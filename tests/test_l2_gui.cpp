#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
    Bridge b(nullptr,true);
    auto solved=[&](){
        auto outcomes=b.assess();
        EXPECT(!outcomes.empty());
        for(int i=0;i<outcomes.size();++i)if(!outcomes[i].toBool()){
            std::cerr<<"exercise "<<b.practiceId()<<" condition "<<i<<" ";
            EXPECT(false);
        }else ++checks;
    };
    QTemporaryDir tmp;
    auto saveReload=[&](int id){
        auto url=QUrl::fromLocalFile(tmp.filePath(QString::number(id)+".ntt"));
        EXPECT(b.save(url));EXPECT(b.open(url));b.advance(40*SEC);
    };
    EXPECT(b.example(16));
    for(int id:{3,4,5}){
        Map stp{{"op","switching"},{"part","stp"},{"rapid",true},{"priority",id==5?4096:32768}};
        EXPECT(b.configure(id,stp));
        stp["priority"]=9;EXPECT(!b.configure(id,stp));
    }
    b.advance(12*SEC);
    EXPECT(flag(b.info(5)["switching"].toMap(),"isRoot"));solved();saveReload(16);solved();
    EXPECT(b.example(17));
    Map group{{"op","switching"},{"part","lacp"},{"mode","active"},{"group",1},{"ports",QStringList{"Gi0/1","Gi0/2"}}};
    auto bad=group;bad["ports"]=QStringList{"Gi0/1","Fa0/2"};
    EXPECT(!b.configure(3,bad));
    for(auto raw:b.info(3)["ports"].toList())EXPECT(num(raw.toMap(),"group")==0);
    EXPECT(b.configure(3,group));group["mode"]="passive";
    EXPECT(b.configure(4,group));b.advance(10*SEC);solved();
    // Saving a port or losing one member of a live LAG must leave both
    // dynamic destinations in place, even before the next ping relearns them.
    EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
    auto entryOn=[&](int sw,int host){
        const auto mac=str(b.info(host),"mac");
        return !mac.isEmpty()&&str(b.info(sw),"table").contains(mac);
    };
    EXPECT(entryOn(3,1)&&entryOn(3,2)&&entryOn(4,1)&&entryOn(4,2));
    Map uplink{{"op","port"},{"port","Gi0/1"},{"channelMode","active"},{"group",1},{"vlan",1},{"up",true}};
    EXPECT(b.configure(3,uplink));
    EXPECT(entryOn(3,1)&&entryOn(3,2));
    uplink["up"]=false;EXPECT(b.configure(3,uplink));
    EXPECT(entryOn(3,1)&&entryOn(3,2)&&entryOn(4,1)&&entryOn(4,2));
    uplink["up"]=true;EXPECT(b.configure(3,uplink));b.advance(6*SEC);
    EXPECT(entryOn(3,1)&&entryOn(3,2));
    EXPECT(b.configure(3,{{"op","switching"},{"part","vlan"},{"vlan",217},{"name","Other"}}));
    EXPECT(entryOn(3,1)&&entryOn(3,2));
    EXPECT(b.configure(3,{{"op","switching"},{"part","vlan"},{"vlan",217},{"remove",true}}));
    EXPECT(entryOn(3,1)&&entryOn(3,2));
    saveReload(17);solved();
    group["remove"]=true;EXPECT(b.configure(4,group));b.undo(false);b.advance(20*SEC);solved();
    group.remove("remove");group["mode"]="active";group["fast"]=true;group["minLinks"]="1";group["maxBundle"]="1";
    auto verifyGroup=[&](){
        int active=0,standby=0;
        for(auto raw:b.info(3)["ports"].toList()){
            auto p=raw.toMap();if(!num(p,"group"))continue;
            EXPECT(flag(p,"lacpFast")&&num(p,"maxBundle")==1&&num(p,"controlRx")>0);
            if(flag(p,"active")){++active;EXPECT(num(p,"bundleMbps")==1000);}
            if(flag(p,"standby"))++standby;
        }
        EXPECT(active==1&&standby==1&&b.config(3).contains("lacp rate fast")&&b.config(3).contains("lacp max-bundle 1"));
        EXPECT(b.probe(1,2));b.advance(SEC);EXPECT(num(b.probeStatus(),"received")==1);
    };
    for(auto low:{"0","-1","bad","2","9"}){
        auto bad=group;bad["minLinks"]=low;auto original=b.snapshot();
        EXPECT(!b.configure(3,bad)&&b.snapshot()==original);
    }
    EXPECT(b.configure(3,group));group["mode"]="passive";EXPECT(b.configure(4,group));
    b.advance(12*SEC);verifyGroup();saveReload(17);verifyGroup();
    EXPECT(!b.events("LACP",0).empty());
    EXPECT(b.example(18));
    Map vlan{{"op","switching"},{"part","vlan"},{"vlan",52},{"name","Офис"}};
    EXPECT(!b.configure(4,vlan));EXPECT(b.configure(3,vlan));
    Map vtp{{"op","switching"},{"part","vtp"},{"mode","client"},{"domain","invalid domain"}};
    EXPECT(!b.configure(4,vtp));vtp["domain"]=b.info(3)["switching"].toMap()["domain"];
    EXPECT(b.configure(4,vtp));
    EXPECT(b.configure(4,{{"op","port"},{"port","Gi0/1"},{"up",true},{"vlan",1},{"dynamic","auto"}}));
    b.advance(30*SEC);solved();
    bool seen=false;for(auto raw:b.info(4)["switching"].toMap()["vlans"].toList())if(str(raw.toMap(),"name")=="Офис")seen=true;
    EXPECT(seen);
    EXPECT(b.example(21));
    EXPECT(b.configure(3,{{"op","port"},{"port","Gi0/1"},{"trunk",true},{"allowed","10,20"},{"vlan",1},{"up",true}}));
    EXPECT(b.configure(4,{{"op","port"},{"port","Gi0/0"},{"ip",""},{"prefix",24},{"up",true}}));
    Map sub{{"op","dot1q"},{"port","Gi0/0"},{"up",true},{"prefix",24},{"suffix",11},{"vlan",10},{"ip","10.1.0.1"}};
    EXPECT(b.configure(4,sub));auto size=b.info(4)["ports"].toList().size();
    sub["suffix"]=22;EXPECT(!b.configure(4,sub));sub["vlan"]=20;EXPECT(!b.configure(4,sub));
    EXPECT(b.info(4)["ports"].toList().size()==size);
    sub["ip"]="10.2.0.1";EXPECT(b.configure(4,sub));EXPECT(b.configure(4,sub));
    EXPECT(b.info(4)["ports"].toList().size()==size+1);
    b.advance(10*SEC);solved();saveReload(21);solved();
    EXPECT(b.example(4));EXPECT(b.configure(3,vlan));
    Map port{{"op","port"},{"port","Fa0/1"},{"up",true},{"vlan",20},{"voice",52},{"nonegotiate",true},
             {"secure",true},{"sticky",true},{"maximum",3},{"violation","restrict"}};
    EXPECT(b.configure(3,port));
    port["maximum"]=0;EXPECT(!b.configure(3,port));
    saveReload(4);
    auto p=b.info(3)["ports"].toList().first().toMap();
    EXPECT(num(p,"maximum")==3&&num(p,"voice")==52&&flag(p,"sticky")&&flag(p,"nonegotiate"));
    // Keep a configured address across a UI edit, forgetting sticky entries and a file round trip.
    b.execute(3,"enable\nconf t\nint Fa0/1\nswitchport port-security mac-address 0200.0102.0304\n"
                "switchport port-security mac-address sticky 0200.0102.0305\nend");
    auto sec=[&](){return b.info(3)["ports"].toList().first().toMap();};
    auto fixed=[&](){return sec()["fixedMac"].toStringList();};
    auto learned=[&](){return sec()["learned"].toStringList();};
    QStringList allowed{"02:00:01:02:03:04"};
    EXPECT(fixed()==allowed);
    EXPECT(learned().contains("02:00:01:02:03:05"));
    saveReload(404);
    EXPECT(fixed()==allowed&&learned().contains("02:00:01:02:03:05"));
    port["maximum"]=1;
    EXPECT(!b.configure(3,port));
    port["forget"]=true;
    EXPECT(b.configure(3,port));
    EXPECT(fixed()==allowed&&learned()==allowed);
    saveReload(405);
    EXPECT(fixed()==allowed&&learned()==allowed&&num(sec(),"maximum")==1);
    std::cout<<checks<<" L2 checks, "<<failures<<" failures\n";
    return failures?1:0;
}
