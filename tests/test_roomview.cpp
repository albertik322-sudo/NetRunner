#include "RoomView.h"
#include "RadioModel.h"
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QLineF>
#include <QThread>
#include <iostream>

using namespace net::rf;
namespace {
int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)&&++failures<16)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}while(false)

QVariantMap radio(int id,int x,int floor=1){
    return {{"id",id},{"name",QString("AP%1").arg(id)},{"type","ap"},{"power",true},{"wireless",true},
        {"x",x},{"y",0},{"storey",floor},{"band",24},{"channel",6},{"rfWidth",20},{"dbm",15},{"measured",true}};
}

// Drain queued completions, including stale jobs and deferred watcher deletes.
// A zero-radio layout has no progress callbacks of its own to wait for.
void settle(RoomView& view,int expected){
    QElapsedTimer clock;
    clock.start();
    while(clock.elapsed()<10000){
        QCoreApplication::processEvents(QEventLoop::AllEvents,20);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        if(!view.findChild<QFutureWatcherBase*>())break;
        QThread::msleep(1);
    }
    EXPECT(!view.findChild<QFutureWatcherBase*>());
    EXPECT(view.loaded()==expected&&view.failed()==0);
}

void survey(){
    int progress=0;
    RoomView v;
    v.setSize({960,660});
    auto lower=radio(1,-30),upper=radio(2,30,2);
    const QVariantMap pc{{"id",3},{"type","pc"},{"name","PC3"},{"power",true},{"x",32},{"y",22}};
    const QVariantMap wall{{"id",8},{"x",0},{"y",-20},{"x2",0},{"y2",20},
        {"material","brick"},{"title","Brick"},{"db24",9},{"db5",13}};
    QVariantMap layout{{"devices",QVariantList{lower,upper,pc}},{"walls",QVariantList{wall}},
        {"bounces",true},{"storey",1}};
    v.setProbe({-17,0,.25f});
    v.setLayout(layout);
    EXPECT(v.deviceCount()==2&&v.wallCount()==1&&v.radios().size()==2);
    EXPECT(v.markers().size()==1&&v.markers().first().toMap()["id"]==1);
    EXPECT(v.reading()["id"]==1&&v.reading()["floor"].toBool()&&v.reading()["ceiling"].toBool());
    settle(v,2);
    QObject::connect(&v,&RoomView::progressChanged,&v,[&]{++progress;});
    const Site ap{1,{-30,0,0},{24,6,20},15,.1,true,false,1,800,true};
    const Wall brick{8,{0,-20},{0,20},9,13,-1,Material::Brick};
    auto comparePath=[&](int floor){
        const auto p=v.probe();
        const auto path=receive(ap,{p.x(),p.y(),elevation(floor)+(std::clamp(double(p.z()),.1,2.9)-1.5)*10.},{brick},-1.e9,8,nullptr,true);
        const auto m=v.reading();
        EXPECT(m["id"]==1&&m["storey"]==1&&m["frequency"]==2437);
        EXPECT(m["level"]==path.signal&&m["direct"]==path.directLevel);
        EXPECT(m["distance"]==path.metres&&m["loss"]==path.wallLoss&&m["slabs"]==path.slabs);
        EXPECT(m["hits"]==int(path.hits.size())-path.slabs);
        EXPECT(m["crossings"].toList().size()==int(path.hits.size()));
        EXPECT(m["echoes"]==int(path.echoes.size())&&m["reflected"].toList().size()==int(path.echoes.size()));
        EXPECT(m["edges"]==int(path.edges.size())&&m["diffracted"].toList().size()==int(path.edges.size()));
    };
    comparePath(1);
    v.setPresentation({{"selected",1}});
    v.setProbe({30,0,1.5f});
    comparePath(1);
    const auto crossing=v.reading()["crossings"].toList();
    EXPECT(crossing.size()==1&&crossing.first().toMap()["name"]=="Brick"&&crossing.first().toMap()["loss"]==9.);
    EXPECT(v.reading()["distance"]==6.&&v.reading()["slabs"]==0);
    for(float height:{-1.f,.1f,1.5f,2.9f,10.f}){
        v.setProbe({17,-4,height});
        EXPECT(v.probe().z()==std::clamp(height,.1f,2.9f));
        EXPECT(QLineF(v.onFloor(v.pin()),{17,-4}).length()<1.e-6);
        comparePath(1);
    }
    const auto point=v.probe();
    v.setProbe({float(qQNaN()),0,1});
    v.setProbe({0,0,float(qInf())});
    EXPECT(v.probe()==point);
    v.setProbe({-30,0,1.5f});
    auto original=v.reading();
    original.remove("ink");
    const auto pin=v.pin();
    for(float yaw:{-45.f,0.f,137.f}){
        v.setOrbit({yaw,37,1.3f});
        v.setPan({27,-14});
        EXPECT(QLineF(v.onFloor(v.pin()),{-30,0}).length()<1.e-6&&v.pin()!=pin);
    }
    v.setSeconds(3.f);
    v.setSize({800,580});
    v.setPresentation({{"selected",1},{"dark",true},{"solid",true},{"section",true},{"echoes",false},{"paths",false}});
    auto changed=v.reading();
    changed.remove("ink");
    EXPECT(changed==original&&v.loaded()==2&&v.failed()==0);
    v.setOrbit({0,89,1});
    const auto hit=v.hit(v.pin());
    EXPECT(hit["id"]==1&&hit["radio"].toBool()&&hit["at"].toPointF()==QPointF(-30,0));
    v.setProbe({32,22,1.5f});
    const auto computer=v.hit(v.pin());
    EXPECT(computer["id"]==3&&computer["type"]=="pc"&&!computer["radio"].toBool());
    EXPECT(v.hit({-800,-600}).isEmpty());
    v.setLayout(layout);
    EXPECT(progress==0);

    layout["storey"]=2;
    v.setLayout(layout);
    EXPECT(v.deviceCount()==1&&v.wallCount()==0&&v.radios().size()==2);
    EXPECT(v.markers().size()==1&&v.markers().first().toMap()["id"]==2);
    v.setProbe({30,0,.25f});
    comparePath(2);
    EXPECT(v.reading()["hits"]==1&&v.reading()["slabs"]==1);
    const auto mixed=v.reading()["crossings"].toList();
    EXPECT(mixed.size()==2&&mixed[0].toMap()["name"]=="Brick"&&
           mixed[1].toMap()["name"]==QStringLiteral("Перекрытие 1–2"));
    // Slab ids -2 and -3 overlap the floor and ceiling echo ids.
    layout["storey"]=4;
    v.setLayout(layout);
    comparePath(4);
    EXPECT(v.reading()["hits"]==0&&v.reading()["slabs"]==3);
    const auto slabs=v.reading()["crossings"].toList();
    EXPECT(slabs.size()==3&&slabs[1].toMap()["name"]==QStringLiteral("Перекрытие 2–3")&&
           slabs[2].toMap()["name"]==QStringLiteral("Перекрытие 3–4"));
    layout["storey"]=2;
    v.setLayout(layout);
    v.setPresentation({{"selected",0}});
    EXPECT(v.reading()["id"]==2&&v.reading()["slabs"]==0&&v.reading()["distance"]==1.25);
    v.setPresentation({{"selected",1}});
    EXPECT(v.reading()["id"]==1);
    lower["power"]=false;
    layout["devices"]=QVariantList{lower,upper,pc};
    v.setLayout(layout);
    EXPECT(v.reading()["id"]==2&&v.radios().size()==1);
    v.setPresentation({{"selected",987}});
    EXPECT(v.reading()["id"]==2);
    settle(v,1);
}

void pulseRange(){
    int updates=0;
    RoomView v;
    auto range=[&]{return v.pulseRange();};
    EXPECT(range()==12.&&v.property("pulseRange").toDouble()==12.);
    auto ap=radio(1,0),quiet=radio(2,180);
    ap["band"]=50;ap["channel"]=36;ap["dbm"]=18;
    quiet["reflections"]=false;
    const QVariantMap pc{{"id",3},{"type","pc"},{"x",40},{"y",0}};
    const QVariantMap mirror{{"id",4},{"x",240},{"x2",240},{"y",-22},{"y2",22},
        {"db24",80},{"db5",80},{"db6",80},{"material","metal"},{"specimen",1}};
    v.setProbe({40,0,1.5f});
    QObject::connect(&v,&RoomView::pulseRangeChanged,&v,[&]{++updates;});
    v.setLayout({{"devices",QVariantList{ap,quiet,pc}},{"walls",QVariantList{mirror}}});
    // At 4 m from the transmitter the reflection off the 24 m wall travels
    // 44 m. The former direct-distance timeline stopped at 35.316 m.
    const auto rays=v.reading()["reflected"].toList();
    EXPECT(v.reading()["distance"]==4.&&rays.size()==1&&rays.first().toMap()["distance"]==44.);
    EXPECT(updates==1&&range()>=47.39); // Exact probe already available before the grid.
    settle(v,2);
    const double all=range();
    EXPECT(updates==3&&all>50.&&all<56.);
    v.setPresentation({{"selected",2}});
    EXPECT(range()>20.&&range()<26.);
    v.setPresentation({{"selected",1},{"echoes",false}});
    // Diffraction around the panel survives hiding the specular echoes.
    EXPECT(range()>std::hypot(25.8,6.,1.4)+3.4&&range()<34.);
    const auto before=updates;
    v.setPresentation({{"selected",1}});
    EXPECT(updates==before+1&&range()==all);
    v.setPresentation({});
    EXPECT(range()==all);
    auto distant=radio(5,100000,2);
    distant["dbm"]=-5;
    v.setLayout({{"devices",QVariantList{pc,distant}}});
    settle(v,1);
    EXPECT(v.reading()["level"].toDouble()<-112.&&range()==12.);
}

QVariantMap batch(int count,int start){
    QVariantList devices;
    for(int i=0;i<count;++i)devices<<radio(start+i,20*i);
    auto off=radio(start+100,-20),disabled=radio(start+101,-40);
    off["power"]=false;
    disabled["wireless"]=false;
    devices<<off<<disabled;
    return {{"devices",devices},{"bounces",true}};
}

void cancellation(){
    for(int i=0;i<4;++i){
        RoomView abandoned;
        abandoned.setLayout(batch(6,100+i));
        EXPECT(abandoned.findChild<QFutureWatcherBase*>());
    }
    QList<int> progress;
    RoomView v;
    QObject::connect(&v,&RoomView::progressChanged,&v,[&]{progress<<v.loaded();});
    // Change the layout before dispatching any of the previous jobs' events.
    for(int size:{7,1,3,6,2,5,0}){
        v.setLayout(batch(size,10*size+1));
        EXPECT(v.deviceCount()==size+2&&v.radios().size()==size);
        EXPECT(v.loaded()==0&&v.failed()==0);
    }
    EXPECT(v.reading().isEmpty()&&v.markers().isEmpty());
    progress.clear();
    settle(v,0);
    EXPECT(progress.isEmpty());
    v.setLayout(batch(8,100));
    progress.clear();
    v.setLayout(batch(3,200));
    settle(v,3);
    EXPECT((progress==QList<int>{0,1,2,3}));
    EXPECT(v.reading()["id"]==200&&v.radios().size()==3);
    v.setPresentation({{"selected",202}});
    EXPECT(v.reading()["id"]==202&&v.radios().size()==3);
    v.setPresentation({{"selected",0}});
    EXPECT(v.reading()["id"]==200&&v.loaded()==3);
    v.setProbe({40,0,1.5f});
    EXPECT(v.reading()["id"]==202&&v.loaded()==3);
    EXPECT((progress==QList<int>{0,1,2,3}));
    v.setLayout({});
    EXPECT(v.deviceCount()==0&&v.radios().isEmpty()&&v.reading().isEmpty()&&v.loaded()==0);
}
}

int main(int argc,char** argv){
    qputenv("QT_QPA_PLATFORM","offscreen");
    QGuiApplication app(argc,argv);
    if(app.platformName()!="offscreen")return 2;
    survey();
    pulseRange();
    cancellation();
    EXPECT(app.allWindows().isEmpty());
    std::cout<<"room view checks "<<checks<<" failed "<<failures<<"\n";
    return failures?1:0;
}
