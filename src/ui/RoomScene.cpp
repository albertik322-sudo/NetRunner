#include "RoomScene.h"
#include <QSet>

namespace room {
using namespace net::rf;
namespace {
bool inside(QPointF p){
    return std::abs(p.x())<=200000.&&std::abs(p.y())<=200000.;
}
int level(const QVariantMap& m){
    return std::clamp(m.value("storey",1).toInt(),1,topStorey);
}
}
Scene Scene::read(const QVariantMap& layout){
    Scene scene;
    scene.storey=level(layout);
    scene.bounces=layout.value("bounces").toBool();
    QPointF lo(1e9,1e9),hi(-1e9,-1e9);
    auto include=[&](QPointF p){
        lo={std::min(lo.x(),p.x()),std::min(lo.y(),p.y())};
        hi={std::max(hi.x(),p.x()),std::max(hi.y(),p.y())};
    };
    QSet<int> seen;
    const auto devices=layout.value("devices").toList();
    for(const auto& item:devices){
        auto m=item.toMap();
        Device d{m["id"].toInt(),m["type"].toString(),m["name"].toString(),
                 {m["x"].toDouble(),m["y"].toDouble()},m["power"].toBool()};
        if(d.id<1||seen.contains(d.id)||!inside(d.at))continue;
        seen.insert(d.id);
        const auto storey=level(m);
        scene.names.insert(d.id,d.name);
        if(storey==scene.storey){
            scene.nodes.push_back(d);
            include(d.at);
        }
        // Keep radios from other floors. The RF solver handles slab crossings.
        if(d.type!="ap"||!d.power||!m.value("wireless").toBool())continue;
        Site s;
        s.id=d.id;
        s.at={d.at.x(),d.at.y(),elevation(storey)};
        s.band={m["band"].toInt(),m["channel"].toInt(),m["rfWidth"].toInt()};
        s.power=m.value("dbm",15).toDouble();
        s.utilization=std::clamp(m.value("load",10).toDouble(),0.,95.)*.01;
        s.reflections=m.value("reflections",true).toBool();
        s.measured=m["measured"].toBool();
        s.wifi6=m["wifi6"].toBool()||s.band.ghz==60;
        s.streams=std::clamp(m["streams"].toInt(),1,4);
        if(!s.band.valid()||!(s.power>=-5&&s.power<=32))continue;
        scene.sites.push_back(s);
    }
    const QStringList media{"drywall","glass","wood","brick","concrete","metal"};
    const auto walls=layout.value("walls").toList();
    for(const auto& item:walls){
        if(scene.walls.size()>=256)break;
        const auto m=item.toMap();
        const int id=m["id"].toInt();
        const QPointF a(m["x"].toDouble(),m["y"].toDouble()),b(m["x2"].toDouble(),m["y2"].toDouble());
        const int material=int(media.indexOf(m["material"].toString()));
        if(id<=0||material<0||!inside(a)||!inside(b)||QLineF(a,b).length()<.1)continue;
        const int storey=level(m);
        if(storey==scene.storey){include(a);include(b);}
        scene.names.insert(id,m["title"].toString());
        scene.walls.push_back({id,{a.x(),a.y()},{b.x(),b.y()},
            m["db24"].toInt(),m["db5"].toInt(),m.value("db6",-1).toInt(),
            Material(material),m["rough"].toDouble(),m["specimen"].toInt(),storey});
    }
    if(lo.x()>hi.x())for(const auto& s:scene.sites)include({s.at.x,s.at.y});
    if(lo.x()>hi.x())include({0,0});
    const auto center=(lo+hi)*.5;
    const auto span=hi-lo;
    // Leave room around the outer walls and give a lone AP a useful area.
    auto half=[](double length){return std::max(60.,length*.5+std::max(18.,length*.06));};
    const QPointF delta=span.manhattanLength()<.1?QPointF(146,118):QPointF(half(span.x()),half(span.y()));
    scene.bounds=QRectF(center-delta,center+delta);
    return scene;
}
QString Scene::title(int id)const{
    if(id==floorEchoId)return QStringLiteral("Пол");
    if(id==ceilingEchoId)return QStringLiteral("Потолок");
    return names.value(id);
}
const Site* Scene::find(int id)const{
    auto it=std::find_if(sites.begin(),sites.end(),[&](const Site& s){return s.id==id;});
    return it==sites.end()?nullptr:&*it;
}
Path Scene::path(int id,QPointF xy,double metres)const{
    auto site=find(id);
    if(!site||!inside(xy)||!std::isfinite(metres))return {};
    const double z=elevation(storey)+(std::clamp(metres,.1,2.9)-1.5)*10;
    return receive(*site,{xy.x(),xy.y(),z},walls,-1.e9,8,nullptr,bounces);
}

Camera Camera::fit(QRectF bounds,QSizeF size,double yaw,double pitch,double mag,QPointF pan){
    Camera c;
    c.viewport=size.expandedTo({1,1});
    c.offset=QPointF(c.viewport.width(),c.viewport.height())*.5+pan;
    c.center=bounds.center();
    const double a=yaw*pi/180.,p=std::clamp(pitch,10.,89.)*pi/180.;
    c.ca=std::cos(a);c.sa=std::sin(a);c.cp=std::cos(p);c.sp=std::sin(p);
    const double w=bounds.width(),h=bounds.height();
    const double screenW=std::abs(c.ca)*w+std::abs(c.sa)*h;
    const double screenH=(std::abs(c.ca)*h+std::abs(c.sa)*w)*c.sp+36*c.cp;
    c.scale=std::max(.00001,std::min((c.viewport.width()-44.)/std::max(1.,screenW),
                                       (c.viewport.height()-36.)/screenH))*std::clamp(mag,.25,30.);
    c.depth=std::hypot(w,h)+2*topStorey*storeyPitch;
    return c;
}
QPointF Camera::project(QPointF xy,double z)const{
    auto d=xy-center;
    return offset+QPointF(d.x()*ca-d.y()*sa,sp*(d.x()*sa+d.y()*ca)-z*cp)*scale;
}
QPointF Camera::pick(QPointF point,double z)const{
    const auto p=(point-offset)/scale;
    const double y=(p.y()+z*cp)/sp;
    return center+QPointF(p.x()*ca+y*sa,-p.x()*sa+y*ca);
}
QMatrix4x4 Camera::matrix()const{
    const auto x=2./viewport.width(),y=2./viewport.height();
    // Invert Y for clip space. Positive local Y and height face the viewer.
    QMatrix4x4 result(
        ca*x*scale,-sa*x*scale,0,offset.x()*x-1.,
        -sa*sp*y*scale,-ca*sp*y*scale,cp*y*scale,1.-offset.y()*y,
        -sa*cp/depth,-ca*cp/depth,-sp/depth,0,
        0,0,0,1);
    result.translate(-center.x(),-center.y(),0);
    return result;
}
} // namespace room
