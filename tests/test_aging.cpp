// End-to-end checks at sparse intervals past route, address, neighbour and
// session lifetimes. Everything, including the clock, lives inside the editor.
#include "Bridge.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>
#include <QDir>
#include <QSet>
#include <iostream>

namespace {
struct Aging {
    Bridge b{nullptr,true};
    QString name;
    int checks=0,errors=0,deliveries=0,problems=0;
    explicit Aging(const QString& key):name(key){
        QObject::connect(&b,&Bridge::problem,[this](QString s){
            if(++problems<4)check(false,s);
        });
    }
    void check(bool result,const QString& what){
        ++checks;
        if(!result&&++errors<10)
            std::cerr<<name.toStdString()<<" @"<<b.seconds()<<"s "<<what.toStdString()<<"\n";
    }
    void tick(int seconds){
        while(seconds>0&&!problems){
            // The campus starts 48 clients together. Advance in smaller
            // increments than Bridge's 50000 event limit for one call.
            int span=std::min(seconds,name=="27-campus"?2:30);
            b.advance(Ns(span)*SEC);seconds-=span;
        }
    }
    void echo4(int a,int d){
        bool started=b.probe(a,d);
        b.advance(SEC);
        auto p=b.probeStatus();
        bool arrived=started&&num(p,"source")==a&&num(p,"target")==d&&num(p,"received")==1;
        check(arrived,QString("ping %1 -> %2").arg(a).arg(d));
        deliveries+=arrived;
    }
    Map nic(int id,int index=0){return b.ipv6Info(id)["ports"].toList().value(index).toMap();}
    void echo6(int a,int d){
        auto ip=str(nic(d),"address");
        bool started=!ip.isEmpty()&&b.configure(a,{{"op","ipv6"},{"action","ping"},{"target",ip}});
        b.advance(SEC);
        auto p=b.ipv6Info(a)["ping"].toMap();
        bool arrived=started&&str(p,"target")==ip&&flag(p,"ok")&&!flag(p,"waiting");
        check(arrived,QString("ping -6 %1 -> %2 %3").arg(a).arg(d).arg(ip));
        deliveries+=arrived;
    }
    void web(int a,QString target,bool allowed=true){
        b.browse(a,target);
        if(allowed)tick(7);
        else{
            // The ACL silently discards TCP SYNs. Neither a reset nor a
            // claim of success should reach this client before its timer.
            b.advance(10*SEC-MS);
            check(str(b.webStatus(a),"state")=="wait","still waiting at 9999 ms");
            b.advance(MS);
            auto end=b.webStatus(a);
            check(str(end,"state")=="error"&&end["ms"].toDouble()==10000&&b.webPage(a).contains("время ожидания"),"HTTP timeout after silent drop at 10s");
        }
        auto p=b.webStatus(a);auto status=str(p,"status");
        bool ok=(status=="200"||status=="304")&&!b.webPage(a).isEmpty();
        check(allowed?ok:!ok&&str(p,"state")!="wait",QString("web %1 -> %2 %3 %4").arg(a).arg(target,status,str(p,"state")));
        deliveries+=ok&&allowed;
    }
    void speed(int source,QString ip,bool reverse){
        b.execute(source,"iperf3 -c "+ip+" -n 16K"+(reverse?" -R":""));
        b.advance(4*SEC);auto s=b.speedInfo(source);
        bool done=flag(s,"complete")&&num(s,"received")==16384&&flag(s,"reverse")==reverse;
        check(done,QString("iPerf3 TCP %1 -> %2").arg(source).arg(ip));
        deliveries+=done;
    }
#include "AgingGallery.inc"
    void exercise(){
        if(name=="51-room"){
            // The access points bridge two independent networks. Exchange
            // real traffic between the stations on each SSID, in both directions.
            echo4(3,4);echo4(4,3);
            echo4(5,6);echo4(6,5);
        }else if(name=="28-hidden") {echo4(2,4);echo4(3,4);}
        else if(name=="30-vpnv4"){echo4(1,2);echo4(3,4);}
        else if(name=="31-ospf6"){
            echo6(1,2);echo6(2,1);
            check(num(b.ipv6Info(4)["ospf"].toMap(),"full")==3,"all three OSPFv3 adjacencies");
        }else if(name=="32-speed"){
            speed(1,"198.51.100.80",false);speed(2,"198.51.100.80",true);
        }else if(name=="33-pvst"){
            echo4(1,3);echo4(2,4);
            check(str(b.treeInfo(7,10),"path")=="Gi0/1"&&str(b.treeInfo(7,20),"path")=="Gi0/2","two roots");
        }else if(name=="34-relay6"||name=="35-filter6"){
            check(flag(nic(1),"leased")&&flag(nic(2),"leased")&&
                  str(nic(1),"address")=="2001:db8:10::100"&&str(nic(2),"address")=="2001:db8:20::200","renewed DHCPv6 addresses");
            echo6(1,5);echo6(2,5);
            if(name=="35-filter6"){
                web(1,"http://[2001:db8:40::5]");web(2,"http://[2001:db8:40::5]",false);
            }
        }else if(name=="36-half"){
            speed(1,"192.0.2.20",false);speed(1,"192.0.2.20",true);
        }else if(name=="38-mp6"||name=="48-gre"){
            echo4(1,2);echo6(1,2);echo6(2,1);echo4(2,1);
            if(name=="48-gre")for(int id:{3,6}){
                check(num(b.ipv6Info(id)["ospf"].toMap(),"full")==2,"both GRE paths");
                for(auto raw:b.info(id)["tunnels"].toMap()["profiles"].toList())
                    check(flag(raw.toMap(),"line")&&!num(raw.toMap(),"outages"),"keepalives");
            }
        }else if(name=="39-zones"){
            web(1,"portal.office.test");
        }else if(name=="40-prefix"){
            check(str(nic(3,2),"block")=="2001:db8:500::/56"&&str(nic(3),"subnet")=="2001:db8:500:1::/64"&&
                str(nic(3,1),"subnet")=="2001:db8:500:2::/64","prefix delegation");
            echo6(1,5);echo6(2,5);echo6(5,2);
        }else if(name=="41-shares"){
            for(int id:{1,16,17})echo4(id,2);
        }else if(name=="42-cells"){
            echo4(2,4);echo4(3,8);
        }else if(name=="45-circuit"){
            echo4(1,6);echo4(2,6);
        }else if(name=="46-ports"){
            check(!num(b.firewallInfo(3),"total"),"idle firewall sessions removed");
            web(1,"198.51.100.70");web(5,"198.51.100.70");
        }else if(name=="50-native"){
            for(int id:{3,4,5,6}){
                auto routes=b.routingInfo(id,"bgp/6/0",true);
                check(flag(routes,"nativeOnly")&&num(routes,"total6")==2,"both IPv6 paths");
                for(auto peer:routes["peers"].toList()){
                    auto p=peer.toMap();
                    check(flag(p,"native6")&&flag(p,"family6")&&str(p,"state")=="Established"&&
                        num(p,"uptime")>b.seconds()-15&&num(p,"received6")==1&&!num(p,"received"),"IPv6 TCP stays connected");
                }
            }
            echo6(1,2);echo6(2,1);web(1,"http://[2001:db8:50:2::80]");
        }else if(name=="49-provider"){
            auto wan=b.info(2)["ports"].toList().value(1).toMap();
            check(flag(wan,"bound")&&str(wan,"ip")=="192.0.2.2"&&wan["leaseExpiry"].toDouble()>b.seconds(),"WAN lease");
            check(str(wan,"dhcpRoutes")=="0.0.0.0/0 192.0.2.1\n198.51.100.0/24 192.0.2.9","both DHCP paths");
            echo4(1,6);echo4(1,7);web(1,"203.0.113.80");web(1,"198.51.100.80");
        }else if(name=="47-call"){
            check(b.configure(4,{{"op","station"},{"action","call"},{"target","10.47.0.13"},{"seconds",2},{"buffer",60}}),"SIP");
            tick(4);
            auto call=b.stationInfo(4)["call"].toMap();
            check(!flag(call,"active")&&num(call["quality"].toMap(),"played")==100,"100 RTP samples");
            deliveries+=num(call["quality"].toMap(),"played")==100;
        }else older();
    }
    void run(bool day){
        check(b.openPreset(name),"open");if(errors)return;
        b.play(false,1);prepare();if(errors)return;
        auto doc=b.snapshot();
        int elapsed=0;
        // Don't erase neighbour caches or protocol state between checkpoints.
        for(int mark:{64,606,1837,3629,7231,14411,28841,43201,86421}){
            if(!day&&mark>14411)break;
            tick(mark-elapsed);if(problems)break;
            exercise();
            check(!b.dirty()&&b.snapshot()==doc,"transient state must not edit a saved network");
            check(b.count()>0&&b.count()<=2000,"journal stays bounded");
            elapsed=int(b.seconds());
        }
        check(b.seconds()>=(day?86400:14400),"reached end of simulation");
    }
};
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    auto options=app.arguments();
    bool day=options.contains("--day");
    int checks=0,errors=0,deliveries=0,networks=0;
    auto examples=QDir(":/presets").entryList({"*.ntt"},QDir::Files,QDir::Name);
    if(examples.size()<50){std::cerr<<"Missing practice examples\n";return 1;}
    for(auto file:examples){
        const auto key=file.chopped(4);
        if(options.contains("--only")&&options.value(options.indexOf("--only")+1)!=key)continue;
        // Keep CTest quick. The mixed-traffic campus has a dedicated CTest
        // suite. Its full endurance run is included in --day and --only.
        if(!day&&!options.contains("--only")&&key=="27-campus")continue;
        if(!vpn::wireAvailable&&QStringList{"06-studio","08-sites","12-home","14-echo","18-access","22-ipsec","25-natt","26-air",
                "27-campus","28-hidden","32-speed","42-cells"}.contains(key))continue;
        ++networks;
        QElapsedTimer clock;clock.start();
        Aging suite(key);
        suite.run(day);
        std::cout<<key.toStdString()<<" "<<int(suite.b.seconds())<<"s "<<suite.deliveries<<" deliveries "<<suite.errors<<" errors in "<<clock.elapsed()<<" ms"<<std::endl;
        checks+=suite.checks;errors+=suite.errors;deliveries+=suite.deliveries;
    }
    std::cout<<networks<<" networks over "<<(day?24:4)<<" hours, "<<deliveries<<" deliveries, "<<checks<<" checks, "<<errors<<" errors\n";
    return (errors||!networks)?1:0;
}
