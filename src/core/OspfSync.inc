// Database description, link state request and neighbour state transitions.
// The higher router ID drives DD sequence numbers. The other end keeps
// its final answer so a lost last packet cannot strand its neighbour.
void Router::ospfTransition(NeighborKey key,OspfState state){
    auto& nb=neighbors.at(key);
    bool changed=nb.full()!=(state==State::Full);
    nb.state=state;
    if(nb.history.empty()||nb.history.back().second!=state){
        if(nb.history.size()>=8)nb.history.pop_front();
        nb.history.emplace_back(eng->now(),state);
    }
    if(state<=State::ExStart){
        nb.cursor=0;nb.summary.clear();nb.lastDd.clear();nb.receivedDd.clear();
        nb.requests.clear();nb.pending.clear();nb.sendDdAt=nb.sendRequestsAt=0;
        if(state==State::ExStart){
            nb.master=true;nb.sequence=++ddSerial;ospfDescription(key,true);
        }
    }else if(state==State::Loading||state==State::Full){
        nb.summary.clear();nb.cursor=0;nb.sendDdAt=0;
        if(state==State::Loading)ospfRequests(key);
        else nb.sendRequestsAt=0;
    }
    decision="OSPF · сосед "+nb.address.str()+" → "+ospfStateName(state)+".";
    if(changed)ospfSchedule();
}
void Router::ospfSummary(NeighborKey key){
    auto& nb=neighbors.at(key);
    auto area=ospfPorts.at(key.first).area;
    nb.summary.clear();nb.cursor=0;
    for(auto& [k,l]:database){
        if(std::get<0>(k)!=area||ospfAge(l)>=maxAge)continue;
        Bytes header(l.raw.begin(),l.raw.begin()+20);
        wr16(header.data(),uint16_t(ospfAge(l)));
        nb.summary.push_back(std::move(header));
    }
}
void Router::ospfDescription(NeighborKey key,bool initial){
    auto& nb=neighbors.at(key);int i=key.first;
    Bytes b(8);wr16(b.data(),uint16_t(ipMtu(i)));b[2]=ospfOptions(ospfPorts.at(i).area);
    wr32(b.data()+4,nb.sequence);
    if(initial)b[3]=7;
    else{
        while(nb.cursor<nb.summary.size()&&b.size()+20<=ipMtu(i)-44){
            auto& header=nb.summary[nb.cursor++];
            b.insert(b.end(),header.begin(),header.end());
        }
        b[3]=(nb.master?1:0)|(nb.cursor<nb.summary.size()?2:0);
    }
    nb.lastDd=b;
    nb.sendDdAt=eng->now()+ifaces[i].retransmit*SEC;
    ospfSend(i,2,b,nb.address);
}
void Router::ospfReceiveDd(NeighborKey key,const Bytes& b){
    auto& nb=neighbors.at(key);int i=key.first;
    if(b.size()<8||(b.size()-8)%20||(b[3]&~7)||!nb.twoWay())return;
    nb.peerMtu=rd16(b.data());
    if(nb.peerMtu>ipMtu(i)){ // RFC 2328, 10.6
        ++ospfStats.mtuRejects;
        decision="OSPF · сосед "+nb.address.str()+" указал MTU "+std::to_string(nb.peerMtu)+
            ". На порту "+ports[i]->name+" допустимо "+std::to_string(ipMtu(i))+" байт. Согласуйте MTU у обоих соседей.";
        return;
    }
    if(nb.state==State::TwoWay)ospfAdjacencies(i);
    if(nb.state<State::ExStart)return;
    const auto area=ospfPorts.at(i).area;
    if(bool(b[2]&2)!=type5Area(area))return;
    if(nb.receivedDd==b){
        if(!nb.master&&!nb.lastDd.empty())ospfSend(i,2,nb.lastDd,nb.address);
        return;
    }
    auto sequence=rd32(b.data()+4);
    if(nb.state==State::ExStart){
        if(b[3]==7&&b.size()==8&&key.second>rid()){
            nb.master=false;nb.sequence=sequence;
        }else if((b[3]&5)==0&&key.second<rid()&&sequence==nb.sequence)nb.master=true;
        else return;
        ospfSummary(key);ospfTransition(key,State::Exchange);
    }else if(nb.state!=State::Exchange||(b[3]&4)||bool(b[3]&1)==nb.master||
             sequence!=(nb.master?nb.sequence:nb.sequence+1)){
        ospfTransition(key,State::ExStart);return;
    }
    nb.receivedDd=b;
    for(size_t off=8;off<b.size();off+=20){
        auto h=b.data()+off;
        if(!acceptsLsa(area,h[3])||!rd32(h+8)||rd16(h+18)<24||rd16(h+18)>bodyLimit-4){
            ospfTransition(key,State::ExStart);return;
        }
        auto k=lsaKey(area,h);auto local=database.find(k);
        if(local==database.end()||compare(h,ospfInstance(local->second).data())>0){
            if(nb.requests.size()>=maxLsas){ospfTransition(key,State::ExStart);return;}
            nb.requests[k]=Bytes(h,h+20);
        }
    }
    if(!nb.master){
        nb.sequence=sequence;ospfDescription(key,false);
    }
    if(!(nb.lastDd[3]&2)&&!(b[3]&2)){
        ospfTransition(key,nb.requests.empty()?State::Full:State::Loading);
    }else if(nb.master){
        ++nb.sequence;ospfDescription(key,false);
    }
}
void Router::ospfRequests(NeighborKey key){
    auto& nb=neighbors.at(key);
    if(nb.requests.empty()){ospfTransition(key,State::Full);return;}
    Bytes b;
    for(auto& [k,_]:nb.requests){
        auto pos=b.size();if(pos+12>ipMtu(key.first)-44)break;
        b.resize(pos+12);auto p=b.data()+pos;
        wr32(p,std::get<1>(k));wr32(p+4,std::get<3>(k));wr32(p+8,std::get<2>(k));
    }
    nb.sendRequestsAt=eng->now()+ifaces[key.first].retransmit*SEC;
    ospfSend(key.first,3,b,nb.address);
}
void Router::ospfReceiveRequests(NeighborKey key,const uint8_t* p,size_t len){
    if(!len||len%12||neighbors.at(key).state<State::Exchange)return;
    auto area=ospfPorts.at(key.first).area;
    for(size_t pos=0;pos<len;pos+=12){
        Key k{area,int(rd32(p+pos)),rd32(p+pos+8),rd32(p+pos+4)};
        auto it=database.find(k);
        if(it==database.end()){ospfTransition(key,State::ExStart);return;}
        ospfSendLsa(key,ospfInstance(it->second));
    }
}
