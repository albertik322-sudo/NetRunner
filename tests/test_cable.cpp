// End-to-end cable geometry and delay. These probes are simulated only.
#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>

static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
namespace {
Map point(int id,double x,double y=0){return {{"id",id},{"x",x},{"y",y}};}
void pair(Bridge& b){
    EXPECT(b.example(-1));
    EXPECT(b.add("pc",0,0)==1&&b.add("pc",100,0)==2);
    for(int id:{1,2})EXPECT(b.configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}}));
}
Ns probe(Bridge& b){
    EXPECT(b.probe(1,2));b.advance(20*MS);
    auto job=b.probeStatus();
    EXPECT(num(job,"received")==1);
    auto ns=job["rttNs"].toULongLong();
    EXPECT(std::abs(job["rtt"].toDouble()*MS-ns)<.001);
    return ns;
}
int latest(Bridge& b,int line){
    auto events=b.events("ICMP",line);int id=0;
    for(const auto& item:events)id=qMax(id,num(item.toMap(),"serial"));
    EXPECT(id>0);return id;
}
#include "ProbeTiming.inc"
void direct(){
    Bridge b(nullptr,true);pair(b);
    int line=b.connectPorts(1,"",2,"","auto");
    EXPECT(line>0&&!flag(b.info(line),"fixed"));
    EXPECT(num(b.info(line),"length")==10&&num(b.info(line),"propagationNs")==50);
    auto cold=probe(b);auto first=b.probeStatus();
    auto t=verifyDelay(b,2,1);auto near=probe(b);
    EXPECT(num(t,"lookupNs")==11620&&num(t,"wireNs")==13860);
    EXPECT(b.probeStatus()["previousRttNs"].toULongLong()==cold);
    verifyDelay(b,2,0);
    EXPECT(first["arpNs"].toULongLong()==cold-near&&first["echoNs"].toULongLong()==near);
    EXPECT(num(b.probeStatus(),"arpNs")==0&&b.probeStatus()["previousNs"].toULongLong()==near);
    EXPECT(cold>near);
    int old=latest(b,line);auto hop=b.hop(old);
    // Each ICMP frame has 74 bytes on capture plus 8 for preamble/SFD and 4 for FCS.
    int bitsNs=86*8*1000/num(b.info(line),"speed");
    EXPECT(near==Ns(2*(bitsNs+50)));
    EXPECT(num(hop,"serializationNs")==bitsNs&&num(hop,"propagationNs")==50);
    EXPECT(flag(hop,"received")&&num(hop,"queuedNs")==0);
    auto record=b.details(old)["timing"].toMap();
    EXPECT(num(record,"metres")==10&&num(record,"propagationNs")==50);
    b.moveItems({point(2,480,640)});
    EXPECT(num(b.info(line),"length")==80&&num(b.info(line),"propagationNs")==400);
    auto far=probe(b);EXPECT(far==near+700);
    EXPECT(b.probeStatus()["echoNs"].toULongLong()-b.probeStatus()["previousNs"].toULongLong()==700);
    auto later=b.hop(latest(b,line));
    EXPECT(num(later,"visualMs")>num(hop,"visualMs")+180);
    EXPECT(num(later,"metres")==80&&num(later,"serializationNs")==bitsNs);
    EXPECT(b.hop(old)==hop&&b.details(old)["timing"].toMap()==record);
    b.moveItems({point(1,-480,-640),point(2,0)});
    EXPECT(probe(b)==far);
    b.moveItems({point(1,-2000,0)});
    EXPECT(num(b.info(line),"length")==200&&probe(b)==near+1900);
    std::cout<<"Warm ping 10 m = "<<near<<" ns, 80 m = "<<far<<" ns, cold 10 m = "<<cold
             <<" ns; drawing "<<num(hop,"visualMs")<<" -> "<<num(later,"visualMs")<<" ms\n";
    int hundreds=num(b.hop(latest(b,line)),"visualMs");
    b.moveItems({point(1,-10000)});
    EXPECT(probe(b)==near+9900);
    int kilometre=num(b.hop(latest(b,line)),"visualMs");
    b.moveItems({point(1,-50000)});
    EXPECT(probe(b)==near+49900);
    EXPECT(kilometre>hundreds&&num(b.hop(latest(b,line)),"visualMs")>kilometre);
    b.moveItems({point(1,-2000)});
    b.execute(1,"ping 192.0.2.2");b.advance(7*SEC);
    EXPECT(b.output(1).contains(qs(durationRu(near+1900))));
    b.moveItems({point(1,-100)});
    // The request is already in transit when the layout changes.
    EXPECT(b.probe(1,2));b.advance(1);
    b.moveItems({point(1,-800)});b.advance(MS);
    EXPECT(b.probeStatus()["rttNs"].toULongLong()==near+350);
    EXPECT(probe(b)==far);
}
void persistence(){
    Bridge b(nullptr,true);pair(b);int line=b.connectPorts(1,"",2,"","auto",5);
    EXPECT(line>0);
    auto legacy=b.snapshot();auto lines=legacy["cables"].toList();
    EXPECT(num(lines[0].toMap(),"length")==5&&!lines[0].toMap().contains("fixed"));
    EXPECT(b.load(legacy)&&b.snapshot()==legacy&&num(b.info(line),"length")==10);
    EXPECT(!b.setCableLength(line,true,0)&&!b.setCableLength(line,true,101));
    EXPECT(!b.setCableLength(line,true,std::numeric_limits<double>::quiet_NaN()));
    EXPECT(!b.setCableLength(1,true,2)&&b.snapshot()==legacy);
    EXPECT(b.setCableLength(line,true,5));
    EXPECT(flag(b.info(line),"fixed")&&num(b.info(line),"length")==5);
    b.moveItems({point(2,390)});
    EXPECT(num(b.info(line),"length")==5);
    auto fixed=b.snapshot();EXPECT(b.load(fixed)&&flag(b.info(line),"fixed"));
    EXPECT(b.setCableLength(line,false));
    EXPECT(!flag(b.info(line),"fixed")&&num(b.info(line),"length")==39);
    b.undo(false);EXPECT(b.snapshot()==fixed&&num(b.info(line),"length")==5);
    b.undo(true);EXPECT(num(b.info(line),"length")==39&&!flag(b.info(line),"fixed"));
    b.moveItems({point(2,2000)});
    QTemporaryDir tmp;EXPECT(tmp.isValid());
    auto file=QUrl::fromLocalFile(tmp.filePath("link.ntt"));EXPECT(b.save(file));
    EXPECT(b.example(-1)&&b.open(file)&&!b.dirty());
    EXPECT(num(b.info(line),"length")==200&&!flag(b.info(line),"fixed"));
    EXPECT(b.duplicate({1,2}).size()==2&&b.links().size()==2);
    for(auto raw:b.links())EXPECT(num(raw.toMap(),"length")==200&&!flag(raw.toMap(),"fixed"));
    EXPECT(b.load(fixed));EXPECT(b.duplicate({1,2}).size()==2);
    for(auto raw:b.links())EXPECT(num(raw.toMap(),"length")==5&&flag(raw.toMap(),"fixed"));
    auto historical=lines[0].toMap();historical["length"]=31.5;legacy["cables"]=List{historical};
    EXPECT(b.load(legacy)&&flag(b.info(line),"fixed"));
    b.moveItems({point(2,40)});
    EXPECT(b.info(line)["length"].toDouble()==31.5);
    historical["fixed"]="bad";legacy["cables"]=List{historical};
    EXPECT(!b.load(legacy)&&b.info(line)["length"].toDouble()==31.5);
    pair(b);line=b.connectPorts(1,"",2,"","auto",5,true);
    EXPECT(line>0&&flag(b.info(line),"fixed")&&num(b.info(line),"length")==5);
}
void settings(){
    Bridge b(nullptr,true);pair(b);
    int line=b.connectPorts(1,"",2,"","auto");
    auto original=b.snapshot();
    Map setup{{"op","physical"},{"checkReach",true},{"queueLimit",12},{"speedMbps",10},{"berExponent",0}};
    EXPECT(b.configure(line,setup));
    const auto saved=b.snapshot();
    EXPECT(saved!=original&&num(b.info(line),"speed")==10);
    auto physical=setup;physical.remove("op");
    EXPECT(b.info(line)["physical"].toMap()==physical);
    EXPECT(std::abs(b.info(line)["insertionDb"].toDouble()-1.93)<1.e-9);
    probe(b);EXPECT(probe(b)==2*(68800+50));
    auto record=b.details(latest(b,line))["timing"].toMap();
    EXPECT(!flag(record,"radio")&&!flag(record,"lost")&&str(record,"fcs").size()==8);
    b.undo(false);EXPECT(b.snapshot()==original);
    b.undo(true);EXPECT(b.snapshot()==saved);
    EXPECT(b.duplicate({1,2}).size()==2&&b.links().size()==2);
    for(auto raw:b.links())EXPECT(raw.toMap()["physical"].toMap()==physical);
    EXPECT(b.load(saved));
    b.moveItems({point(2,1000)});
    EXPECT(!flag(b.info(line),"beyond")&&num(b.info(line),"length")==100);
    probe(b);
    b.moveItems({point(2,1010)});
    EXPECT(flag(b.info(line),"beyond")&&!flag(b.info(line),"cut")&&str(b.info(line),"left")=="down");
    bool found=false;
    for(auto row:b.diagnose())if(num(row.toMap(),"id")==line&&str(row.toMap(),"title").contains("100"))found=true;
    EXPECT(found);
    EXPECT(b.configure(line,{{"op","line"},{"enabled",false}}));
    EXPECT(b.setCableLength(line,true,65));
    EXPECT(!flag(b.info(line),"beyond")&&flag(b.info(line),"cut")&&str(b.info(line),"left")=="down");
    EXPECT(b.configure(line,{{"op","line"},{"enabled",true}}));probe(b);
    EXPECT(b.setCableLength(line,false)&&flag(b.info(line),"beyond"));
    b.moveItems({point(2,720)});probe(b);
    setup["queuePolicy"]=2;
    EXPECT(b.configure(line,setup));EXPECT(b.info(line)["queues"].toList().size()==2);
    EXPECT(num(b.info(line)["physical"].toMap(),"queuePolicy")==2);
    for(int mode:{1,2,3}){
        setup["duplex"]=mode;setup["speedMbps"]=0;
        EXPECT(b.configure(line,setup)&&num(b.info(line),"speed")==100);
        auto doc=b.snapshot();EXPECT(b.load(doc)&&b.snapshot()==doc);
        const auto detail=b.info(line);
        EXPECT(flag(detail,"mismatch")==bool(mode>1));
        EXPECT(num(detail["physical"].toMap(),"duplex")==mode);
        auto stats=detail["collisionStats"].toList();
        EXPECT(stats.size()==2&&flag(stats.first().toMap(),"half")==(mode!=3)&&flag(stats.last().toMap(),"half")==(mode!=2));
        bool detected=false;for(auto item:b.diagnose())if(str(item.toMap(),"title").contains("дуплекса"))detected=true;
        EXPECT(detected==bool(mode>1));
        probe(b);
        auto attempt=b.details(latest(b,line))["timing"].toMap();
        EXPECT(!flag(attempt,"radio")&&num(attempt,"attempts")>=1);
        auto bad=setup;bad["speedMbps"]=1000;EXPECT(!b.configure(line,bad)&&b.snapshot()==doc);
    }
    setup.remove("duplex");setup["speedMbps"]=10;
    setup["berExponent"]=4;
    EXPECT(b.configure(line,setup));EXPECT(b.info(line)["dropRisk"].toDouble()>.69);
    QTemporaryDir tmp;EXPECT(tmp.isValid());
    auto file=QUrl::fromLocalFile(tmp.filePath("line.ntt"));auto snapshot=b.snapshot();
    EXPECT(b.save(file)&&b.example(-1)&&b.open(file)&&b.snapshot()==snapshot);
    for(auto item:std::vector<std::pair<QString,QVariant>>{
        {"speedMbps",13},{"speedMbps",10.01},{"queueLimit",0},{"queueLimit",2049},{"queueLimit","50"},
        {"duplex",4},{"duplex",1.01},{"duplex",-1},{"duplex","1"},{"duplex",true},
        {"queuePolicy",3},{"queuePolicy",-1},{"queuePolicy",1.5},{"queuePolicy","2"},{"queuePolicy",false},
        {"berExponent",3},{"berExponent",13},{"checkReach","true"},{"checkReach",1}}){
        auto bad=setup;bad[item.first]=item.second;
        EXPECT(!b.configure(line,bad)&&b.snapshot()==snapshot);
        bad.remove("op");auto doc=snapshot;auto first=doc["cables"].toList().first().toMap();
        first["physical"]=bad;doc["cables"]=List{first};
        EXPECT(!b.load(doc)&&b.snapshot()==snapshot);
    }
    for(int k=0;k<80;++k){b.probe(1,2);b.advance(7*SEC);}
    int badCount=0;
    for(auto item:b.events("",line)){
        auto r=b.hop(num(item.toMap(),"serial"));if(!flag(r,"lost"))continue;
        EXPECT(!flag(r,"received")&&flag(r,"finished")&&str(r,"decision").contains("FCS"));
        ++badCount;
    }
    EXPECT(badCount>0&&num(b.info(line),"errors")>=badCount);
    EXPECT(b.load(original)&&b.snapshot()==original);
}
void dualStack(){
    Bridge b(nullptr,true);pair(b);
    int line=b.connectPorts(1,"",2,"","auto");
    EXPECT(line>0&&b.probeFamilies(1,2)==List{4});
    auto enable=[&](int mode){
        for(int i:{1,2}){
            Map cfg{{"op","ipv6"},{"action","interface"},{"index",0},{"mode",mode}};
            if(mode==2)cfg.insert({{"ip","2001:db8:14::"+QString::number(i)},{"prefix",64}});
            EXPECT(b.configure(i,cfg));
        }
    };
    enable(2);
    EXPECT(!b.probe(1,2,"",6)); // DAD is not finished
    b.advance(5*SEC);b.clearEvents();
    EXPECT(b.probeFamilies(1,2)==List({4,6}));
    EXPECT(b.probeFamilies(1,2,"eth0","eth1").isEmpty());
    EXPECT(!b.probe(1,2,"eth3",6,"eth0"));
    EXPECT(!b.probe(1,2,"eth0",8,"eth0"));
    const auto first=b.snapshot();
    EXPECT(b.probe(1,2,"eth0",6,"eth0"));
    EXPECT(!b.probe(1,2,"",6)&&flag(b.probeStatus(),"running"));
    b.advance(50*MS);
    auto cold=b.probeStatus();
    constexpr Ns nd=2*(7840+50),echo=2*(8480+50);
    std::cout<<"ICMPv6 cold "<<num(cold,"rttNs")<<" ns, ND "<<num(cold,"ndNs")<<" ns, echo "<<num(cold,"echoNs")<<" ns\n";
    EXPECT(num(cold,"family")==6&&num(cold,"ident")>=65536&&num(cold,"received")==1);
    EXPECT(num(cold,"egress")==0&&str(cold,"sourceIp")=="2001:db8:14::1"&&str(cold,"ip")=="2001:db8:14::2");
    EXPECT(num(cold,"ndNs")==nd&&num(cold,"echoNs")==echo&&num(cold,"rttNs")==echo+nd);
    EXPECT(num(verifyDelay(b,2,1),"wireNs")==echo);
    EXPECT(num(cold,"previousNs")==0&&num(cold,"arpNs")==0);
    EXPECT(b.events("NDP",line).size()==2&&b.events("ICMPv6",line).size()==2);
    EXPECT(b.probe(1,2,"",6));b.advance(50*MS);
    auto warm=b.probeStatus();
    EXPECT(num(warm,"rttNs")==echo&&num(warm,"previousNs")==echo&&num(warm,"ndNs")==0);
    EXPECT(b.snapshot()==first);
    b.moveItems({point(2,800,0)});
    EXPECT(b.probe(1,2,"",6));b.advance(50*MS);
    EXPECT(num(b.probeStatus(),"rttNs")==echo+700&&num(b.probeStatus(),"previousNs")==echo);
    EXPECT(b.probe(1,2,"",0));b.advance(50*MS);
    EXPECT(num(b.probeStatus(),"family")==4&&num(b.probeStatus(),"received")==1&&!num(b.probeStatus(),"previousNs"));
    EXPECT(b.probe(1,2,"",6));b.advance(50*MS);
    EXPECT(num(b.probeStatus(),"family")==6&&!num(b.probeStatus(),"previousNs"));
    b.execute(1,"ping -6 2001:db8:14::2");b.advance(50*MS);
    EXPECT(!num(b.probeStatus(),"received")&&!str(b.probeStatus(),"reason").isEmpty());
    EXPECT(b.load(first)&&b.probeStatus().isEmpty());
    Map transit{{"fiberKm",2040},{"delayAB",210},{"delayBA",370}};
    EXPECT(b.configure(line,{{"op","physical"},{"checkReach",true},{"queueLimit",12},{"speedMbps",100},{"berExponent",0},{"transit",transit}}));
    b.advance(6*SEC);b.clearEvents();
    EXPECT(b.probe(1,2,"",6));b.advance(1199*MS);
    EXPECT(flag(b.probeStatus(),"running")&&!num(b.probeStatus(),"received"));
    b.advance(2*MS);
    auto longHop=b.probeStatus();
    EXPECT(num(longHop,"ndNs")==600*MS+nd&&num(longHop,"echoNs")==600*MS+echo);
    EXPECT(num(longHop,"rttNs")==1200*MS+nd+echo);
    EXPECT(b.probe(1,2,"",6));b.advance(601*MS);
    EXPECT(num(b.probeStatus(),"rttNs")==600*MS+echo&&num(b.probeStatus(),"previousNs")==600*MS+echo);
    EXPECT(b.load(first));
    enable(4);b.advance(5*SEC);
    // Link-local scope is meaningful for the two named ends of one wire.
    EXPECT(b.probeFamilies(1,2)==List{4}&&b.probeFamilies(1,2,"eth0","eth0")==List({4,6}));
    EXPECT(!b.probe(1,2,"",6));
    EXPECT(b.probe(1,2,"eth0",6,"eth0"));b.advance(20*MS);
    auto local=b.probeStatus();
    EXPECT(num(local,"received")==1&&str(local,"ip").startsWith("fe80:")&&str(local,"sourceIp").startsWith("fe80:"));
}
void leasedLine(){
    Bridge b(nullptr,true);pair(b);
    int line=b.connectPorts(1,"",2,"","auto");
    auto original=b.snapshot();
    Map setup{{"op","physical"},{"checkReach",true},{"queueLimit",12},{"speedMbps",100},{"berExponent",0}};
    Map provider{{"fiberKm",2040},{"delayAB",210},{"delayBA",370}};
    setup["transit"]=provider;
    EXPECT(b.configure(line,setup));
    const auto saved=b.snapshot();
    EXPECT(saved!=original&&b.info(line)["physical"].toMap()["transit"].toMap()==provider);
    EXPECT(num(b.info(line),"propagationNs")==220000050&&num(b.info(line),"reverseNs")==380000050);
    EXPECT(num(b.info(line),"fiberNs")==10*int(MS)&&num(b.info(line),"transitNs")==220*int(MS));
    EXPECT(b.probe(1,2));b.advance(1199*MS);
    EXPECT(num(b.probeStatus(),"received")==0);b.advance(2*MS);
    EXPECT(num(b.probeStatus(),"received")==1);
    auto echo=b.probeStatus()["echoNs"].toULongLong(),arp=b.probeStatus()["arpNs"].toULongLong();
    EXPECT(arp==600*MS+2*(5760+50)&&echo==600*MS+2*(6880+50));
    EXPECT(b.probe(1,2));b.advance(601*MS);
    EXPECT(num(b.probeStatus(),"received")==1&&b.probeStatus()["rttNs"].toULongLong()==echo);
    int old=latest(b,line);auto hop=b.hop(old);auto detail=b.details(old)["timing"].toMap();
    EXPECT(num(hop,"propagationNs")==380000050&&hop["transitNs"]==detail["transitNs"]);
    EXPECT(num(detail,"transitNs")==380000000&&num(detail,"queuedNs")==0);
    EXPECT(num(b.hop(old-1),"transitNs")==220000000&&num(hop,"visualMs")>num(b.hop(old-1),"visualMs"));
    b.moveItems({point(2,980,0)});EXPECT(num(b.info(line),"propagationNs")==220000490);
    EXPECT(b.probe(1,2));b.advance(601*MS);
    EXPECT(b.probeStatus()["rttNs"].toULongLong()==echo+880);
    EXPECT(b.hop(old)==hop&&b.details(old)["timing"].toMap()==detail);
    std::cout<<"Intercity: cold +ARP "<<arp<<" ns, warm "<<echo<<" ns, 10 to 98 m +880 ns\n";
    b.undo(false);EXPECT(b.snapshot()==saved);
    b.undo(false);EXPECT(b.snapshot()==original);
    b.undo(true);EXPECT(b.snapshot()==saved);
    EXPECT(b.load(saved)&&b.snapshot()==saved);
    auto bad=[&](Map spec){
        auto cfg=setup;cfg["transit"]=spec;
        EXPECT(!b.configure(line,cfg)&&b.snapshot()==saved);
        auto copy=saved;auto first=copy["cables"].toList().first().toMap();cfg.remove("op");
        first["physical"]=cfg;copy["cables"]=List{first};
        EXPECT(!b.load(copy)&&b.snapshot()==saved);
    };
    for(auto fields:{Map{{"fiberKm",-1}},Map{{"fiberKm",40001}},Map{{"fiberKm",true}},Map{{"fiberKm",0.5}},
          Map{{"delayAB",-1}},Map{{"delayBA",1001}},Map{{"delayBA",false}},Map{{"delayAB","0"}},Map{{"unknown",5}}}){
        auto invalid=provider;invalid.insert(fields);bad(invalid);
    }
    bad(Map{});bad(Map{{"fiberKm",1}});
    for(int duplex:{1,2,3}){
        auto cfg=setup;cfg["duplex"]=duplex;
        EXPECT(!b.configure(line,cfg)&&b.snapshot()==saved);
    }
    EXPECT(b.duplicate({1,2}).size()==2&&b.links().size()==2);
    for(auto raw:b.links())EXPECT(raw.toMap()["physical"].toMap()["transit"].toMap()==provider);
    EXPECT(b.load(saved));
    setup["transit"]=Map{{"fiberKm",0},{"delayAB",0},{"delayBA",0}};
    EXPECT(b.configure(line,setup)&&!b.info(line)["physical"].toMap().contains("transit"));
    EXPECT(!b.info(line).contains("reverseNs")&&num(b.info(line),"propagationNs")==50);
}
void priority(){
    Bridge b(nullptr,true);pair(b);
    int line=b.connectPorts(1,"",2,"","auto");
    auto original=b.snapshot();
    Map settings{{"op","physical"},{"checkReach",false},{"queueLimit",64},{"speedMbps",100},{"berExponent",0},{"queuePolicy",2}};
    Map schedule{{"priority",true},{"kbps",2000},{"burst",3072},{"voice",12},{"normal",4},{"video",3}};
    auto configure=[&](Map left,Map right={}){
        auto cfg=settings;cfg["qos"]=List{left,right};
        return b.configure(line,cfg);
    };
    EXPECT(configure(schedule));
    auto qos=b.info(line)["physical"].toMap()["qos"].toList();
    EXPECT(qos.size()==2&&qos[0].toMap()==schedule&&qos[1].toMap().isEmpty());
    auto saved=b.snapshot();
    EXPECT(b.load(saved)&&b.snapshot()==saved);
    probe(b);probe(b);
    auto service=[&](int side=0){return b.info(line)["traffic"].toList().value(side).toMap();};
    auto lane=[&](int id){return service()["bands"].toList().value(id).toMap();};
    EXPECT(service(1).isEmpty()&&num(service(),"effective")==2000&&num(lane(2),"frames")>=2);
    b.execute(2,"iperf3 -s");
    b.execute(1,"iperf3 -c 192.0.2.2 -u -b 3M -t 1 --dscp AF41");
    b.advance(500*MS);
    EXPECT(num(service(),"waiting")>0&&num(lane(1),"frames")>40&&num(lane(1),"maxNs")>int(MS));
    auto during=b.snapshot();
    for(auto invalid:{Map{{"kbps",12}},Map{{"voice",91}},Map{{"normal",17}},Map{{"burst",1500}},Map{{"priority",1}},
                      Map{{"kbps","110"}},Map{{"kbps",false}},Map{{"video",1.3}},Map{{"bad",1}}}){
        EXPECT(!configure(invalid)&&!configure(schedule,invalid)&&b.snapshot()==during);
    }
    for(auto policy:{List{},List{schedule},List{1,2},List{schedule,schedule,schedule}}){
        auto cfg=settings;cfg["qos"]=policy;EXPECT(!b.configure(line,cfg)&&b.snapshot()==during);
    }
    for(auto extra:{Map{{"duplex",1}},Map{{"queueLimit",2}}}){
        auto cfg=settings;cfg.insert(extra);cfg["qos"]=List{schedule,Map{}};EXPECT(!b.configure(line,cfg)&&b.snapshot()==during);
    }
    b.advance(3*SEC);
    EXPECT(num(lane(1),"frames")>100&&num(lane(1),"lost")>0&&!num(service(),"waiting")&&num(service(),"deferred")>0);
    bool marked=false;
    for(auto raw:b.events("iPerf3",line)){
        auto meta=b.details(num(raw.toMap(),"serial"))["timing"].toMap();
        if(num(meta,"band")==1&&meta["queuedNs"].toULongLong()>MS)marked=true;
    }
    EXPECT(marked&&b.snapshot()==during);
    EXPECT(configure(Map{},schedule)&&service().isEmpty()&&num(service(1),"effective")==2000);
    auto reverse=b.snapshot();EXPECT(b.load(reverse)&&b.snapshot()==reverse);
    EXPECT(b.duplicate({1,2}).size()==2&&b.links().size()==2);
    for(auto row:b.links())EXPECT(row.toMap()["physical"].toMap()["qos"].toList().value(1).toMap()==schedule);
    EXPECT(b.load(original)&&!b.info(line).contains("traffic"));
}
void tracing(){
    Bridge b(nullptr,true);pair(b);
    int line=b.connectPorts(1,"",2,"","auto");
    EXPECT(line>0&&b.traceLimit()==2000&&b.overwritten()==0);
    EXPECT(!b.setTraceLimit(0)&&!b.setTraceLimit(50001)&&b.traceLimit()==2000);
    EXPECT(b.setTraceLimit(50000)&&b.traceLimit()==50000);
    EXPECT(b.setTraceLimit(10000));
    b.execute(2,"iperf3 -s");
    b.execute(1,"iperf3 -c 192.0.2.2 -u -b 20M -t 3 --dscp AF41");
    for(int t=0;t<40;++t)b.advance(100*MS);
    auto count=b.count();
    EXPECT(count>6000&&count<10000&&!b.overwritten()&&flag(b.speedInfo(1),"complete"));
    auto before=b.snapshot();
    auto page=[&](int i){return b.tracePage(i).value("rows").toList();};
    auto index=[&](int n){return num(page(n).value(0).toMap(),"serial");};
    int first=index(0);EXPECT(first>6000&&b.events("",0).size()==300);
    EXPECT(flag(b.tracePage(0),"more")&&index(1)==first-300);
    EXPECT(index(-99)==first&&page(9999999).isEmpty());
    auto window=b.tracePage(0);
    EXPECT(window.value("rows").toList()==b.events("",0));
    int offset=0;
    for(int n=0;n<40;++n){
        auto batch=b.tracePage(n);
        auto rows=batch["rows"].toList();
        bool ordered=!rows.empty();
        for(auto raw:rows)ordered&=num(raw.toMap(),"serial")==first-offset++;
        EXPECT(ordered&&rows.size()<=300);
        if(!flag(batch,"more"))break;
    }
    EXPECT(offset==count);
    using Filter=trace::Selector;
    auto layer=[&](Filter::Layer value){return Map{{"layer",int(value)}};};
    EXPECT(b.setTraceMask(layer(Filter::V4)).isEmpty()&&page(0).size()==300);
    EXPECT(b.setTraceMask(layer(Filter::V6)).isEmpty()&&page(0).empty());
    EXPECT(b.setTraceMask(layer(Filter::Tcp)).isEmpty()&&!page(0).empty()&&page(0).size()<100);
    auto tcp=page(0);
    EXPECT(b.setTraceMask(layer(Filter::Udp)).isEmpty()&&page(0).size()==300);
    const int focus=index(0);
    auto label=str(b.details(focus),"exchangeLabel");
    EXPECT(label.startsWith("UDP")&&label.contains("192.0.2.2:5201"));
    EXPECT(!b.setTraceMask({{"exchange",-1}}).isEmpty()&&b.traceMask()==layer(Filter::Udp));
    EXPECT(!b.setTraceMask({{"layer",500}}).isEmpty()&&b.traceMask()==layer(Filter::Udp));
    auto connection=Map{{"exchange",focus},{"exchangeLabel","untrusted"}};
    EXPECT(b.setTraceMask(connection).isEmpty()&&str(b.traceMask(),"exchangeLabel")==label);
    EXPECT(page(1).size()==300&&str(page(1).front().toMap(),"proto")=="iPerf3");
    connection["layer"]=int(Filter::Tcp);
    EXPECT(b.setTraceMask(connection).isEmpty()&&page(0).empty());
    if(!tcp.empty()){
        int open=num(tcp.last().toMap(),"serial");
        EXPECT(b.setTraceMask({{"exchange",open}}).isEmpty());
        EXPECT(page(0)==tcp&&str(b.traceMask(),"exchangeLabel").startsWith("TCP"));
    }
    Map query{{"address","192.0.2.2"},{"direction",2},{"port","5201"},{"dscp","af41"},{"exchange",focus}};
    query["exchangeLabel"]=label;
    EXPECT(b.setTraceMask(query).isEmpty()&&b.traceMask()==query);
    EXPECT(!b.setTraceMask({{"port","65536"}}).isEmpty()&&b.traceMask()==query);
    EXPECT(!b.setTraceMask({{"vlan","0.1"}}).isEmpty()&&!b.setTraceMask({{"address","::/140"}}).isEmpty());
    EXPECT(!b.setTraceMask({{"direction",3}}).isEmpty()&&!b.setTraceMask({{"dscp","NONE"}}).isEmpty());
    EXPECT(page(1).size()==300&&str(page(1).front().toMap(),"proto")=="iPerf3");
    b.captureFilter("ARP",line);EXPECT(page(0).isEmpty()&&!b.events("ARP",line).isEmpty());
    b.captureFilter("iPerf3",line);
    EXPECT(page(0).size()==300&&index(0)!=first);
    QTemporaryDir tmp;EXPECT(tmp.isValid());
    auto path=tmp.filePath("one-flow.pcap");
    EXPECT(b.exportShown(QUrl::fromLocalFile(path)));
    QFile cap(path);EXPECT(cap.open(QFile::ReadOnly));
    auto data=cap.readAll();const auto* raw=reinterpret_cast<const uint8_t*>(data.constData());
    int read=0;bool valid=true;
    for(qsizetype pos=24;pos<data.size();){
        if(pos+16>data.size()){valid=false;break;}
        auto p=raw+pos+8;size_t len=p[0]|(p[1]<<8)|(p[2]<<16)|(uint64_t(p[3])<<24);pos+=16;
        if(len<42||len>size_t(data.size()-pos)){valid=false;break;}
        p=raw+pos;
        valid&=rd16(p+12)==ETH_IPV4&&p[15]>>2==34&&p[23]==17&&rd16(p+36)==5201&&rd32(p+30)==0xc0000202;
        ++read;pos+=qsizetype(len);
    }
    EXPECT(valid&&read>6000&&read<count);
    EXPECT(b.setTraceMask({{"ce",true}}).isEmpty()&&page(0).isEmpty());
    EXPECT(!b.exportShown(QUrl::fromLocalFile(tmp.filePath("missing.pcap"))));
    b.captureFilter("",0);EXPECT(b.setTraceMask({}).isEmpty());
    const int early=index(10);
    EXPECT(early>0&&b.setTraceMask({{"exchange",early}}).isEmpty()&&page(0).size()==300);
    EXPECT(b.setTraceLimit(2000)&&b.count()==2000&&b.overwritten()==qulonglong(count-2000));
    EXPECT(b.details(early).isEmpty()&&page(0).size()==300);
    EXPECT(b.setTraceMask({{"exchange",early},{"port","5201"}}).isEmpty()&&page(0).size()==300);
    EXPECT(b.setTraceMask({}).isEmpty()&&!b.setTraceMask({{"exchange",early}}).isEmpty()&&b.traceMask().isEmpty());
    EXPECT(index(0)==first&&page(6).size()==200&&!flag(b.tracePage(6),"more"));
    EXPECT(b.hop(first-2000).isEmpty()&&!b.hop(first-1999).isEmpty());
    EXPECT(b.setTraceLimit(50000)&&b.count()==2000&&b.overwritten()==qulonglong(count-2000));
    EXPECT(b.snapshot()==before);
    b.clearEvents();EXPECT(!b.count()&&!b.overwritten()&&page(0).isEmpty());
    EXPECT(b.setTraceMask({{"address","192.0.2.2"},{"direction",1}}).isEmpty());
    b.captureFilter("ICMP",line);
    b.play(false,1);EXPECT(b.probe(1,2));b.step();
    EXPECT(page(0).size()==1&&b.events("ICMP",line).size()==2&&num(b.probeStatus(),"received")==1);
    EXPECT(b.load(before)&&b.traceLimit()==50000&&b.traceMask().isEmpty()&&page(0).empty());
}
void switched(){
    Bridge b(nullptr,true);pair(b);int sw=b.add("switch",50,0);
    int left=b.connectPorts(1,"",sw,"","auto"),right=b.connectPorts(2,"",sw,"","auto");
    EXPECT(left>0&&right>0);
    b.advance(45*SEC);probe(b);verifyDelay(b,4,1);auto first=probe(b);verifyDelay(b,4,0);
    b.moveItems({point(sw,50,120)});
    EXPECT(num(b.info(left),"length")==13&&num(b.info(right),"length")==13);
    EXPECT(probe(b)==first+160);
    EXPECT(b.setCableLength(left,true,13));
    b.moveItems({point(sw,50,0)});
    EXPECT(probe(b)==first+80);
    b.moveItems({point(2,50,0)});
    EXPECT(num(b.info(right),"length")==0&&probe(b)==first+30);
}
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    direct();persistence();settings();dualStack();leasedLine();priority();switched();tracing();routedTiming();sharedMedia();
    std::cout<<checks<<" cable checks, "<<failures<<" failures\n";
    return failures?1:0;
}
