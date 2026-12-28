// LS Update, explicit and implicit acknowledgement, reliable flooding.
void Router::ospfSendLsa(NeighborKey key,const Bytes& raw,bool retry){
    auto& nb=neighbors.at(key);
    if(retry)++ospfStats.retries;
    ospfSend(key.first,4,update(raw),nb.address);
}
void Router::ospfAck(NeighborKey key,const uint8_t* p,size_t len){
    if(!len||len%20)return;
    auto& nb=neighbors.at(key);
    auto area=ospfPorts.at(key.first).area;
    for(size_t pos=0;pos<len;pos+=20){
        auto h=p+pos;auto it=nb.pending.find(lsaKey(area,h));
        if(it!=nb.pending.end()&&!compare(h,it->second.raw.data()))nb.pending.erase(it);
    }
}
void Router::ospfFlood(uint32_t area,const Bytes& raw,NeighborKey from){
    auto k=lsaKey(area,raw.data());Bytes packet=update(raw);
    for(auto& [i,line]:ospfPorts){
        if(line.area!=area||ospfSilent(i))continue;
        if(i==from.first){
            auto address=neighbors.at(from).address;
            if(line.point||ifaces[i].ip!=line.dr||address==line.bdr)continue;
        }
        bool send=false;
        for(auto& [key,nb]:neighbors){
            if(key.first!=i||key==from||nb.state<State::Exchange)continue;
            // On a shared network the other DROthers are only 2-Way.
            if(nb.pending.size()>=maxLsas&&!nb.pending.count(k))continue;
            nb.pending[k]={raw,eng->now()+ifaces[i].retransmit*SEC};
            send=true;
        }
        if(send)ospfSend(i,4,packet);
    }
}
void Router::ospfOriginate(uint32_t area,int type,uint32_t id,Bytes b,bool force){
    if(b.size()<24||b.size()>bodyLimit-4)return;
    Key k{area,type,rid(),id};auto it=database.find(k);
    if(it==database.end()&&database.size()>=maxLsas)return;
    ospfOwned.insert(k);
    if(!acceptsLsa(area,type)){ospfOwned.erase(k);return;}
    b[2]=type==7?(b[2]&8):type5Area(area)?2:0;b[3]=uint8_t(type);
    if(!force&&it!=database.end()&&ospfAge(it->second)<refreshAt&&it->second.raw[2]==b[2]&&
       b.size()==it->second.raw.size()&&std::equal(b.begin()+20,b.end(),it->second.raw.begin()+20))return;
    // Rate-limit each self-originated LSA, not the whole process. Keep a
    // single wake-up for the earliest pending change and recompute from
    // live links then. A newer event may reverse the change entirely.
    if(!force&&it!=database.end()){
        const auto due=it->second.seen+ospf_wire::minInterval*SEC;
        if(eng->now()<due){
            if(!ospfOriginDue||due<ospfOriginDue){
                ospfOriginDue=due;
                eng->scheduleEpochFor(this,due-eng->now(),&ospfEpoch,ospfEpoch,[this,due]{
                    if(ospfOriginDue!=due)return;
                    ospfOriginDue=0;
                    ospfRebuild();
                });
            }
            return;
        }
    }
    wr16(b.data(),0);wr32(b.data()+4,id);wr32(b.data()+8,rid());
    if(lsaSequence==0x7fffffffu)lsaSequence=0x80000000u;
    wr32(b.data()+12,++lsaSequence);wr16(b.data()+18,uint16_t(b.size()));checksum(b);
    database[k]={b,eng->now()};wr16(b.data(),1);ospfFlood(area,b);
}
void Router::ospfShareExternal(const LsaKey& key){
    auto src=database.find(key);if(src==database.end())return;
    std::set<uint32_t> copied{std::get<0>(key)};
    for(auto& [i,line]:ospfPorts){
        auto a=line.area;if(!type5Area(a)||!copied.insert(a).second)continue;
        Key target=key;std::get<0>(target)=a;
        auto it=database.find(target);
        if(it==database.end()&&database.size()>=maxLsas)continue;
        if(std::get<2>(key)==rid())ospfOwned.insert(target);
        if(it!=database.end()&&compare(src->second.raw.data(),it->second.raw.data())<=0)continue;
        database[target]=src->second;
        ospfFlood(a,ospfInstance(src->second));
    }
}
void Router::ospfFlush(const LsaKey& key){
    auto it=database.find(key);if(it==database.end())return;
    auto b=it->second.raw;wr16(b.data(),maxAge);
    ospfFlood(std::get<0>(key),b);
    database.erase(it);
}
void Router::ospfWithdraw(){
    std::vector<Key> expired;
    for(auto& [k,l]:database)if(std::get<2>(k)==rid()&&!ospfOwned.count(k))expired.push_back(k);
    for(auto& k:expired)ospfFlush(k);
}
void Router::ospfReceiveUpdate(NeighborKey key,const uint8_t* p,size_t len){
    auto& nb=neighbors.at(key);
    if(len<4||nb.state<State::Exchange)return;
    auto count=rd32(p);size_t pos=4;
    if(!count||count>(len-4)/24)return;
    auto area=ospfPorts.at(key.first).area;
    bool changed=false;Bytes ack;
    for(uint32_t j=0;j<count;++j){
        if(pos+20>len)return;
        auto h=p+pos;auto size=rd16(h+18);
        if(size<24||pos+size>len)return;
        pos+=size;
        if(!validLsa(h,size)||!acceptsLsa(area,h[3]))continue;
        auto k=lsaKey(area,h);
        auto req=nb.requests.find(k);
        if(req!=nb.requests.end()&&compare(h,req->second.data())<0){
            ospfTransition(key,State::ExStart);return;
        }
        auto it=database.find(k);
        int order=it==database.end()?1:compare(h,ospfInstance(it->second).data());
        // RFC 2328 §13 (5a): leave rapid newer instances unacknowledged
        // so the sender retransmits after MinLSArrival.
        if(order>0&&it!=database.end()&&rd32(h+8)!=rid()&&
           eng->now()<it->second.seen+ospf_wire::minArrival*SEC)continue;
        if(req!=nb.requests.end())nb.requests.erase(req);
        auto pending=nb.pending.find(k);
        if(pending!=nb.pending.end()&&compare(h,pending->second.raw.data())>=0)nb.pending.erase(pending);
        if(order<0){ospfSendLsa(key,ospfInstance(it->second));continue;}
        ack.insert(ack.end(),h,h+20);
        if(!order)continue;
        Bytes b(h,h+size);
        if(rd32(h+8)==rid()){
            // A neighbour retained a previous instance across our restart.
            // Reassert only LSAs that are still justified by our configuration.
            if((rd32(h+12)^0x80000000u)>(lsaSequence^0x80000000u))lsaSequence=rd32(h+12);
            if(it!=database.end()&&ospfOwned.count(k)){
                ospfOriginate(area,h[3],rd32(h+4),it->second.raw,true);
                if(h[3]==5)ospfShareExternal(k);
            }
            else if(rd16(h)<maxAge){wr16(b.data(),maxAge);ospfFlood(area,b);}
            continue;
        }
        bool flush=rd16(h)>=maxAge;
        auto install=[&](uint32_t a){
            auto route=lsaKey(a,h);
            auto existing=database.find(route);
            if(a!=area&&existing!=database.end()&&compare(h,ospfInstance(existing->second).data())<=0)return;
            if(flush){
                if(!database.erase(route))return;
            }else{
                if(database.size()>=maxLsas&&!database.count(route))return;
                database[route]={b,eng->now()};
            }
            changed=true;
            Bytes copy=b;wr16(copy.data(),uint16_t(std::min(maxAge,1+rd16(h))));
            ospfFlood(a,copy,key);
        };
        install(area);
        if(h[3]==5){
            std::set<uint32_t> pushed{area};
            for(auto& [i,link]:ospfPorts)
                if(type5Area(link.area)&&pushed.insert(link.area).second)install(link.area);
        }
    }
    if(!ack.empty())ospfSend(key.first,5,ack,nb.address);
    if(changed){
        decision="OSPF · карта сети обновлена. Пересчитываем кратчайшие пути.";
        ospfSchedule();
    }
    if(nb.state==State::Loading&&nb.requests.empty())ospfTransition(key,State::Full);
}
