#include "RoomView.h"
#include "RoomFrame.h"
#include "RoomAnalysis.h"
#include <QFutureWatcher>
#include <QThreadPool>
#include <QtConcurrentRun>

using namespace room;
namespace {
QThreadPool* volumePool(){
    static QThreadPool pool;
    static const bool configured=[](){pool.setMaxThreadCount(2);return true;}();
    Q_UNUSED(configured)
    return &pool;
}
}
RoomView::RoomView(QQuickItem* parent):QQuickRhiItem(parent),data(std::make_unique<RoomData>()){}
RoomView::~RoomView(){
    if(data->cancelled)data->cancelled->store(true);
}
QVariantMap RoomView::layout()const{return data->layout;}
void RoomView::setLayout(const QVariantMap& value){
    if(data->layout==value)return;
    data->layout=value;
    if(data->cancelled)data->cancelled->store(true);
    data->cancelled=std::make_shared<std::atomic_bool>(false);
    auto& frame=data->frame;
    frame.scene=std::make_shared<Scene>(Scene::read(value));
    frame.layers.assign(frame.scene->sites.size(),{});
    const int selected=data->presentation.value("selected").toInt();
    frame.selected=frame.scene->find(selected)?selected:0;
    ++frame.staticRevision;
    data->next=0;
    data->active=data->loaded=data->failed=0;
    updateCamera();
    survey();
    emit markersChanged();
    emit layoutChanged();
    emit progressChanged();
    launch();
}
void RoomView::launch(){
    const auto scene=data->frame.scene;
    const auto cancelled=data->cancelled;
    while(data->active<2&&data->next<scene->sites.size()){
        const size_t slot=data->next++;
        ++data->active;
        auto watcher=new QFutureWatcher<Layer>(this);
        connect(watcher,&QFutureWatcher<Layer>::finished,this,[this,slot,watcher,cancelled]{
            watcher->deleteLater();
            if(cancelled->load())return;
            --data->active;
            auto layer=watcher->result();
            if(layer&&layer->nx>0){
                data->frame.layers[slot]=std::move(layer);
                ++data->loaded;
                emit pulseRangeChanged();
            }else ++data->failed;
            update();
            emit progressChanged();
            launch();
        });
        watcher->setFuture(QtConcurrent::run(volumePool(),[scene,cancelled,slot]() -> Layer {
            if(cancelled->load())return {};
            return std::make_shared<Volume>(buildVolume(scene->sites[slot],scene->walls,
                scene->bounds,scene->storey,scene->bounces,cancelled.get(),int(scene->sites.size())));
        }));
    }
}
QVariantMap RoomView::presentation()const{return data->presentation;}
void RoomView::setPresentation(const QVariantMap& value){
    if(value==data->presentation)return;
    data->presentation=value;
    auto& f=data->frame;
    const bool dark=value["dark"].toBool();
    const bool solid=value["solid"].toBool();
    const int selected=value["selected"].toInt();
    const bool needsSurvey=f.selected!=selected||f.dark!=dark;
    const bool oldEchoes=f.echoes,oldPaths=f.paths;
    const int oldKey=f.pathKey;
    if(f.dark!=dark||f.solid!=solid||(f.scene->sites.size()>180&&f.selected!=selected))
        ++f.staticRevision;
    f.dark=dark;f.solid=solid;
    f.selected=f.scene->find(selected)?selected:0;
    f.echoes=value.value("echoes",true).toBool();
    f.paths=value.value("paths",true).toBool();
    f.fresnel=value["fresnel"].toBool();
    f.pathKey=f.paths?value.value("pathKey",allPaths).toInt():allPaths;
    if(f.pathKey<allPaths||f.pathKey>firstEdge+1)f.pathKey=allPaths;
    f.section=value["section"].toBool();
    ++f.pathRevision;
    if(needsSurvey)survey();
    else if(f.echoes!=oldEchoes||f.paths!=oldPaths||f.pathKey!=oldKey)emit pulseRangeChanged();
    emit presentationChanged();
    emit markersChanged();
    update();
}
QVector3D RoomView::orbit()const{return data->orbit;}
void RoomView::setOrbit(QVector3D value){
    if(data->orbit==value)return;
    data->orbit=value;
    updateCamera();
    emit cameraChanged();
}
QPointF RoomView::pan()const{return data->pan;}
void RoomView::setPan(QPointF value){
    if(data->pan==value)return;
    data->pan=value;
    updateCamera();
    emit cameraChanged();
}
void RoomView::geometryChange(const QRectF& rect,const QRectF& old){
    QQuickRhiItem::geometryChange(rect,old);
    if(data&&rect.size()!=old.size())updateCamera();
}
void RoomView::updateCamera(){
    const auto orbit=data->orbit;
    auto& f=data->frame;
    const auto before=f.camera.scale;
    f.camera=Camera::fit(f.scene->bounds,size(),orbit.x(),orbit.y(),orbit.z(),data->pan);
    if(!qFuzzyCompare(before,f.camera.scale))++f.staticRevision;
    emit markersChanged();
    update();
}
QVector3D RoomView::probe()const{return data->frame.probe;}
void RoomView::setProbe(QVector3D value){
    if(!std::isfinite(value.x())||!std::isfinite(value.y())||!std::isfinite(value.z()))return;
    value.setZ(std::clamp(value.z(),.1f,2.9f));
    if(data->frame.probe==value)return;
    data->frame.probe=value;
    survey();
    emit probeChanged();
    emit markersChanged();
}
float RoomView::seconds()const{return data->frame.seconds;}
void RoomView::setSeconds(float value){
    if(value==data->frame.seconds)return;
    data->frame.seconds=value;
    emit secondsChanged();
    update();
}
float RoomView::pulseMetres()const{return data->frame.pulseMetres;}
double RoomView::pulseRange()const{
    const auto& f=data->frame;
    double reach=0.;
    for(size_t i=0;i<f.layers.size();++i){
        const auto& layer=f.layers[i];
        if(!layer||(f.selected&&f.scene->sites[i].id!=f.selected))continue;
        reach=std::max(reach,layer->pulseReach);
        if(f.echoes)reach=std::max(reach,layer->echoReach);
    }
    // The exact probe can lie between samples and the ray overlay shows
    // one more reflection than the volume. It is also ready before the grid.
    const auto& p=f.path;
    if(p.id){
        constexpr double threshold=-112.;
        if(p.directLevel>threshold||(f.paths&&f.pathKey==directPath))
            reach=std::max(reach,p.metres);
        auto include=[&](const auto& rays,size_t count){
            for(size_t i=0;i<std::min(count,rays.size());++i)
                if(rays[i].dbm>threshold)reach=std::max(reach,rays[i].metres);
        };
        if(f.echoes)include(p.echoes,f.paths?3:2);
        include(p.edges,1);
        const auto inspect=[&](const auto& rays,int first){
            const int index=f.pathKey-first;
            if(index>=0&&size_t(index)<rays.size())
                reach=std::max(reach,rays[size_t(index)].metres);
        };
        if(f.paths){
            if(f.echoes)inspect(p.echoes,firstEcho);
            inspect(p.edges,firstEdge);
        }
    }
    // Leave room for the slowest fade (1.66 * 2 m in roomfield.frag).
    return std::max(12.,reach+3.4);
}
void RoomView::setPulseMetres(float value){
    if(value==data->frame.pulseMetres||!std::isfinite(value))return;
    data->frame.pulseMetres=value;
    emit pulseMetresChanged();
    update();
}
int RoomView::loaded()const{return data->loaded;}
int RoomView::failed()const{return data->failed;}
bool RoomView::graphicsError()const{return data->graphicsError;}
void RoomView::setGraphicsError(bool value){
    if(data->graphicsError==value)return;
    data->graphicsError=value;
    emit graphicsErrorChanged();
}
int RoomView::deviceCount()const{return int(data->frame.scene->nodes.size());}
int RoomView::wallCount()const{
    const Scene& scene=*data->frame.scene;
    return int(std::count_if(scene.walls.begin(),scene.walls.end(),
        [&](const auto& w){return w.storey==scene.storey;}));
}
QRectF RoomView::bounds()const{return data->frame.scene->bounds;}
QVariantList RoomView::radios()const{return data->radios;}
QVariantMap RoomView::reading()const{return data->reading;}
QVariantMap RoomView::spectrum()const{
    const auto& f=data->frame;
    const auto* ap=f.scene->find(f.path.id);
    return ap?channelResponse(*ap,f.path):QVariantMap{};
}
void RoomView::survey(){
    auto& f=data->frame;
    const Scene& scene=*f.scene;
    data->radios.clear();
    data->reading.clear();
    f.path={};
    const QPointF at(f.probe.x(),f.probe.y());
    for(size_t i=0;i<scene.sites.size();++i){
        const auto& ap=scene.sites[i];
        auto path=scene.path(ap.id,at,f.probe.z());
        QVariantMap item{{"id",ap.id},{"name",scene.title(ap.id)},{"ink",f.ink(i)},
            {"storey",net::rf::storeyAt(ap.at.z)},{"dbm",ap.power},{"frequency",ap.band.frequency()},
            {"channel",ap.band.channel},{"level",path.signal},{"reflects",ap.reflections},
            {"x",ap.at.x},{"y",ap.at.y}};
        data->radios<<item;
        if(f.selected?f.selected!=ap.id:(f.path.id&&path.signal<=f.path.signal))continue;
        f.path=std::move(path);
        data->reading=item;
    }
    const auto& p=f.path;
    if(p.id){
        auto& m=data->reading;
        m["distance"]=p.metres;
        m["loss"]=p.wallLoss;
        m["direct"]=p.directLevel;
        m["hits"]=int(p.hits.size())-p.slabs;
        m["slabs"]=p.slabs;
        m["echoes"]=int(p.echoes.size());
        m["edges"]=int(p.edges.size());
        m["floor"]=std::any_of(p.echoes.begin(),p.echoes.end(),
            [](const auto& e){return e.id==net::rf::floorEchoId||e.secondId==net::rf::floorEchoId;});
        m["ceiling"]=std::any_of(p.echoes.begin(),p.echoes.end(),
            [](const auto& e){return e.id==net::rf::ceilingEchoId||e.secondId==net::rf::ceilingEchoId;});
        describePaths(m,scene,p,{at.x(),at.y(),net::rf::elevation(scene.storey)+f.z()});
        QVariantList details;
        for(const auto& hit:p.hits){
            const auto title=hit.id<0?QStringLiteral("Перекрытие %1–%2").arg(-hit.id).arg(1-hit.id):
                                      scene.title(hit.id);
            details<<QVariantMap{{"name",title},{"loss",hit.loss},{"angle",hit.angle}};
        }
        m["crossings"]=details;
        details.clear();
        for(const auto& e:p.echoes){
            auto title=scene.title(e.id);
            if(e.twice())title+=" → "+scene.title(e.secondId);
            details<<QVariantMap{{"name",title},{"distance",e.metres},{"delay",e.delay},{"dbm",e.dbm}};
        }
        m["reflected"]=details;
        details.clear();
        for(const auto& e:p.edges)
            details<<QVariantMap{{"name",scene.title(e.id)},{"distance",e.metres},{"delay",e.delay},{"dbm",e.dbm}};
        m["diffracted"]=details;
    }
    ++f.pathRevision;
    emit surveyChanged();
    emit pulseRangeChanged();
    update();
}
QVariantList RoomView::markers()const{
    const auto& f=data->frame;
    QVariantList list;
    for(size_t i=0;i<f.scene->sites.size();++i){
        const auto& ap=f.scene->sites[i];
        if(net::rf::storeyAt(ap.at.z)!=f.scene->storey)continue;
        auto pt=f.camera.project({ap.at.x,ap.at.y},std::max(2.,-15.+f.size()));
        if(pt.x()<0||pt.x()>width()||pt.y()<0||pt.y()>height())continue;
        list<<QVariantMap{{"id",ap.id},{"name",f.scene->title(ap.id)},{"ink",f.ink(i)},{"at",pt}};
    }
    return list;
}
QVariantList RoomView::track()const{
    // The camera is orthographic. Project only the vertices of the chosen
    // ray when it or the camera changes, then interpolate by path length.
    const auto& f=data->frame;
    if(!f.paths||f.pathKey<directPath||f.fresnel)return {};
    const auto* ap=f.scene->find(f.path.id);
    if(!ap)return {};
    QVariantList points;
    auto add=[&](net::rf::Point p,double d,const QString& name){
        const auto at=f.camera.project({p.x,p.y},p.z-net::rf::elevation(f.scene->storey));
        points<<QVariantMap{{"at",at},{"metres",d},{"name",name}};
    };
    add(ap->at,0.,f.scene->title(ap->id));
    double length=f.path.metres;
    if(f.pathKey>=firstEdge){
        const auto i=size_t(f.pathKey-firstEdge);
        if(i>=f.path.edges.size())return {};
        const auto& e=f.path.edges[i];
        add(e.point,e.firstLeg,QStringLiteral("Край · ")+f.scene->title(e.id));
        length=e.metres;
    }else if(f.pathKey>=firstEcho){
        const auto i=size_t(f.pathKey-firstEcho);
        if(!f.echoes||i>=f.path.echoes.size())return {};
        const auto& e=f.path.echoes[i];
        add(e.point,e.firstLeg,f.scene->title(e.id));
        if(e.twice())add(e.second,e.firstLeg+e.middleLeg,f.scene->title(e.secondId));
        length=e.metres;
    }
    points<<QVariantMap{{"at",pin()},{"metres",length},{"name",QStringLiteral("Приём")}};
    return points;
}
QPointF RoomView::pin()const{
    const auto& f=data->frame;
    return f.camera.project({f.probe.x(),f.probe.y()},f.z());
}
double RoomView::pixelsPerMetre()const{return data->frame.camera.scale*10.;}
QPointF RoomView::onFloor(QPointF at)const{
    const auto& f=data->frame;
    return f.camera.pick(at,f.z());
}
QVariantMap RoomView::hit(QPointF at)const{
    const auto& f=data->frame;
    const Device* pick=nullptr;
    auto radius=std::max(8.,f.size()*f.camera.scale*.58);
    for(const auto& d:f.scene->nodes){
        auto distance=QLineF(at,f.camera.project(d.at,-15+f.size()*.41)).length();
        if(distance<radius){pick=&d;radius=distance;}
    }
    if(!pick)return {};
    return {{"id",pick->id},{"name",pick->name},{"type",pick->type},{"power",pick->power},
        {"radio",bool(f.scene->find(pick->id))},{"at",pick->at}};
}
