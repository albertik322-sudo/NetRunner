// RFC 7868 educational IPv4 process. One classic AS, internal destinations,
// reliable per-neighbour unicast for updates, queries and replies. Each
// prefix carries an independent feasible distance and outstanding replies.
using EigrpKey=std::pair<int,Ipv4>;
struct EigrpMessage {
    uint32_t seq=0;
    bool initial=false;
    Bytes bytes;
    Ns due=0;
    unsigned transmissions=0;
    Ns started=0;
};
struct EigrpNeighbor {
    Ns first=0,seen=0;
    int hold=15;
    uint16_t stub=0;
    uint32_t received=0;
    bool receivedInit=false,ackedInit=false,full=false;
    Ns srtt=0,variation=0,rto=SEC;
    uint64_t retries=0;
    std::deque<EigrpMessage> pending;
    std::set<Prefix> dueProbes,dueAnswers;
    // Reserve a position in the reliable stream without adding a packet
    // to a possibly full queue. Only a matching ACK advances the position.
    uint32_t siaSequence=0;
    unsigned beforeSia=0;
    bool preferProbe=false;
    void releaseUnusedSlot(){
        if(dueProbes.empty()&&dueAnswers.empty()){siaSequence=0;beforeSia=0;}
    }
    void clearProbes(){dueProbes.clear();releaseUnusedSlot();}
    std::map<Prefix,eigrp::Metric> sent;
    bool ready()const{return hold&&receivedInit&&ackedInit;}
    void measure(Ns elapsed){
        if(!elapsed)return;
        if(!srtt){srtt=elapsed;variation=elapsed/2;}
        else{
            auto error=elapsed>srtt?elapsed-srtt:srtt-elapsed;
            variation=(variation*3+error)/4;srtt=(srtt*7+elapsed)/8;
        }
        rto=std::clamp<Ns>(srtt+4*variation,200*MS,5*SEC);
    }
};
struct EigrpTopology {
    int local=-1;
    std::map<EigrpKey,eigrp::Metric> reports;
    eigrp::Metric best;
    EigrpKey successor{-1,{}};
    std::vector<EigrpKey> equal,unequal;
    uint32_t fd=eigrp::infinity;
    bool active=false;
    std::set<EigrpKey> awaiting,owe;
    struct Watch {Ns due=0;unsigned probes=0;bool pending=false;};
    std::map<EigrpKey,Watch> sia;
    Ns started=0;
    bool uses(EigrpKey key)const{
        return key==successor||std::find(equal.begin(),equal.end(),key)!=equal.end()||
               std::find(unequal.begin(),unequal.end(),key)!=unequal.end();
    }
};
uint16_t eigrpAs=0,eigrpStub=0;
unsigned eigrpVariance=1,eigrpPaths=4,eigrpActiveMinutes=3;
bool eigrpMinimum=false;
struct EigrpTimers {uint16_t hello=5,hold=15;};
std::map<std::pair<int,uint16_t>,EigrpTimers> eigrpIntervals;
EigrpTimers eigrpTimers(int i)const{
    auto t=eigrpIntervals.find({i,eigrpAs});
    return t==eigrpIntervals.end()?EigrpTimers{}:t->second;
}
std::vector<Network> eigrpNetworks;
std::set<int> passiveEigrp;
std::map<EigrpKey,EigrpNeighbor> eigrpPeers;
std::map<Prefix,EigrpTopology> eigrpTable;
uint32_t eigrpSequence=0;
uint64_t eigrpQueries=0,eigrpReplies=0,eigrpRetransmits=0;
uint64_t eigrpSiaQueries=0,eigrpSiaReplies=0,eigrpSiaResets=0,eigrpRetryResets=0;
std::map<int,Ns> eigrpNextHello;
Ns eigrpWake=0,eigrpSiaWake=0;
bool eigrpLink(int i)const{
    return eigrpAs&&areaFor(i,eigrpNetworks).has_value()&&!ifaces[i].loopback&&!passiveEigrp.count(i);
}
eigrp::Metric eigrpCost(int i)const{
    const auto& addr=ifaces[i];
    uint64_t speed=ports[physical(i)]->negotiated();
    auto kbps=addr.bandwidth?addr.bandwidth:uint32_t(std::max<uint64_t>(1,speed/1000));
    auto delay=addr.delay?addr.delay:speed>=1000000000?1u:speed>=100000000?10u:100u;
    auto cost=eigrp::cost(kbps,delay);cost.mtu=ipMtu(i);return cost;
}
void eigrpHello(int i,bool goodbye=false){
    if(!eigrpLink(i))return;
    eigrp::Packet p;
    p.asn=eigrpAs;p.parameters=true;p.hold=eigrpTimers(i).hold;p.stub=eigrpStub;
    if(goodbye){p.stub=0;std::fill_n(p.coefficients.begin(),5,uint8_t(255));}
    sendLocalFrame(i,Ipv4(eigrp::allRouters),eigrp::proto,p.encode(),Mac{{1,0,0x5e,0,0,10}},2,{},0xc0);
}
void eigrpSchedule(Ns due){
    // One wake-up per router. Pending messages belong to the neighbour,
    // never to the lambda: a link change may destroy the adjacency.
    if(!eng||due<=eng->now()||(eigrpWake&&eigrpWake<=due))return;
    eigrpWake=due;
    eng->scheduleFor(this,due-eng->now(),[this,due](){
        if(eigrpWake!=due)return;
        eigrpWake=0;
        if(eng&&powered&&eigrpAs)eigrpReliable();
    });
}
// A query can become active between two routing ticks. Schedule the earliest
// outstanding half-time, then recheck its watches (the route may be gone).
void eigrpScheduleSia(Ns due){
    if(!eng||!eigrpActiveMinutes||due<=eng->now()||(eigrpSiaWake&&eigrpSiaWake<=due))return;
    eigrpSiaWake=due;
    eng->scheduleFor(this,due-eng->now(),[this,due](){
        if(eigrpSiaWake!=due)return;
        eigrpSiaWake=0;
        if(eng&&powered&&eigrpAs&&eigrpActiveMinutes)eigrpCheckSia();
    });
}
uint32_t eigrpNextSequence(){
    if(++eigrpSequence==0)++eigrpSequence;
    return eigrpSequence;
}
// A single outage can affect the entire 4096-entry topology table. Keep
// one mark per active destination in each direction. Losing a single
// SIA-REPLY can block all subsequent replies for one RTO while queries
// keep arriving. Only materialize a packet when it can be transmitted.
bool eigrpNextSia(EigrpKey key,EigrpNeighbor& peer){
    if(peer.dueProbes.empty()&&peer.dueAnswers.empty())return false;
    if(!peer.receivedInit){
        peer.dueAnswers.clear();
        peer.clearProbes();return false;
    }
    // The link may recover before the deferred routing refresh. Keep
    // unsent work on this adjacency until that refresh retries or removes it.
    if(!eigrpLink(key.first))return false;
    // Disabling our timer does not suppress answers to the remote timer.
    if(!eigrpActiveMinutes||!peer.ready()||peer.stub)peer.clearProbes();
    if(peer.dueProbes.empty()&&peer.dueAnswers.empty())return false;
    if(!peer.siaSequence){
        peer.siaSequence=eigrpNextSequence();
        peer.beforeSia=unsigned(peer.pending.size());
    }
    if(peer.beforeSia)return false;
    // Either the queue was empty or an ACK just freed a slot. Recheck
    // DUAL before sending. Queue time never consumes the reply deadline.
    auto sequence=peer.siaSequence;peer.siaSequence=0;
    while(!peer.dueProbes.empty()||!peer.dueAnswers.empty()){
        // Alternate when both ends are waiting for progress.
        bool answer=!peer.dueAnswers.empty()&&(!peer.preferProbe||peer.dueProbes.empty());
        auto& due=answer?peer.dueAnswers:peer.dueProbes;
        auto dest=*due.begin();
        due.erase(due.begin());
        auto route=eigrpTable.find(dest);
        if(route==eigrpTable.end()||!route->second.active)continue;
        auto& t=route->second;
        if(answer)++eigrpSiaReplies;
        else{
            auto it=t.sia.find(key);
            if(it==t.sia.end()||!t.awaiting.count(key))continue;
            auto& watch=it->second;
            if(watch.pending||watch.due>eng->now())continue;
            ++eigrpSiaQueries;++watch.probes;watch.pending=true;
            watch.due=eng->now()+eigrpActiveMinutes*30*SEC;
            eigrpScheduleSia(watch.due);
        }
        peer.preferProbe=answer;
        eigrp::Packet p;p.asn=eigrpAs;p.opcode=answer?eigrp::siaReply:eigrp::siaQuery;p.sequence=sequence;
        p.routes.push_back({dest,t.best,eigrp::active});
        peer.pending.push_front({sequence,false,p.encode()});
        return true;
    }
    return false;
}
void eigrpTransmit(EigrpKey key,EigrpNeighbor& peer){
    if(peer.pending.empty()||!eigrpLink(key.first))return;
    auto& first=peer.pending.front();
    auto now=eng->now();
    if(first.due>now){eigrpSchedule(first.due);return;}
    if(first.transmissions++==0)first.started=now;
    else{
        ++eigrpRetransmits;++peer.retries;
        peer.rto=std::min<Ns>(peer.rto*2,5*SEC);
    }
    first.due=now+peer.rto;
    eigrpSchedule(first.due);
    ipSendLocal(key.second,eigrp::proto,first.bytes,ifaces[key.first].ip,2,false,false,ecn::NotEct,48);
}
void eigrpReliable(){
    auto now=eng->now();
    std::vector<EigrpKey> departed;
    for(auto& [key,peer]:eigrpPeers){
        if(!eigrpLink(key.first)||direct(key.second)!=key.first||now-peer.seen>=peer.hold*SEC){
            departed.push_back(key);continue;
        }
        // RFC 7868 §5.3.1. Hold runs from the last packet, even if the
        // retransmission queue is empty. A stale wake-up rechecks peer.seen.
        eigrpSchedule(peer.seen+peer.hold*SEC);
        // A probe that fell due during a brief outage has no RTP ACK
        // to restart it when the ordinary queue is empty.
        if(peer.pending.empty()&&!eigrpNextSia(key,peer))continue;
        auto& current=peer.pending.front();
        if(current.transmissions>=17&&current.due<=now){
            auto deadline=current.started+peer.hold*SEC;
            if(now<deadline){current.due=deadline;eigrpSchedule(deadline);continue;}
            if(log)log("EIGRP · нет ACK от "+key.second.str()+" после 16 повторов.");
            ++eigrpRetryResets;departed.push_back(key);
        }else eigrpTransmit(key,peer);
    }
    for(auto key:departed)eigrpRemove(key);
    if(!departed.empty())eigrpRescan();
}
void eigrpSend(EigrpKey key,uint8_t op,const std::vector<eigrp::Advertisement>& routes={},uint32_t flags=0){
    auto it=eigrpPeers.find(key);if(it==eigrpPeers.end())return;
    auto& peer=it->second;
    eigrp::Packet p;p.asn=eigrpAs;p.opcode=op;p.flags=flags;p.routes=routes;
    p.parameters=bool(flags&eigrp::init);
    if(p.parameters){p.hold=eigrpTimers(key.first).hold;p.stub=eigrpStub;}
    // Many destinations can be queried on the same link failure.
    // Append TLVs only to an unsent datagram, never mutate an in-flight packet.
    // RFC 7868 §4.4.1.1 uses per-destination SIA probes. The reliable
    // queue must not turn simultaneous probes into an ordinary batch.
    if(!flags&&op!=eigrp::siaQuery&&op!=eigrp::siaReply&&!peer.pending.empty()&&!routes.empty()){
        auto& tail=peer.pending.back();
        if(!tail.transmissions&&!tail.initial&&tail.bytes[1]==op&&!rd32(tail.bytes.data()+4)){
            auto data=p.encode();
            if(tail.bytes.size()+data.size()-eigrp::headerLength+20<=ipMtu(key.first)){
                auto& merged=tail.bytes;
                merged.insert(merged.end(),data.begin()+eigrp::headerLength,data.end());
                wr16(merged.data()+2,0);wr16(merged.data()+2,ipChecksum(merged.data(),merged.size()));
                return;
            }
        }
    }
    if(peer.pending.size()>=1024){peer.hold=0;return;}
    p.sequence=eigrpNextSequence();
    peer.pending.push_back({p.sequence,p.parameters,p.encode()});
    if(op==eigrp::query)++eigrpQueries;
    if(op==eigrp::reply)++eigrpReplies;
    if(op==eigrp::siaQuery)++eigrpSiaQueries;
    if(op==eigrp::siaReply)++eigrpSiaReplies;
    if(peer.pending.size()==1)eigrpTransmit(key,peer);
}
void eigrpAck(EigrpKey key,uint32_t seq){
    eigrp::Packet ack;ack.asn=eigrpAs;ack.ack=seq;
    ipSendLocal(key.second,eigrp::proto,ack.encode(),ifaces[key.first].ip,2,false,false,ecn::NotEct,48);
}
eigrp::Metric eigrpAdvertised(const EigrpTopology& t,int port)const{
    if(eigrpStub&&(t.local<0||!(eigrpStub&eigrp::connected)))return {};
    // Split horizon. Previously advertised paths get an explicit poison
    // when the best path moves to the peer's own segment.
    if(t.active||t.local==port||t.successor.first==port||
       std::any_of(t.equal.begin(),t.equal.end(),[port](auto& key){return key.first==port;})||
       std::any_of(t.unequal.begin(),t.unequal.end(),[port](auto& key){return key.first==port;}))return {};
    return t.best;
}
void eigrpPublish(){
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& rt){return rt.origin=='D';}),learned.end());
    for(const auto& [dest,t]:eigrpTable){
        if(t.active||!t.best.reachable()||t.local>=0||t.successor.first<0)continue;
        learned.push_back({Ipv4(dest.first),Ipv4(dest.second),t.successor.second,t.successor.first,
                           false,90,int(t.best.value()),'D'});
        for(auto& alternate:t.equal)
            learned.push_back({Ipv4(dest.first),Ipv4(dest.second),alternate.second,alternate.first,
                               false,90,int(t.best.value()),'D'});
        for(auto& key:t.unequal){
            auto value=t.reports.at(key).via(eigrpCost(key.first)).value();
            learned.push_back({Ipv4(dest.first),Ipv4(dest.second),key.second,key.first,false,90,int(value),'D'});
        }
    }
    for(auto& [key,peer]:eigrpPeers){
        if(!peer.ready())continue;
        std::vector<eigrp::Advertisement> batch;
        const auto cap=std::max(1u,(std::max(68u,ipMtu(key.first))-40u)/29u);
        for(auto& [dest,t]:eigrpTable){
            if(t.active)continue;
            auto old=peer.sent.find(dest);
            auto value=eigrpAdvertised(t,key.first);
            if(value.reachable()){
                if(old!=peer.sent.end()&&old->second==value)continue;
                peer.sent[dest]=value;
            }else{
                if(old==peer.sent.end())continue;
                peer.sent.erase(old);
            }
            batch.push_back({dest,value});
            if(batch.size()==cap){eigrpSend(key,eigrp::update,batch);batch.clear();}
        }
        if(!batch.empty()||!peer.full)eigrpSend(key,eigrp::update,batch,peer.full?0:eigrp::end);
        peer.full=true;
    }
    for(auto it=eigrpTable.begin();it!=eigrpTable.end();){
        auto& t=it->second;
        if(!t.active&&t.reports.empty()&&t.local<0)it=eigrpTable.erase(it);
        else ++it;
    }
}
void eigrpChoose(Prefix dest,EigrpTopology& t,std::optional<EigrpKey> requester={}){
    // A crossing QUERY must not deadlock two active computations. No route
    // is advertised from an unfinished computation.
    if(t.active&&!t.awaiting.empty()){
        if(requester){
            if(t.successor==*requester)t.owe.insert(*requester);
            else eigrpSend(*requester,eigrp::reply,{{dest,{}}});
        }
        return;
    }
    if(requester)t.owe.insert(*requester);
    bool finished=t.active;t.active=false;
    if(finished){
        t.fd=eigrp::infinity;
        // Do not send an obsolete ACTIVE status after a final REPLY.
        for(auto& [_,peer]:eigrpPeers){
            peer.dueAnswers.erase(dest);peer.dueProbes.erase(dest);
            peer.releaseUnusedSlot();
        }
    }
    eigrp::Metric winner;
    EigrpKey via{-1,{}};
    uint32_t reported=0;
    if(t.local>=0){
        winner=eigrpCost(t.local);
    }else{
        for(auto& [key,rd]:t.reports){
            if(!eigrpLink(key.first)||!eigrpPeers.count(key)||!eigrpPeers.at(key).ready())continue;
            auto path=rd.via(eigrpCost(key.first));
            if(!path.reachable())continue;
            if(path.value()<winner.value()||
               (path.value()==winner.value()&&reported>=t.fd&&rd.value()<t.fd)){
                winner=path;via=key;reported=rd.value();
            }
        }
        // The condition is strict. A merely equal RD might point back to us.
        // Query all remaining adjacent routers if no least-cost path is safe.
        if(t.fd!=eigrp::infinity&&(!winner.reachable()||reported>=t.fd)){
            t.awaiting.clear();t.sia.clear();
            for(auto& [key,peer]:eigrpPeers)if(peer.ready()&&!peer.stub&&!t.owe.count(key)){
                t.awaiting.insert(key);
                t.sia[key].due=eng->now()+eigrpActiveMinutes*30*SEC;
                eigrpScheduleSia(t.sia[key].due);
                peer.sent.erase(dest);
                eigrpSend(key,eigrp::query,{{dest,{},eigrp::active}});
            }
            if(!t.awaiting.empty()){
                t.best={};t.active=true;t.started=eng->now();
                return;
            }
            t.fd=eigrp::infinity;
        }
    }
    t.best=winner;t.successor=via;
    if(winner.reachable())t.fd=std::min(t.fd,winner.value());else t.fd=eigrp::infinity;
    // Variance never relaxes the feasibility condition. Use the best
    // calculated distance for the multiplier, the historical FD for RD.
    t.equal.clear();t.unequal.clear();t.sia.clear();
    if(via.first>=0&&winner.reachable()&&eigrpPaths>1){
        std::vector<std::pair<uint32_t,EigrpKey>> candidates;
        for(auto& [key,rd]:t.reports){
            if(key==via||rd.value()>=t.fd||!eigrpLink(key.first)||
                !eigrpPeers.count(key)||!eigrpPeers.at(key).ready())continue;
            auto path=rd.via(eigrpCost(key.first));
            if(!path.reachable())continue;
            if(path.value()==winner.value()||path.value()<uint64_t(winner.value())*eigrpVariance)
                candidates.emplace_back(path.value(),key);
        }
        std::sort(candidates.begin(),candidates.end());
        for(auto& candidate:candidates){
            if(1+t.equal.size()+t.unequal.size()>=eigrpPaths)break;
            (candidate.first==winner.value()?t.equal:t.unequal).push_back(candidate.second);
        }
    }
    for(auto& key:t.owe)eigrpSend(key,eigrp::reply,{{dest,eigrpAdvertised(t,key.first)}});
    t.owe.clear();
}
void eigrpRescan(){
    for(auto& [_,t]:eigrpTable)t.local=-1;
    for(int i=0;i<int(ifaces.size());++i){
        if(!areaFor(i,eigrpNetworks))continue;
        auto& a=ifaces[i];Prefix net{a.ip.v&a.mask.v,a.mask.v};
        if(eigrpTable.size()<4096||eigrpTable.count(net))eigrpTable[net].local=i;
    }
    for(auto& [net,t]:eigrpTable)eigrpChoose(net,t);
    eigrpPublish();
}
void eigrpRemove(EigrpKey key){
    eigrpPeers.erase(key);
    for(auto& [dest,t]:eigrpTable){
        t.reports.erase(key);t.awaiting.erase(key);t.owe.erase(key);t.sia.erase(key);
    }
}
void receiveEigrp(int i,Ipv4 src,Ipv4 dst,const uint8_t* data,size_t n){
    if(!eigrpLink(i)||direct(src)!=i||isOwnAddress(src)||(dst.v!=eigrp::allRouters&&dst!=ifaces[i].ip))return;
    auto incoming=eigrp::Packet::parse(data,n);
    if(!incoming){decision="EIGRP. Неверный заголовок, контрольная сумма или длина TLV.";return;}
    auto& p=*incoming;
    EigrpKey key{i,src};
    if(p.asn!=eigrpAs){decision="EIGRP. Номер автономной системы не совпадает.";return;}
    if(p.goodbye()){
        if(eigrpPeers.count(key)){eigrpRemove(key);eigrpRescan();}
        decision="EIGRP · сосед "+src.str()+" завершил работу.";return;
    }
    if(p.parameters&&!p.standardWeights()){decision="EIGRP. Коэффициенты метрики различаются.";return;}
    if(dst.v==eigrp::allRouters&&p.ack)return;
    auto found=eigrpPeers.find(key);
    // An overflow discarded a reliable vector. Until the scheduled
    // neighbour removal, neither a late ACK nor HELLO may revive that stream.
    if(found!=eigrpPeers.end()&&!found->second.hold)return;
    if(p.opcode==eigrp::hello&&!p.ack){
        if(!p.hold)return;
        if(found==eigrpPeers.end()){
            if(eigrpPeers.size()>=128)return;
            auto& peer=eigrpPeers[key];peer.first=peer.seen=eng->now();peer.hold=p.hold;peer.stub=p.stub;
            eigrpHello(i);
            eigrpSend(key,eigrp::update,{},eigrp::init);
        }else{
            auto& peer=found->second;peer.hold=p.hold;peer.seen=eng->now();
            if(peer.stub!=p.stub){
                peer.stub=p.stub;
                if(peer.stub)for(auto& [_,t]:eigrpTable){
                    t.awaiting.erase(key);t.sia.erase(key);
                }
                eigrpRescan();
            }
        }
        decision="EIGRP HELLO. Сосед "+src.str()+", время удержания "+std::to_string(p.hold)+" с.";
        return;
    }
    if(found==eigrpPeers.end())return;
    auto& peer=found->second;
    peer.seen=eng->now();
    const bool initial=p.opcode==eigrp::update&&(p.flags&eigrp::init);
    const bool duplicate=p.sequence==peer.received||(!initial&&peer.received&&int32_t(p.sequence-peer.received)<=0);
    if(p.ack&&!peer.pending.empty()&&peer.pending.front().seq==p.ack){
        auto& sent=peer.pending.front();
        if(sent.transmissions==1)peer.measure(eng->now()-sent.started);
        bool start=sent.initial;
        peer.pending.pop_front();
        if(peer.beforeSia)--peer.beforeSia;
        // A unicast REPLY can also ACK the last datagram ahead of a
        // probe. Cancel only destinations answered by this fresh REPLY.
        // A piggybacked SIA-REPLY cannot answer an as-yet unsent probe.
        if(!duplicate&&peer.receivedInit){
            if(initial){peer.dueAnswers.clear();peer.clearProbes();}
            else if(p.opcode==eigrp::reply&&!peer.dueProbes.empty()){
                for(auto& ad:p.routes)peer.dueProbes.erase(ad.prefix);
                peer.releaseUnusedSlot();
            }else if(p.opcode==eigrp::siaReply&&!peer.dueProbes.empty()){
                auto unsent=[&](const auto& ad){return peer.dueProbes.count(ad.prefix);};
                p.routes.erase(std::remove_if(p.routes.begin(),p.routes.end(),unsent),p.routes.end());
            }
        }
        eigrpNextSia(key,peer);eigrpTransmit(key,peer);
        if(start){
            peer.ackedInit=true;
            if(peer.ready())eigrpRescan();
        }
    }
    if(p.opcode==eigrp::hello){decision="EIGRP. Подтверждение пакета "+std::to_string(p.ack)+".";return;}
    if(!initial&&!peer.receivedInit)return;
    eigrpAck(key,p.sequence);
    if(duplicate){
        decision="EIGRP. Повторный пакет подтверждён без переустановки маршрутов.";return;
    }
    if(initial&&peer.receivedInit){
        // Remote process restarted. Replace its old vectors before accepting
        // the next table and confirm both sides of the new adjacency.
        eigrpRemove(key);
        auto& replacement=eigrpPeers[key];
        replacement.first=replacement.seen=eng->now();
        replacement.received=p.sequence;replacement.receivedInit=true;
        if(p.parameters){replacement.hold=p.hold;replacement.stub=p.stub;}
        eigrpSend(key,eigrp::update,{},eigrp::init);
        eigrpRescan();return;
    }
    peer.received=p.sequence;
    if(initial)peer.receivedInit=true;
    bool changed=false;
    decision="EIGRP "+p.name()+" от "+src.str()+". Сетей "+std::to_string(p.routes.size())+".";
    for(auto& ad:p.routes){
        auto net=ad.prefix;
        bool probe=p.opcode==eigrp::siaQuery;
        bool query=p.opcode==eigrp::query||probe;
        bool reply=p.opcode==eigrp::reply||p.opcode==eigrp::siaReply;
        if(eigrpTable.size()>=4096&&!eigrpTable.count(net)){
            if(query)eigrpSend(key,eigrp::reply,{{net,{}}});
            continue;
        }
        if(reply&&(!eigrpTable.count(net)||!eigrpTable.at(net).awaiting.count(key)))continue;
        auto& t=eigrpTable[net];
        if(p.opcode==eigrp::siaReply){
            auto watch=t.sia.find(key);
            if(watch==t.sia.end()||!watch->second.pending)continue;
            if(ad.flags&eigrp::active){
                // An SIA-REPLY is evidence of progress. It does not
                // satisfy the original QUERY while the path is active.
                watch->second.pending=false;
                watch->second.due=eng->now()+eigrpActiveMinutes*30*SEC;
                eigrpScheduleSia(watch->second.due);
                continue;
            }
        }
        if(probe&&t.active){
            peer.dueAnswers.insert(net);
            continue;
        }
        if(!ad.metric.reachable()||(ad.flags&eigrp::active))t.reports.erase(key);
        else t.reports[key]=ad.metric;
        if(reply){t.awaiting.erase(key);t.sia.erase(key);}
        eigrpChoose(net,t,query?std::optional<EigrpKey>(key):std::nullopt);
        changed=true;
        if(probe&&t.active)peer.dueAnswers.insert(net);
    }
    // RFC 7868 §4.4.1.2. Finish processing the entire SIA-QUERY first.
    if(p.opcode==eigrp::siaQuery&&eigrpNextSia(key,peer))eigrpTransmit(key,peer);
    if(initial&&peer.ready())eigrpRescan();
    else if(changed)eigrpPublish();
}
void eigrpStop(){
    eigrpPeers.clear();eigrpTable.clear();eigrpNextHello.clear();eigrpWake=eigrpSiaWake=0;
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& r){return r.origin=='D';}),learned.end());
}
void eigrpGoodbye(){
    if(eng&&powered&&eigrpAs)for(int i=0;i<int(ifaces.size());++i)eigrpHello(i,true);
}
void eigrpSetActive(unsigned minutes){
    if(minutes==eigrpActiveMinutes)return;
    eigrpActiveMinutes=minutes;
    eigrpSiaWake=0;
    for(auto& [key,peer]:eigrpPeers)peer.clearProbes();
    auto now=eng?eng->now():0;
    for(auto& [dest,t]:eigrpTable)if(t.active){
        for(auto& [key,watch]:t.sia)watch={now+minutes*30*SEC,0,false};
        if(!t.sia.empty())eigrpScheduleSia(now+minutes*30*SEC);
    }
}
void eigrpDisable(){
    eigrpGoodbye();eigrpStop();
    eigrpAs=0;eigrpStub=0;eigrpMinimum=false;
    eigrpActiveMinutes=3;eigrpPaths=4;eigrpVariance=1;
    eigrpNetworks.clear();passiveEigrp.clear();
}
void eigrpCheckSia(){
    auto now=eng->now();
    std::set<EigrpKey> departed;
    for(auto& [dest,t]:eigrpTable)if(t.active){
        for(auto& [key,watch]:t.sia){
            if(now<watch.due){eigrpScheduleSia(watch.due);continue;}
            if(watch.pending||watch.probes>=3){
                departed.insert(key);continue;
            }
            auto peer=eigrpPeers.find(key);
            if(peer!=eigrpPeers.end())peer->second.dueProbes.insert(dest);
        }
    }
    for(auto key:departed){
        ++eigrpSiaResets;eigrpRemove(key);
        if(log)log("EIGRP · сосед "+key.second.str()+" не завершил расчёт маршрута (SIA).");
    }
    if(!departed.empty())eigrpRescan();
    for(auto& [key,peer]:eigrpPeers)if(eigrpNextSia(key,peer))eigrpTransmit(key,peer);
}
void eigrpTick(bool restart){
    auto now=eng->now();
    eigrpReliable();
    if(restart||eigrpNextHello.empty())eigrpRescan();
    for(int i=0;i<int(ifaces.size());++i){
        if(!eigrpLink(i)){eigrpNextHello.erase(i);continue;}
        if(restart||eigrpNextHello[i]<=now){
            eigrpNextHello[i]=now+eigrpTimers(i).hello*SEC;
            eigrpHello(i);
        }
    }
}
