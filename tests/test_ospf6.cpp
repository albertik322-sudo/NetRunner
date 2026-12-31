#include "Router.h"
#include "SwitchL2.h"
#include "Ospf6.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(failures<35)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
using A=v6::Address;
using O=v6::Ospf6;
using B=v6::Bytes;
using Stack=v6::Stack;
namespace o=v6::o6;
static A ip(const std::string& str){return A::parse(str).value();}
static v6::Config manual(std::string addr,int bits=64,std::string gateway={}){
    v6::Config cfg;cfg.mode=v6::Manual;cfg.ip=ip(addr);cfg.prefix=bits;
    if(gateway.size())cfg.gateway=ip(gateway);
    return cfg;
}
static O::Config circuit(int area=0,int cost=1,bool point=true){
    O::Config cfg;cfg.area=area;cfg.hello=1;cfg.dead=4;cfg.retry=1;cfg.point=point;cfg.cost=cost;return cfg;
}
static void codec(){
    auto source=ip("fe80::a");
    v6::Header h{source,o::allSpf,89,1};
    B hello(20);wr32(hello.data(),1);hello[4]=1;hello[7]=19;hello[9]=10;hello[11]=40;
    auto b=o::packet(h,1,1,0,3,hello);
    EXPECT(b.size()==76&&b[6]==89&&b[7]==1&&b[54]==3);
    EXPECT(o::packetOk(h,b.data()+40,36));
    for(unsigned i=0;i<36;i++)EXPECT(!o::packetOk(h,b.data()+40,i));
    auto wrong=h;wrong.dst=o::allDr;EXPECT(!o::packetOk(wrong,b.data()+40,36));
    for(int bits=0;bits<=128;bits++){
        auto a=ip("2001:db8:3:4:b00:1:2:3").network(bits);B p;
        v6::add32(p,1);o::append(p,{a,uint8_t(bits),0,0});
        auto l=o::lsa({1,-1,o::interType,100,2},0x80000001u,p);
        EXPECT(l.size()==size_t(28+4*((bits+31)/32)));
        EXPECT(o::valid(l.data(),l.size()));
        EXPECT(o::prefixes(l.data()+24,l.size()-24,1,[&](auto x){EXPECT(x.bits==bits&&x.net==a);}));
        for(size_t n=0;n<l.size();n++)EXPECT(!o::valid(l.data(),n));
        wr16(l.data(),3600);EXPECT(o::valid(l.data(),l.size()));
        l.back()^=1;EXPECT(!o::valid(l.data(),l.size()));
        l[24]=129;ospf_wire::checksum(l);EXPECT(!o::valid(l.data(),l.size()));
    }
}
struct Lab {
    Engine engine;
    std::array<Router,6> r;
    Host a,b;
    SwitchL2 sw;
    std::array<std::unique_ptr<Stack>,6> ip6;
    Stack left{a,engine},right{b,engine};
    std::vector<std::unique_ptr<Link>> cables;
    std::map<int,int> sent;
    int bad=0,ns=0,echoes=0;
    Lab(){
        for(int i=0;i<6;i++){
            r[i].eng=&engine;
            for(int j=0;j<4;j++){
                r[i].addIface("Gi0/"+std::to_string(j));
                r[i].ports[j]->mac=Mac{{2,1,0,0,uint8_t(i+1),uint8_t(j+1)}};
            }
            ip6[i]=std::make_unique<Stack>(r[i],engine);
            EXPECT(proc(i).start(i+1,i+1));
        }
        a.eng=b.eng=sw.eng=&engine;sw.stpEnabled=false;
        a.nic().mac=Mac{{2,1,0,0,20,1}};b.nic().mac=Mac{{2,1,0,0,21,1}};
        for(int j=0;j<6;++j)sw.addSwitchPort("Fa"+std::to_string(j))->mac=Mac{{2,1,0,0,22,uint8_t(j+1)}};
    }
    O& proc(int i){return ip6.at(i)->routing();}
    void run(Ns d=SEC){EXPECT(engine.runUntil(engine.now()+d,250000));}
    void attach(Port* x,Port* y){
        cables.push_back(connect(x,y));
        cables.back()->observe=[this](const FrameSight& s){
            auto& w=*s.frame;
            if(w.size()<54||rd16(w.data()+12)!=ETH_IPV6)return;
            auto h=v6::Header::parse(w.data()+14,w.size()-14);
            if(!h){++bad;return;}
            auto p=w.data()+54;
            if(h->next==58&&h->length>=8){if(*p==135)++ns;if(*p==128)++echoes;}
            if(h->next!=89)return;
            if(h->hops!=1||!h->src.local()||!o::packetOk(*h,p,h->length)){++bad;return;}
            ++sent[p[1]];
            if(p[1]==4)for(unsigned j=20;j<h->length;){
                if(j+20>h->length||j+rd16(p+j+18)>h->length||!o::valid(p+j,rd16(p+j+18))){++bad;break;}
                j+=rd16(p+j+18);
            }
        };
    }
    void port(int i,int p,O::Config cfg,v6::Config addr={}){
        if(!addr.mode)addr.mode=v6::Local;
        ip6[i]->configure(p,addr);
        EXPECT(proc(i).configure(p,cfg));
    }
    void link(int x,int a,int y,int b,O::Config cfg){
        attach(r[x].ports[a].get(),r[y].ports[b].get());
        port(x,a,cfg);port(y,b,cfg);
    }
    void host(int i,int p,bool first,int area=0){
        auto cfg=circuit(area,2);cfg.passive=true;
        attach(first?&a.nic():&b.nic(),r[i].ports[p].get());
        if(first){left.configure(0,manual("2001:db8:1::a",64,"2001:db8:1::1"));port(i,p,cfg,manual("2001:db8:1::1"));}
        else{right.configure(0,manual("2001:db8:2::b",64,"2001:db8:2::1"));port(i,p,cfg,manual("2001:db8:2::1"));}
    }
    void lo(int i,int area=0){
        int p=r[i].loopbackPort(0);
        port(i,p,circuit(area),manual("2001:db8::"+std::to_string(i+1),128));
    }
    void line(int id,bool up){
        auto& l=*cables.at(id);l.signal=up;++l.epoch[0];++l.epoch[1];
        for(auto& stack:ip6)stack->linksChanged();
    }
    bool ping(std::string dst="2001:db8:2::b"){
        if(!left.run(ip(dst)))return false;
        run(200*MS);return left.ping.success;
    }
    void route(int i,int port,unsigned metric,char origin='O',std::string target="2001:db8:2::b"){
        auto r=ip6[i]->lookup(ip(target));
        if(!r||r->metric!=metric||r->origin!=origin||r->port!=port)
            std::cerr<<"unexpected path from "<<i<<" to "<<target<<" via "<<(r?r->port:-1)<<" metric "<<(r?r->metric:0)<<"\n";
        EXPECT(r&&r->origin==origin&&r->distance==110&&r->port==port&&r->metric==metric&&r->gateway.local());
    }
};
static void minArrival(){
    Lab l;l.link(0,0,1,0,circuit());l.run(8*SEC);
    auto& proc=l.proc(0);auto& neighbor=proc.neighbors.at({0,2});
    o::Key key{0,-1,o::routerType,0,2};
    auto& current=proc.database.at(key);
    auto next=current.wire;
    wr32(next.data()+12,rd32(next.data()+12)+1);ospf_wire::checksum(next);
    neighbor.wanted[key]={next.begin(),next.begin()+20};
    neighbor.outstanding.insert(key);
    B body{0,0,0,1};body.insert(body.end(),next.begin(),next.end());
    v6::Header h{neighbor.source,o::allSpf,89,1};
    auto packet=o::packet(h,4,2,0,0,body);
    auto acks=proc.stats.sent[5];
    current.install=l.engine.now()-999*MS;
    proc.receive(0,h,packet.data()+40,packet.size()-40);
    EXPECT(current.wire!=next&&neighbor.wanted.count(key)&&neighbor.outstanding.count(key));
    EXPECT(proc.stats.sent[5]==acks);
    current.install=l.engine.now()-SEC;
    proc.receive(0,h,packet.data()+40,packet.size()-40);
    EXPECT(current.wire==next&&neighbor.wanted.empty()&&neighbor.outstanding.empty());
    EXPECT(proc.stats.sent[5]==acks+1);
}
static void sequenceRollover(bool localRefresh){
    Lab l;l.link(0,0,1,0,circuit());l.link(0,1,2,0,circuit());l.run(12*SEC);
    auto& local=l.proc(0);auto& peer=local.neighbors.at({0,2});
    o::Key own{0,-1,o::routerType,0,1};
    auto seq=[&](int router){
        const auto& db=l.proc(router).database;
        auto it=db.find(own);
        EXPECT(it!=db.end());
        return it==db.end()?0x80000000u:rd32(it->second.wire.data()+12);
    };
    auto previous=local.database.at(own).wire;
    EXPECT(previous.size()>=40);
    if(previous.size()<40)return;
    auto retained=[&](uint32_t number){
        auto copy=previous;
        wr16(copy.data()+26,99); // Obsolete cost from before the restart.
        wr32(copy.data()+12,number);ospf_wire::checksum(copy);
        B body{0,0,0,1};body.insert(body.end(),copy.begin(),copy.end());
        v6::Header h{peer.source,o::allSpf,89,1};
        auto packet=o::packet(h,4,2,0,0,body);
        local.receive(0,h,packet.data()+40,packet.size()-40);
        return copy;
    };
    retained(0xfffffffeu);l.run(6*SEC);
    EXPECT(seq(0)==0xffffffffu);
    EXPECT(local.configure(0,circuit(0,2)));l.run(6*SEC);
    EXPECT(seq(0)==0u&&seq(1)==0u);
    EXPECT(local.configure(0,circuit(0,3)));l.run(6*SEC);
    EXPECT(seq(0)==1u&&seq(1)==1u&&seq(2)==1u);
    if(localRefresh){
        retained(0x7ffffffeu);l.run(6*SEC);
        EXPECT(seq(0)==0x7fffffffu&&seq(1)==0x7fffffffu&&seq(2)==0x7fffffffu);
    }

    // Drop exactly one LS Ack for the MaxSequenceNumber flush. The other
    // neighbor's ACK must not release a new instance while this one is pending.
    bool lost=false;
    auto receive=l.r[0].receive6;
    l.r[0].receive6=[&](int i,const uint8_t* p,size_t n,Mac src){
        if(!lost&&i==0&&n>=76&&p[6]==89&&p[41]==5&&rd16(p+56)==ospf_wire::maxAge&&rd32(p+68)==0x7fffffffu){
            lost=true;return;
        }
        receive(i,p,n,src);
    };
    auto flush=localRefresh?local.database.at(own).wire:retained(0x7fffffffu);
    if(localRefresh)EXPECT(local.configure(0,circuit(0,4)));
    wr16(flush.data(),ospf_wire::maxAge);
    auto retries=local.stats.retries;
    l.run(300*MS);
    EXPECT(lost&&!local.database.count(own)&&!l.proc(1).database.count(own)&&!l.proc(2).database.count(own));
    EXPECT(peer.pending.count(own)&&peer.pending.at(own).wire==flush);
    EXPECT(!local.neighbors.at({1,3}).pending.count(own));
    retained(0x7ffffffeu);l.run(300*MS);
    EXPECT(!local.database.count(own)&&peer.pending.count(own)&&peer.pending.at(own).wire==flush);
    l.run(3*SEC);
    l.r[0].receive6=receive;
    EXPECT(local.stats.retries>retries&&!peer.pending.count(own));
    for(int i=0;i<3;++i)EXPECT(seq(i)==0x80000001u);
    EXPECT(local.database.count(own)&&rd16(local.database.at(own).wire.data()+26)==(localRefresh?4:3));
    EXPECT(local.full()==2&&l.proc(1).full()==1&&l.proc(2).full()==1&&!l.bad);
}
static void triangle(){
    {
        Lab p;p.link(0,0,1,0,circuit(0,4));p.host(0,1,true);p.host(1,1,false);p.run(14*SEC);
        p.route(0,0,6);
        // Two cost changes affect the same LSA. Only the newest value
        // is announced after the hold period, and no adjacency is lost.
        auto lan=circuit(0,6);lan.passive=true;
        EXPECT(p.proc(1).configure(1,lan));p.run(100*MS);
        p.route(0,0,10);
        lan.cost=12;EXPECT(p.proc(1).configure(1,lan));p.run(100*MS);
        p.route(0,0,10);
        lan.cost=22;EXPECT(p.proc(1).configure(1,lan));p.run(4*SEC);
        p.route(0,0,10);
        p.run(SEC);p.route(0,0,26);EXPECT(p.proc(0).full()==1);
    }
    Lab l;l.link(0,0,2,0,circuit(0,3));l.link(0,1,1,0,circuit(0,5));l.link(1,1,2,1,circuit(0,7));
    l.host(0,2,true);l.host(2,2,false);l.lo(2);l.run(12*SEC);
    for(int i:{0,1,2})EXPECT(l.proc(i).full()==2);
    for(int i:{1,2,3,4,5})EXPECT(l.sent[i]>0);
    EXPECT(l.bad==0);
    l.route(0,0,5);l.route(0,0,3,'O',"2001:db8::3");EXPECT(l.ping());
    EXPECT(l.ping("2001:db8::3"));EXPECT(l.ns>0&&l.echoes>0);
    l.line(0,false);l.run(200*MS);
    l.route(0,1,14);EXPECT(l.ping());EXPECT(l.ping("2001:db8::3"));
    l.line(0,true);l.run(6*SEC);l.route(0,0,5);EXPECT(l.ping());
    EXPECT(l.bad==0);
}
static void backbone(){
    Lab l;l.link(0,0,1,0,circuit(10,1));l.link(1,1,2,0,circuit(0,3));l.link(2,1,3,0,circuit(20,5));
    l.host(0,1,true,10);l.host(3,1,false,20);l.lo(3,20);l.run(12*SEC);
    for(int i:{0,1,2,3})EXPECT(l.proc(i).full()==size_t(i==0||i==3?1:2));
    l.route(0,0,11,'I');l.route(1,1,10,'I');l.route(2,1,7);l.route(3,0,11,'I',"2001:db8:1::a");
    EXPECT(l.ping());EXPECT(l.ping("2001:db8::4"));
    for(auto& [key,lsa]:l.proc(0).database){
        EXPECT(key.area==10&&key.adv<3);
        if(key.type==o::linkType)EXPECT(key.port==0);
    }
    EXPECT(l.proc(0).database.count({10,-1,o::routerType,0,1}));
    auto server=ip("2001:db8:2::b");
    l.ip6[0]->statics.push_back({server.network(64),ip("fe80::a"),64,0,1,'S'});
    EXPECT(l.ip6[0]->lookup(server)->origin=='S');
    l.ip6[0]->statics.front().distance=130;EXPECT(l.ip6[0]->lookup(server)->origin=='I');
    l.ip6[0]->statics.clear();
    l.line(1,false);l.run(500*MS);
    EXPECT(!l.ip6[0]->lookup(server));
    l.line(1,true);l.run(11*SEC);l.route(0,0,11,'I');EXPECT(l.ping());
    l.proc(1).stop();l.run(6*SEC);EXPECT(!l.ip6[0]->lookup(server));
    EXPECT(l.bad==0);
}
static void parallel(){
    Lab l;l.link(0,0,1,0,circuit());l.link(0,1,1,1,circuit());
    l.host(0,2,true);l.host(1,2,false);l.run(11*SEC);
    EXPECT(l.proc(0).full()==2&&l.proc(1).full()==2);
    std::set<int> ports;auto net=ip("2001:db8:2::");
    for(int i=1;i<=128;i++){
        auto dst=net;dst.b[15]=uint8_t(i);
        auto a=l.ip6[0]->lookup(dst),b=l.ip6[0]->lookup(dst);
        EXPECT(a&&b&&a->metric==3&&a->port==b->port);
        if(a)ports.insert(a->port);
    }
    EXPECT(ports.size()==2);
    EXPECT(l.proc(0).configure(0,circuit(0,30)));l.run(500*MS);
    l.route(0,1,3);EXPECT(l.ping());
    l.line(1,false);l.run(6*SEC);l.route(0,0,32);EXPECT(l.ping());
    EXPECT(l.bad==0);
}
static void lan(){
    Lab l;
    auto join=[&](int i,int priority){
        auto cfg=circuit(7,4,false);cfg.priority=priority;
        l.attach(l.r[i].ports[0].get(),l.sw.ports[i].get());
        l.port(i,0,cfg,manual("2001:db8:aa::"+std::to_string(i+1)));
    };
    for(int i:{0,1,2,3})join(i,1);
    l.host(0,1,true,7);l.host(1,1,false,7);l.run(14*SEC);
    auto check=[&](int i,unsigned dr,unsigned bdr){
        auto& line=l.proc(i).lines.at(0);
        if(line.dr!=dr||line.bdr!=bdr)std::cerr<<"election "<<i<<" DR "<<line.dr<<" BDR "<<line.bdr<<"\n";
        EXPECT(line.dr==dr&&line.bdr==bdr);
    };
    for(int i:{0,1,2,3})check(i,4,3);
    EXPECT(l.proc(0).full()==2&&l.proc(3).full()==3);
    EXPECT(l.proc(0).neighbors.at({0,2}).state==O::TwoWay);
    EXPECT(l.proc(0).database.count({7,-1,o::networkType,1,4}));
    EXPECT(l.proc(0).database.count({7,-1,o::intraType,1,4}));
    l.route(0,0,6);EXPECT(l.ping());
    join(4,100);join(5,0);l.run(12*SEC);
    for(int i:{0,1,2,3,4,5})check(i,4,3);
    // Loss of DR. The BDR takes over despite a higher-priority late joiner.
    l.line(3,false);l.run(7*SEC);
    for(int i:{0,1,2,4,5})check(i,3,5);
    EXPECT(l.proc(2).role(0)=="DR"&&l.proc(5).role(0)=="DROTHER");
    EXPECT(l.proc(0).stats.expired>0&&l.proc(0).database.count({7,-1,o::networkType,1,3}));
    EXPECT(l.ping());EXPECT(l.bad==0);
}
static void faults(){
    for(int kind:{1,2,3,4,5}){
        Lab l;l.link(0,0,1,0,circuit());l.host(0,1,true);l.host(1,1,false);
        int dropped=0;
        for(int i:{0,1}){
            auto original=l.r[i].receive6;
            l.r[i].receive6=[&,original,drop=1](int port,const uint8_t* b,size_t n,Mac m)mutable{
                if(drop&&n>=56&&b[6]==89&&b[41]==kind){
                    --drop;++dropped;return;
                }
                original(port,b,n,m);
            };
        }
        l.run(14*SEC);
        EXPECT(dropped&&l.proc(0).full()==1&&l.proc(1).full()==1);
        EXPECT(l.ping()&&l.bad==0);
        for(int i:{0,1})for(auto& [key,peer]:l.proc(i).neighbors)EXPECT(peer.pending.empty()&&peer.wanted.empty());
    }
    {
        Lab l;l.link(0,0,1,0,circuit());l.host(0,1,true);l.host(1,1,false);
        auto& p=l.proc(0);auto& q=l.proc(1);
        auto cfg=circuit(1);EXPECT(q.configure(0,cfg));l.run(4*SEC);
        EXPECT(p.stats.badArea&&p.neighbors.empty());
        cfg.area=0;cfg.hello=2;EXPECT(q.configure(0,cfg));l.run(4*SEC);
        EXPECT(p.stats.badTime&&p.neighbors.empty());
        cfg.hello=1;cfg.instance=31;EXPECT(q.configure(0,cfg));l.run(3*SEC);
        EXPECT(p.stats.badInstance&&p.neighbors.empty());
        cfg.instance=32;EXPECT(!q.configure(0,cfg));cfg.instance=0;
        auto settings=l.ip6[0]->ports.at(0).cfg;settings.mtu=1280;
        l.ip6[0]->configure(0,settings);EXPECT(q.configure(0,cfg));l.run(7*SEC);
        EXPECT(p.stats.badMtu&&p.full()==0&&p.neighbors.at({0,2}).state==O::ExStart);
        l.ip6[1]->configure(0,settings);l.run(8*SEC);
        EXPECT(p.full()==1&&l.ping());
        EXPECT(!p.start(0,1)&&!p.start(1,0));
        cfg.dead=1;EXPECT(!p.configure(0,cfg));
        auto peer=l.r[0].receive6;
        l.r[0].receive6=[peer](int port,const uint8_t* b,size_t n,Mac m){
            if(n>=56&&b[6]==89&&b[41]==1)return;
            peer(port,b,n,m);
        };
        l.run(6*SEC);EXPECT(p.stats.expired>0&&p.full()==0&&!l.ip6[0]->lookup(ip("2001:db8:2::b")));
        l.r[0].receive6=peer;l.run(5*SEC);EXPECT(p.full()==1&&l.ping());
        auto seq=[&](){return rd32(p.database.at({0,-1,o::routerType,0,2}).wire.data()+12);};
        auto old=seq();
        l.run(1802*SEC);EXPECT(seq()!=old&&p.full()==1&&l.ping());
        auto capture=l.r[1].receive6;
        l.r[1].receive6=[capture](int port,const uint8_t* b,size_t n,Mac m){
            B copy(b,b+n);if(n>=56&&b[6]==89)copy[55]^=1;capture(port,copy.data(),n,m);
        };
        l.run(7*SEC);EXPECT(q.stats.badChecksum&&q.full()==0);
        EXPECT(l.bad==0);
    }
}
static void unnumbered(){
    Lab l;l.link(0,0,1,0,circuit());l.link(1,1,2,0,circuit());
    l.host(0,1,true);l.host(2,1,false);l.run(8*SEC);
    auto dest=ip("2001:db8:2::b");EXPECT(l.ping());
    // An unnumbered middle router cannot use fe80:: beyond its link.
    EXPECT(l.left.run(dest,-1,true));l.run(4*SEC);
    EXPECT(l.left.ping.success&&l.left.ping.lines.size()==4&&l.left.ping.lines[1].find("истекло")!=std::string::npos);
    l.lo(1);l.run(SEC);
    EXPECT(l.left.run(dest,-1,true));l.run(250*MS);
    EXPECT(l.left.ping.success&&l.left.ping.lines.size()==4&&l.left.ping.lines[1].find("2001:db8::2")!=std::string::npos);
    EXPECT(l.ip6[1]->run(dest));l.run(250*MS);EXPECT(l.ip6[1]->ping.success);
    // PTB must reach the first host even though the returning line is unnumbered.
    auto cfg=l.ip6[1]->ports.at(1).cfg;cfg.mtu=1280;
    l.ip6[1]->configure(1,cfg);l.ip6[2]->configure(0,cfg);l.run(8*SEC);
    EXPECT(l.left.run(dest,-1,false,64,1400));l.run(300*MS);
    EXPECT(!l.left.ping.success&&l.left.pathMtu(0,dest)==1280);
    EXPECT(!l.left.ping.lines.empty()&&l.left.ping.lines[0].find("2001:db8::2")!=std::string::npos);
    EXPECT(l.left.run(dest,-1,false,64,1400));l.run(300*MS);
    EXPECT(l.right.reassembled==1&&l.right.pathMtu(0,ip("2001:db8:1::a"))==1280);
    // The PTB for the reply goes to its sender. The original host sees a
    // timeout on this probe. Only the next one fits in both directions.
    EXPECT(l.left.ping.waiting);l.run(3*SEC);EXPECT(!l.left.ping.success&&!l.left.ping.waiting);
    EXPECT(l.left.run(dest,-1,false,64,1400));l.run(300*MS);
    EXPECT(l.left.ping.success&&l.left.reassembled==1&&l.right.reassembled==2);
    EXPECT(l.bad==0);
}
// A late router learns more headers than fit in one DD or LS Request.
// Both the incomplete chain and the closed ring must forward actual traffic.
static void ring(){
    constexpr int n=84;
    Engine eng;
    std::vector<std::unique_ptr<Router>> r(n);
    std::vector<std::unique_ptr<Stack>> s(n);
    std::vector<std::unique_ptr<Link>> cables;
    for(int i=0;i<n;++i){
        r[i]=std::make_unique<Router>();r[i]->eng=&eng;
        for(int p=0;p<2;++p){
            r[i]->addIface("Gi0/"+std::to_string(p));
            r[i]->ports[p]->mac=Mac{{2,1,1,0,uint8_t(i+1),uint8_t(p+1)}};
        }
        s[i]=std::make_unique<Stack>(*r[i],eng);
    }
    for(int i=0;i<n;++i){
        cables.push_back(connect(r[i]->ports[1].get(),r[(i+1)%n]->ports[0].get()));
        cables.back()->signal=i<n-2;
    }
    auto lo=[](int i){return "2001:db8::"+std::to_string(i+1);};
    for(int i=0;i<n;++i){
        auto& proc=s[i]->routing();EXPECT(proc.start(1,i+1));
        for(int p=0;p<2;++p){
            v6::Config cfg;cfg.mode=v6::Local;cfg.mtu=1280;
            s[i]->configure(p,cfg);EXPECT(proc.configure(p,circuit()));
        }
        int p=r[i]->loopbackPort(0);
        s[i]->configure(p,manual(lo(i),128));EXPECT(proc.configure(p,circuit()));
    }
    auto run=[&](Ns span){EXPECT(eng.runUntil(eng.now()+span,3000000));};
    auto join=[&](int i,bool up=true){
        auto& c=*cables[i];c.signal=up;++c.epoch[0];++c.epoch[1];
        s[i]->linksChanged();s[(i+1)%n]->linksChanged();run(7*SEC);
    };
    auto ping=[&](int i,int j,int hops=255){
        EXPECT(s[i]->run(ip(lo(j)),-1,false,hops));run(500*MS);
        EXPECT(s[i]->ping.success);
    };
    run(9*SEC);EXPECT(s[0]->routing().routes.size()==n-2);
    EXPECT(s[n-1]->routing().routes.empty());
    EXPECT(!s[0]->lookup(ip(lo(n-1))));
    // The limit of the outbound probe does not set the reply's limit.
    // 64 hops fit exactly. On an 82-hop path the 64th hop of the return
    // path must originate Time Exceeded, addressed to the echo responder.
    ping(0,64,64);
    int echo=0,last=0,expired=0;
    cables[n-2-64]->observe=[&](const FrameSight& sight){
        auto& frame=*sight.frame;
        if(frame.size()<62||rd16(frame.data()+12)!=ETH_IPV6||frame.data()[20]!=58)return;
        auto h=v6::Header::parse(frame.data()+14,frame.size()-14);
        if(!h)return;
        if(frame.data()[54]==128&&h->dst==ip(lo(n-2)))++echo;
        if(frame.data()[54]==129&&h->hops==1&&h->dst==ip(lo(0)))++last;
        if(frame.data()[54]==3&&!frame.data()[55]&&h->dst==ip(lo(n-2)))++expired;
    };
    EXPECT(s[0]->run(ip(lo(n-2)),-1,false,255));run(4*SEC);
    EXPECT(!s[0]->ping.success&&!s[0]->ping.waiting);
    EXPECT(echo==1&&last==1&&expired==1);
    cables[n-2-64]->observe={};
    join(n-2);
    EXPECT(s[n-1]->routing().stats.received[2]>=3);
    EXPECT(s[n-1]->routing().stats.sent[3]>=2);
    EXPECT(s[0]->routing().routes.size()==n-1);
    ping(n-1,19,64);ping(0,63);
    join(n-1);
    for(int i=0;i<n;++i){
        auto& o=s[i]->routing();
        EXPECT(o.full()==2&&o.database.size()==2*n+4&&o.routes.size()==n);
        EXPECT(!o.stats.bad&&!o.stats.badChecksum&&!o.stats.badMtu&&!o.stats.badId);
        auto dst=ip(lo((i+n/2)%n));
        std::set<int> paths;
        for(auto& rt:o.routes)if(rt.network==dst&&rt.metric==n/2)paths.insert(rt.port);
        EXPECT(paths.size()==2);
        for(auto& [key,neighbor]:o.neighbors)EXPECT(neighbor.wanted.empty()&&neighbor.pending.empty());
    }
    ping(0,n/2);ping(0,n-1,1);
    join(n-2,false);
    EXPECT(s[n-1]->routing().routes.size()==n-1);
    ping(n-1,63,64);ping(20,n-2);
}
// More than 301 neighbors require over 1280 bytes for a single Hello.
// A second router must learn the last ID as well as the first.
static void jumboHello(){
    Lab l;
    auto c=circuit(0,1,false);c.dead=40;
    v6::Config cfg;cfg.mode=v6::Local;cfg.mtu=1280;
    l.attach(l.r[0].ports[0].get(),l.r[1].ports[0].get());
    l.port(0,0,c,cfg);l.port(1,0,c,cfg);
    EXPECT(l.proc(1).start(1,4096));
    l.run(4*SEC);EXPECT(l.proc(1).neighbors.at({0,1}).state==O::TwoWay);
    auto& p=l.proc(0);
    B b(20);wr32(b.data(),1);b[7]=o::options;wr16(b.data()+8,1);wr16(b.data()+10,40);
    for(int id=4;id<324;++id){
        auto src=ip("fe80::a:"+std::to_string(id));
        v6::Header h{src,o::allSpf,89,1};
        auto w=o::packet(h,1,id,0,0,b);
        l.r[0].receive6(0,w.data(),w.size(),Mac{});
    }
    EXPECT(p.neighbors.size()==321);
    auto old=p.stats.sent[1];
    size_t pieces=0;
    l.cables[0]->observe=[&](const FrameSight& s){
        auto& frame=*s.frame;
        if(rd16(frame.data()+12)==ETH_IPV6&&frame.data()[20]==v6::Fragment){
            ++pieces;EXPECT(frame.size()<=1294);
        }
    };
    l.run(20*MS);
    EXPECT(p.stats.sent[1]==old+1);
    EXPECT(pieces==2&&l.ip6[0]->fragmented==1&&l.ip6[1]->reassembled==1);
    EXPECT(l.proc(1).neighbors.at({0,1}).state==O::TwoWay);
    EXPECT(!l.proc(1).stats.bad&&!l.proc(1).stats.badChecksum);
    l.run(3*SEC);
    EXPECT(l.ip6[1]->reassembled==4&&l.proc(1).neighbors.at({0,1}).state==O::TwoWay);
}
#include "External6.inc"
#include "Ospf6Stub.inc"
int main(){
    stubBackbone();stubRedundancy();stubFloodScope();stubRoleChanges();
    extensionCodec();externalBackbone();externalChoices();externalForwarding();
    externalUnnumberedLan();externalIntraBeforeSummary();externalRouterFragments();
    codec();minArrival();sequenceRollover(false);sequenceRollover(true);
    jumboHello();ring();triangle();unnumbered();parallel();backbone();lan();faults();
    std::cout<<checks<<" OSPFv3 checks, "<<failures<<" failures\n";return failures?1:0;
}
