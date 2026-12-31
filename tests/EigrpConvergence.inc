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

static void independentProbes(){
    // ACK receipt, but delay the DUAL decision for three lost LANs at once.
    struct Busy:Router {
        std::set<Prefix> asked;
        int probes=0;
        void onFrame(Port& p,const Frame& f)override{
            auto pkt=eigrpPacket(f);
            if(pkt&&(pkt->opcode==eigrp::query||pkt->opcode==eigrp::siaQuery)){
                if(pkt->opcode==eigrp::siaQuery){
                    ++probes;
                    EXPECT(pkt->routes.size()==1);
                    for(auto& ad:pkt->routes){
                        EXPECT(ad.flags&eigrp::active);
                        asked.insert(ad.prefix);
                    }
                }
                eigrpAck({ifIndexOf(p),Ipv4(rd32(f.data()+26))},pkt->sequence);
                return;
            }
            Router::onFrame(p,f);
        }
    } busy;
    Lab l;Router a;Host lans[3];
    l.router(a,{"10.6.1.1","10.6.2.1","10.6.3.1","10.6.0.1"});
    l.router(busy,{"10.6.0.2"});
    std::set<Router::Prefix> lost;
    for(int i=0;i<3;++i){
        const auto net="10.6."+std::to_string(i+1);
        l.pc(lans[i],net+".2",net+".1");l.wire(a,i,lans[i],0);
        a.passiveEigrp.insert(i);lost.insert({ip(net+".0").v,maskBits(24)});
    }
    l.wire(a,3,busy,0);
    a.eigrpSetActive(0);a.refreshRoutingLinks();busy.refreshRoutingLinks();
    l.run();
    for(int i=0;i<3;++i)l.cut(i,true);
    l.run(375*MS);
    for(auto dest:lost)EXPECT(a.eigrpTable.count(dest)&&a.eigrpTable.at(dest).active);
    a.eigrpSetActive(1);
    // Re-enabling the timer between routing ticks starts a fresh half-time.
    l.run(30*SEC-1);EXPECT(!a.eigrpSiaQueries);
    l.run(1);EXPECT(a.eigrpSiaQueries==1); // the remaining two wait for RTP ACK
    l.run(SEC);EXPECT(a.eigrpSiaQueries==3&&busy.probes==3&&busy.asked==lost);
    a.eigrpSetActive(0);l.run(32*SEC);
    EXPECT(!a.eigrpSiaResets&&a.eigrpPeers.size()==1&&busy.probes==3);
}

static void crowdedProbes(bool cancel){
    // Isolate RTP pacing after a large simultaneous DUAL transition. Hold
    // the first ACK long enough to distinguish queue time from send time.
    struct Computing:Router {
        std::set<Prefix> seen;
        size_t packets=0;
        void onFrame(Port& p,const Frame& f)override{
            auto pkt=eigrpPacket(f);
            if(!pkt||pkt->opcode!=eigrp::siaQuery){Router::onFrame(p,f);return;}
            ++packets;
            EXPECT(pkt->routes.size()==1);
            for(const auto& ad:pkt->routes)seen.insert(ad.prefix);
            EigrpKey key{ifIndexOf(p),Ipv4(rd32(f.data()+26))};
            if(packets==1)eng->scheduleFor(this,50*MS,[this,key,seq=pkt->sequence]{eigrpAck(key,seq);});
            else eigrpAck(key,pkt->sequence);
        }
    } slow;
    Lab l;Router r;
    l.router(r,{"10.9.0.1"});l.router(slow,{"10.9.0.2"});
    l.wire(r,0,slow,0);r.refreshRoutingLinks();slow.refreshRoutingLinks();
    l.run();
    Router::EigrpKey key{0,ip("10.9.0.2")};
    EXPECT(r.eigrpPeers.count(key)&&r.eigrpPeers.at(key).ready());
    auto net=[](unsigned n){return Router::Prefix{ip("172.16.0.0").v+n,maskBits(32)};};
    constexpr unsigned count=2048;
    for(unsigned n=0;n<count;++n){
        auto& t=r.eigrpTable[net(n)];
        t.active=true;t.awaiting.insert(key);t.sia[key]={};
    }
    r.eigrpSetActive(1);
    auto firstDeadline=l.e.now()+30*SEC;
    l.run(30*SEC+10*MS);
    EXPECT(slow.packets==1&&r.eigrpPeers.count(key)&&r.eigrpPeers.at(key).ready());
    if(!r.eigrpPeers.count(key)||!r.eigrpTable.count(net(count-1)))return;
    EXPECT(r.eigrpTable.at(net(0)).sia.at(key).pending);
    EXPECT(!r.eigrpTable.at(net(count-1)).sia.at(key).pending);
    r.eigrpTable.erase(net(3)); // already resolved while its probe was waiting
    if(cancel)r.eigrpSetActive(0);
    l.run(SEC);
    EXPECT(slow.packets==(cancel?1:count-1)&&slow.seen.size()==slow.packets&&!slow.seen.count(net(3)));
    EXPECT(!r.eigrpSiaResets&&r.eigrpPeers.count(key)&&r.eigrpPeers.at(key).ready());
    if(!cancel&&r.eigrpTable.count(net(count-1))){
        auto& last=r.eigrpTable.at(net(count-1)).sia.at(key);
        EXPECT(last.pending&&last.probes==1&&last.due>=firstDeadline+50*MS+30*SEC);
    }
    r.eigrpSetActive(0);
    l.run(31*SEC);
    EXPECT(!r.eigrpSiaResets&&r.eigrpPeers.count(key));
}

static void crowdedAnswers(bool resolveOne){
    // A waits for B, B for C. Losing the first SIA-REPLY stops the return
    // stream for one RTO, but A still gets an ACK for every SIA-QUERY.
    struct Receiver:Router {
        std::set<Prefix> answered;
        uint32_t dropped=0;
        Ns lostAt=0,retriedAt=0;
        void onFrame(Port& p,const Frame& f)override{
            auto pkt=eigrpPacket(f);
            if(pkt&&pkt->opcode==eigrp::siaReply){
                EXPECT(pkt->routes.size()==1&&(pkt->routes.front().flags&eigrp::active));
                if(!dropped){dropped=pkt->sequence;lostAt=eng->now();return;}
                if(pkt->sequence==dropped)retriedAt=eng->now();
                for(auto& ad:pkt->routes)EXPECT(answered.insert(ad.prefix).second);
            }
            Router::onFrame(p,f);
        }
    } a;
    Lab l;Router b,c;
    l.router(a,{"10.9.0.1"});l.router(b,{"10.9.0.2","10.9.1.1"});l.router(c,{"10.9.1.2"});
    l.wire(a,0,b,0);l.wire(b,1,c,0);
    for(auto r:std::array<Router*,3>{&a,&b,&c})r->refreshRoutingLinks();
    l.run();
    Router::EigrpKey ab{0,b.ifaces[0].ip},ba{0,a.ifaces[0].ip},bc{1,c.ifaces[0].ip};
    EXPECT(a.eigrpPeers.at(ab).ready()&&b.eigrpPeers.at(ba).ready()&&b.eigrpPeers.at(bc).ready());
    const auto rto=b.eigrpPeers.at(ba).rto;
    const auto first=b.eigrpPeers.at(ba).first;
    auto net=[](unsigned n){return Router::Prefix{ip("172.16.0.0").v+n,maskBits(32)};};
    // Include a full table on B (two link networks and 4094 destinations).
    const unsigned count=resolveOne?1100u:4094u;
    for(unsigned n=0;n<count;++n){
        auto& t=a.eigrpTable[net(n)];t.active=true;t.awaiting.insert(ab);t.sia[ab]={};
        auto& u=b.eigrpTable[net(n)];u.active=true;u.awaiting.insert(bc);u.sia[bc]={};u.owe.insert(ba);
    }
    a.eigrpSetActive(1);b.eigrpSetActive(0);
    l.run(30*SEC+75*MS);
    EXPECT(a.dropped&&a.eigrpSiaQueries==count&&a.answered.empty());
    EXPECT(b.eigrpPeers.count(ba)&&b.eigrpPeers.at(ba).ready());
    if(!b.eigrpPeers.count(ba))return;
    auto& queue=b.eigrpPeers.at(ba).pending;
    EXPECT(queue.size()==1&&!b.eigrpRetransmits);
    EXPECT(b.eigrpPeers.at(ba).dueAnswers.size()==count-1);
    if(queue.empty())return;
    auto deadline=queue.front().started+rto;
    EXPECT(queue.front().due==deadline&&deadline>l.e.now());
    if(deadline<=l.e.now())return;
    if(resolveOne){
        // A local timer change must not cancel replies to remote probes.
        // A final DUAL reply does supersede a queued ACTIVE answer.
        b.eigrpSetActive(1);b.eigrpSetActive(0);
        b.eigrpSend(ba,eigrp::update,{},eigrp::end);
        auto& t=b.eigrpTable.at(net(count-1));t.awaiting.clear();t.sia.clear();
        b.eigrpChoose(net(count-1),t);b.eigrpPublish();
    }
    l.run(deadline-l.e.now()-1);EXPECT(!b.eigrpRetransmits);
    l.run(1);EXPECT(b.eigrpRetransmits==1);
    l.run(500*MS);
    EXPECT(b.eigrpPeers.count(ba)&&b.eigrpPeers.at(ba).ready());
    EXPECT(b.eigrpRetransmits==1&&!b.eigrpRetryResets&&!a.eigrpSiaResets);
    EXPECT(a.retriedAt>=deadline&&a.retriedAt>a.lostAt);
    EXPECT(a.answered.size()==count-unsigned(resolveOne)&&b.eigrpSiaReplies==a.answered.size());
    if(!b.eigrpPeers.count(ba))return;
    EXPECT(b.eigrpPeers.at(ba).first==first&&b.eigrpPeers.at(ba).pending.empty());
    EXPECT(b.eigrpPeers.at(ba).dueAnswers.empty()&&!b.eigrpPeers.at(ba).siaSequence);
    if(resolveOne)EXPECT(!a.eigrpTable.count(net(count-1))&&!a.answered.count(net(count-1)));
    auto& t=a.eigrpTable.at(net(0));auto& watch=t.sia.at(ab);
    EXPECT(t.active&&!watch.pending&&watch.probes==1&&watch.due==a.retriedAt+30*SEC);
}

enum class ProbeCase { Live, Passive, NotReady, Disabled, ReplyWithAck, RepeatWithAck, OtherWithAck, EarlySia };
static void continuousUpdates(unsigned depth,ProbeCase mode=ProbeCase::Live){
    // Keep at least one ordinary UPDATE queued across every ACK. A due
    // SIA must follow packets already numbered but precede later arrivals.
    struct Sink:Router {
        bool manual=false;
        std::vector<std::pair<uint32_t,uint8_t>> seen;
        void onFrame(Port& p,const Frame& f)override{
            auto pkt=eigrpPacket(f);
            if(manual&&pkt&&(pkt->opcode==eigrp::update||pkt->opcode==eigrp::siaQuery)){
                seen.emplace_back(pkt->sequence,pkt->opcode);return;
            }
            Router::onFrame(p,f);
        }
    } sink;
    Lab l;Router r;
    l.router(r,{"10.12.0.1"});l.router(sink,{"10.12.0.2"});
    l.wire(r,0,sink,0);r.refreshRoutingLinks();sink.refreshRoutingLinks();l.run();
    Router::EigrpKey key{0,sink.ifaces[0].ip};
    auto& peer=r.eigrpPeers.at(key);
    EXPECT(peer.ready()&&peer.pending.empty());
    const Router::Prefix dest{ip("172.29.1.0").v,maskBits(24)};
    auto& t=r.eigrpTable[dest];
    t.active=true;t.awaiting.insert(key);t.sia[key]={};
    r.eigrpSetActive(1);l.run(30*SEC-1);
    sink.manual=true;
    // Exercise sequence wrap at the exact boundary, zero is reserved.
    r.eigrpSequence=0xffffffffu-depth;
    auto update=[&]{r.eigrpSend(key,eigrp::update,{},eigrp::end);};
    for(unsigned i=0;i<depth;++i)update();
    l.run(100*US);
    EXPECT(peer.hold&&peer.pending.size()==depth&&!r.eigrpSiaQueries);
    EXPECT(!t.sia.at(key).pending&&!t.sia.at(key).probes);
    if(mode==ProbeCase::Passive)t.active=false;
    if(mode==ProbeCase::NotReady)peer.receivedInit=false;
    if(mode==ProbeCase::Disabled)r.eigrpSetActive(0);
    auto ack=[&]{
        if(sink.seen.empty())return;
        sink.eigrpAck({0,r.ifaces[0].ip},sink.seen.back().first);l.run(100*US);
    };
    Ns last=0;
    for(unsigned i=0;i<depth;++i){
        if(sink.seen.size()!=i+1){EXPECT(false);return;}
        EXPECT(sink.seen.back().first==0xffffffffu-depth+i+1&&sink.seen.back().second==eigrp::update);
        EXPECT(peer.pending.size()<=1024&&!r.eigrpSiaQueries&&!t.sia.at(key).pending);
        last=l.e.now();
        if(i+1==depth&&(mode==ProbeCase::ReplyWithAck||mode==ProbeCase::RepeatWithAck||
                        mode==ProbeCase::OtherWithAck||mode==ProbeCase::EarlySia)){
            // A unicast REPLY can itself acknowledge the UPDATE immediately
            // preceding the probe. Only a fresh answer for this prefix counts.
            eigrp::Packet reply;reply.asn=sink.eigrpAs;
            reply.opcode=mode==ProbeCase::EarlySia?eigrp::siaReply:eigrp::reply;
            reply.ack=sink.seen.back().first;
            EXPECT(peer.received!=0);
            reply.sequence=mode==ProbeCase::RepeatWithAck?peer.received:peer.received+1;
            auto net=mode==ProbeCase::OtherWithAck?Router::Prefix{ip("172.29.2.0").v,maskBits(24)}:dest;
            reply.routes.push_back({net,eigrp::cost(100000,10)});
            sink.ipSendLocal(r.ifaces[0].ip,eigrp::proto,reply.encode(),sink.ifaces[0].ip,2,false,false,ecn::NotEct,48);
            l.run(100*US);
        }else ack();
        if(i+1<depth)update();
    }
    EXPECT(peer.hold&&peer.pending.size()<=1024&&sink.seen.size()==depth+1);
    if(mode==ProbeCase::ReplyWithAck)
        EXPECT(r.eigrpTable.count(dest)&&!r.eigrpTable.at(dest).active&&!r.eigrpTable.at(dest).awaiting.count(key));
    if(mode==ProbeCase::Live||mode==ProbeCase::RepeatWithAck||mode==ProbeCase::OtherWithAck||mode==ProbeCase::EarlySia){
        EXPECT(r.eigrpSiaQueries==1&&sink.seen.back().second==eigrp::siaQuery&&sink.seen.back().first==1);
        if(!t.active||!t.sia.count(key)){EXPECT(false);return;}
        auto& watch=t.sia.at(key);
        EXPECT(watch.pending&&watch.probes==1&&watch.due>last+30*SEC&&watch.due<=l.e.now()+30*SEC);
        ack();
        EXPECT(sink.seen.back().second==eigrp::update&&sink.seen.back().first==2);
    }else EXPECT(!r.eigrpSiaQueries&&sink.seen.back().second==eigrp::update);
    for(unsigned n=0;n<depth&&!peer.pending.empty();++n)ack();
    EXPECT(peer.pending.empty()&&peer.dueProbes.empty()&&!r.eigrpRetransmits&&!r.eigrpSiaResets);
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
