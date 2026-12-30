#include "Cli.h"
#include "SwitchL2.h"
#include "OspfWire.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(failures<50)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static Ipv4 ip(const std::string& str){return Ipv4::parse(str).value();}
using Pair=Router::NeighborKey;
using State=Router::OspfState;
using Key=Router::LsaKey;
struct Lab {
    Engine e;
    int macId=1,number=0;
    std::vector<std::unique_ptr<Link>> cables;
    void assign(Node& n){for(auto& p:n.ports)p->mac=Mac{{2,1,1,0,uint8_t(macId>>8),uint8_t(macId++)}};}
    void pc(Host& h,std::string a,std::string gw){h.eng=&e;h.ip=ip(a);h.gateway=ip(gw);assign(h);}
    void router(Router& r,std::initializer_list<std::string> addrs){
        r.eng=&e;int i=0;
        for(auto& text:addrs){
            r.addIface("Gi0/"+std::to_string(i),1000000000);
            r.setIp(i,ip(text),24);
            auto& in=r.ifaces[i++];
            in.helloInterval=1;in.deadInterval=4;in.retransmit=1;
        }
        assign(r);
        r.ospfId=++number;r.routerId=Ipv4(0x01010101u*number);
        r.ospfNetworks.push_back({ip("10.0.0.0"),ip("0.255.255.255"),0});
    }
    void wire(Node& a,int i,Node& b,int j){cables.push_back(connect(a.ports[i].get(),b.ports[j].get()));}
    void cut(int k,bool state){
        auto& link=cables.at(k);link->signal=!state;
        for(int i:{0,1}){
            ++link->epoch[i];
            if(auto r=dynamic_cast<Router*>(link->end[i]->owner))r->refreshRoutingLinks();
        }
    }
    void run(Ns d=2*SEC){EXPECT(e.runUntil(e.now()+d,250000));}
    bool reaches(Host& a,Ipv4 dst){
        auto id=a.nextIdent;a.ping(dst,1);run(500*MS);
        return a.pings.at(id).received==1;
    }
    void start(std::initializer_list<Router*> rs){for(auto r:rs)r->refreshRoutingLinks();}
    void quiet(Router& r){
        for(const auto& [key,nb]:r.neighbors){
            EXPECT(nb.requests.empty()&&nb.pending.empty());
            EXPECT(nb.full()||nb.state==State::TwoWay);
        }
    }
};
static bool full(const Router& a,const Router& b,int port=0){
    auto it=a.neighbors.find({port,b.rid()});return it!=a.neighbors.end()&&it->second.full();
}
static int countType(const Router& r,int type,unsigned area=0){
    int n=0;for(auto& [key,item]:r.database)if(std::get<1>(key)==type&&std::get<0>(key)==area)++n;
    return n;
}
struct Unreliable:Router {
    int drop[6]{},lost[6]{};
    bool muted=false;
    void onFrame(Port& p,const Frame& f) override{
        if(f.size()>=58&&rd16(f.data()+12)==ETH_IPV4&&f.data()[23]==89){
            unsigned type=f.data()[35];
            if(type<6&&(drop[type]||muted)){if(drop[type])--drop[type];++lost[type];return;}
        }
        Router::onFrame(p,f);
    }
};
static void helloDeadlines(){
    Lab l;Unreliable a;Router b;Host spare;
    l.router(a,{"10.1.0.1","10.2.0.1"});
    l.router(b,{"10.1.0.2"});
    l.pc(spare,"10.2.0.2","10.2.0.1");
    l.wire(a,0,b,0);l.wire(a,1,spare,0);
    a.passiveOspf.insert(1);
    l.start({&a,&b});l.run(500*MS);
    EXPECT(full(a,b)&&full(b,a));
    const auto due=a.ospfPorts.at(0).nextHello;
    // An immediate reply during adjacency formation is not a new periodic timer.
    EXPECT(due==SEC+MS);
    const auto sent=a.ospfStats.sent[1];
    l.cut(1,true);l.run(400*MS);
    EXPECT(a.ospfStats.sent[1]==sent&&a.ospfPorts.at(0).nextHello==due);
    EXPECT(l.e.runUntil(SEC+MS-1));EXPECT(a.ospfStats.sent[1]==sent);
    EXPECT(l.e.runUntil(SEC+MS));EXPECT(a.ospfStats.sent[1]==sent+1);
    EXPECT(a.ospfPorts.at(0).nextHello==2*SEC+MS);
    l.run(100*MS);a.muted=true;
    auto expiry=a.neighbors.at({0,b.rid()}).seen+4*SEC;
    l.cut(1,false);
    EXPECT(l.e.runUntil(expiry-1));EXPECT(full(a,b));
    EXPECT(l.e.runUntil(expiry));EXPECT(!full(a,b));
    a.muted=false;l.run(2*SEC);
    EXPECT(full(a,b)&&full(b,a));
}
static void direct(){
    Lab l;Host a,b;Router first,last;
    l.pc(a,"10.2.0.11","10.2.0.1");l.pc(b,"10.3.0.11","10.3.0.1");
    l.router(first,{"10.1.0.1","10.2.0.1"});l.router(last,{"10.1.0.2","10.3.0.1"});
    first.passiveOspf.insert(1);last.passiveOspf.insert(1);
    l.wire(first,0,last,0);l.wire(first,1,a,0);l.wire(last,1,b,0);
    int packets[6]{};
    for(auto& wire:l.cables)wire->observe=[&](const FrameSight& s){
        const auto& frame=*s.frame;
        if(rd16(frame.data()+12)!=ETH_IPV4||frame.data()[23]!=89)return;
        EXPECT(s.link==l.cables[0].get());
        auto ipv4=frame.data()+14,raw=ipv4+20;
        EXPECT(ipv4[1]==0xc0&&ipv4[8]==1&&ipChecksum(ipv4,20)==0);
        auto n=rd16(raw+2);
        EXPECT(raw[0]==2&&n+20==rd16(ipv4+2)&&raw[1]>0&&raw[1]<=5);
        EXPECT(rd32(raw+8)==0&&rd16(raw+14)==0&&ipChecksum(raw,n)==0);
        auto sender=dynamic_cast<Router*>(s.link->end[s.dir]->owner);
        EXPECT(sender&&rd32(raw+4)==sender->rid());
        auto type=raw[1];if(type>5)return;
        ++packets[type];
        if(type==1){
            EXPECT(rd32(ipv4+16)==0xe0000005u&&rd32(raw+24)==0xffffff00u);
            EXPECT(n>=44&&rd16(raw+28)==1&&rd32(raw+32)==4&&rd32(raw+36)==0&&rd32(raw+40)==0);
        }
        if(type==2)EXPECT(n>=32&&(n-32)%20==0&&rd16(raw+24)==1500);
        if(type==3)EXPECT(n>=36&&(n-24)%12==0);
        if(type==4){
            EXPECT(rd32(raw+24)==1&&rd16(raw+46)+28==n&&raw[31]==1);
            int x=0,y=0;
            for(int i=30;i<n;++i){x=(x+raw[i])%255;y=(y+x)%255;}
            EXPECT(x==0&&y==0);
        }
        if(type==5)EXPECT(n>=44&&(n-24)%20==0);
    };
    l.start({&first,&last});l.run(500*MS);
    // DD exchange can already finish before the new Router-LSA is due.
    EXPECT(full(first,last)&&full(last,first));
    Route early;EXPECT(!first.lookup(b.ip,early));
    l.run(5500*MS);
    for(int t=1;t<=5;++t)EXPECT(packets[t]>=2);
    EXPECT(full(first,last)&&full(last,first));
    EXPECT(first.ospfPorts.at(0).point&&first.election(0).first.v==0);
    EXPECT(first.database.size()==2&&last.database.size()==2);
    l.quiet(first);l.quiet(last);
    Route rt;EXPECT(first.lookup(b.ip,rt)&&rt.origin=='O'&&rt.metric==2&&rt.distance==110&&rt.nextHop==ip("10.1.0.2"));
    EXPECT(l.reaches(a,b.ip)&&l.reaches(b,a.ip));
    for(auto& wire:l.cables)wire->observe={};
    auto seq=first.ospfStats.originated;auto spf=first.ospfStats.spf;
    l.run(60*SEC);EXPECT(seq==first.ospfStats.originated&&spf==first.ospfStats.spf);
    l.run(1760*SEC);EXPECT(seq!=first.ospfStats.originated&&full(first,last));
    for(auto& [key,v]:last.database)EXPECT(last.ospfAge(v)<100);
    l.cut(2,true);l.run(400*MS);
    EXPECT(!first.lookup(b.ip,rt)&&full(first,last));
    l.cut(2,false);l.run(250*MS);
    // The local interface is already back, but its Router-LSA cannot
    // be reissued before MinLSInterval. Keep the existing adjacency.
    EXPECT(!first.lookup(b.ip,rt)&&full(first,last));
    l.run(4*SEC);EXPECT(!first.lookup(b.ip,rt));
    l.run(500*MS);EXPECT(first.lookup(b.ip,rt));
    EXPECT(l.reaches(a,b.ip));
    l.cut(0,true);l.run(80*MS);EXPECT(first.neighbors.empty()&&!first.lookup(b.ip,rt));
    l.cut(0,false);l.run(2*SEC);EXPECT(full(first,last)&&full(last,first));
    l.run(4*SEC);EXPECT(full(first,last)&&full(last,first)&&l.reaches(a,b.ip));
}
// An instance received too soon must not satisfy a pending LS Request.
static void minArrival(){
    Lab l;Router a,b;
    l.router(a,{"10.1.0.1"});l.router(b,{"10.1.0.2"});
    l.wire(a,0,b,0);l.start({&a,&b});l.run(8*SEC);
    Pair peer{0,b.rid()};Key key{0,1,b.rid(),b.rid()};
    auto& neighbor=a.neighbors.at(peer);
    auto& current=a.database.at(key);
    auto next=current.raw;
    wr32(next.data()+12,rd32(next.data()+12)+1);ospf_wire::checksum(next);
    neighbor.requests[key]={next.begin(),next.begin()+20};
    std::vector<uint8_t> body{0,0,0,1};body.insert(body.end(),next.begin(),next.end());
    current.seen=l.e.now()-999*MS;
    a.ospfReceiveUpdate(peer,body.data(),body.size());
    EXPECT(current.raw!=next&&neighbor.requests.count(key)==1);
    current.seen=l.e.now()-SEC;
    a.ospfReceiveUpdate(peer,body.data(),body.size());
    EXPECT(current.raw==next&&neighbor.requests.empty());
}
static uint32_t sequence(const Router& r,const Key& k){
    auto it=r.database.find(k);
    EXPECT(it!=r.database.end());
    if(it==r.database.end())return 0x80000000u;
    const auto& raw=it->second.raw;
    EXPECT(ospf_wire::validChecksum(raw.data(),raw.size()));
    return rd32(raw.data()+12);
}
static void advertisementSequences(){
    // Same broadcast link and silent interval as the FRR two-router fixture.
    Lab l;Router a,b;
    l.router(a,{"10.17.0.1"});l.router(b,{"10.17.0.2"});
    a.ifaces[0].ospfMode=b.ifaces[0].ospfMode=1;
    l.wire(a,0,b,0);l.start({&a,&b});l.run(11*SEC);
    Key network{0,2,b.rid(),b.ifaces[0].ip.v},router{0,1,b.rid(),b.rid()};
    EXPECT(full(a,b)&&full(b,a));
    EXPECT(sequence(a,network)==0x80000001u);
    EXPECT(sequence(a,router)==0x80000002u);
    l.cables[0]->profile.berExponent=1;l.run(7*SEC);
    EXPECT(!full(a,b)&&!full(b,a)&&!b.database.count(network));
    l.cables[0]->profile.berExponent=0;l.run(13*SEC);
    EXPECT(full(a,b)&&full(b,a));
    EXPECT(sequence(a,network)==0x80000002u);
    EXPECT(sequence(a,network)==sequence(b,network));
    // A copy from before a router-ID change is still ours by interface IP.
    auto old=b.database.at(network).raw;
    auto former=ip("10.255.0.2").v;
    wr32(old.data()+8,former);wr32(old.data()+24,former);ospf_wire::checksum(old);
    std::vector<uint8_t> update{0,0,0,1};update.insert(update.end(),old.begin(),old.end());
    Pair neighbor{0,a.rid()};Key prior{0,2,former,b.ifaces[0].ip.v};
    b.ospfReceiveUpdate(neighbor,update.data(),update.size());
    EXPECT(!b.database.count(prior)&&b.neighbors.at(neighbor).pending.count(prior));
    l.run(2*SEC);
    l.quiet(a);l.quiet(b);
}
static void sequenceScope(){
    Lab l;Router abr;Host a,b;
    l.router(abr,{"10.1.0.1","10.2.0.1"});
    abr.ospfNetworks.push_back({ip("10.2.0.0"),ip("0.0.0.255"),1});
    abr.passiveOspf={0,1};abr.ospfDefault=2;
    l.pc(a,"10.1.0.2","10.1.0.1");l.pc(b,"10.2.0.2","10.2.0.1");
    l.wire(abr,0,a,0);l.wire(abr,1,b,0);l.start({&abr});l.run(6*SEC);
    Key left{0,1,abr.rid(),abr.rid()},right{1,1,abr.rid(),abr.rid()};
    Key ext0{0,5,abr.rid(),0},ext1{1,5,abr.rid(),0};
    EXPECT(sequence(abr,left)==0x80000001u&&sequence(abr,right)==0x80000001u);
    EXPECT(sequence(abr,ext0)==0x80000001u&&sequence(abr,ext1)==0x80000001u);
    abr.ifaces[0].cost=7;abr.ospfMetric=22;abr.refreshRoutingLinks();l.run(6*SEC);
    EXPECT(sequence(abr,left)==0x80000002u&&sequence(abr,right)==0x80000001u);
    EXPECT(sequence(abr,ext0)==0x80000002u&&sequence(abr,ext1)==0x80000002u);
    // The external LSA remains AS-wide if the first area disappears.
    abr.ospfMetric=23;l.cut(0,true);l.run(6*SEC);
    EXPECT(!abr.database.count(ext0)&&sequence(abr,ext1)==0x80000003u);
}
static void sequenceRollover(){
    Lab l;Unreliable a;Router b;
    l.router(a,{"10.1.0.1"});l.router(b,{"10.1.0.2"});
    l.wire(a,0,b,0);l.start({&a,&b});l.run(11*SEC);
    Pair peer{0,b.rid()};Key own{0,1,a.rid(),a.rid()};
    // A neighbor can still have a newer copy after a restart. Its old
    // metric must never replace our configuration, even during rollover.
    auto body=a.database.at(own).raw;
    auto retained=[&](uint32_t seq){
        auto copy=body;copy.back()^=1;
        wr32(copy.data()+12,seq);ospf_wire::checksum(copy);
        std::vector<uint8_t> update{0,0,0,1};
        update.insert(update.end(),copy.begin(),copy.end());
        a.ospfReceiveUpdate(peer,update.data(),update.size());
        return copy;
    };
    retained(0xfffffffeu);l.run(2*SEC);
    EXPECT(sequence(a,own)==0xffffffffu);
    a.ospfOriginate(0,1,a.rid(),body,true);
    EXPECT(sequence(a,own)==0u); // zero is valid in the signed interval
    l.run(2*SEC);a.ospfOriginate(0,1,a.rid(),body,true);l.run(2*SEC);
    EXPECT(sequence(b,own)==1u);
    a.drop[5]=1;
    auto flushed=retained(0x7fffffffu);
    wr16(flushed.data(),ospf_wire::maxAge);
    EXPECT(a.neighbors.at(peer).pending.at(own).raw==flushed);
    l.run(300*MS);
    EXPECT(a.lost[5]==1&&!a.database.count(own)&&!b.database.count(own));
    // An older copy arriving during retransmission must not replace the
    // unacknowledged MaxSequenceNumber flush in the neighbor's queue.
    retained(0x7ffffffeu);
    EXPECT(a.neighbors.at(peer).pending.at(own).raw==flushed);
    l.run(3*SEC);
    EXPECT(sequence(a,own)==0x80000001u&&sequence(b,own)==0x80000001u);
    EXPECT(a.database.count(own)&&a.database.at(own).raw.back()==body.back());
    EXPECT(full(a,b)&&full(b,a));
    l.quiet(a);l.quiet(b);
}
static void lost(){
    for(int kind:{2,3,4,5}){
        Lab l;Unreliable a,b;Host x,y;
        l.router(a,{"10.80.0.1","10.81.0.1"});l.router(b,{"10.80.0.2","10.82.0.1"});
        l.pc(x,"10.81.0.2","10.81.0.1");l.pc(y,"10.82.0.2","10.82.0.1");
        l.wire(a,0,b,0);l.wire(a,1,x,0);l.wire(b,1,y,0);
        a.drop[kind]=b.drop[kind]=1;
        l.start({&a,&b});l.run(100*MS);
        EXPECT(a.lost[kind]&&b.lost[kind]);
        if(kind==5){
            // Replies to a request aren't queued for acknowledgement (RFC 2328 §10.7).
            // Lose a separate ack for an unsolicited, flooded Router LSA.
            a.drop[5]=b.drop[5]=1;
            a.ifaces[1].cost=7;b.ifaces[1].cost=9;
            a.ospfRebuild();b.ospfRebuild();
        }
        if(kind<5){Route r;EXPECT(!a.lookup(y.ip,r)&&!b.lookup(x.ip,r));}
        l.run(10*SEC);
        EXPECT(full(a,b)&&full(b,a));l.quiet(a);l.quiet(b);
        EXPECT(a.ospfStats.retries+b.ospfStats.retries>0);
        EXPECT(l.reaches(x,y.ip)&&l.reaches(y,x.ip));
        a.muted=true;l.run(7*SEC);
        EXPECT(a.neighbors.empty()&&!full(b,a));
        a.muted=false;l.run(7*SEC);EXPECT(full(a,b)&&full(b,a));
        EXPECT(l.reaches(x,y.ip));l.quiet(a);l.quiet(b);
    }
}
static void shared(){
    Lab l;SwitchL2 sw;sw.eng=&l.e;sw.stpEnabled=false;
    Router r[5];Host h[5];
    for(int i=0;i<5;++i){
        std::string net="10."+std::to_string(10+i)+".0.";
        l.router(r[i],{"10.1.0."+std::to_string(1+i),net+"1"});
        r[i].ifaces[0].priority=std::array<int,5>{30,20,1,0,100}[i];
        r[i].passiveOspf.insert(1);
        l.pc(h[i],net+"5",net+"1");
        sw.addSwitchPort("Fa0/"+std::to_string(1+i));
        l.wire(r[i],0,sw,i);l.wire(r[i],1,h[i],0);
    }
    l.assign(sw);l.cut(8,true);
    int toDr=0,fromDr=0;
    for(auto& cable:l.cables)cable->observe=[&](const FrameSight& s){
        const auto& f=*s.frame;
        if(!s.dir&&f.size()>=58&&f.data()[23]==89&&f.data()[35]==4){
            if(rd32(f.data()+30)==0xe0000006u)++toDr;
            if(rd32(f.data()+30)==0xe0000005u)++fromDr;
        }
    };
    l.start({r,r+1,r+2,r+3});l.run(3*SEC);
    for(int i=0;i<4;i++)EXPECT(r[i].ospfPorts.at(0).waiting==(i!=3));
    l.run(5*SEC);
    for(int i=0;i<4;i++){
        EXPECT(r[i].neighbors.size()==3);
        EXPECT(r[i].election(0)==std::make_pair(ip("10.1.0.1"),ip("10.1.0.2")));
        EXPECT(countType(r[i],2)==1&&countType(r[i],1)==4);
        for(int j=0;j<4;j++)if(i!=j)EXPECT(full(r[i],r[j])==(i<2||j<2));
        l.quiet(r[i]);
    }
    EXPECT(toDr&&fromDr);
    EXPECT(l.reaches(h[2],h[3].ip));
    Route out;EXPECT(r[2].lookup(h[3].ip,out)&&out.nextHop==ip("10.1.0.4")&&out.metric==2);
    l.cut(8,false);l.run(7*SEC);
    for(auto& a:r){
        EXPECT(a.election(0)==std::make_pair(ip("10.1.0.1"),ip("10.1.0.2")));
        EXPECT(countType(a,2)==1&&countType(a,1)==5);
        l.quiet(a);
    }
    l.cut(0,true);l.run(2*SEC);EXPECT(r[1].election(0).first==ip("10.1.0.1"));
    l.run(6*SEC);
    for(int i=1;i<5;i++){
        EXPECT(r[i].election(0)==std::make_pair(ip("10.1.0.2"),ip("10.1.0.5")));
        EXPECT(!r[i].lookup(h[0].ip,out));
        l.quiet(r[i]);
    }
    EXPECT(l.reaches(h[2],h[3].ip)&&l.reaches(h[4],h[1].ip));
    l.cut(0,false);l.run(8*SEC);
    EXPECT(l.reaches(h[2],h[0].ip)&&countType(r[2],2)==1);
    for(auto& a:r)l.quiet(a);
}
static void areas(){
    Lab l;Router edge,abr,leaf;Host outside,host;
    l.router(edge,{"10.1.0.1","172.16.0.1"});
    l.router(abr,{"10.1.0.2","10.2.0.1"});
    l.router(leaf,{"10.2.0.2","10.3.0.1"});
    abr.ospfNetworks={{ip("10.2.0.0"),ip("0.0.0.255"),1},{ip("10.1.0.0"),ip("0.0.0.255"),0}};
    leaf.ospfNetworks.front().area=1;
    edge.ospfConnected=true;edge.ospfStatic=true;edge.ospfDefault=1;
    edge.addStaticRoute(ip("172.20.0.0"),16,ip("172.16.0.2"));
    l.pc(outside,"172.16.0.2","172.16.0.1");l.pc(host,"10.3.0.2","10.3.0.1");
    l.wire(edge,0,abr,0);l.wire(abr,1,leaf,0);l.wire(leaf,1,host,0);l.wire(edge,1,outside,0);
    l.start({&edge,&abr,&leaf});l.run(7*SEC);
    for(auto a:{&edge,&abr,&leaf})l.quiet(*a);
    Route out;
    EXPECT(countType(leaf,5,1)==2&&countType(leaf,4,1)==1&&countType(edge,5)==2);
    EXPECT(leaf.lookup(outside.ip,out)&&out.metric==20&&leaf.ospfRouteName(out)=="O E2");
    EXPECT(leaf.lookup(ip("172.20.9.9"),out)&&out.metric==20);
    EXPECT(!leaf.lookup(ip("203.0.113.1"),out));
    EXPECT(edge.lookup(host.ip,out)&&out.metric==3&&edge.ospfRouteName(out)=="O IA");
    EXPECT(l.reaches(host,outside.ip)&&l.reaches(outside,host.ip));
    edge.ospfMetric=30;edge.ospfMetricType=1;edge.addStaticRoute({},0,outside.ip);
    edge.updateIgp('O');l.run(5*SEC);
    EXPECT(leaf.lookup(outside.ip,out)&&out.metric==32&&leaf.ospfRouteName(out)=="O E1");
    EXPECT(leaf.lookup(ip("203.0.113.1"),out)&&out.metric==32&&out.prefixLen()==0);
    edge.staticRoutes.clear();edge.updateIgp('O');l.run(5*SEC);
    EXPECT(countType(leaf,5,1)==1&&!leaf.lookup(ip("203.0.113.1"),out));
    abr.stubAreas.insert(1);leaf.stubAreas.insert(1);abr.updateIgp('O');leaf.updateIgp('O');l.run(7*SEC);
    EXPECT(countType(leaf,5,1)==0&&countType(leaf,4,1)==0&&countType(abr,5)==1);
    EXPECT(leaf.lookup(outside.ip,out)&&out.metric==2&&out.prefixLen()==0&&leaf.ospfRouteName(out)=="O IA");
    EXPECT(l.reaches(host,outside.ip));
    abr.stubAreas.clear();leaf.stubAreas.clear();abr.updateIgp('O');leaf.updateIgp('O');l.run(5*SEC);
    EXPECT(countType(leaf,5,1)==1&&countType(leaf,4,1)==1&&l.reaches(host,outside.ip));
    l.cut(0,true);l.run(1*SEC);
    EXPECT(!leaf.lookup(outside.ip,out)&&countType(leaf,4,1)==0);
    l.cut(0,false);l.run(6*SEC);
    EXPECT(l.reaches(host,outside.ip)&&countType(leaf,4,1)==1);
    edge.ospfConnected=false;edge.updateIgp('O');l.run(4*SEC);
    EXPECT(!leaf.lookup(outside.ip,out)&&countType(leaf,5,1)==0);
}
static void equalCost(){
    Lab l;Router a,b,c,d;Host x,y;
    l.router(a,{"10.1.0.1","10.2.0.1","10.10.0.1"});
    l.router(b,{"10.1.0.2","10.3.0.1"});
    l.router(c,{"10.2.0.2","10.4.0.1"});
    l.router(d,{"10.3.0.2","10.4.0.2","10.20.0.1"});
    l.pc(x,"10.10.0.8","10.10.0.1");l.pc(y,"10.20.0.8","10.20.0.1");
    l.wire(a,0,b,0);l.wire(a,1,c,0);l.wire(b,1,d,0);l.wire(c,1,d,1);
    l.wire(a,2,x,0);l.wire(d,2,y,0);
    l.start({&a,&b,&c,&d});l.run(11*SEC);
    for(auto r:{&a,&b,&c,&d})l.quiet(*r);
    auto distribution=[&](){
        std::set<Ipv4> hops;
        for(int i=1;i<128;++i){
            Ipv4 src(x.ip.v+i);Route rt,next;
            EXPECT(a.lookup(y.ip,rt,true,src)&&a.lookup(y.ip,next,true,src)&&rt.nextHop==next.nextHop);
            hops.insert(rt.nextHop);
        }
        return hops;
    };
    EXPECT(distribution()==std::set<Ipv4>({ip("10.1.0.2"),ip("10.2.0.2")}));
    EXPECT(l.reaches(x,y.ip));
    auto serial=a.ddSerial;
    a.ospfPaths=1;a.updateIgp('O');l.run(150*MS);
    EXPECT(distribution().size()==1&&a.ddSerial==serial);
    a.ospfPaths=4;a.ifaces[0].cost=10;a.updateIgp('O');l.run(100*MS);
    EXPECT(distribution()==std::set<Ipv4>({ip("10.2.0.2")})&&a.ddSerial==serial);
    l.cut(3,true);l.run(200*MS);
    Route out;EXPECT(a.lookup(y.ip,out)&&out.metric==12&&out.nextHop==ip("10.1.0.2"));
    EXPECT(l.reaches(x,y.ip));
    l.cut(3,false);l.run(6*SEC);
    EXPECT(a.lookup(y.ip,out)&&out.metric==3&&out.nextHop==ip("10.2.0.2"));
    EXPECT(l.reaches(y,x.ip));
}
static void changingConfig(){
    Lab l;Router a,b;Host x;
    l.router(a,{"10.1.1.1","172.16.0.1"});l.router(b,{"10.1.1.2"});
    l.pc(x,"172.16.0.2","172.16.0.1");
    l.wire(a,0,b,0);l.wire(a,1,x,0);
    b.ospfNetworks.push_back({ip("10.1.1.0"),ip("0.0.0.255"),27});
    l.start({&a,&b});l.run(7*SEC);
    EXPECT(b.areaFor(0,b.ospfNetworks)==27&&a.neighbors.empty()&&b.neighbors.empty());
    b.ospfNetworks.pop_back();b.ifaces[0].deadInterval=8;b.updateIgp('O');l.run(5*SEC);
    EXPECT(a.neighbors.empty()&&b.neighbors.empty());
    b.ifaces[0].deadInterval=4;b.updateIgp('O');l.run(3*SEC);EXPECT(full(a,b)&&full(b,a));
    a.passiveOspf.insert(0);a.updateIgp('O');l.run(6*SEC);EXPECT(a.neighbors.empty()&&b.neighbors.empty());
    a.passiveOspf.clear();a.routerId=b.routerId;a.updateIgp('O');l.run(6*SEC);EXPECT(a.neighbors.empty()&&b.neighbors.empty());
    a.routerId=ip("10.10.10.10");a.updateIgp('O');l.run(3*SEC);EXPECT(full(a,b)&&full(b,a));
    b.ospfReset();b.refreshRoutingLinks();l.run(7*SEC);EXPECT(full(a,b)&&full(b,a));l.quiet(a);l.quiet(b);
    a.ospfStatic=true;a.ospfDefault=1;a.updateIgp('O');l.run();
    Route out;EXPECT(!b.lookup(ip("8.8.8.8"),out));
    a.addStaticRoute({},0,x.ip);
    for(int p:{16,20,24,32})a.addStaticRoute(ip("172.22.0.0"),p,x.ip);
    l.run();
    EXPECT(countType(b,5)==5);
    EXPECT(b.lookup(ip("8.8.8.8"),out)&&out.prefixLen()==0);
    EXPECT(b.lookup(ip("172.22.0.0"),out)&&out.prefixLen()==32);
    EXPECT(b.lookup(ip("172.22.0.1"),out)&&out.prefixLen()==24);
    EXPECT(b.lookup(ip("172.22.5.1"),out)&&out.prefixLen()==20);
    EXPECT(b.lookup(ip("172.22.20.1"),out)&&out.prefixLen()==16);
    auto seq=a.ospfStats.originated;l.run(10*SEC);EXPECT(a.ospfStats.originated==seq);
    a.staticRoutes.clear();l.run();EXPECT(!b.lookup(ip("8.8.8.8"),out)&&countType(b,5)==0);
    a.ospfDefault=2;a.updateIgp('O');l.run(6*SEC);
    EXPECT(b.lookup(ip("8.8.8.8"),out)&&out.prefixLen()==0&&countType(b,5)==1);
    a.clearOspfConfig();a.updateIgp('O');l.run(6*SEC);
    EXPECT(a.neighbors.empty()&&a.database.empty()&&a.ospfDefault==0&&a.ospfPaths==4);
    EXPECT(!b.lookup(ip("8.8.8.8"),out)&&b.neighbors.empty());
    l.run(3605*SEC);EXPECT(countType(b,5)==0&&countType(b,1)==1);
}
static void largeDatabase(){
    Lab l;Router a,b,c;Host x;
    l.router(a,{"10.1.1.1","10.2.0.1","172.16.0.1"});l.router(b,{"10.1.1.2"});l.router(c,{"10.2.0.2"});
    a.ospfNetworks.push_back({ip("10.2.0.0"),ip("0.0.0.255"),20});c.ospfNetworks[0].area=20;
    l.pc(x,"172.16.0.2","172.16.0.1");l.wire(a,2,x,0);l.wire(a,0,b,0);l.wire(a,1,c,0);
    a.ospfStatic=true;
    a.ifaces[0].ipMtu=b.ifaces[0].ipMtu=576;
    for(int i=0;i<164;++i)a.addStaticRoute(Ipv4(0xc6120000u+(i<<8)),24,x.ip);
    l.start({&a,&b,&c});l.run(8*SEC);
    EXPECT(full(b,a)&&full(c,a)&&full(a,b)&&full(a,c,1));
    EXPECT(countType(b,5)==164&&countType(c,5,20)==164);
    EXPECT(a.ospfStats.sent[2]>=8&&b.ospfStats.sent[3]>=4);
    for(auto& [key,lsa]:a.database){
        auto [area,type,adv,id]=key;
        if(!area&&type==5)EXPECT(a.database.at({20,5,adv,id}).raw==lsa.raw);
    }
    for(auto r:{&a,&b,&c})l.quiet(*r);
    auto seq=a.ospfStats.originated;l.run(15*SEC);EXPECT(a.ospfStats.originated==seq);
    Route rt;EXPECT(b.lookup(ip("198.18.163.6"),rt)&&rt.prefixLen()==24);
    a.staticRoutes.clear();l.run(5*SEC);
    EXPECT(!b.lookup(ip("198.18.163.6"),rt)&&countType(b,5)==0&&countType(c,5,20)==0);
    for(auto r:{&a,&b,&c})l.quiet(*r);
}
static void aggregate(){
    Lab l;Router abr,edge,leaf;Host host,other;
    l.router(edge,{"10.1.0.1"});l.router(abr,{"10.1.0.2","10.2.0.1"});l.router(leaf,{"10.2.0.2","10.3.0.1","10.3.1.1"});
    l.pc(host,"10.3.0.2","10.3.0.1");l.pc(other,"10.3.1.2","10.3.1.1");
    l.wire(edge,0,abr,0);l.wire(abr,1,leaf,0);l.wire(leaf,1,host,0);l.wire(leaf,2,other,0);
    abr.ospfNetworks.push_back({ip("10.2.0.0"),ip("0.0.0.255"),1});leaf.ospfNetworks.front().area=1;
    leaf.ifaces[2].cost=7;
    Router::OspfRange range{1,{ip("10.3.0.0").v,maskBits(16)}};
    abr.ospfRanges[range]=true;abr.addStaticRoute({},0,ip("10.1.0.1"));
    l.start({&edge,&abr,&leaf});l.run(8*SEC);
    Route out;
    EXPECT(edge.lookup(host.ip,out)&&out.metric==9&&out.prefixLen()==16);
    EXPECT(abr.lookup(other.ip,out)&&out.metric==8&&out.prefixLen()==24);
    EXPECT(abr.lookup(ip("8.8.8.8"),out)&&!abr.lookup(ip("10.3.2.1"),out));
    l.cut(3,true);l.run(6*SEC);
    EXPECT(edge.lookup(host.ip,out)&&out.metric==3&&out.prefixLen()==16);
    abr.ospfRanges[range]=false;abr.updateIgp('O');l.run();
    EXPECT(!edge.lookup(host.ip,out)&&abr.lookup(host.ip,out));
    abr.ospfRanges.clear();abr.updateIgp('O');l.run();
    EXPECT(edge.lookup(host.ip,out)&&out.prefixLen()==24&&abr.ospfDiscard.empty());
}
static void mtuAndBandwidth(){
    Lab l;Router a,b;Host x;
    l.router(a,{"10.1.1.1","10.3.0.1"});l.router(b,{"10.1.1.2"});
    l.pc(x,"10.3.0.2","10.3.0.1");l.wire(a,0,b,0);l.wire(a,1,x,0);
    a.ifaces[0].ipMtu=576;
    l.start({&a,&b});l.run(10*SEC);
    const auto& nb=a.neighbors.at({0,b.rid()});
    EXPECT(!full(a,b)&&!full(b,a)&&nb.peerMtu==1500&&nb.state==State::ExStart);
    EXPECT(a.ospfStats.mtuRejects>1&&b.ospfStats.mtuRejects==0);
    Route out;EXPECT(!b.lookup(x.ip,out));
    Cli cli;setupRouterCli(cli,b);cli.execute("enable");
    EXPECT(cli.execute("show ip ospf neighbor").find("1500 / 576")!=std::string::npos);
    cli.execute("conf t");cli.execute("int Gi0/0");cli.execute("ip mtu 576");cli.execute("end");
    l.run(6*SEC);EXPECT(full(a,b)&&full(b,a));
    EXPECT(b.lookup(x.ip,out)&&out.metric==2);
    l.cables[0]->profile.speedMbps=10;l.run();
    EXPECT(b.lookup(x.ip,out)&&out.metric==11&&full(b,a));
    cli.execute("conf t");cli.execute("router ospf 2");
    EXPECT(cli.execute("auto-cost reference-bandwidth 4294968").find('%')==0);
    cli.execute("auto-cost reference-bandwidth 1000");cli.execute("end");l.run(6*SEC);
    EXPECT(b.ospfCost(0)==100&&b.lookup(x.ip,out)&&out.metric==101);
    cli.execute("conf t");cli.execute("int Gi0/0");cli.execute("ip ospf cost 1");cli.execute("end");l.run(6*SEC);
    EXPECT(b.ospfCost(0)==1&&routerConfig(b).find("ip ospf cost 1\n")!=std::string::npos);
    EXPECT(b.lookup(x.ip,out)&&out.metric==2);
    cli.execute("conf t");cli.execute("int Gi0/0");cli.execute("no ip ospf cost");cli.execute("end");l.run(6*SEC);
    EXPECT(b.ospfCost(0)==100&&b.lookup(x.ip,out)&&out.metric==101);
    b.ifaces[0].bandwidth=128;EXPECT(b.ospfCost(0)==7812);
    b.ifaces[0].bandwidth=1;EXPECT(b.ospfCost(0)==65535);
    cli.execute("conf t");cli.execute("router ospf 2");cli.execute("no auto-cost reference-bandwidth");cli.execute("end");
    EXPECT(b.ospfReference==100);
}
static void largeRouterLsa(){
    Lab l;Router a,b;
    l.router(a,{"10.1.1.1"});l.router(b,{"10.1.1.2"});l.wire(a,0,b,0);
    a.ifaces[0].ipMtu=b.ifaces[0].ipMtu=576;
    std::vector<std::unique_ptr<Host>> machines;
    for(int i=1;i<=128;++i){
        auto h=std::make_unique<Host>();h->eng=&l.e;l.assign(*h);
        auto p=a.addIface("Gi1/"+std::to_string(i));p->mac=Mac{{2,1,1,0,9,uint8_t(i)}};
        a.setIp(i,Ipv4(0x0a020001u+(i<<8)),24);a.passiveOspf.insert(i);
        l.wire(a,i,*h,0);machines.push_back(std::move(h));
    }
    l.start({&a,&b});l.run(6*SEC);
    EXPECT(full(b,a)&&a.fragmentsSent>=3);
    auto& lsa=b.database.at({0,1,a.rid(),a.rid()}).raw;
    EXPECT(lsa.size()>1500&&rd16(lsa.data()+22)==130);
    Route route;
    for(int i=1;i<=128;++i)EXPECT(b.lookup(Ipv4(0x0a020002u+(i<<8)),route)&&route.origin=='O'&&route.metric==2);
    l.quiet(a);l.quiet(b);
}
static void commands(){
    Lab l;Router a,b;l.router(a,{"10.0.0.1","10.2.0.1"});
    l.router(b,{"10.0.0.2","10.3.0.1"});l.wire(a,0,b,0);
    Cli cli;setupRouterCli(cli,a);
    auto config=[&](Cli& c,const std::string& data){
        c.execute("enable");c.execute("conf t");
        std::istringstream input(data);std::string line;
        while(std::getline(input,line)){
            auto result=c.execute(line);
            EXPECT(result.empty()||result[0]!='%');
            if(result.size()&&result.front()=='%')std::cerr<<line<<" => "<<result;
        }
        c.execute("end");
    };
    config(cli,"int Gi0/0\nip ospf network point-to-point\nip ospf priority 45\nip ospf cost 22\nexit\n"
        "int Gi0/1\nip ospf dead-interval 240\nip ospf hello-interval 60\nip ospf retransmit-interval 15\nexit\n"
        "router ospf 2\nauto-cost reference-bandwidth 1000\nnetwork 10.0.0.0 0.255.255.255 area 0\nnetwork 10.2.0.0 0.0.0.255 area 0.0.0.1\n"
        "passive-interface Gi0/1\narea 1 stub\narea 1 range 10.2.0.0 255.255.0.0\n"
        "area 255.255.255.255 range 10.4.0.0 255.255.0.0 not-advertise\nmaximum-paths 8\n"
        "redistribute static subnets\nredistribute connected subnets\ndefault-information originate always\ndefault-metric 14 metric-type 1\n");
    EXPECT(a.ifaces[0].cost==22&&a.ifaces[0].priority==45&&a.ifaces[0].ospfMode==2);
    EXPECT(a.ifaces[1].deadInterval==240&&a.ifaces[1].helloInterval==60&&a.ifaces[1].retransmit==15);
    EXPECT(a.stubAreas.count(1)&&a.ospfRanges.size()==2&&a.ospfPaths==8&&a.ospfDefault==2&&a.ospfMetricType==1);
    auto cfg=routerConfig(a);
    Router copy;l.router(copy,{"0.0.0.0","0.0.0.0"});copy.clearOspfConfig();Cli c;setupRouterCli(c,copy);config(c,cfg);
    EXPECT(routerConfig(copy)==cfg);l.e.cancel(&copy);
    l.start({&a,&b});l.run();
    EXPECT(cli.execute("sh ip ospf").find("ECMP")!=std::string::npos);
    EXPECT(cli.execute("sh ip ospf nei").find("Full/P2P")!=std::string::npos);
    EXPECT(cli.execute("sh ip ospf int").find("Cost 22")!=std::string::npos);
    EXPECT(cli.execute("sh ip ospf database external").find("AS External")!=std::string::npos);
    cli.execute("clear ip ospf process");EXPECT(a.neighbors.empty());l.run(5*SEC);EXPECT(full(a,b));
    cli.execute("conf t");cli.execute("router ospf 2");
    for(auto line:{"area 0 stub","area 4294967296 stub","area 1 range 10.0.0.5 255.255.0.0","maximum-paths 17","default-metric 0","default-metric 20 metric-type 0"})
        EXPECT(cli.execute(line).find('%')==0);
    cli.execute("exit");cli.execute("int Gi0/0");
    for(auto line:{"ip ospf hello-interval 65536","ip ospf dead-interval 1","ip ospf retransmit-interval 0","ip ospf cost 0","ip ospf priority 256"})
        EXPECT(cli.execute(line).find('%')==0);
    EXPECT(routerConfig(a)==cfg);
    cli.execute("no ip ospf network");cli.execute("no ip ospf cost");cli.execute("exit");cli.execute("no router ospf 2");
    EXPECT(!a.ospfId&&!a.ospfStatic&&!a.ospfDefault&&a.stubAreas.empty()&&a.ospfRanges.empty()&&!a.ifaces[0].ospfMode&&a.ifaces[0].cost==1);
}
static void loopbackFailover(){
    Lab l;Router a,b,c;Host pc;
    l.router(a,{"10.12.0.1","10.13.0.1","10.1.0.1"});
    l.router(b,{"10.12.0.2","10.23.0.2"});
    l.router(c,{"10.13.0.3","10.23.0.3"});
    l.pc(pc,"10.1.0.99","10.1.0.1");
    l.wire(a,0,b,0);l.wire(a,1,c,0);l.wire(b,1,c,1);l.wire(a,2,pc,0);
    b.routerId={};
    Cli cli;setupRouterCli(cli,b);
    auto cmd=[&](const std::string& line){EXPECT(cli.execute(line).find('%')!=0);};
    for(auto line:{"enable","configure terminal","interface Loopback 0","ip address 10.0.0.2 255.255.255.255",
                   "no shutdown","exit","int lo0","exit","int Loopback0"})cmd(line);
    if(b.ifaces.size()!=3){EXPECT(false);return;}
    auto dst=ip("10.0.0.2");
    EXPECT(b.online(2)&&!b.wirePort(2)&&b.rid()==dst.v&&b.bgpRid()==dst);
    for(auto line:{"ip address 10.0.0.2 255.255.255.0","mpls ip","standby 1 ip 10.0.0.3","ip helper-address 10.1.1.1","ip nat inside"})
        EXPECT(cli.execute(line).find('%')==0);
    cmd("exit");
    for(auto line:{"int Loopback0.12","int lo65536","int loopback -2"})EXPECT(cli.execute(line).find('%')==0);
    cmd("end");EXPECT(b.ifaces.size()==3);
    EXPECT(routerConfig(b).find("interface Loopback0\n ip address 10.0.0.2 255.255.255.255")!=std::string::npos);
    l.start({&a,&b,&c});l.run(8*SEC);
    EXPECT(b.ospfSilent(2)&&b.ospfCost(2)==0);
    EXPECT(cli.execute("show ip ospf interface").find("LOOPBACK")!=std::string::npos);
    Route best;
    EXPECT(a.lookup(dst,best)&&best.metric==1&&best.prefixLen()==32&&best.nextHop==ip("10.12.0.2"));
    EXPECT(l.reaches(pc,dst));
    auto n=b.nextPingIdent;b.ping(dst,1);l.run(100*MS);
    EXPECT(b.pingJobs.at(n).received==1&&b.ifaces[2].arp.empty()&&b.ports[2]->txFrames==0&&b.ports[2]->txDrops==0);
    l.cut(0,true);l.run(8*SEC);
    EXPECT(b.online(2)&&a.lookup(dst,best)&&best.metric==2&&best.nextHop==ip("10.13.0.3"));
    EXPECT(l.reaches(pc,dst));
    cmd("conf t");cmd("int Lo0");cmd("shutdown");l.run(7*SEC);
    EXPECT(!b.online(2)&&!a.lookup(dst,best)&&!l.reaches(pc,dst));
    cmd("no shutdown");l.run(7*SEC);
    EXPECT(b.online(2)&&l.reaches(pc,dst));
    l.cut(2,true);l.run();
    EXPECT(b.online(2)&&b.ports[2]->txFrames==0&&b.ports[2]->txDrops==0);
}
#include "NssaChecks.inc"
int main(){
    advertisementSequences();sequenceScope();sequenceRollover();
    nssa();loopbackFailover();minArrival();helloDeadlines();
    direct();lost();shared();areas();equalCost();changingConfig();largeDatabase();aggregate();mtuAndBandwidth();largeRouterLsa();commands();
    std::cout<<checks<<" OSPF checks, "<<failures<<" failures\n";return failures?1:0;
}
