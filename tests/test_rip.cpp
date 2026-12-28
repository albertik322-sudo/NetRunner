// RIPv2 route origin versus the advertised next hop, Requests, holdoff and purge.
#include "Cli.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<16)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
struct Station final:Node {
    std::vector<std::vector<uint8_t>> packets;
    struct Address {Ipv4 ip;uint16_t port;size_t bytes;};
    std::vector<Address> unicast;
    Station(unsigned n):Node(Kind::Pc){addPort("lan")->mac=Mac{{2,0,0,1,1,uint8_t(n)}};}
    void onFrame(Port&,const Frame& f)override{
        if(f.size()<46||rd16(f.data()+12)!=ETH_IPV4||rd16(f.data()+34)!=520)return;
        auto ip=Ipv4Hdr::parse(f.data()+14,f.size()-14);
        if(!ip)return;
        auto udp=f.data()+34;
        EXPECT(ip->ttl==1&&ip->proto==17&&rd16(udp+4)==ip->totalLen-20);
        EXPECT(udpChecksum(ip->src,ip->dst,udp,rd16(udp+4))==0);
        packets.emplace_back(udp+8,udp+rd16(udp+4));
        if(ip->dst.v!=Router::ripGroup)unicast.push_back({ip->dst,rd16(udp+2),packets.back().size()});
    }
};
static Ipv4 ip(const char* x){return Ipv4::parse(x).value();}
struct Lab {
    Engine e;Router r;Station a{1},b{2};
    std::unique_ptr<Link> la,lb;
    Ipv4 source=ip("10.0.1.4"),left=ip("10.0.1.1"),right=ip("10.0.2.1");
    Router::Prefix key{ip("192.0.2.0").v,maskBits(24)};
    Lab(){
        r.eng=&e;
        for(int i:{0,1}){
            auto p=r.addIface(i?"right":"left",100000000);
            p->mac=Mac{{2,0,0,1,2,uint8_t(i)}};
            r.setIp(i,i?right:left,24);
        }
        la=connect(a.ports[0].get(),r.ports[0].get());lb=connect(b.ports[0].get(),r.ports[1].get());
        r.rip=true;r.ripNetworks.push_back({ip("10.0.0.0"),ip("0.255.255.255"),0});
        r.refreshRoutingLinks();advance(2*MS);
    }
    void advance(Ns span){EXPECT(e.runUntil(e.now()+span,50000));}
    Router::Bytes msg(int metric,Ipv4 hop={},uint16_t tag=0){
        Router::Bytes data(24,0);data[0]=2;data[1]=2;wr16(data.data()+4,2);wr16(data.data()+6,tag);
        wr32(data.data()+8,key.first);wr32(data.data()+12,key.second);wr32(data.data()+16,hop.v);wr32(data.data()+20,metric);
        return data;
    }
    void receive(const Router::Bytes& data,Ipv4 peer={},uint16_t port=520){
        r.receiveRip(0,peer.v?peer:source,data.data(),data.size(),port);
    }
    void check(int metric,Ipv4 hop={}){
        Route rt;
        bool reachable=r.lookup(Ipv4(key.first+10),rt);
        EXPECT(reachable==(metric<16));
        if(metric<16)EXPECT(rt.origin=='R'&&rt.distance==120&&rt.metric==metric&&rt.nextHop==(hop.v?hop:source));
    }
};
static void onLink(){
    Lab l;
    EXPECT(l.a.packets.size()==2&&l.b.packets.size()==2&&l.r.ripRequests==2);
    EXPECT(l.a.packets[0][0]==1&&!rd16(l.a.packets[0].data()+4)&&rd32(l.a.packets[0].data()+20)==16);
    EXPECT(l.a.packets[1][0]==2&&rd32(l.a.packets[1].data()+8)==ip("10.0.2.0").v);
    auto next=ip("10.0.1.7");auto when=l.r.nextRip;
    EXPECT(when>=25*SEC&&when<36*SEC);
    l.receive(l.msg(2,next,43));l.check(2,next);
    l.advance(2*SEC);
    EXPECT(l.r.ripTriggered==1&&l.r.nextRip==when);
    EXPECT(rd32(l.a.packets.back().data()+20)==16&&rd32(l.b.packets.back().data()+20)==3);
    EXPECT(rd16(l.b.packets.back().data()+6)==43);
    l.receive(l.msg(3));l.check(3); // the sender owns the advertisement, not the next hop
    l.receive(l.msg(4),ip("10.0.1.6"));l.check(3);
    l.receive(l.msg(3,ip("10.0.2.15")));l.check(3);
    l.receive(l.msg(3,l.left));l.check(3);
    l.receive(l.msg(3,ip("10.0.1.255")));l.check(3);
    l.advance(5*SEC);EXPECT(l.r.ripTriggered==2);
    l.receive(l.msg(16));l.check(16);l.advance(100*SEC);
    EXPECT(l.r.ripRib.count(l.key)==1);l.receive(l.msg(16));
    l.advance(21*SEC);EXPECT(!l.r.ripRib.count(l.key));
    l.r.ripPolicy.paths=1; // single-path RFC timeout heuristic
    l.receive(l.msg(3));l.advance(91*SEC);l.receive(l.msg(3),ip("10.0.1.6"));l.check(3,ip("10.0.1.6"));
    l.advance(179*SEC);l.check(3,ip("10.0.1.6"));l.advance(2*SEC);l.check(16);
}
static void requests(){
    Lab l;l.r.ifaces[0].arp[l.source]={l.a.ports[0]->mac,l.e.now(),true};
    l.receive(l.msg(2));
    l.receive(l.a.packets[0]);l.advance(MS);
    // A triggered multicast can follow the solicited reply in this millisecond.
    // Identify the reply by destination and port, not by capture order.
    EXPECT(l.r.ripReplies==1&&l.a.unicast.size()==1&&l.a.unicast.back().bytes==44);
    EXPECT(l.a.unicast.size()==1&&l.a.unicast.back().ip==l.source&&l.a.unicast.back().port==520);
    auto specific=l.msg(16);specific[0]=1;
    l.receive(specific,{},40000);l.advance(MS);
    EXPECT(l.r.ripReplies==2&&l.a.packets.back()[0]==2&&rd32(l.a.packets.back().data()+20)==2);
    EXPECT(l.a.unicast.size()==2&&l.a.unicast.back().port==40000&&l.a.unicast.back().bytes==24);
    l.r.passiveRip.insert(0);l.receive(specific);l.advance(MS);EXPECT(l.r.ripReplies==2);
    l.receive(l.msg(1));l.check(1);
    l.r.passiveRip.clear();l.r.ripRib.clear();l.r.installRip();
    for(unsigned i=0;i<60;++i){
        auto next=l.msg(4);wr32(next.data()+8,ip("172.16.0.0").v+(i<<8));l.receive(next);
    }
    l.b.packets.clear();l.r.sendRip(1);l.advance(5*MS);
    EXPECT(l.b.packets.size()==3&&l.b.packets[0].size()==504&&l.b.packets[1].size()==504&&l.b.packets[2].size()==224);
    for(auto m:{0,16,17})l.receive(l.msg(m));
    l.receive(l.msg(1),ip("172.16.1.1"));l.receive(l.msg(1),{},1000);
    auto invalid=l.msg(1);wr32(invalid.data()+12,0xff00ff00);l.receive(invalid);
    invalid=l.msg(1);invalid.resize(524);l.receive(invalid);l.check(16);
}
static void withdrawal(){
    Lab l;l.lb->signal=false;l.r.refreshRoutingLinks();l.advance(5*MS);
    EXPECT(l.r.ripWithdrawn.size()==1&&rd32(l.a.packets.back().data()+20)==16);
    EXPECT(rd32(l.a.packets.back().data()+8)==ip("10.0.2.0").v);
    l.lb->signal=true;l.r.refreshRoutingLinks();l.advance(5*MS);
    EXPECT(l.r.ripWithdrawn.empty()&&rd32(l.a.packets.back().data()+20)==1);
    EXPECT(l.r.ripRequests==3);
}
static void equalPaths(){
    Lab l;
    auto paths=[&](){return l.r.ripRib.at(l.key).paths;};
    auto second=ip("10.0.2.4");
    auto fromRight=[&](int cost,unsigned tag=0){
        auto b=l.msg(cost,{},uint16_t(tag));l.r.receiveRip(1,second,b.data(),b.size());
    };
    fromRight(2,89);l.receive(l.msg(2,{},56));
    EXPECT(paths().size()==2&&paths()[0].tag==56&&paths()[1].tag==89);
    EXPECT(l.r.ripSources.size()==2&&l.r.learned.size()==2);
    unsigned right=0;
    for(unsigned n=1;n<513;++n){
        Route first,again;
        Ipv4 src(0x0a123400+n),dst(l.key.first+9);
        EXPECT(l.r.lookup(dst,first,true,src)&&l.r.lookup(dst,again,true,src));
        EXPECT(first.nextHop==again.nextHop&&first.origin=='R'&&first.metric==2);
        EXPECT(first.nextHop==l.source||first.nextHop==second);
        right+=first.nextHop==second;
    }
    EXPECT(right>190&&right<320);
    l.advance(2*SEC);
    for(auto* ep:{&l.a,&l.b})EXPECT(rd32(ep->packets.back().data()+20)==16);
    fromRight(3);l.check(2);
    EXPECT(l.r.learned.size()==1&&paths().size()==1);
    fromRight(2);l.receive(l.msg(16));l.check(2,second);
    l.receive(l.msg(2));fromRight(1);l.check(1,second);
    EXPECT(paths().size()==1);
    l.receive(l.msg(1));l.lb->signal=false;l.r.refreshRoutingLinks();l.advance(2*MS);
    EXPECT(paths().size()==1&&l.r.ripSources.size()==1);l.check(1);
    l.receive(l.msg(2,ip("10.0.1.7"),31));
    l.receive(l.msg(2,ip("10.0.1.7"),32),ip("10.0.1.5"));
    EXPECT(paths().size()==2&&l.r.learned.size()==1);
    l.receive(l.msg(16,{},31));
    l.check(2,ip("10.0.1.7"));EXPECT(paths().front().tag==32);
    // Sorted ECMP limit does not depend on arrival order.
    for(int k=16;k>=2;--k)l.receive(l.msg(2),Ipv4(0x0a000100+k));
    EXPECT(paths().size()==4&&paths().front().sender==ip("10.0.1.2")&&paths().back().sender==ip("10.0.1.5"));
    auto p=l.r.ripPolicy;p.paths=1;EXPECT(l.r.setRipPolicy(p));
    EXPECT(paths().size()==1&&l.r.learned.size()==1);
    l.check(2,ip("10.0.1.2"));
}
static void timers(){
    Lab l;auto p=l.r.ripPolicy;p.update=3;p.invalid=12;p.hold=5;p.flush=21;
    EXPECT(l.r.setRipPolicy(p));l.advance(2*MS);
    auto peer=ip("10.0.1.5");
    l.receive(l.msg(2));l.advance(7*SEC);
    l.receive(l.msg(2),peer);
    l.advance(6*SEC);l.check(2,peer);
    EXPECT(l.r.learned.size()==1&&l.r.ripSources.size()==1);
    l.advance(6*SEC);l.check(16);EXPECT(l.r.ripSources.empty());
    l.receive(l.msg(2));l.check(16);
    l.receive(l.msg(1));l.check(1); // demonstrably better
    l.receive(l.msg(16));l.receive(l.msg(4));l.check(4); // original neighbor returns
    l.receive(l.msg(16));l.receive(l.msg(2),peer);l.check(2,peer);
    l.receive(l.msg(16),peer);l.receive(l.msg(3));l.check(16);
    l.advance(4*SEC);l.receive(l.msg(16),peer);l.receive(l.msg(3));l.check(16);
    l.advance(SEC);l.receive(l.msg(3));l.check(3);
    l.receive(l.msg(16));l.advance(8*SEC);EXPECT(l.r.ripRib.count(l.key)==1);
    l.advance(2*SEC);EXPECT(!l.r.ripRib.count(l.key));
    EXPECT(l.r.ripFull>9&&l.r.ripTriggered>0);
    for(auto bad:{Router::RipPolicy{0},Router::RipPolicy{17},Router::RipPolicy{4,5,5},Router::RipPolicy{4,1,6,-1},
                  Router::RipPolicy{4,1,2,0,2},Router::RipPolicy{4,1,2,0,65536}})EXPECT(!l.r.setRipPolicy(bad));
    EXPECT(l.r.ripPolicy.paths==4&&l.r.ripPolicy.hold==5);
}
static void deadlines(){
    Lab l;
    auto p=l.r.ripPolicy;p.update=3;p.invalid=12;p.flush=21;
    EXPECT(l.r.setRipPolicy(p));l.advance(306*MS+219);
    auto when=l.e.now();l.receive(l.msg(2));l.advance(12*SEC-1);
    l.check(2);EXPECT(l.r.ripSources.size()==1);
    l.advance(1);l.check(16);EXPECT(l.r.ripSources.empty());
    EXPECT(l.r.ripRib.at(l.key).paths.front().refreshed==when+12*SEC);
    l.advance(9*SEC-1);EXPECT(l.r.ripRib.count(l.key)==1);
    l.advance(1);EXPECT(l.r.ripRib.empty());
    l.advance(29);l.receive(l.msg(2));l.advance(11*SEC);l.receive(l.msg(2));
    l.advance(12*SEC-1);l.check(2);l.advance(1);l.check(16);
    l.receive(l.msg(3));l.r.disableRip();l.advance(90*SEC);
    EXPECT(!l.r.ripAlarm&&l.r.ripRib.empty()&&!l.e.pending());
}
static void horizon(){
    Lab l;l.receive(l.msg(2));
    auto report=[&](int i,Router::Prefix net)->int{
        auto& frames=i?l.b.packets:l.a.packets;frames.clear();
        l.r.sendRip(i);l.advance(MS);
        for(auto& frame:frames)for(size_t j=4;j+20<=frame.size();j+=20){
            auto p=frame.data()+j;
            if(rd32(p+4)==net.first&&rd32(p+8)==net.second)return int(rd32(p+16));
        }
        return -1;
    };
    EXPECT(report(0,l.key)==16&&report(1,l.key)==3);
    l.r.setHorizon(0,Router::Split);EXPECT(report(0,l.key)==-1);
    l.r.setHorizon(0,Router::Advertise);EXPECT(report(0,l.key)==3);
    l.r.setHorizon(0,Router::Poison);EXPECT(report(0,l.key)==16);
    auto p=l.r.ripPolicy;p.originate=true;
    l.r.setRipPolicy(p);l.advance(3*MS);
    EXPECT(report(0,{0,0})==1&&report(1,{0,0})==1);
    Route best;EXPECT(!l.r.lookup(ip("198.51.100.4"),best));
    p.originate=false;l.r.setRipPolicy(p);l.advance(3*MS);
    EXPECT(report(1,{0,0})==16);
    auto add=[&](const char* addr,uint32_t mask,int value){
        auto data=l.msg(value);wr32(data.data()+8,ip(addr).v);wr32(data.data()+12,mask);l.receive(data);
    };
    add("0.0.0.0",0,3);EXPECT(l.r.lookup(ip("198.51.100.4"),best)&&!best.mask.v);
    add("172.22.0.0",0,2);add("10.4.0.0",0,2);add("10.4.0.1",0,2);
    add("172.23.0.1",0,2);add("172.24.20.0",maskBits(24),5);add("172.24.30.0",maskBits(24),7);
    EXPECT(report(1,{ip("172.22.0.0").v,maskBits(16)})==3);
    EXPECT(report(1,{ip("10.4.0.0").v,maskBits(24)})==3);
    EXPECT(report(1,{ip("10.4.0.1").v,maskBits(32)})==3);
    EXPECT(report(1,{ip("172.23.0.0").v,maskBits(16)})==-1);
    p.summary=true;l.r.setRipPolicy(p);l.advance(2*MS);
    Router::Prefix agg{ip("172.24.0.0").v,maskBits(16)};
    EXPECT(report(1,agg)==6);
    EXPECT(report(1,{ip("172.24.20.0").v,maskBits(24)})==-1);
    add("172.24.20.0",maskBits(24),16);EXPECT(report(1,agg)==8);
    add("172.24.30.0",maskBits(24),16);EXPECT(report(1,agg)==16);
}
static void commands(){
    Lab first,copy;Cli a,b;
    setupRouterCli(a,first.r);setupRouterCli(b,copy.r);
    auto apply=[](Cli& c,const std::string& text){
        c.execute("enable");c.execute("conf t");
        std::istringstream input(text);std::string line;
        while(std::getline(input,line))if(!line.empty()){
            auto s=c.execute(line);if(!s.empty())std::cerr<<line<<" -> "<<s;EXPECT(s.empty());
        }
    };
    apply(a,"router rip\nnetwork 10.45.0.1\nauto-summary\nmaximum-paths 6\ndefault-information originate\ntimers basic 7 28 10 53\ninterface left\nip rip split-horizon\ninterface right\nno ip split-horizon\nend");
    first.advance(2*MS);
    auto config=routerConfig(first.r);
    EXPECT(first.r.ripNetworks.size()==1&&first.r.ripPolicy.paths==6&&first.r.ripPolicy.originate);
    EXPECT(first.r.horizon(0)==Router::Split&&first.r.horizon(1)==Router::Advertise);
    EXPECT(first.r.ospfPaths==4&&first.r.eigrpPaths==4&&!first.r.ospfDefault);
    apply(b,config);copy.advance(2*MS);EXPECT(routerConfig(copy.r)==config);
    EXPECT(copy.r.ripPolicy.hold==10&&copy.r.ripPolicy.update==7&&copy.r.ripPolicy.invalid==28&&copy.r.ripPolicy.flush==53);
    copy.receive(copy.msg(2,ip("10.0.1.7"),93));
    auto db=b.execute("show ip rip database");
    for(auto s:{"192.0.2.0/24","via 10.0.1.7","from 10.0.1.4","tag 93","default-information originate","7 28 10 53"})
        EXPECT(db.find(s)!=std::string::npos);
    EXPECT(b.execute("show ip protocols").find("Maximum paths: 6")!=std::string::npos);
    apply(b,"router rip\nno auto-summary\nno default-information originate\nno maximum-paths\nno timers basic\nend");
    EXPECT(copy.r.ripPolicy.paths==4&&copy.r.ripPolicy.standard()&&!copy.r.ripPolicy.originate&&!copy.r.ripPolicy.summary);
    copy.check(2,ip("10.0.1.7")); // changes to timers need not erase a good route
    b.execute("conf t");b.execute("router rip");
    for(auto bad:{"timers basic","timers basic 0 2 0 3","timers basic 4 3 2 5","timers basic 4 12 0 12","maximum-paths 17","network 224.0.0.1"})
        EXPECT(b.execute(bad).find("%")!=std::string::npos);
    b.execute("end");apply(b,"no router rip\nend");
    EXPECT(!copy.r.rip&&!copy.r.ripRib.size()&&copy.r.ripNetworks.empty()&&copy.r.learned.empty());
}
int main(){
    onLink();requests();withdrawal();equalPaths();timers();deadlines();horizon();commands();
    std::cout<<"RIPv2: "<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}
