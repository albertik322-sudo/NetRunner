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
};
struct EigrpNeighbor {
    Ns first=0,seen=0;
    int hold=15;
    uint32_t received=0;
    bool receivedInit=false,ackedInit=false,full=false;
    std::deque<EigrpMessage> pending;
    std::map<Prefix,eigrp::Metric> sent;
    bool ready()const{return receivedInit&&ackedInit;}
};
struct EigrpTopology {
    // The local path and all neighbour-reported distances (RD).
    int local=-1;
    std::map<EigrpKey,eigrp::Metric> reports;
    eigrp::Metric best;
    EigrpKey successor{-1,{}};
    uint32_t fd=eigrp::infinity;
    bool active=false;
    std::set<EigrpKey> awaiting,owe;
    Ns started=0;
};
uint16_t eigrpAs=0;
std::vector<Network> eigrpNetworks;
std::set<int> passiveEigrp;
std::map<EigrpKey,EigrpNeighbor> eigrpPeers;
std::map<Prefix,EigrpTopology> eigrpTable;
uint32_t eigrpSequence=0;
uint64_t eigrpQueries=0,eigrpReplies=0,eigrpRetransmits=0;
Ns lastEigrpHello=0;
bool eigrpLink(int i)const{
    return eigrpAs&&areaFor(i,eigrpNetworks).has_value()&&!passiveEigrp.count(i);
}
eigrp::Metric eigrpCost(int i)const{
    const auto& addr=ifaces[i];
    uint64_t speed=ports[physical(i)]->speed;
    auto kbps=addr.bandwidth?addr.bandwidth:uint32_t(std::max<uint64_t>(1,speed/1000));
    auto delay=addr.delay?addr.delay:speed>=1000000000?1u:speed>=100000000?10u:100u;
    return eigrp::cost(kbps,delay);
}
void eigrpHello(int i){
    if(!eigrpLink(i))return;
    eigrp::Packet p;
    p.asn=eigrpAs;p.parameters=true;
    sendLocalFrame(i,Ipv4(eigrp::allRouters),eigrp::proto,p.encode(),Mac{{1,0,0x5e,0,0,10}},2);
}
void eigrpTransmit(EigrpKey key,EigrpNeighbor& peer){
    if(peer.pending.empty()||!eigrpLink(key.first))return;
    auto& first=peer.pending.front();
    if(first.due>eng->now())return;
    if(first.transmissions++)++eigrpRetransmits;
    first.due=eng->now()+SEC*(1u<<std::min(first.transmissions-1,2u));
    ipSendLocal(key.second,eigrp::proto,first.bytes,ifaces[key.first].ip,2);
}
void eigrpSend(EigrpKey key,uint8_t op,const std::vector<eigrp::Advertisement>& routes={},uint32_t flags=0){
    auto it=eigrpPeers.find(key);if(it==eigrpPeers.end())return;
    auto& peer=it->second;
    if(peer.pending.size()>=256){peer.hold=0;return;}
    eigrp::Packet p;p.asn=eigrpAs;p.opcode=op;p.flags=flags;
    if(++eigrpSequence==0)++eigrpSequence;
    p.sequence=eigrpSequence;p.parameters=bool(flags&eigrp::init);
    p.routes=routes;
    peer.pending.push_back({p.sequence,p.parameters,p.encode()});
    if(op==eigrp::query)++eigrpQueries;
    if(op==eigrp::reply)++eigrpReplies;
    if(peer.pending.size()==1)eigrpTransmit(key,peer);
}
void eigrpAck(EigrpKey key,uint32_t seq){
    eigrp::Packet ack;ack.asn=eigrpAs;ack.ack=seq;
    ipSendLocal(key.second,eigrp::proto,ack.encode(),ifaces[key.first].ip,2);
}
static eigrp::Metric eigrpAdvertised(const EigrpTopology& t,int port){
    // Split horizon. Previously advertised paths get an explicit poison
    // when the best path moves to the peer's own segment.
    if(t.active||t.local==port||t.successor.first==port)return {};
    return t.best;
}
void eigrpPublish(){
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& rt){return rt.origin=='D';}),learned.end());
    for(const auto& [dest,t]:eigrpTable){
        if(t.active||!t.best.reachable()||t.local>=0||t.successor.first<0)continue;
        learned.push_back({Ipv4(dest.first),Ipv4(dest.second),t.successor.second,t.successor.first,
                           false,90,int(t.best.value()),'D'});
    }
    for(auto& [key,peer]:eigrpPeers){
        if(!peer.ready())continue;
        std::vector<eigrp::Advertisement> batch;
        for(auto& [dest,t]:eigrpTable){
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
            if(batch.size()==48){eigrpSend(key,eigrp::update,batch);batch.clear();}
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
        if(requester)eigrpSend(*requester,eigrp::reply,{{dest,{}}});
        return;
    }
    if(requester)t.owe.insert(*requester);
    bool finished=t.active;t.active=false;
    if(finished)t.fd=eigrp::infinity;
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
            t.awaiting.clear();
            for(auto& [key,peer]:eigrpPeers)if(peer.ready()&&!t.owe.count(key)){
                t.awaiting.insert(key);eigrpSend(key,eigrp::query,{{dest,{}}});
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
        t.reports.erase(key);t.awaiting.erase(key);t.owe.erase(key);
    }
}
void receiveEigrp(int i,Ipv4 src,Ipv4 dst,const uint8_t* data,size_t n){
    if(!eigrpLink(i)||direct(src)!=i||isOwnAddress(src)||(dst.v!=eigrp::allRouters&&dst!=ifaces[i].ip))return;
    auto incoming=eigrp::Packet::parse(data,n);
    if(!incoming){decision="EIGRP. Неверный заголовок, контрольная сумма или длина TLV.";return;}
    auto& p=*incoming;
    EigrpKey key{i,src};
    if(p.asn!=eigrpAs){decision="EIGRP. Номер автономной системы не совпадает.";return;}
    if(p.parameters&&!p.standardWeights()){decision="EIGRP. Коэффициенты метрики различаются.";return;}
    if(dst.v==eigrp::allRouters&&p.ack)return;
    auto found=eigrpPeers.find(key);
    if(p.opcode==eigrp::hello&&!p.ack){
        if(!p.hold)return;
        if(found==eigrpPeers.end()){
            if(eigrpPeers.size()>=128)return;
            auto& peer=eigrpPeers[key];peer.first=peer.seen=eng->now();peer.hold=p.hold;
            eigrpHello(i);
            eigrpSend(key,eigrp::update,{},eigrp::init);
        }else{found->second.hold=p.hold;found->second.seen=eng->now();}
        decision="EIGRP HELLO. Сосед "+src.str()+", время удержания "+std::to_string(p.hold)+" с.";
        return;
    }
    if(found==eigrpPeers.end())return;
    auto& peer=found->second;
    peer.seen=eng->now();
    if(p.ack&&!peer.pending.empty()&&peer.pending.front().seq==p.ack){
        bool start=peer.pending.front().initial;
        peer.pending.pop_front();eigrpTransmit(key,peer);
        if(start){
            peer.ackedInit=true;
            if(peer.ready())eigrpRescan();
        }
    }
    if(p.opcode==eigrp::hello){decision="EIGRP. Подтверждение пакета "+std::to_string(p.ack)+".";return;}
    bool initial=p.opcode==eigrp::update&&(p.flags&eigrp::init);
    if(!initial&&!peer.receivedInit)return;
    eigrpAck(key,p.sequence);
    if(p.sequence==peer.received||(!initial&&peer.received&&int32_t(p.sequence-peer.received)<=0)){
        decision="EIGRP. Повторный пакет подтверждён без переустановки маршрутов.";return;
    }
    if(initial&&peer.receivedInit){
        // Remote process restarted. Replace its old vectors before accepting
        // the next table and confirm both sides of the new adjacency.
        eigrpRemove(key);
        auto& replacement=eigrpPeers[key];
        replacement.first=replacement.seen=eng->now();
        replacement.received=p.sequence;replacement.receivedInit=true;
        eigrpSend(key,eigrp::update,{},eigrp::init);
        eigrpRescan();return;
    }
    peer.received=p.sequence;
    if(initial)peer.receivedInit=true;
    decision="EIGRP "+p.name()+" от "+src.str()+". Сетей "+std::to_string(p.routes.size())+".";
    for(auto& ad:p.routes){
        auto net=ad.prefix;
        if(eigrpTable.size()>=4096&&!eigrpTable.count(net))continue;
        if(p.opcode==eigrp::reply&&(!eigrpTable.count(net)||!eigrpTable.at(net).awaiting.count(key)))continue;
        auto& t=eigrpTable[net];
        if(!ad.metric.reachable()||p.opcode==eigrp::query)t.reports.erase(key);
        else t.reports[key]=ad.metric;
        if(p.opcode==eigrp::reply)t.awaiting.erase(key);
        eigrpChoose(net,t,p.opcode==eigrp::query?std::optional<EigrpKey>(key):std::nullopt);
    }
    if(initial&&peer.ready())eigrpRescan();
    else if(!p.routes.empty())eigrpPublish();
}
void eigrpStop(){
    eigrpPeers.clear();eigrpTable.clear();lastEigrpHello=0;
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& r){return r.origin=='D';}),learned.end());
}
void eigrpTick(bool restart){
    auto now=eng->now();
    std::set<EigrpKey> departed;
    for(auto& [key,peer]:eigrpPeers){
        if(!eigrpLink(key.first)||direct(key.second)!=key.first||now-peer.seen>=peer.hold*SEC||
           (!peer.pending.empty()&&peer.pending.front().transmissions>=6&&peer.pending.front().due<=now))
            departed.insert(key);
        else eigrpTransmit(key,peer);
    }
    for(auto& [_,t]:eigrpTable)if(t.active&&now-t.started>=90*SEC)
        departed.insert(t.awaiting.begin(),t.awaiting.end());
    for(auto key:departed)eigrpRemove(key);
    if(restart||!departed.empty()||!lastEigrpHello)eigrpRescan();
    if(restart||!lastEigrpHello||now-lastEigrpHello>=5*SEC){
        lastEigrpHello=now;
        for(int i=0;i<int(ifaces.size());++i)if(eigrpLink(i))eigrpHello(i);
    }
}
