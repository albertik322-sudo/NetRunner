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
                    EXPECT(eth->src==ar->sha&&ar->sha==hsrp::virtualMac(7));
                    ++garp;
                }
                return;
            }
            if(eth->ethertype!=ETH_IPV4||rd32(p+16)!=hsrp::allRouters)return;
            EXPECT(f.size()>=62&&p[8]==1&&p[9]==17);
            EXPECT(rd16(p+20)==1985&&rd16(p+22)==1985);
            auto packet=hsrp::Packet::parse(p+28,f.size()-42);
            EXPECT(packet.has_value());if(!packet)return;
            if(packet->op==hsrp::Hello){
                ++hello;
                if(packet->role==hsrp::Active)EXPECT(eth->src==hsrp::virtualMac(7));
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
int main(){
    failover();elections();
    std::cout<<"Redundancy: "<<checks<<" checks, "<<failures<<" failed\n";
    return failures?1:0;
}
