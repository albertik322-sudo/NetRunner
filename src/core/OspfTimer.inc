// Each interface has its own Hello timer. Inactivity runs from the last
// received Hello, even when a different port resets the routing tick.
void Router::ospfTick(bool restart){
    if(!eng||!ospfId)return;
    auto now=eng->now();
    Ns due=now+SEC;
    auto wake=[&](Ns t){if(t>now&&t<due)due=t;};
    if(ospfProcess!=ospfId||ospfIdentity!=rid()){
        ospfReset();ospfProcess=ospfId;ospfIdentity=rid();restart=true;
    }
    bool changed=restart||((ospfDefault==1||ospfStatic||ospfConnected)&&ospfAdvertised!=ospfExternalRoutes());
    for(auto& [area,t]:translators)if(t.holdUntil&&t.holdUntil<=now)changed=true;
    for(auto& [area,config]:nssaAreas)if(config.defaultRoute){
        const bool abr=std::any_of(ospfPorts.begin(),ospfPorts.end(),[](auto& p){return p.second.area==0;});
        const bool active=std::any_of(ospfPorts.begin(),ospfPorts.end(),[area](auto& p){return p.second.area==area;});
        if(active&&nssaDefaultReady(area,abr)!=bool(ospfOwned.count({area,7,rid(),0})))changed=true;
    }
    std::set<int> elect;
    for(auto it=ospfPorts.begin();it!=ospfPorts.end();){
        int i=it->first;
        auto& link=it->second;
        auto area=i<int(ifaces.size())?areaFor(i,ospfNetworks):std::optional<uint32_t>{};
        if(area){
            auto& in=ifaces[i];
            if(link.area==*area&&link.point==pointToPoint(i)&&link.address==in.ip&&link.mask==in.mask&&
               link.hello==in.helloInterval&&link.dead==in.deadInterval&&link.mtu==ipMtu(i)&&
               link.options==ospfOptions(*area)&&link.passive==bool(ospfSilent(i))){
                if(link.cost!=ospfCost(i)){link.cost=ospfCost(i);changed=true;}
                if(link.priority!=in.priority){
                    link.priority=in.priority;if(!in.priority)link.waiting=false;
                    elect.insert(i);
                }
                ++it;continue;
            }
        }
        it=ospfPorts.erase(it);changed=true;
        for(auto n=neighbors.begin();n!=neighbors.end();)
            if(n->first.first==i)n=neighbors.erase(n);else ++n;
    }
    for(int i=0;i<int(ifaces.size());++i){
        if(ospfPorts.count(i))continue;
        auto area=areaFor(i,ospfNetworks);if(!area)continue;
        auto& in=ifaces[i];auto& link=ospfPorts[i];
        link.area=*area;link.point=pointToPoint(i);link.address=in.ip;link.mask=in.mask;
        link.hello=in.helloInterval;link.dead=in.deadInterval;link.priority=in.priority;
        link.mtu=ipMtu(i);link.cost=ospfCost(i);
        link.options=ospfOptions(*area);link.passive=ospfSilent(i);
        link.waiting=!link.point&&link.priority&&!link.passive;
        link.waitUntil=now+in.deadInterval*SEC;changed=true;
    }
    for(auto it=neighbors.begin();it!=neighbors.end();){
        int i=it->first.first;auto& nb=it->second;
        if(!ospfPorts.count(i)||ospfSilent(i)||now-nb.seen>=ifaces[i].deadInterval*SEC){
            decision="OSPF · истекло ожидание Hello от "+nb.address.str()+".";
            it=neighbors.erase(it);changed=true;
            if(ospfPorts.count(i))elect.insert(i);
            continue;
        }
        wake(nb.seen+ifaces[i].deadInterval*SEC);
        auto interval=ifaces[i].retransmit*SEC;
        if((nb.state==State::ExStart||(nb.state==State::Exchange&&nb.master))&&nb.sendDdAt<=now){
            ++ospfStats.retries;ospfSend(i,2,nb.lastDd,nb.address);nb.sendDdAt=now+interval;
        }
        if(nb.state==State::Loading&&nb.sendRequestsAt<=now){
            ++ospfStats.retries;ospfRequests(it->first);
        }
        if(nb.state==State::ExStart||(nb.state==State::Exchange&&nb.master))wake(nb.sendDdAt);
        if(nb.state==State::Loading)wake(nb.sendRequestsAt);
        for(auto& [k,r]:nb.pending){
            if(r.due<=now){
                auto newer=database.find(k);
                if(newer!=database.end()&&compare(newer->second.raw.data(),r.raw.data())>=0)
                    r.raw=ospfInstance(newer->second);
                ospfSendLsa(it->first,r.raw,true);r.due=now+interval;
            }
            wake(r.due);
        }
        ++it;
    }
    for(auto& [i,line]:ospfPorts){
        if(ospfSilent(i))continue;
        if(line.waiting&&now>=line.waitUntil){line.waiting=false;elect.insert(i);}
        if(elect.count(i)){ospfElect(i);ospfAdjacencies(i);}
        if(line.nextHello<=now)hello(i);
        wake(line.nextHello);
        if(line.waiting)wake(line.waitUntil);
    }
    std::vector<Key> expired;
    for(auto& [k,l]:database){
        int age=ospfAge(l);
        if(std::get<2>(k)==rid()){if(age>=refreshAt)changed=true;}
        else if(age>=maxAge)expired.push_back(k);
    }
    for(auto& k:expired){ospfFlush(k);changed=true;}
    if(changed)ospfRebuild();
    // routingTick runs at least once per second. Arm only the earlier
    // deadline and share the wake-up across interfaces and neighbours.
    if(due<now+SEC&&(!ospfTimerDue||due<ospfTimerDue)){
        ospfTimerDue=due;
        eng->scheduleEpochFor(this,due-now,&ospfEpoch,ospfEpoch,[this,due](){
            if(ospfTimerDue!=due)return;
            ospfTimerDue=0;
            if(ospfId&&powered)ospfTick(false);
        });
    }
}
void Router::receiveOspf(int i,Ipv4 src,Ipv4 dst,const uint8_t* p,size_t len){
    if(!eng||!ospfId||ospfIdentity!=rid()||!ospfPorts.count(i)||ospfSilent(i)||!online(i)||len<24||len>24+bodyLimit||
       p[0]!=2||rd16(p+2)!=len||rd16(p+14)||ipChecksum(p,len)||direct(src)!=i||isOwnAddress(src))return;
    auto& line=ospfPorts.at(i);auto& f=ifaces[i];
    if(dst.v==allDr&&f.ip!=line.dr&&f.ip!=line.bdr)return;
    if(dst.v!=allSpf&&dst.v!=allDr&&dst!=f.ip)return;
    auto id=rd32(p+4),area=rd32(p+8);
    if(!id||id==rid()||line.area!=area){
        decision="OSPF · проверьте номер области и уникальность Router ID.";return;
    }
    auto type=p[1];auto key=NeighborKey{i,id};p+=24;len-=24;
    if(type==1){
        if(len<20||len%4)return;
        if((!line.point&&rd32(p)!=f.mask.v)||rd16(p+4)!=f.helloInterval||rd32(p+8)!=uint32_t(f.deadInterval)||
           (p[6]&10)!=ospfOptions(area)){
            decision="OSPF · у соседей различаются маски, таймеры Hello/Dead или типы области.";return;
        }
        bool two=false;
        for(size_t j=20;j+4<=len;j+=4)if(rd32(p+j)==rid())two=true;
        bool first=!neighbors.count(key);
        if(first&&neighbors.size()>=1024)return;
        ++ospfStats.received;
        auto& nb=neighbors[key];
        if(!first&&src!=nb.address){decision="OSPF · у двух узлов совпадает Router ID.";return;}
        auto dr=Ipv4(rd32(p+12)),bdr=Ipv4(rd32(p+16));
        bool role=nb.dr!=dr||nb.bdr!=bdr||nb.priority!=p[7];
        bool changed=first||nb.twoWay()!=two;
        nb.address=src;nb.seen=eng->now();nb.priority=p[7];nb.dr=dr;nb.bdr=bdr;
        if(changed)ospfTransition(key,two?State::TwoWay:State::Init);
        if(changed)hello(i);
        bool backup=two&&(src==bdr||(src==dr&&!bdr.v));
        if(line.waiting&&backup){line.waiting=false;role=true;}
        if(changed||role){ospfElect(i);ospfAdjacencies(i);}
        return;
    }
    if(!neighbors.count(key)||neighbors.at(key).address!=src)return;
    ++ospfStats.received;
    if(type==2)ospfReceiveDd(key,Bytes(p,p+len));
    else if(type==3)ospfReceiveRequests(key,p,len);
    else if(type==4)ospfReceiveUpdate(key,p,len);
    else if(type==5)ospfAck(key,p,len);
}
