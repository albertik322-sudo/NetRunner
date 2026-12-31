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
    void pc(Host& h,std::string a,std::string gw){
        h.eng=&e;h.ip=ip(a);h.gateway=ip(gw);assign(h);
    }
    void router(Router& r,std::initializer_list<std::string> addrs){
        r.eng=&e;int i=0;
        for(auto& text:addrs){
            r.addIface("Gi0/"+std::to_string(i),1000000000);
            r.setIp(i++,ip(text),24);
        }
        assign(r);
        r.eigrpAs=120;r.eigrpNetworks.push_back({ip("10.0.0.0"),ip("0.255.255.255"),0});
    }
    void wire(Node& a,int i,Node& b,int j){cables.push_back(connect(a.ports[i].get(),b.ports[j].get()));}
    void cut(int k,bool state){
        auto& link=cables.at(k);link->signal=!state;
        for(int i:{0,1}){
            ++link->epoch[i];
            if(auto r=dynamic_cast<Router*>(link->end[i]->owner))r->refreshRoutingLinks();
        }
    }
    void run(Ns d=2*SEC){EXPECT(e.runUntil(e.now()+d,120000));}
    bool reaches(Host& a,Ipv4 dst){
        auto id=a.nextIdent;a.ping(dst,1);run(500*MS);
        return a.pings.at(id).received==1;
    }
};
static void encoding(){
    using namespace net::eigrp;
    EXPECT(cost(56,2200).value()==46'277'376); // Cisco worked example, integer division
    EXPECT(cost(10'000,100).value()==281'600);
    Packet p;p.parameters=true;p.asn=500;
    auto helloData=p.encode();EXPECT(helloData.size()==32&&helloData[0]==2&&helloData[1]==5);
    EXPECT(rd16(helloData.data()+18)==500&&rd16(helloData.data()+20)==1&&rd16(helloData.data()+22)==12);
    auto read=Packet::parse(helloData.data(),helloData.size());
    EXPECT(read&&read->parameters&&read->hold==15&&read->standardWeights());
    p.opcode=update;p.flags=end;p.sequence=3;p.parameters=false;
    for(int bits=0;bits<=32;++bits){
        auto mask=maskBits(bits);p.routes.push_back({{ip("10.91.23.210").v&mask,mask},cost(100000,10)});
    }
    p.routes.push_back({{ip("10.1.1.0").v,maskBits(24)},{}});
    auto data=p.encode();
    EXPECT(ipChecksum(data.data(),data.size())==0);
    read=Packet::parse(data.data(),data.size());
    EXPECT(read&&read->routes.size()==34&&read->flags==end&&read->sequence==3);
    for(size_t k=0;k<p.routes.size();++k)EXPECT(p.routes[k].prefix==read->routes[k].prefix&&p.routes[k].metric==read->routes[k].metric);
    EXPECT(read->routes[0].metric.value()==28160&&read->routes.back().metric.value()==infinity);
    for(size_t n=0;n<data.size();++n)EXPECT(!Packet::parse(data.data(),n));
    for(auto offset:{0,1,2,8,16,19,44,55,80}){
        auto bad=data;bad[offset]^=0x40;EXPECT(!Packet::parse(bad.data(),bad.size()));
    }
    data[44]=33;wr16(data.data()+2,0);wr16(data.data()+2,ipChecksum(data.data(),data.size()));
    EXPECT(!Packet::parse(data.data(),data.size()));
}
static void chain(){
    Lab l;Host a,b;Router left,mid,right;
    l.pc(a,"10.0.0.10","10.0.0.1");l.pc(b,"10.0.3.10","10.0.3.1");
    l.router(left,{"10.0.0.1","10.0.1.1"});l.router(mid,{"10.0.1.2","10.0.2.1"});l.router(right,{"10.0.2.2","10.0.3.1"});
    l.wire(a,0,left,0);l.wire(left,1,mid,0);l.wire(mid,1,right,0);l.wire(right,1,b,0);
    left.passiveEigrp.insert(0);right.passiveEigrp.insert(1);
    int packets=0,acks=0;
    for(auto& wire:l.cables)wire->observe=[&](const FrameSight& s){
        auto& frame=*s.frame;
        if(rd16(frame.data()+12)!=ETH_IPV4||frame.data()[23]!=88)return;
        auto raw=frame.data()+34;
        auto p=eigrp::Packet::parse(raw,rd16(frame.data()+16)-20);
        auto sender=dynamic_cast<Router*>(s.link->end[s.dir]->owner);
        EXPECT(p&&sender&&p->asn==sender->eigrpAs);
        if(p&&p->ack)++acks;
        ++packets;
        EXPECT(s.link!=l.cables[0].get()&&s.link!=l.cables[3].get());
    };
    for(auto r:{&left,&mid,&right})r->refreshRoutingLinks();
    l.run();
    EXPECT(left.eigrpPeers.size()==1&&mid.eigrpPeers.size()==2&&right.eigrpPeers.size()==1);
    EXPECT(packets>=18&&acks>=8);
    Route rt;EXPECT(left.lookup(b.ip,rt));
    // Two gigabit transits (10 us each) and a 100 Mbps PC (100 us).
    EXPECT(rt.origin=='D'&&rt.distance==90&&rt.metric==256*(100+1+1+10));
    EXPECT(b.nic().negotiated()==100'000'000);
    b.nic().speed=1'000'000'000;right.refreshRoutingLinks();l.run();
    EXPECT(left.lookup(b.ip,rt)&&rt.metric==3328); // all three links at gigabit
    l.cables[3]->profile.speedMbps=10;right.refreshRoutingLinks();l.run();
    EXPECT(left.lookup(b.ip,rt)&&rt.metric==256*(1000+1+1+100));
    right.ifaces[1].bandwidth=100'000;right.ifaces[1].delay=13;right.refreshRoutingLinks();l.run();
    EXPECT(left.lookup(b.ip,rt)&&rt.metric==256*(100+1+1+13));
    EXPECT(b.nic().negotiated()==10'000'000); // metric override does not retime packets
    right.ifaces[1].bandwidth=right.ifaces[1].delay=0;
    l.cables[3]->profile.speedMbps=100;right.refreshRoutingLinks();l.run();
    EXPECT(left.lookup(b.ip,rt)&&rt.metric==28'672);
    EXPECT(l.reaches(a,b.ip)&&l.reaches(b,a.ip));
    auto dest=Router::Prefix{ip("10.0.3.0").v,maskBits(24)};
    EXPECT(left.eigrpTable.count(dest)&&left.eigrpTable.at(dest).best.hops==2);
    l.cut(3,true);l.run();
    EXPECT(!left.lookup(b.ip,rt)&&!mid.lookup(b.ip,rt));
    EXPECT(!l.reaches(a,b.ip));
    EXPECT(right.eigrpQueries>0&&mid.eigrpQueries>0&&mid.eigrpReplies>0&&left.eigrpReplies>0);
    l.cut(3,false);l.run();EXPECT(l.reaches(a,b.ip));
    l.cut(2,true);l.run();EXPECT(!left.lookup(b.ip,rt));
    l.cut(2,false);l.run();EXPECT(l.reaches(a,b.ip));
    right.passiveEigrp.insert(0);right.refreshRoutingLinks();l.run(18*SEC);
    EXPECT(right.eigrpPeers.empty()&&!left.lookup(b.ip,rt));
    right.passiveEigrp.clear();right.passiveEigrp.insert(1);right.refreshRoutingLinks();l.run();EXPECT(l.reaches(a,b.ip));
    auto count=left.eigrpSequence;
    l.run(60*SEC);EXPECT(left.eigrpSequence==count);
    left.eigrpAs=300;left.eigrpStop();left.refreshRoutingLinks();l.run(18*SEC);
    EXPECT(!left.lookup(b.ip,rt)&&left.eigrpPeers.empty());
}
static void diamond(){
    Lab l;Host a,b;Router first,fast,spare,last;
    l.pc(a,"10.1.0.9","10.1.0.1");l.pc(b,"10.2.0.9","10.2.0.1");
    l.router(first,{"10.1.0.1","10.3.0.1","10.4.0.1"});
    l.router(fast,{"10.3.0.2","10.5.0.1"});l.router(spare,{"10.4.0.2","10.6.0.1"});
    l.router(last,{"10.2.0.1","10.5.0.2","10.6.0.2"});
    first.ifaces[2].delay=50;last.ifaces[2].delay=50;
    l.wire(a,0,first,0);l.wire(first,1,fast,0);l.wire(first,2,spare,0);
    l.wire(fast,1,last,1);l.wire(spare,1,last,2);l.wire(b,0,last,0);
    for(auto r:{&first,&fast,&spare,&last})r->refreshRoutingLinks();
    l.run();Route rt;auto dest=Router::Prefix{ip("10.2.0.0").v,maskBits(24)};
    EXPECT(first.lookup(b.ip,rt)&&rt.nextHop==ip("10.3.0.2"));
    EXPECT(l.reaches(a,b.ip));
    EXPECT(first.eigrpTable.count(dest)&&first.eigrpTable.at(dest).reports.size()==2);
    l.cut(1,true);l.run(20*MS);
    EXPECT(first.lookup(b.ip,rt)&&rt.nextHop==ip("10.4.0.2"));
    EXPECT(l.reaches(a,b.ip));
    l.cut(1,false);l.run();
    EXPECT(first.lookup(b.ip,rt)&&rt.nextHop==ip("10.3.0.2"));
    first.ifaces[2].delay=last.ifaces[2].delay=0;
    first.refreshRoutingLinks();last.refreshRoutingLinks();l.run(5*SEC);
    std::set<Ipv4> next;
    for(unsigned n=1;n<40;++n){
        auto src=Ipv4::bytes(10,1,0,uint8_t(n));Route again;
        EXPECT(first.lookup(b.ip,rt,true,src)&&first.lookup(b.ip,again,true,src)&&rt.nextHop==again.nextHop);
        next.insert(rt.nextHop);
    }
    EXPECT(next.size()==2&&next.count(ip("10.3.0.2"))&&next.count(ip("10.4.0.2")));
    EXPECT(first.eigrpTable.at(dest).equal.size()==1);
    // RD=111, best=112; the expensive alternative costs exactly 224.
    // Test the strict upper bound and feasible distance independently.
    auto validate=[&](unsigned scale,unsigned limit,size_t extra){
        first.eigrpVariance=scale;first.eigrpPaths=limit;
        first.refreshRoutingLinks();l.run(100*MS);
        const auto& t=first.eigrpTable.at(dest);
        EXPECT(t.fd==112*256&&t.unequal.size()==extra&&t.equal.empty());
        EXPECT(std::count_if(first.learned.begin(),first.learned.end(),[&](auto& r){
            return r.origin=='D'&&r.net.v==dest.first;
        })==int(extra+1));
    };
    first.ifaces[2].delay=113;
    validate(2,4,0);validate(3,4,1);
    auto flows=[&](bool minimum){
        first.eigrpMinimum=minimum;
        int primary=0;
        for(unsigned n=1;n<=3072;++n){
            auto src=Ipv4(0x0a010000+n);Route again;
            EXPECT(first.lookup(b.ip,rt,true,src)&&first.lookup(b.ip,again,true,src)&&rt.nextHop==again.nextHop);
            if(rt.nextHop==ip("10.3.0.2")){++primary;EXPECT(rt.metric==112*256);}
            else EXPECT(rt.nextHop==ip("10.4.0.2")&&rt.metric==224*256);
        }
        return primary;
    };
    int primary=flows(false);EXPECT(primary>=1930&&primary<=2160);
    EXPECT(flows(true)==3072);
    first.eigrpMinimum=false;validate(128,1,0);validate(128,16,1);
    spare.ifaces[1].delay=2;spare.refreshRoutingLinks();l.run(150*MS);
    validate(128,16,0);
    EXPECT(first.eigrpTable.at(dest).reports.at({2,ip("10.4.0.2")}).value()==112*256);
    spare.ifaces[1].delay=first.ifaces[2].delay=0;spare.refreshRoutingLinks();
    first.eigrpVariance=1;first.eigrpPaths=4;first.refreshRoutingLinks();l.run();
    EXPECT(first.eigrpTable.at(dest).equal.size()==1);
    l.cut(2,true);l.run();
    EXPECT(first.lookup(b.ip,rt,true,a.ip)&&rt.nextHop==ip("10.3.0.2")&&first.eigrpTable.at(dest).equal.empty());
    l.cut(2,false);l.run();
    l.cut(5,true);l.run(40*SEC);
    for(auto r:{&first,&fast,&spare,&last}){EXPECT(!r->lookup(b.ip,rt));EXPECT(!r->eigrpTable.count(dest));}
    l.cut(5,false);l.run();EXPECT(l.reaches(a,b.ip));
}
static void reliability(){
    struct Unreliable:Router {
        int lostInit=1,lostUpdate=1,repeated=0;
        uint32_t first=0;
        void onFrame(Port& p,const Frame& f) override{
            if(f.size()>=54&&rd16(f.data()+12)==ETH_IPV4&&f.data()[23]==88){
                auto pkt=eigrp::Packet::parse(f.data()+34,rd16(f.data()+16)-20);
                if(pkt&&pkt->ack&&lostInit){--lostInit;return;}
                if(pkt&&pkt->opcode==eigrp::update&&!pkt->routes.empty()){
                    if(lostUpdate){--lostUpdate;first=pkt->sequence;return;}
                    if(first==pkt->sequence)++repeated;
                }
            }
            Router::onFrame(p,f);
        }
    };
    Lab l;Host a,b;Unreliable one;Router two;
    l.pc(a,"10.0.0.10","10.0.0.1");l.pc(b,"10.0.2.10","10.0.2.1");
    l.router(one,{"10.0.0.1","10.0.1.1"});l.router(two,{"10.0.1.2","10.0.2.1"});
    l.wire(a,0,one,0);l.wire(one,1,two,0);l.wire(two,1,b,0);
    one.refreshRoutingLinks();two.refreshRoutingLinks();l.run(8*SEC);
    EXPECT(one.lostInit==0&&one.lostUpdate==0&&one.repeated==1);
    EXPECT(one.eigrpRetransmits>=1&&two.eigrpRetransmits>=1);
    EXPECT(l.reaches(a,b.ip)&&l.reaches(b,a.ip));
    for(auto r:{static_cast<Router*>(&one),&two}){
        EXPECT(r->eigrpPeers.size()==1);
        for(auto& [key,peer]:r->eigrpPeers)EXPECT(peer.pending.empty()&&peer.ready());
        EXPECT(r->learned.size()==1);
    }
    one.eigrpStop();one.refreshRoutingLinks();
    l.run(9*SEC);EXPECT(l.reaches(a,b.ip));
    EXPECT(one.eigrpPeers.size()==1&&two.eigrpPeers.size()==1);
}
static void commands(){
    Lab lab;Router first,restored;Cli a,b;
    lab.router(first,{"10.0.0.1","10.0.1.1"});lab.router(restored,{"0.0.0.0","0.0.0.0"});
    first.eigrpAs=restored.eigrpAs=0;first.eigrpNetworks.clear();restored.eigrpNetworks.clear();
    setupRouterCli(a,first);setupRouterCli(b,restored);
    auto apply=[](Cli& c,const std::string& text){
        c.execute("enable");c.execute("conf t");
        std::istringstream input(text);std::string line;
        while(std::getline(input,line))if(!line.empty()){
            auto s=c.execute(line);if(!s.empty())std::cerr<<line<<" -> "<<s;EXPECT(s.empty());
        }
    };
    apply(a,"router eigrp 314\nno auto-summary\nnetwork 10.0.0.0 0.0.1.255\npassive-interface Gi0/0\nvariance 3\nmaximum-paths 6\ntraffic-share min across-interfaces\ntimers active-time 1\neigrp stub connected\nint Gi0/1\nip hello-interval eigrp 314 2\nip hold-time eigrp 314 7\nbandwidth 10000\ndelay 50\nexit\nip dhcp pool home\nnetwork 10.0.0.0 255.255.255.0\ndefault-router 10.0.0.1\nend");
    auto text=routerConfig(first);apply(b,text);
    EXPECT(restored.eigrpAs==314&&restored.eigrpNetworks.size()==1&&restored.passiveEigrp.count(0));
    EXPECT(restored.ifaces[1].delay==50&&restored.ifaces[1].bandwidth==10000);
    EXPECT(restored.pools.at("home").poolStart==ip("10.0.0.1"));
    EXPECT(routerConfig(restored)==text);
    EXPECT(b.execute("show ip eigrp neighbors").find("314")!=std::string::npos);
    EXPECT(b.execute("show ip eigrp topology").find("Passive")!=std::string::npos);
    EXPECT(restored.eigrpTimers(1).hello==2&&restored.eigrpTimers(1).hold==7&&restored.eigrpTimers(0).hello==5);
    EXPECT(restored.eigrpStub==eigrp::connected&&restored.eigrpVariance==3&&restored.eigrpPaths==6);
    EXPECT(restored.eigrpMinimum&&restored.eigrpActiveMinutes==1&&restored.ospfPaths==4);
    EXPECT(b.execute("show ip eigrp traffic").find("SIA-Queries 0")!=std::string::npos);
    apply(b,"router eigrp 314\neigrp stub receive-only\ntimers active-time disabled\nend");
    EXPECT(restored.eigrpStub==eigrp::receiveOnly&&restored.eigrpActiveMinutes==0);
    apply(b,"router eigrp 314\nno eigrp stub\nno variance\nno maximum-paths\nno traffic-share\nno timers active-time\nint Gi0/1\nno ip hello-interval eigrp 314\nno ip hold-time eigrp 314\nend");
    EXPECT(restored.eigrpIntervals.empty()&&restored.eigrpStub==0&&restored.eigrpActiveMinutes==3);
    EXPECT(!restored.eigrpMinimum&&restored.eigrpVariance==1&&restored.eigrpPaths==4);
    apply(b,"no router eigrp 314\nint Gi0/1\nno bandwidth\nno delay\nend");
    EXPECT(!restored.eigrpAs&&restored.eigrpNetworks.empty()&&restored.passiveEigrp.empty());
    EXPECT(!restored.ifaces[1].delay&&!restored.ifaces[1].bandwidth);
}
static void holdDeadline(bool update){
    Lab l;Router a,b;Host lan;
    l.router(a,{"10.17.0.1"});l.router(b,{"10.17.0.2","10.17.2.1"});
    l.pc(lan,"10.17.2.2","10.17.2.1");
    l.wire(a,0,b,0);l.wire(b,1,lan,0);
    b.passiveEigrp.insert(1);b.eigrpIntervals[{0,120}]={2,7};
    a.refreshRoutingLinks();l.run(375*MS);b.refreshRoutingLinks();
    l.run(4*SEC+250*MS);
    Router::EigrpKey peer{0,b.ifaces[0].ip};
    Route route;
    EXPECT(a.eigrpPeers.count(peer)&&a.lookup(lan.ip,route)&&route.origin=='D');
    auto lastHello=a.eigrpPeers.at(peer).seen;
    if(update){
        // A reliable UPDATE received after the last Hello also renews Hold.
        b.ifaces[1].delay=37;b.eigrpRescan();l.run(50*MS);
        EXPECT(a.eigrpPeers.at(peer).seen>lastHello);
    }
    const auto& state=a.eigrpPeers.at(peer);
    EXPECT(state.hold==7&&state.pending.empty());
    auto due=state.seen+7*SEC;
    l.cables[0]->profile.berExponent=1;
    EXPECT(l.e.runUntil(due-1,120000));
    EXPECT(a.eigrpPeers.count(peer)&&a.lookup(lan.ip,route));
    for(int n=0;n<10000&&a.eigrpPeers.count(peer);++n)if(!l.e.step(due+2*SEC))break;
    std::cout<<"EIGRP Hold after "<<(update?"UPDATE":"HELLO")<<" error "
             <<(double(l.e.now())-double(due))/MS<<" ms\n";
    EXPECT(l.e.now()==due);
    EXPECT(!a.eigrpPeers.count(peer)&&!a.lookup(lan.ip,route)&&a.online(0));
    l.cables[0]->profile.berExponent=0;l.run(9*SEC);
    EXPECT(a.eigrpPeers.at(peer).ready()&&a.lookup(lan.ip,route));
}
#include "EigrpConvergence.inc"
static void siaRecovery(bool overflow){
    // Let a half-time fall between routing ticks. This is the only ACTIVE
    // prefix: no unrelated SIA wake-up can accidentally restart its timer.
    struct Paused:Router {
        bool pause=false;
        uint32_t held=0;
        void onFrame(Port& p,const Frame& f)override{
            auto pkt=eigrpPacket(f);
            if(pause&&pkt&&pkt->opcode==eigrp::update){held=pkt->sequence;return;}
            Router::onFrame(p,f);
        }
    } b;
    Lab l;Router a;
    l.router(a,{"10.19.0.1"});l.router(b,{"10.19.0.2"});
    l.wire(a,0,b,0);a.refreshRoutingLinks();b.refreshRoutingLinks();l.run(2*SEC+125*MS);
    const Router::EigrpKey key{0,b.ifaces[0].ip};
    const Router::Prefix dest{ip("172.29.2.0").v,maskBits(24)};
    const auto first=a.eigrpPeers.at(key).first;
    EXPECT(a.eigrpPeers.at(key).ready()&&a.eigrpPeers.at(key).pending.empty());
    auto& t=a.eigrpTable[dest];t.active=true;t.awaiting.insert(key);t.sia[key]={};
    a.eigrpSetActive(1);l.run(30*SEC-200*US);
    if(overflow){
        b.pause=true;
        for(unsigned n=0;n<1024;++n)a.eigrpSend(key,eigrp::update,{},eigrp::end);
        l.run(400*US);
        EXPECT(b.held&&a.eigrpPeers.at(key).pending.size()==1024);
        EXPECT(a.eigrpPeers.at(key).dueProbes.count(dest)&&!a.eigrpSiaQueries);
        // The extra UPDATE is lost. An ACK and a fresh HELLO arrive before
        // the next routing tick. They cannot restore the lost vector.
        a.eigrpSend(key,eigrp::update,{},eigrp::end);
        b.pause=false;b.eigrpAck({0,a.ifaces[0].ip},b.held);l.run(100*US);
        b.eigrpHello(0);l.run(2*SEC);
        EXPECT(!a.eigrpTable.count(dest));
        l.run(10*SEC);
        EXPECT(a.eigrpPeers.count(key)&&a.eigrpPeers.at(key).ready()&&a.eigrpPeers.at(key).first>first);
        EXPECT(!a.eigrpSiaQueries&&!a.eigrpSiaResets);
    }else{
        // The cable comes back before the deferred link refresh. The
        // original adjacency survives and the unsent probe is still due.
        l.cut(0,true);l.run(400*US);
        EXPECT(!a.eigrpSiaQueries&&a.eigrpPeers.count(key)&&a.eigrpTable.at(dest).active);
        l.cut(0,false);l.run(2*SEC);
        EXPECT(a.eigrpSiaQueries==1&&!a.eigrpTable.count(dest));
        EXPECT(a.eigrpPeers.count(key)&&a.eigrpPeers.at(key).first==first&&!a.eigrpSiaResets);
    }
}
int main(){
    siaRecovery(false);siaRecovery(true);
    holdDeadline(false);holdDeadline(true);
    encoding();chain();diamond();reliability();commands();stub();largeUpdate();
    stuck(0);stuck(1);stuck(2);independentProbes();retryLimit();
    crowdedProbes(false);crowdedProbes(true);
    crowdedAnswers(false);crowdedAnswers(true);
    continuousUpdates(2);continuousUpdates(1024);
    for(auto mode:{ProbeCase::Passive,ProbeCase::NotReady,ProbeCase::Disabled})continuousUpdates(3,mode);
    for(auto mode:{ProbeCase::ReplyWithAck,ProbeCase::RepeatWithAck,ProbeCase::OtherWithAck,ProbeCase::EarlySia})
        continuousUpdates(3,mode);
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
