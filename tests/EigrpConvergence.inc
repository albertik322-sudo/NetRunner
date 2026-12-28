// These peers deliberately delay a protocol decision or lose a control
// packet. Neither hook exists in the simulator build.
static std::optional<eigrp::Packet> eigrpPacket(const Frame& f){
    if(f.size()<54||rd16(f.data()+12)!=ETH_IPV4||f.data()[23]!=88)return {};
    unsigned size=rd16(f.data()+16);EXPECT(size>=40&&size+14<=f.size());
    if(size<40||size+14>f.size())return {};
    auto packet=eigrp::Packet::parse(f.data()+34,size-20);
    EXPECT(packet);return packet;
}

static void stub(){
    Lab l;Router branch,core,upstream;Host pc,server;
    l.pc(pc,"10.0.0.3","10.0.0.1");l.pc(server,"10.0.3.8","10.0.3.1");
    l.router(branch,{"10.0.0.1","10.0.1.1"});l.router(core,{"10.0.1.2","10.0.2.1"});l.router(upstream,{"10.0.2.2","10.0.3.1"});
    l.wire(pc,0,branch,0);l.wire(branch,1,core,0);l.wire(core,1,upstream,0);l.wire(upstream,1,server,0);
    branch.eigrpIntervals[{1,120}]={2,9};
    branch.eigrpStub=eigrp::connected;
    int ends=0,questions=0,stubs=0;
    l.cables[1]->observe=[&](const FrameSight& s){
        auto p=eigrpPacket(*s.frame);if(!p)return;
        if(p->goodbye()){if(s.dir==0)++ends;EXPECT(p->name()=="GOODBYE"&&!p->standardWeights());}
        else if(p->parameters&&s.dir==0&&p->opcode==eigrp::hello){
            EXPECT(p->stub==branch.eigrpStub&&p->hold==9);++stubs;
        }
        if(s.dir==1&&p->opcode==eigrp::query)++questions;
    };
    for(auto r:{&branch,&core,&upstream})r->refreshRoutingLinks();
    l.run(7*SEC);
    auto peer=Router::EigrpKey{0,ip("10.0.1.1")};
    EXPECT(stubs>=4&&core.eigrpPeers.count(peer)&&core.eigrpPeers.at(peer).hold==9);
    EXPECT(core.eigrpPeers.at(peer).stub==eigrp::connected);
    EXPECT(l.reaches(pc,server.ip));Route rt;
    l.cut(3,true);l.run();
    EXPECT(upstream.eigrpQueries>0&&!questions&&!branch.lookup(server.ip,rt));
    l.cut(3,false);l.run();EXPECT(l.reaches(pc,server.ip));
    Cli cli;setupRouterCli(cli,branch);cli.execute("enable");cli.execute("conf t");
    cli.execute("router eigrp 120");EXPECT(cli.execute("eigrp stub receive-only").empty());
    l.run();EXPECT(ends==1&&core.eigrpPeers.at(peer).stub==eigrp::receiveOnly);
    EXPECT(branch.lookup(server.ip,rt)&&!core.lookup(pc.ip,rt)&&!upstream.lookup(pc.ip,rt));
    EXPECT(cli.execute("no eigrp stub").empty());l.run();
    EXPECT(ends==2&&!core.eigrpPeers.at(peer).stub&&l.reaches(pc,server.ip));
    // Stub mode on a transit router stops the re-advertisement of learned networks.
    core.eigrpGoodbye();core.eigrpStop();core.eigrpStub=eigrp::connected;
    core.refreshRoutingLinks();l.run();
    EXPECT(core.lookup(pc.ip,rt)&&core.lookup(server.ip,rt));
    EXPECT(!upstream.lookup(pc.ip,rt)&&!branch.lookup(server.ip,rt));
    branch.eigrpDisable();l.run(10*MS);
    EXPECT(ends==3&&!core.eigrpPeers.count(peer)&&!core.lookup(pc.ip,rt));
}

static void largeUpdate(){
    Lab l;Router a,b;l.router(a,{"10.7.7.1"});l.router(b,{"10.7.7.2"});
    l.wire(a,0,b,0);
    for(int k=1;k<=105;++k)a.setIp(a.loopbackPort(k),Ipv4(0x0a120000+k),32);
    a.ifaces[0].ipMtu=b.ifaces[0].ipMtu=576;
    int batches=0,full=0;
    l.cables[0]->observe=[&](const FrameSight& s){
        auto pkt=eigrpPacket(*s.frame);if(!pkt)return;
        EXPECT(rd16(s.frame->data()+16)<=576);
        if(s.dir==0&&pkt->opcode==eigrp::update){
            if(!pkt->routes.empty())++batches;
            if(pkt->flags&eigrp::end)++full;
        }
    };
    a.refreshRoutingLinks();b.refreshRoutingLinks();l.run();
    EXPECT(batches==6&&full==1&&b.learned.size()==105);
    EXPECT(!a.fragmentsSent&&!b.fragmentsSent&&!b.eigrpRetransmits);
    auto dst=Router::Prefix{ip("10.18.0.4").v,maskBits(32)};
    EXPECT(b.eigrpTable.at(dst).best.mtu==576);
    for(int k=1;k<=105;++k)a.ports[k]->up=false;
    a.refreshRoutingLinks();l.run();
    EXPECT(!a.fragmentsSent&&!b.fragmentsSent&&b.learned.empty());
    EXPECT(a.eigrpQueries>1&&a.eigrpQueries<=8&&b.eigrpReplies>=a.eigrpQueries);
}

static void stuck(int scenario){
    struct Paused:Router {
        uint8_t pause=0;Frame held;
        void onFrame(Port& p,const Frame& f)override{
            auto pkt=eigrpPacket(f);
            if(pause&&pkt&&pkt->opcode==pause){
                held=f;
                eigrpAck({ifIndexOf(p),Ipv4(rd32(f.data()+26))},pkt->sequence);
                return;
            }
            Router::onFrame(p,f);
        }
    };
    Lab l;Paused a,c;Router b;Host origin;
    l.pc(origin,"10.0.0.3","10.0.0.1");
    l.router(a,{"10.0.0.1","10.0.1.1"});l.router(b,{"10.0.1.2","10.0.2.1"});l.router(c,{"10.0.2.2"});
    l.wire(origin,0,a,0);l.wire(a,1,b,0);l.wire(b,1,c,0);
    a.eigrpActiveMinutes=1;b.eigrpActiveMinutes=0;
    a.refreshRoutingLinks();b.refreshRoutingLinks();c.refreshRoutingLinks();
    l.run();
    auto dest=Router::Prefix{ip("10.0.0.0").v,maskBits(24)};
    auto key=Router::EigrpKey{1,ip("10.0.1.2")};
    Route rt;EXPECT(c.lookup(origin.ip,rt));
    int probes=0,answers=0;
    l.cables[1]->observe=[&](const FrameSight& s){
        auto pkt=eigrpPacket(*s.frame);
        if(!pkt||(pkt->opcode!=eigrp::siaQuery&&pkt->opcode!=eigrp::siaReply))return;
        EXPECT(pkt->routes.size()==1&&pkt->routes[0].prefix==dest&&(pkt->routes[0].flags&eigrp::active));
        if(pkt->opcode==eigrp::siaQuery)++probes;
        else ++answers;
    };
    c.pause=eigrp::query;
    if(scenario==1)a.pause=eigrp::siaReply;
    l.cut(0,true);
    l.run(29*SEC);EXPECT(!probes&&c.held.size()>0&&a.eigrpTable.at(dest).active&&b.eigrpTable.at(dest).active);
    l.run(3*SEC);
    EXPECT(probes==1&&answers==1&&a.eigrpSiaQueries==1&&b.eigrpSiaReplies==1);
    auto& t=a.eigrpTable.at(dest);
    EXPECT(t.active&&t.awaiting.count(key)&&t.sia.at(key).probes==1&&t.sia.at(key).pending==(scenario==1));
    EXPECT(!a.eigrpSiaResets&&!a.eigrpRetryResets&&!b.eigrpSiaQueries);
    if(scenario==0){
        c.pause=0;c.Router::onFrame(*c.ports[0],c.held);l.run();
        EXPECT(!a.eigrpTable.count(dest)&&!b.eigrpTable.count(dest)&&!c.eigrpTable.count(dest));
        EXPECT(a.eigrpPeers.count(key)&&!a.eigrpSiaResets);
        l.cut(0,false);l.run();EXPECT(c.lookup(origin.ip,rt));
    }else{
        l.run((scenario==1?33:98)*SEC);
        EXPECT(a.eigrpSiaResets==1&&!a.eigrpRetryResets&&!b.eigrpSiaResets);
        EXPECT(probes==(scenario==1?1:3)&&answers==probes);
        EXPECT(!a.eigrpTable.count(dest)&&!a.lookup(origin.ip,rt));
    }
}

static void retryLimit(){
    struct Loss:Router {
        bool discard=false;
        void onFrame(Port& p,const Frame& f)override{
            auto pkt=eigrpPacket(f);if(discard&&pkt&&pkt->ack)return;
            Router::onFrame(p,f);
        }
    };
    Lab l;Loss a;Router b;l.router(a,{"10.4.0.1"});l.router(b,{"10.4.0.2"});
    l.wire(a,0,b,0);a.refreshRoutingLinks();b.refreshRoutingLinks();l.run();
    auto peer=Router::EigrpKey{0,ip("10.4.0.2")};
    EXPECT(a.eigrpPeers.at(peer).srtt>0&&a.eigrpPeers.at(peer).rto==200*MS);
    a.discard=true;
    std::vector<Ns> tries;uint32_t seq=0;
    l.cables[0]->observe=[&](const FrameSight& s){
        auto pkt=eigrpPacket(*s.frame);
        if(s.dir||!pkt||pkt->opcode!=eigrp::update||pkt->routes.empty())return;
        if(!seq)seq=pkt->sequence;
        if(pkt->sequence==seq)tries.push_back(l.e.now());
    };
    a.setIp(a.loopbackPort(0),ip("10.18.0.9"),32);a.refreshRoutingLinks();
    l.run(270*MS);EXPECT(a.eigrpRetransmits==1&&a.eigrpPeers.at(peer).rto==400*MS);
    l.run(20*SEC);EXPECT(a.eigrpPeers.at(peer).rto==5*SEC&&!a.eigrpRetryResets);
    l.run(51*SEC);
    EXPECT(tries.size()==17&&a.eigrpRetryResets==1&&!b.eigrpRetryResets);
    for(size_t k=1;k<tries.size();++k)EXPECT(tries[k]-tries[k-1]==std::min<Ns>(5*SEC,(200*MS)<<(k-1)));
    a.discard=false;l.run(7*SEC);
    Route rt;EXPECT(b.lookup(ip("10.18.0.9"),rt)&&a.eigrpPeers.at(peer).ready()&&b.learned.size()==1);
}
