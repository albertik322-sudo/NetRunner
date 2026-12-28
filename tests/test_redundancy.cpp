#include "Cli.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static Ipv4 ip(const std::string& str){return Ipv4::parse(str).value();}
struct Lab {
    Engine e;
    int macId=1;
    std::vector<std::unique_ptr<Link>> cables;
    void assign(Node& n){for(auto& p:n.ports)p->mac=Mac{{2,1,1,0,0,uint8_t(macId++)}};}
    void pc(Host& h,std::string a,std::string gw="0.0.0.0"){
        h.eng=&e;h.ip=ip(a);h.gateway=ip(gw);assign(h);
    }
    void router(Router& r,std::string a,std::string b){
        r.eng=&e;for(int i=0;i<2;++i)r.addIface("Gi0/"+std::to_string(i));
        assign(r);r.setIp(0,ip(a),24);r.setIp(1,ip(b),24);
    }
    void wire(Node& a,int i,Node& b,int j){
        cables.push_back(connect(a.ports[i].get(),b.ports[j].get()));
    }
    bool reaches(Host& a,Ipv4 dst){
        auto id=a.nextIdent;a.ping(dst,1);e.runUntil(e.now()+500*MS);
        return a.pings.at(id).received==1;
    }
};
static void config(Cli& c,std::string commands){
    if(c.mode==Mode::UserExec)c.execute("enable");
    if(c.mode==Mode::PrivExec)c.execute("conf t");
    std::istringstream s(commands);std::string line;
    while(getline(s,line)){
        auto reply=c.execute(line);
        ++checks;
        if(!reply.empty() && reply[0]=='%'){
            ++failures;std::cerr<<"FAIL "<<c.prompt()<<line<<" "<<reply;
        }
    }
}

struct Pair : Lab {
    SwitchL2 left,right;
    Host a,b;
    Router r,s;
    Cli c,d;
    int hello=0,garp=0,coup=0,resign=0;
    int wireGroup=7;
    Ipv4 vip=ip("10.0.0.1");
    Pair(){
        for(auto sw:{&left,&right}){
            for(int i=1;i<=3;++i)sw->addSwitchPort("Fa0/"+std::to_string(i));
            assign(*sw);sw->rapid=true;sw->boot(e);
        }
        pc(a,"10.0.0.8",vip.str());pc(b,"10.0.1.9","10.0.1.1");
        router(r,"10.0.0.2","10.0.1.2");router(s,"10.0.0.3","10.0.1.3");
        wire(a,0,left,0);wire(b,0,right,0);wire(r,0,left,1);wire(r,1,right,1);
        wire(s,0,left,2);wire(s,1,right,2);
        left.linksChanged();right.linksChanged();
        setupRouterCli(c,r);setupRouterCli(d,s);
        for(int i=2;i<=5;++i)cables[i]->observe=[this](const FrameSight& h){
            if(h.dir!=0)return;
            auto& f=*h.frame;if(f.size()<42)return;
            auto eth=EthHdr::parse(f);if(!eth)return;
            auto p=f.data()+14;
            if(eth->ethertype==ETH_ARP){
                auto ar=ArpPkt::parse(p,f.size()-14);
                if(ar&&ar->op==ArpPkt::REPLY&&ar->spa==ar->tpa){
                    EXPECT(eth->src==ar->sha&&(ar->sha==hsrp::virtualMac(wireGroup)||ar->sha==hsrp::virtualMac(wireGroup,2)));
                    ++garp;
                }
                return;
            }
            if(eth->ethertype!=ETH_IPV4||(rd32(p+16)!=hsrp::allRouters&&rd32(p+16)!=hsrp::allV2))return;
            EXPECT(f.size()>=62&&p[8]==1&&p[9]==17);
            EXPECT(rd16(p+20)==1985&&rd16(p+22)==1985);
            auto packet=hsrp::Packet::parse(p+28,f.size()-42);
            EXPECT(packet.has_value());if(!packet)return;
            EXPECT(packet->group==wireGroup);
            if(packet->version==2){
                EXPECT(rd32(p+16)==0xe0000066u&&eth->dst.str()=="01:00:5e:00:00:66");
                EXPECT(f.size()==94&&p[28]==1&&p[29]==40&&p[30]==2&&p[33]==4);
                EXPECT(packet->identifier!=hsrp::virtualMac(wireGroup,2));
                if(packet->role==hsrp::Active)EXPECT(p[32]==6);
                if(packet->role==hsrp::Standby)EXPECT(p[32]==5);
                if(packet->role!=hsrp::Active)EXPECT(packet->identifier==eth->src);
            }
            if(packet->op==hsrp::Hello){
                ++hello;
                if(packet->role==hsrp::Active)EXPECT(eth->src==hsrp::virtualMac(wireGroup,packet->version));
            }
            if(packet->op==hsrp::Coup)++coup;
            if(packet->op==hsrp::Resign)++resign;
        };
    }
    void start(Cli& cl,int priority,bool preempt=false,bool track=false){
        for(int i:{0,1}){
            auto ix=std::to_string(i);
            std::string text="int Gi0/"+ix+"\nstandby 7 ip 10.0."+ix+".1\nstandby 7 priority "+std::to_string(priority);
            if(preempt)text+="\nstandby 7 preempt";
            if(track)text+="\nstandby 7 track Gi0/"+std::to_string(1-i)+" 40";
            config(cl,text+"\nexit");
        }
        config(cl,"end");
    }
    void step(int sec){e.runUntil(e.now()+sec*SEC,100000);}
    void change(int line,bool up){
        cables[line]->signal=up;r.refreshRoutingLinks();s.refreshRoutingLinks();left.linksChanged();right.linksChanged();
    }
    auto& role(Router& which,int iface=0){
        return which.standby.at({iface,7}).state;
    }
};
static void failover(){
    Pair p;p.start(p.c,120,true,true);p.start(p.d,100,true,true);p.step(50);
    EXPECT(p.hello>0&&p.garp==2);
    EXPECT(p.role(p.r)==hsrp::Active&&p.role(p.s)==hsrp::Standby);
    EXPECT(p.c.execute("show standby brief").find("Active")!=std::string::npos);
    EXPECT(p.reaches(p.a,p.vip));
    EXPECT(p.a.arpCache[p.vip].mac==hsrp::virtualMac(7));
    EXPECT(p.reaches(p.a,p.b.ip));EXPECT(p.reaches(p.b,p.a.ip));
    p.change(3,false);p.step(3);
    EXPECT(p.role(p.r)!=hsrp::Active&&p.role(p.s)==hsrp::Active);
    EXPECT(p.coup>0&&p.resign>0);
    p.step(10);EXPECT(p.role(p.s,1)==hsrp::Active);
    EXPECT(p.reaches(p.a,p.b.ip));
    EXPECT(p.a.arpCache[p.vip].mac==hsrp::virtualMac(7));
    p.change(3,true);p.step(40);
    EXPECT(p.role(p.r)==hsrp::Active&&p.role(p.s)==hsrp::Standby);
    EXPECT(p.reaches(p.a,p.b.ip));
    auto txt=p.c.execute("sh run");Router restore;Cli read;
    p.router(restore,"0.0.0.0","0.0.0.0");setupRouterCli(read,restore);
    config(read,txt);EXPECT(routerConfig(restore)==txt);p.e.cancel(&restore);
    p.r.powered=false;p.r.refreshRoutingLinks();
    p.step(1);EXPECT(!p.reaches(p.a,p.b.ip));p.step(12);
    EXPECT(p.reaches(p.a,p.b.ip));EXPECT(p.role(p.s)==hsrp::Active);
    p.r.powered=true;p.r.refreshRoutingLinks();p.step(45);
    EXPECT(p.reaches(p.a,p.b.ip));EXPECT(p.role(p.r)==hsrp::Active);
    config(p.c,"int gi0/0\nno standby 7");
    p.step(1);EXPECT(p.r.standby.size()==1&&p.role(p.s)==hsrp::Active);
    EXPECT(p.reaches(p.a,p.vip));
}
static void elections(){
    Pair p;p.start(p.c,115);p.start(p.d,115);p.step(50);
    EXPECT(p.role(p.s)==hsrp::Active&&p.role(p.r)==hsrp::Standby);
    p.change(4,false);p.step(15);
    EXPECT(p.role(p.r)==hsrp::Active);
    p.change(4,true);p.step(40);
    EXPECT(p.role(p.r)==hsrp::Active&&p.role(p.s)==hsrp::Standby);
    config(p.d,"interface gi0/0\nstandby 7 priority 220");
    p.step(6);EXPECT(p.role(p.r)==hsrp::Active);
    config(p.d,"standby 7 preempt");p.step(5);
    EXPECT(p.role(p.s)==hsrp::Active);
    for(auto line:{"standby 256 ip 10.0.0.1","standby 9 ip 10.0.0.3","standby 9 ip 10.0.0.255","standby 7 priority 333","standby 7 timers 4 2","standby 7 track Gi0/0 200"})
        EXPECT(p.d.execute(line).find('%')!=std::string::npos);
    config(p.d,"standby 7 ip 10.0.0.4\nstandby 7 timers 1 4");
    p.step(20);EXPECT(p.r.standby.at({0,7}).disagreement==ip("10.0.0.4"));
    auto bytes=hsrp::Packet{}.bytes();
    EXPECT(!hsrp::Packet::parse(bytes.data(),19));
    bytes[1]=7;
    EXPECT(!hsrp::Packet::parse(bytes.data(),20));
}
static void delayedPreempt(){
    Pair p;p.start(p.c,120);p.step(35);p.start(p.d,120,true);p.step(40);
    // Higher IP alone cannot preempt a healthy active of equal priority.
    EXPECT(p.role(p.r)==hsrp::Active&&p.role(p.s)==hsrp::Standby);
    config(p.d,"int Gi0/0\nstandby 7 preempt delay minimum 12\nstandby 7 priority 135\nexit\nend");
    p.step(4);auto& g=p.s.standby.at({0,7});
    EXPECT(g.preemptDelay==12&&g.preemptAt>p.e.now()&&p.role(p.r)==hsrp::Active);
    auto due=g.preemptAt;
    EXPECT(p.d.execute("sh standby").find("Preempt delay 12")!=std::string::npos);
    EXPECT(routerConfig(p.s).find("preempt delay minimum 12")!=std::string::npos);
    p.e.runUntil(due-1);EXPECT(p.role(p.r)==hsrp::Active&&p.role(p.s)!=hsrp::Active);
    p.e.runUntil(due);EXPECT(p.role(p.s)==hsrp::Active);
    p.step(4);EXPECT(p.role(p.r)!=hsrp::Active&&p.role(p.s)==hsrp::Active);
    config(p.d,"int Gi0/0\nstandby 7 timers 1 4\nexit\nend");p.step(15);
    auto& other=p.r.standby.at({0,7});
    EXPECT(other.periodMs()==1000&&other.lifetimeMs()==4000&&!other.explicitTimers);
    EXPECT(g.explicitTimers&&g.nextHello>p.e.now()&&g.nextHello<=p.e.now()+SEC);
    auto first=g.nextHello;p.e.runUntil(first);EXPECT(g.nextHello>first+949*MS&&g.nextHello<first+SEC);
    p.e.runUntil(first+100*MS);p.change(4,false);
    p.step(3);EXPECT(p.role(p.r)!=hsrp::Active);
    p.step(2);EXPECT(p.role(p.r)==hsrp::Active);
    p.change(4,true);p.step(5);EXPECT(p.role(p.r)==hsrp::Active&&g.preemptAt>p.e.now());
    config(p.d,"int Gi0/0\nstandby 7 priority 90\nexit\nend");p.step(15);
    EXPECT(!g.preemptAt&&p.role(p.r)==hsrp::Active);
    config(p.d,"int Gi0/0\nno standby 7 preempt\nexit\nend");EXPECT(!g.preempt&&g.preemptDelay==0);
}
static void hsrpBytes(){
    Mac id{{2,1,1,0,0,17}};
    const std::vector<uint8_t> v2{
        1,40,2,0,6,4,0x0c,0x8a, 2,1,1,0,0,17,
        0,0,0,120, 0,0,0,250, 0,0,3,132, 10,0,0,1,
        0,0,0,0,0,0,0,0,0,0,0,0,
        3,8,0x63,0x69,0x73,0x63,0x6f,0,0,0};
    hsrp::Packet active{hsrp::Hello,hsrp::Active,250,900,120,3210,ip("10.0.0.1"),2,id};
    EXPECT(active.bytes()==v2);
    EXPECT(hsrp::virtualMac(3210,2).str()=="00:00:0c:9f:fc:8a");
    EXPECT(hsrp::virtualMac(4095,2).str()=="00:00:0c:9f:ff:ff");
    EXPECT(hsrp::virtualMac(0,2).str()=="00:00:0c:9f:f0:00");
    auto parsed=hsrp::Packet::parse(v2.data(),v2.size());
    EXPECT(parsed&&parsed->role==hsrp::Active&&parsed->identifier==id&&parsed->group==3210);
    for(size_t n=0;n<52;++n)EXPECT(bool(hsrp::Packet::parse(v2.data(),n))==(n==42));
    for(auto [at,value]:std::vector<std::pair<int,int>>{
            {0,3},{1,38},{2,1},{3,6},{4,16},{4,7},{4,0},{5,6},{6,16},{8,1},{14,1},
            {18,1},{21,2},{22,1},{24,0},{42,4},{43,17},{44,10}}){
        auto bad=v2;bad[at]=value;
        EXPECT(!hsrp::Packet::parse(bad.data(),bad.size()));
    }
    for(int version:{1,2})for(auto op:{hsrp::Hello,hsrp::Coup,hsrp::Resign})
        for(auto role:hsrp::Packet::states){
            hsrp::Packet sent{op,role,3000,10000,0,uint16_t(hsrp::limit(version)),ip("10.0.0.1"),uint8_t(version),id};
            auto bytes=sent.bytes();
            auto packet=hsrp::Packet::parse(bytes.data(),bytes.size());
            EXPECT(packet&&packet->version==version&&packet->role==role&&packet->op==op&&packet->bytes()==bytes);
        }
}
static void fastPair(){
    Pair p;
    // Traffic crosses the switches, giving both ends a virtual gateway.
    p.step(34);
    p.wireGroup=3210;
    for(auto cli:{&p.c,&p.d})for(int i:{0,1}){
        auto ix=std::to_string(i);
        config(*cli,"int Gi0/"+ix+"\nstandby version 2\nstandby 3210 ip 10.0."+ix+
               ".1\nstandby 3210 priority "+std::string(cli==&p.c?"120":"100")+
               "\nstandby 3210 preempt\nstandby 3210 timers msec 250 msec 900\nstandby 3210 track Gi0/"+
               std::to_string(1-i)+" decrement 35\nend");
    }
    p.step(5);
    auto& a=p.r.standby.at({0,3210});auto& b=p.s.standby.at({0,3210});
    EXPECT(p.hello>20&&p.garp>=2);
    EXPECT(a.state==hsrp::Active&&b.state==hsrp::Standby);
    EXPECT(b.activeId==p.r.ports[0]->mac&&a.backupId==p.s.ports[0]->mac);
    EXPECT(p.c.execute("show standby").find("hello 250 ms, hold 900 ms")!=std::string::npos);
    EXPECT(p.reaches(p.a,p.vip)&&p.reaches(p.a,p.b.ip)&&p.reaches(p.b,p.a.ip));
    EXPECT(p.a.arpCache[p.vip].mac==hsrp::virtualMac(3210,2));
    EXPECT(!p.r.standbyMac(0,hsrp::virtualMac(138)));
    EXPECT(!p.r.standbyMac(0,hsrp::virtualMac(138,2)));
    auto txt=p.c.execute("sh run");Router restore;Cli read;
    p.router(restore,"0.0.0.0","0.0.0.0");setupRouterCli(read,restore);
    config(read,txt);EXPECT(routerConfig(restore)==txt);p.e.cancel(&restore);
    config(p.d,"int Gi0/0\nno standby 3210 timers\nend");
    p.step(1);
    EXPECT(!b.explicitTimers&&b.periodMs()==250&&b.lifetimeMs()==900&&b.active==p.r.ifaces[0].ip);
    const auto hello=a.nextHello;p.e.runUntil(hello+5*MS);
    EXPECT(a.nextHello>=hello+237*MS&&a.nextHello<=hello+250*MS);
    auto deadline=b.activeUntil;
    EXPECT(deadline>=hello+900*MS&&deadline<=hello+947*MS);
    p.r.powered=false;p.r.refreshRoutingLinks();
    EXPECT(!p.reaches(p.a,p.b.ip));
    p.e.runUntil(deadline-1);EXPECT(b.state==hsrp::Standby);
    p.e.runUntil(deadline);EXPECT(b.state==hsrp::Active&&b.lastChange==deadline);
    p.e.runUntil(deadline+60*MS);EXPECT(p.reaches(p.a,p.b.ip));
    EXPECT(p.a.arpCache[p.vip].mac==hsrp::virtualMac(3210,2));
    p.r.powered=true;p.r.refreshRoutingLinks();p.step(5);
    EXPECT(a.state==hsrp::Active&&b.state==hsrp::Standby);
    int resign=p.resign,coup=p.coup;
    p.change(3,false);
    p.e.runUntil(p.e.now()+100*MS);
    EXPECT(p.r.standbyPriority(a)==85);
    EXPECT(b.state==hsrp::Active&&p.coup>coup&&p.resign>resign);
    p.step(2);EXPECT(p.reaches(p.a,p.b.ip));
    p.change(3,true);p.step(6);
    EXPECT(a.state==hsrp::Active&&b.state==hsrp::Standby);
    std::cout<<"HSRPv2: hold + jitter + propagation "<<(deadline-hello)/1000<<" us from last transmitted Hello\n";
}
static void interfaceVersions(){
    Pair p;p.step(35);
    p.start(p.c,120);p.start(p.d,105);p.step(42);
    EXPECT(!p.a.arpCache.count(p.vip)); // Unsolicited GARP does not install a new host entry.
    EXPECT(p.reaches(p.a,p.b.ip));
    EXPECT(p.a.arpCache.count(p.vip)&&p.a.arpCache.at(p.vip).mac==hsrp::virtualMac(7));
    config(p.d,"int Gi0/0\nstandby version 2\nstandby 7 timers msec 150 msec 600\nend");
    p.step(35);
    auto& a=p.r.standby.at({0,7});auto& b=p.s.standby.at({0,7});
    EXPECT(a.state==hsrp::Active&&b.state==hsrp::Active);
    EXPECT(a.mismatch==p.s.ifaces[0].ip&&b.mismatch==p.r.ifaces[0].ip);
    EXPECT(a.backup.isZero()&&b.backup.isZero());
    EXPECT(p.c.execute("show standby").find("10.0.0.3")!=std::string::npos);
    EXPECT(p.r.standbyMac(0,hsrp::virtualMac(7))&&!p.r.standbyMac(0,hsrp::virtualMac(7,2)));
    EXPECT(p.s.standbyMac(0,hsrp::virtualMac(7,2))&&!p.s.standbyMac(0,hsrp::virtualMac(7)));
    config(p.c,"int Gi0/0\nstandby version 2\nstandby 7 preempt\nstandby 7 timers msec 150 msec 600\nend");
    p.step(15);
    EXPECT(a.state==hsrp::Active&&b.state==hsrp::Standby&&!a.mismatch.v&&!b.mismatch.v);
    EXPECT(p.a.arpCache.count(p.vip)&&p.a.arpCache.at(p.vip).mac==hsrp::virtualMac(7,2));
    EXPECT(p.reaches(p.a,p.b.ip));
    auto previous=b.activeUntil;
    auto msg=hsrp::Packet{hsrp::Hello,hsrp::Active,150,600,120,7,p.vip,2,p.r.ports[0]->mac}.bytes();
    p.s.receiveStandby(0,p.r.ifaces[0].ip,Ipv4(hsrp::allRouters),msg.data(),msg.size());
    EXPECT(b.activeUntil==previous);
    config(p.c,"int Gi0/0");
    auto saved=routerConfig(p.r);
    for(auto line:{"standby version 3","standby version 1","no standby version","standby 4096 ip 10.0.0.15",
                   "standby 7 timers msec 14 msec 95","standby 7 timers msec 15 msec 49",
                   "standby 7 timers msec 999 msec 2996","standby 7 timers msec 300 msec 700","standby 7 timers msec 750 msec 2000",
                   "standby 7 timers msec 300 msec 3001","standby 7 timers msec 990 1","standby 7 timers"})
        EXPECT(p.c.execute(line).find('%')!=std::string::npos);
    EXPECT(saved==routerConfig(p.r));
    config(p.c,"standby 7 timers msec 999 msec 3000\nstandby 7 timers msec 250 1\nstandby 7 timers msec 15 msec 50\nno standby 7 timers\nstandby 4095 priority 101");
    EXPECT(p.c.execute("no standby version").find('%')!=std::string::npos);
    config(p.c,"no standby 4095\nno standby version");
    EXPECT(p.r.ifaces[0].standbyVersion==1&&a.state!=hsrp::Active);
    EXPECT(p.c.execute("standby 7 timers msec 250 msec 750").find('%')!=std::string::npos);
    p.r.addIface("Gi0/2");p.r.addIface("Gi0/3");
    config(p.c,"standby 7 track Gi0/2\nstandby 7 track Gi0/3 20");
    EXPECT(p.r.standbyPriority(a)==90);
    config(p.c,"standby 7 track Gi0/2 decrement 255");EXPECT(p.r.standbyPriority(a)==0);
    config(p.c,"no standby 7 track Gi0/2");EXPECT(p.r.standbyPriority(a)==100);
    config(p.c,"no standby 7 track");EXPECT(p.r.standbyPriority(a)==120);
}
int main(){
    failover();elections();delayedPreempt();hsrpBytes();fastPair();interfaceVersions();
    std::cout<<"Redundancy: "<<checks<<" checks, "<<failures<<" failed\n";
    return failures?1:0;
}
