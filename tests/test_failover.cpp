#include "Bridge.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <iostream>

static int checks=0,failed=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failed;}}while(false)
static int wire(const Bridge& b,int a,int end){
    for(auto raw:b.links()){
        auto l=raw.toMap();
        if((num(l,"a")==a&&num(l,"b")==end)||(num(l,"a")==end&&num(l,"b")==a))return num(l,"id");
    }
    return 0;
}
static void linkStatus(){
    Bridge b(nullptr,true);b.example(0);
    int w=wire(b,3,4);EXPECT(w>0);
    EXPECT(b.probe(1,6));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    auto original=b.snapshot();
    EXPECT(b.configure(w,{{"op","line"},{"enabled",false}}));
    EXPECT(b.links().size()==6&&b.info(w)["cut"]==true);
    EXPECT(b.info(w)["left"]=="down"&&b.info(w)["right"]=="down");
    EXPECT(b.info(4)["ports"].toList().front().toMap()["up"]==true);
    EXPECT(!b.diagnose().isEmpty());EXPECT(b.probe(1,6));b.advance(4*SEC);EXPECT(b.probeStatus()["received"]==0);
    auto broken=b.snapshot();EXPECT(broken!=original);
    b.undo(false);EXPECT(b.snapshot()==original);
    b.undo(true);EXPECT(b.snapshot()==broken);EXPECT(b.info(w)["left"]=="down");
    EXPECT(b.load(broken));EXPECT(b.info(w)["cut"]==true);
    EXPECT(b.configure(w,{{"op","line"},{"enabled",true}}));EXPECT(b.snapshot()==original);
    EXPECT(b.probe(1,6));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    EXPECT(!b.configure(w,{{"op","line"},{"enabled","false"}}));
    EXPECT(!b.configure(2,{{"op","line"},{"enabled",false}}));
    b.execute(4,"en\nconf t\nint Gi0/0\nshutdown");
    EXPECT(b.info(w)["left"]=="down");b.execute(4,"no shutdown");EXPECT(b.info(w)["left"]=="forwarding");
}
static void experiment(){
    Bridge b(nullptr,true);b.example(0);
    auto current=b.snapshot();auto ts=b.seconds();
    auto w=wire(b,3,4);
    auto report=Network::failover(current,w,1,6,5);
    EXPECT(!report.contains("error"));EXPECT(report["used"]==true);
    EXPECT(num(report,"initial")>=0&&num(report,"alternate")==-1&&num(report,"restored")>=0);
    EXPECT(num(report,"lost")==10);
    auto readings=report["readings"].toList(),paths=report["paths"].toList();
    EXPECT(readings.size()==32);
    EXPECT(paths.value(num(report,"initial")).toList().size()==4);
    EXPECT(readings.value(5).toMap()["ok"]==true);EXPECT(readings.value(6).toMap()["ok"]==false);
    EXPECT(readings.value(6).toMap()["time"].toDouble()==0);
    EXPECT(!str(readings.value(6).toMap(),"reason").isEmpty());
    EXPECT(readings.value(16).toMap()["ok"]==true);
    EXPECT(b.count()==0&&b.snapshot()==current&&b.seconds()==ts);
    auto other=Network::failover(current,wire(b,2,3),1,6,5);
    EXPECT(other["used"]==false&&num(other,"lost")==0);
    EXPECT(Network::failover(current,999,1,6,5).contains("error"));
    EXPECT(Network::failover(current,w,6,6,5).contains("error"));
    EXPECT(Network::failover(current,w,6,1,999).contains("error"));
    EXPECT(Network::failover(current,w,6,1,6,std::make_shared<std::atomic_bool>(true)).empty());
    EXPECT(b.example(17));
    for(int id:{3,4})b.execute(id,"en\nconf t\ninterface range Gi0/1 - 2\nchannel-group 1 mode active\nend");
    auto lacp=Network::failover(b.snapshot(),wire(b,3,4),1,2,15);
    EXPECT(!lacp.contains("error"));
    EXPECT(num(lacp,"initial")>=0&&num(lacp,"alternate")>=0&&num(lacp,"restored")>=0);
    EXPECT(num(lacp,"lost")==0);
    EXPECT(b.example(16));
    for(int id:{3,4,5})b.execute(id,"en\nconf t\nspanning-tree mode rapid-pvst\nspanning-tree priority "+QString::number(id==5?4096:32768)+"\nend");
    auto stp=Network::failover(b.snapshot(),wire(b,3,5),1,2,45);
    EXPECT(!stp.contains("error"));EXPECT(flag(stp,"used"));
    EXPECT(num(stp,"alternate")>=0&&num(stp,"initial")!=num(stp,"alternate"));
    EXPECT(num(stp,"restored")==num(stp,"initial"));
    std::cout<<"STP lost "<<num(stp,"lost")<<"\n";
    QEventLoop loop;Map received;
    QObject::connect(&b,&Bridge::experimentReady,[&](Map r){received=r;loop.quit();});
    b.experiment(wire(b,3,5),1,2,45);EXPECT(b.analyzing());
    QTimer::singleShot(5000,&loop,&QEventLoop::quit);loop.exec();
    EXPECT(!b.analyzing()&&received==stp);
    b.experiment(wire(b,3,5),1,2,45);b.example(-1);EXPECT(!b.analyzing());
}
static void dual(){
    Bridge b(nullptr,true);
    auto check=[&](QString example,int cable,int family,int step,int secs,int src=1,int dst=2){
        EXPECT(b.openPreset(example));
        auto before=b.snapshot();auto t=b.seconds();
        auto r=Network::failover(before,cable,src,dst,secs,{},family,step);
        if(r.contains("error"))std::cerr<<"problem "<<example.toStdString()<<" "<<str(r,"error").toStdString()<<"\n";
        EXPECT(!r.contains("error")&&b.snapshot()==before&&b.seconds()==t);
        EXPECT(num(r,"sampleMs")==step&&num(r,"timeoutMs")==3000);
        EXPECT(num(r,"family")==family||family==0);
        auto points=r["readings"].toList(),stats=r["stats"].toList(),paths=r["paths"].toList();
        const int hz=1000/step;int total=0,lost=0;
        EXPECT(points.size()==(3+secs+std::clamp(secs,8,45))*hz&&stats.size()==3);
        EXPECT(num(r,"initial")>=0&&num(r,"restored")>=0);
        for(int p=0;p<3;++p){
            auto part=stats.value(p).toMap();
            auto count=num(part,"sent");int received=0;
            EXPECT(count==hz*(p==0?3:p==1?secs:std::clamp(secs,8,45)));
            for(int j=0;j<count;++j,++total){
                auto row=points.value(total).toMap();
                EXPECT(num(row,"phase")==p&&row["time"].toDouble()==(total-3*hz)/double(hz));
                if(!flag(row,"ok")){
                    EXPECT(!str(row,"reason").isEmpty());++lost;continue;
                }
                ++received;
                EXPECT(row["rtt"].toDouble()>0&&row["rtt"].toDouble()<=3000);
                for(bool reverse:{false,true}){
                    int from=reverse?dst:src,to=reverse?src:dst;
                    const int start=num(row,reverse?"reverseStart":"forwardStart");
                    if(!flag(r,"partial"))EXPECT(start==from);
                    auto path=paths.value(num(row,reverse?"returnPath":"path")).toList();
                    EXPECT(!path.empty()&&(p!=1||!path.contains(cable)));
                    int node=start;
                    for(auto link:path){
                        auto edge=b.info(link.toInt());
                        auto a=num(edge,"a"),c=num(edge,"b");
                        EXPECT(node==a||node==c);node=node==a?c:a;
                    }
                    EXPECT(node==to);
                }
            }
            EXPECT(received==num(part,"received")&&count-received==num(part,"lost"));
        }
        EXPECT(num(r,"lost")==lost&&total==int(points.size()));
        std::cout<<example.toStdString()<<" IPv"<<num(r,"family")<<" "<<lost<<"/"<<total
            <<" stable "<<stats.value(1).toMap()["stable"].toDouble()<<" s "
            <<str(r,"summary").toStdString()<<"\n";
        return r;
    };
    auto initial=[](Map r){return r["paths"].toList().value(num(r,"initial")).toList();};
    auto alternate=[](Map r){return r["paths"].toList().value(num(r,"alternate")).toList();};
    auto o=check("31-ospf6",10,0,100,15);
    EXPECT(num(o,"family")==6&&str(o,"target")=="2001:db8:20::80");
    EXPECT(flag(o,"used")&&initial(o)==List({8,9,10,11,12})&&alternate(o)==List({8,9,13,14,11,12}));
    EXPECT(!flag(o,"partial")&&num(o,"lost")<150);
    auto snap=b.snapshot();
    EXPECT(Network::failover(snap,10,1,2,5,{},4,100).contains("error"));
    EXPECT(Network::failover(snap,10,1,2,5,{},5,100).contains("error"));
    EXPECT(Network::failover(snap,10,1,2,5,{},6,0).contains("error"));
    EXPECT(Network::failover(snap,10,1,2,5,{},6,250).contains("error"));
    auto native=check("50-native",8,0,100,15);
    EXPECT(num(native,"family")==6&&flag(native,"used")&&!flag(native,"partial"));
    EXPECT(initial(native)==List({7,8,10,12})&&alternate(native)==List({7,9,11,12}));
    EXPECT(num(native,"lost")<20&&num(native,"restored")==num(native,"initial"));
    auto h=check("44-quick",11,4,100,5);
    EXPECT(flag(h,"used")&&num(h,"alternate")>=0&&num(h,"lost")<20);
    EXPECT(Network::failover(b.snapshot(),11,1,2,5,{},6,100).contains("error"));
    for(int f:{4,6}){
        auto g=check("48-gre",8,f,100,15);
        EXPECT(flag(g,"used")&&!flag(g,"partial"));
        EXPECT(initial(g)==List({7,8,10,12})&&alternate(g)==List({7,9,11,12}));
        // Same failure, two different backlink tests. R3 advertises the
        // change over Tunnel2. R6 still has a reverse router link in OSPFv2
        // until its own keepalives expire, but no matching interface pair
        // for the cheaper OSPFv3 edge.
        auto during=g["readings"].toList().value(35).toMap();
        auto paths=g["paths"].toList();
        EXPECT(paths.value(num(during,"path")).toList()==List({7,9,11,12}));
        auto answer=paths.value(num(during,"returnPath")).toList();
        if(f==4){
            EXPECT(!flag(during,"ok")&&answer==List({12,10}));
            EXPECT(num(g,"lost")>=29&&num(g,"lost")<=32);
        }else{
            EXPECT(flag(during,"ok")&&answer==List({12,11,9,7}));
            EXPECT(num(g,"lost")<=2);
        }
    }
    auto m=check("20-labels",8,4,500,5);
    EXPECT(initial(m)==List({10,7,8,9,11})&&!flag(m,"partial")&&flag(m,"used"));
    auto v=check("21-vrf",14,4,500,5);
    EXPECT(initial(v)==List({9,13,14,15,11})&&!flag(v,"partial")&&flag(v,"used"));
    if(vpn::wireAvailable){
        auto e=check("22-ipsec",7,4,500,5);
        EXPECT(flag(e,"partial")&&!flag(e,"used")&&initial(e)==List({9}));
    }
    auto u=check("27-campus",8,6,100,15,128,7);
    EXPECT(flag(u,"used")&&num(u,"alternate")>=0&&!flag(u,"partial"));
    EXPECT(initial(u).contains(8)&&alternate(u).contains(10)&&str(u,"target")=="2001:db8:51:100::80");
}
// More than six probes can be in flight on a transparent WAN circuit.
// A cut elsewhere cannot turn any of these delayed replies into losses.
static void delayed(){
    Bridge b(nullptr,true);EXPECT(b.example(-1));
    for(int id=1;id<=4;++id){
        EXPECT(b.add("pc",id*100,0)==id);
        EXPECT(b.configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}}));
        EXPECT(b.configure(id,{{"op","ipv6"},{"action","interface"},{"mode",2},{"index",0},
              {"ip","2001:db8:14::"+QString::number(id)},{"prefix",64}}));
    }
    int line=b.connectPorts(1,"",2,"","auto");
    int idle=b.connectPorts(3,"",4,"","auto");
    EXPECT(line>0&&idle>0);
    Map transit{{"fiberKm",2040},{"delayAB",210},{"delayBA",370}};
    EXPECT(b.configure(line,{{"op","physical"},{"checkReach",true},{"queueLimit",12},{"speedMbps",100},{"berExponent",0},{"transit",transit}}));
    auto snap=b.snapshot();
    for(int family:{4,6})for(int step:{100,500}){
        auto r=Network::failover(snap,idle,1,2,5,{},family,step);
        auto points=r["readings"].toList(),states=r["stats"].toList();
        const int hz=1000/step;
        EXPECT(points.size()==16*hz&&states.size()==3&&!r.contains("error"));
        EXPECT(!flag(r,"used")&&b.snapshot()==snap&&num(r,"lost")==0);
        const auto period=states.value(1).toMap();
        EXPECT(num(period,"received")==5*hz&&num(period,"lost")==0);
        // Last send is a full interval before the next phase. Replies
        // still in flight at the transition left 100 .. 600 ms earlier.
        EXPECT(num(period,"overlap")==600/step&&num(states.value(0).toMap(),"overlap")==600/step);
        EXPECT(num(states.value(2).toMap(),"received")==8*hz);
        EXPECT(num(states.value(2).toMap(),"overlap")==0);
        int warm=0;
        for(int i=3*hz;i<points.size();++i){
            auto row=points[i].toMap();
            EXPECT(flag(row,"ok")&&num(row,"forwardStart")==1&&num(row,"reverseStart")==2);
            EXPECT(r["paths"].toList().value(num(row,"path")).toList()==List({line}));
            if(std::abs(row["rtt"].toDouble()-(family==4?600.01386:600.01706))<1e-7)++warm;
        }
        EXPECT(warm==13*hz);
        std::cout<<"delay IPv"<<family<<" step "<<step<<" tx "<<points.size()<<" lost "<<num(r,"lost")
            <<" overlap "<<num(period,"overlap")<<" warm "<<warm<<" mean "<<period["mean"].toDouble()<<"\n";
    }
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);linkStatus();experiment();dual();delayed();
    std::cout<<checks<<" checks, "<<failed<<" failures\n";return failed?1:0;
}
