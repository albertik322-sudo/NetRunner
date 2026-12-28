#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    EXPECT(b.example(-1));
    for(auto type:{"pc","printer","phone","camera","iot","phone","pc","switch"})b.add(type,0,0);
    auto ip=[](int id){return "192.168.11."+QString::number(id);};
    int sensorWire=-1;
    for(int id=1;id<=7;++id){
        EXPECT(b.configure(id,{{"op","host"},{"ip",ip(id)},{"prefix",24}}));
        int wire=b.connectPorts(id,"",8,"","auto",3);
        EXPECT(wire>0);if(id==5)sensorWire=wire;
    }
    auto action=[&](int from,QString task,int to=0,QString value=""){
        return b.configure(from,{{"op","station"},{"action",task},{"target",ip(to)},{"value",value}});
    };
    auto set=[&](int id,Map settings){
        settings["op"]="station";settings["action"]="settings";
        return b.configure(id,settings);
    };
    auto get=[&](int id){return b.stationInfo(id);};
    auto video=[&](int id){return get(id)["video"].toMap();};
    auto call=[&](int id){return get(id)["call"].toMap();};
    auto jobs=[&](){return get(2)["jobs"].toList();};
    auto events=[&](QString type){auto l=b.events(type,0);if(l.empty())return false;
        auto layers=b.details(l.first().toMap()["serial"].toULongLong())["layers"].toList();
        return !layers.empty();};
    b.advance(33*SEC);EXPECT(b.diagnose().isEmpty());
    EXPECT(!action(1,"print",2));EXPECT(!action(1,"print",2,QString(8193,'A')));
    EXPECT(action(1,"print",2,"Курсовая работа"));b.advance(100*MS);
    EXPECT(jobs().size()==1&&!flag(jobs().value(0).toMap(),"done"));
    b.advance(SEC);EXPECT(events("IPP"));EXPECT(num(get(1),"received")==1);
    EXPECT(action(1,"job",2));b.advance(SEC);EXPECT(num(get(1)["print"].toMap(),"state")==5);
    b.advance(SEC);EXPECT(action(1,"job",2));b.advance(SEC);EXPECT(num(get(1)["print"].toMap(),"state")==9);
    EXPECT(action(1,"printer",2));b.advance(SEC);EXPECT(num(get(1)["print"].toMap(),"ppm")==20);
    EXPECT(str(jobs().value(0).toMap(),"body")=="Курсовая работа"&&num(get(2),"received")==1);
    QString large=QString(3000,QString("б")[0]);EXPECT(action(7,"print",2,large));b.advance(3*SEC);
    EXPECT(str(jobs().value(0).toMap(),"body")==large);
    EXPECT(set(2,{{"enabled",false}}));EXPECT(action(1,"print",2,"test"));b.advance(SEC);
    EXPECT(jobs().size()==2&&str(get(1),"result").contains("ответа"));
    EXPECT(!set(2,{{"enabled",true},{"ppm",0}}));
    EXPECT(set(2,{{"enabled",true},{"ppm",60}}));
    EXPECT(action(7,"cancelJob",2));b.advance(SEC);EXPECT(num(jobs().value(0).toMap(),"state")==7);
    EXPECT(action(2,"clear"));EXPECT(jobs().isEmpty());
    EXPECT(action(1,"watch",4));b.advance(SEC);
    EXPECT(events("RTSP")&&events("RTP"));auto v=video(1);
    EXPECT(flag(v,"active")&&num(v,"frames")==5&&num(v,"received")==25);
    EXPECT(str(v,"image").startsWith("data:image/png;base64,"));
    EXPECT(action(7,"watch",4));b.advance(SEC);
    EXPECT(!flag(video(7),"active")&&str(get(7),"result").contains("453"));
    EXPECT(str(v,"image")!=str(video(1),"image"));
    EXPECT(action(1,"pause"));b.advance(SEC);EXPECT(flag(video(1),"paused")&&flag(video(4),"paused"));
    int paused=num(video(4),"sent");b.advance(3*SEC);EXPECT(num(video(4),"sent")==paused);
    EXPECT(action(1,"resume"));b.advance(SEC);EXPECT(num(video(4),"sent")>paused&&events("RTCP"));
    EXPECT(action(1,"stop"));b.advance(SEC);
    EXPECT(!flag(video(1),"active")&&!flag(video(4),"active"));
    auto sent=num(video(4),"sent");b.advance(SEC);EXPECT(num(video(4),"sent")==sent);
    EXPECT(action(7,"watch",4));b.advance(11*SEC);
    EXPECT(!flag(video(7),"active")&&num(video(7),"frames")==40&&!flag(video(4),"active"));
    EXPECT(set(5,{{"enabled",true},{"temperature",-32}}));EXPECT(action(1,"measure",5));b.advance(SEC);
    EXPECT(str(get(1),"response")=="-3.2"&&events("CoAP"));
    EXPECT(action(1,"lamp",5,"1"));b.advance(SEC);EXPECT(flag(get(5),"lamp"));
    EXPECT(action(7,"lamp",5));b.advance(SEC);EXPECT(str(get(7),"response")=="1");
    EXPECT(!action(1,"lamp",5,"abc"));EXPECT(!set(5,{{"enabled",true},{"temperature",3000}}));
    EXPECT(b.configure(sensorWire,{{"op","line"},{"enabled",false}}));
    EXPECT(action(1,"measure",5));b.advance(SEC);EXPECT(str(get(1),"response").isEmpty());
    EXPECT(b.configure(sensorWire,{{"op","line"},{"enabled",true}}));b.advance(80*SEC);
    EXPECT(str(get(1),"response")=="-3.2");
    EXPECT(action(1,"observe",5));b.advance(SEC);
    EXPECT(num(get(5),"observers")==1&&flag(get(1)["coap"].toMap(),"active"));
    EXPECT(set(5,{{"enabled",true},{"temperature",271},{"lamp",true}}));b.advance(SEC);
    EXPECT(str(get(1)["coap"].toMap(),"reading")=="27.1"&&num(get(1)["coap"].toMap(),"changes")==2);
    EXPECT(action(1,"unobserve"));b.advance(SEC);EXPECT(!num(get(5),"observers"));
    EXPECT(set(5,{{"enabled",true},{"temperature",-32},{"lamp",true}}));b.advance(SEC);
    EXPECT(str(get(1),"response")=="27.1");
    EXPECT(action(3,"call",6));b.advance(2*SEC);
    EXPECT(events("SIP")&&flag(call(3),"talk")&&flag(call(6),"talk"));
    EXPECT(num(call(6),"received")>50&&num(call(3),"received")>50);
    EXPECT(action(1,"call",3));b.advance(SEC);EXPECT(!flag(call(1),"active")&&str(get(1),"result").contains("486"));
    EXPECT(action(6,"end"));b.advance(SEC);EXPECT(!flag(call(3),"active")&&!flag(call(6),"active"));
    EXPECT(set(6,{{"enabled",true},{"answer",false}}));EXPECT(action(3,"call",6));b.advance(SEC);
    EXPECT(flag(call(6),"incoming")&&!flag(call(3),"talk"));
    EXPECT(action(6,"accept"));b.advance(SEC);EXPECT(flag(call(3),"talk"));
    b.advance(9*SEC);EXPECT(!flag(call(6),"active")&&num(call(3),"received")==400);
    EXPECT(num(call(6)["quality"].toMap(),"reports")>0&&num(call(3)["quality"].toMap(),"lost")==0);
    auto sound=[&](int id){return call(id)["quality"].toMap();};
    EXPECT(num(sound(3),"played")==400&&!num(sound(3),"gaps")&&str(sound(3),"sound")==QString(50,'1'));
    EXPECT(flag(sound(6),"remoteXr")&&num(sound(6),"remoteBuffer")==60);
    bool extended=false;
    for(const auto& item:b.events("RTCP",0)){
        auto entry=b.details(num(item.toMap(),"serial"));
        extended|=QJsonDocument::fromVariant(entry).toJson().contains("RTCP XR");
    }
    EXPECT(extended);
    EXPECT(b.configure(3,{{"op","station"},{"action","call"},{"target",ip(6)},{"seconds",5},{"adaptive",true}}));
    b.advance(SEC);EXPECT(action(6,"accept"));b.advance(7*SEC);
    EXPECT(flag(sound(3),"adaptive")&&num(sound(3),"buffer")==20&&num(sound(3),"peak")==60);
    EXPECT(flag(sound(6),"remoteAuto")&&num(sound(6),"remoteBuffer")<=60&&num(sound(6),"remoteBuffer")>=20);
    EXPECT(!b.configure(3,{{"op","station"},{"action","call"},{"target",ip(6)},{"seconds",61}}));
    EXPECT(!action(6,"accept"));EXPECT(!action(1,"call",1));
    EXPECT(action(3,"call",6));b.advance(SEC);EXPECT(action(6,"end"));b.advance(SEC);EXPECT(!flag(call(3),"active"));
    QTemporaryDir tmp;auto url=QUrl::fromLocalFile(tmp.filePath("devices.ntt"));
    auto saved=b.snapshot();EXPECT(b.save(url));EXPECT(b.open(url));b.advance(40*SEC);EXPECT(b.snapshot()==saved);
    EXPECT(num(get(2),"ppm")==60);
    EXPECT(!flag(get(6),"answer")&&flag(get(5),"lamp")&&num(get(5),"temperature")==-32);
    EXPECT(action(1,"lamp",5,"0"));b.advance(SEC);EXPECT(!flag(get(5),"lamp"));
    EXPECT(action(1,"watch",4));b.advance(SEC);EXPECT(b.configure(4,{{"op","power"}}));
    b.advance(17*SEC);EXPECT(!flag(video(1),"active"));
    EXPECT(b.configure(4,{{"op","power"}}));b.advance(30*SEC);EXPECT(action(1,"watch",4));b.advance(SEC);EXPECT(num(video(1),"frames")>0);
    EXPECT(b.example(-1));EXPECT(b.add("iot",-30,0)==1&&b.add("ap",0,0)==2);
    Map cfg{{"op","radio"},{"enabled",true},{"ssid","Lab"},{"key","test-home-6"},{"auth","wpa3"},{"secure",true},{"band",60},{"wifi6",true}};
#ifdef NETTRACER_WIREGUARD
    EXPECT(b.configure(2,cfg));EXPECT(b.configure(1,cfg));b.advance(SEC);
    EXPECT(str(b.info(1)["radio"].toMap(),"state")=="Подключено");
#endif
    std::cout<<checks<<" peripherals checks, "<<failures<<" failures\n";
    return failures?1:0;
}
