#include "Bridge.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <iostream>

static int checks=0,failed=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failed;}}while(false)
static List suggest(Bridge& b,List focus={}){
    QEventLoop wait;
    auto link=QObject::connect(&b,&Bridge::suggestionsChanged,&wait,[&](){if(!b.planning())wait.quit();});
    b.suggest(focus);
    QTimer::singleShot(15000,&wait,&QEventLoop::quit);wait.exec();QObject::disconnect(link);
    if(b.planning()){EXPECT(false);b.closePlans();return {};}
    auto options=b.plans()["options"].toList();
    if(options.empty())std::cout<<"No proposals: "<<b.plans()["warnings"].toStringList().join(" | ").toStdString()<<"\n";
    return options;
}
static bool ping(Bridge& b,int a,int end){if(!b.probe(a,end))return false;b.advance(2*SEC);return b.probeStatus()["received"]==1;}
static void lab(Bridge& b){
    EXPECT(b.example(-1));EXPECT(b.add("pc",0,0)==1);EXPECT(b.add("laptop",350,0)==2);
}
static void cabling(){
    Bridge b(nullptr,true);lab(b);
    auto before=b.snapshot();auto options=suggest(b);
    EXPECT(options.size()==2);EXPECT(b.snapshot()==before);EXPECT(b.count()==0);EXPECT(!b.applyPlan(19));
    EXPECT(b.applyPlan(0));EXPECT(b.links().size()==1);EXPECT(b.info(1)["ip"]=="192.168.10.10");
    EXPECT(b.info(2)["ip"]=="192.168.10.11");EXPECT(ping(b,1,2));
    EXPECT(!b.applyPlan(0));b.undo(false);EXPECT(b.snapshot()==before);b.undo(true);EXPECT(ping(b,1,2));
    EXPECT(suggest(b).empty());
    lab(b);EXPECT(suggest(b).size()==2);EXPECT(b.applyPlan(1));
    EXPECT(b.links().size()==1&&b.info(1)["ip"].toString().isEmpty());
    EXPECT(suggest(b).size()==1);EXPECT(b.applyPlan(0));EXPECT(ping(b,1,2));
    lab(b);b.add("server",600,0);
    before=b.snapshot();options=suggest(b);
    EXPECT(options.size()==2);
    EXPECT(b.applyPlan(0));EXPECT(b.links().size()==3&&b.devices().size()==4);
    EXPECT(ping(b,1,3));EXPECT(ping(b,2,3));b.undo(false);EXPECT(b.snapshot()==before);
    EXPECT(suggest(b,{1,2}).size()==2);EXPECT(b.applyPlan(0));
    EXPECT(b.links().size()==1&&b.info(3)["ip"].toString().isEmpty());
    lab(b);b.moveItems({Map{{"id",1},{"x",3000},{"y",100}}});EXPECT(suggest(b).empty());
    lab(b);b.add("switch",180,0);b.add("switch",240,300);before=b.snapshot();
    EXPECT(suggest(b).size()==2&&b.snapshot()==before);
    EXPECT(b.applyPlan(1));EXPECT(b.links().size()==2&&b.links().first().toMap()["b"]==4);
    lab(b);b.add("switch",170,0);
    b.execute(3,"en\nconf t\nint fa0/1\nswitchport mode trunk\nint fa0/2\nshutdown\nint fa0/3\nswitchport port-security\nend");
    EXPECT(!suggest(b).empty());EXPECT(b.applyPlan(0));
    EXPECT(b.links().value(0).toMap()["pb"]=="Fa0/4");
    lab(b);b.configure(1,{{"op","host"},{"ip","10.0.0.1"},{"prefix",24}});
    b.configure(2,{{"op","host"},{"ip","11.0.0.1"},{"prefix",24}});
    EXPECT(suggest(b).empty());
    lab(b);EXPECT(!suggest(b).empty());b.add("server",500,0);before=b.snapshot();
    EXPECT(!b.applyPlan(0));EXPECT(b.snapshot()==before);
    b.suggest({});b.example(-1);EXPECT(!b.planning()&&b.plans().isEmpty());
}
static void networks(){
    Bridge b(nullptr,true);
    for(int id:{1,2,3,5,6,9,15}){
        EXPECT(b.example(id));auto original=b.snapshot();
        auto options=suggest(b);EXPECT(b.snapshot()==original);
        if(options.empty()){std::cerr<<"no option for lab "<<id<<"\n";EXPECT(false);continue;}
        EXPECT(b.applyPlan(0));b.advance(7*SEC);
        auto result=b.grade();
        if(result.contains(false))std::cerr<<"unresolved lab "<<id<<"\n";
        EXPECT(!result.empty()&&!result.contains(false));b.undo(false);EXPECT(original==b.snapshot());
    }
    EXPECT(b.example(0));EXPECT(suggest(b).empty());
    b.add("pc",42,145);
    auto id=b.devices().last().toMap()["id"];
    EXPECT(!suggest(b,{id,3}).empty());EXPECT(b.applyPlan(0));
    EXPECT(b.info(id.toInt())["ip"]=="192.168.10.10");
    EXPECT(b.info(id.toInt())["gateway"]=="192.168.10.1");
    EXPECT(ping(b,id.toInt(),6));EXPECT(b.info(1)["ip"]=="192.168.10.11");
    EXPECT(b.example(6));auto m=b.info(2)["services"].toMap();m["op"]="services";
    m["from"]="192.168.20.10";m["to"]="192.168.20.10";EXPECT(b.configure(2,m));
    EXPECT(suggest(b).empty());
    EXPECT(b.example(0));
    EXPECT(b.configure(8,{{"op","line"},{"enabled",false}}));EXPECT(suggest(b).empty());EXPECT(b.info(8)["cut"]==true);
    lab(b);
    int s=b.add("switch",160,0);b.connectPorts(1,"",s,"","auto",5);b.connectPorts(2,"",s,"","auto",5);
    b.execute(s,"en\nconf t\nvlan 4\nexit\nint Fa0/1\nswitchport access vlan 4\nend");
    EXPECT(suggest(b).empty());
    lab(b);
    s=b.add("switch",160,0);b.connectPorts(1,"",s,"","auto",5);b.connectPorts(2,"",s,"","auto",5);
    int r1=b.add("router",160,180);int r2=b.add("router",160,330);
    b.connectPorts(r1,"",s,"","auto",5);b.connectPorts(r2,"",s,"","auto",5);
    EXPECT(suggest(b).empty());
}
static void chain(){
    Bridge b(nullptr,true);b.example(-1);
    for(int i=1;i<=5;++i)b.add(i==1||i==5?"pc":"router",180*i,0);
    for(int i=1;i<=4;++i)b.connectPorts(i,"",i+1,"","auto",10);
    auto doc=b.snapshot();auto plans=suggest(b);EXPECT(!plans.empty());
    EXPECT(b.applyPlan(0));EXPECT(ping(b,1,5));EXPECT(ping(b,5,1));
    EXPECT(b.config(2).contains("ip route"));EXPECT(b.config(4).contains("ip route"));
    EXPECT(suggest(b).empty());b.undo(false);EXPECT(b.snapshot()==doc);
    EXPECT(b.example(9));b.execute(3,"en\nconf t\nrouter rip\nversion 2\nnetwork 10.0.0.0\nend");
    EXPECT(suggest(b).empty());
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);cabling();networks();chain();
    std::cout<<checks<<" checks, "<<failed<<" failures\n";return failed?1:0;
}
