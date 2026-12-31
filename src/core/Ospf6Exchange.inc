// The higher Router ID drives the DD sequence. A secondary repeats its
// cached final reply on a duplicate DD, even after reaching Full.
void Ospf6::transition(Peer key,Phase state){
    auto& n=neighbors.at(key);
    bool changed=(n.state==Full)!=(state==Full);
    if(n.state!=state){
        if(n.history.size()>=12)n.history.pop_front();
        n.history.emplace_back(ip.now(),state);
    }
    n.state=state;
    if(state<=ExStart){
        n.dd=n.req=0;n.lastIn.clear();n.lastOut.clear();n.cursor=0;
        n.wanted.clear();n.outstanding.clear();n.pending.clear();n.summary.clear();
        if(state==ExStart){n.primary=true;n.serial=++ddSerial;describe(key,true);}
    }else if(state==Loading||state==Full){
        n.dd=n.req=0;n.cursor=0;n.summary.clear();
        if(state==Loading)requests(key);
    }
    if(changed)schedule();
    if(state==Full||state==Init)lines.at(key.first).note.clear();
    ip.node.decision="OSPFv3 · "+Ipv4(key.second).str()+" → "+phase(state)+".";
}
void Ospf6::describe(Peer key,bool first){
    auto& n=neighbors.at(key);int i=key.first;auto& line=lines.at(i);
    Bytes b;add32(b,areaOptions(line.cfg.area));add16(b,uint16_t(line.mtu));add16(b,0);add32(b,n.serial);
    if(first)b[7]=7;
    else{
        while(n.cursor<n.summary.size()&&b.size()+20+56<=line.mtu){
            auto& header=n.summary[n.cursor++];
            b.insert(b.end(),header.begin(),header.end());
        }
        b[7]=uint8_t((n.primary?1:0)|(n.cursor<n.summary.size()?2:0));
    }
    n.lastOut=b;
    n.dd=(first||n.primary)?ip.now()+line.cfg.retry*SEC:0;
    wake(n.dd);send(i,2,b,n.source);
}
void Ospf6::description(Peer key,const Bytes& b){
    auto& n=neighbors.at(key);int i=key.first;auto& line=lines.at(i);
    if(b.size()<12||(b.size()-12)%20||n.state<TwoWay)return;
    if((b[3]&0x0a)!=(areaOptions(line.cfg.area)&0x0a)){
        ++stats.badArea;note(i,"Не совпадает тип области в Database Description.");
        if(n.state>=Exchange)transition(key,ExStart);
        return;
    }
    n.mtu=rd16(b.data()+4);
    if(n.mtu>line.mtu){
        ++stats.badMtu;
        note(i,"Сосед объявил MTU "+std::to_string(n.mtu)+". Здесь MTU "+std::to_string(line.mtu)+". Согласуйте размер на обоих портах.");
        return;
    }
    if(n.state==TwoWay)election(i);
    if(n.state<ExStart)return;
    if(n.lastIn==b){
        if(!n.primary&&!n.lastOut.empty())send(i,2,n.lastOut,n.source);
        return;
    }
    auto sequence=rd32(b.data()+8);
    auto flags=b[7]&7;
    if(n.state==ExStart){
        if(flags==7&&b.size()==12&&key.second>rid){
            n.primary=false;n.serial=sequence;
        }else if((flags&5)==0&&key.second<rid&&sequence==n.serial){
            n.primary=true;
        }else return;
        for(auto& [k,l]:database)if(k.scope(line.cfg.area,i)&&allows(line.cfg.area,k.type)&&age(l)<maxAge){
            auto h=instance(l);h.resize(20);n.summary.push_back(std::move(h));
        }
        transition(key,Exchange);
    }else if(n.state!=Exchange||(flags&4)||bool(flags&1)==n.primary||
             sequence!=(n.primary?n.serial:n.serial+1)){
        transition(key,ExStart);return;
    }
    n.lastIn=b;
    for(size_t off=12;off<b.size();off+=20){
        auto h=b.data()+off;
        if(!validHeader(h)){++stats.bad;transition(key,ExStart);return;}
        auto k=o6::key(line.cfg.area,i,h);
        if(!allows(line.cfg.area,k.type)){++stats.badArea;transition(key,ExStart);return;}
        auto local=database.find(k);
        if(local==database.end()||compare(h,instance(local->second,false).data())>0){
            if(n.wanted.size()>=limit){transition(key,ExStart);return;}
            n.wanted[k]=Bytes(h,h+20);
        }
    }
    if(!n.primary){n.serial=sequence;describe(key);}
    if(!(n.lastOut[7]&2)&&!(flags&2))transition(key,n.wanted.empty()?Full:Loading);
    else if(n.primary){++n.serial;describe(key);}
}
void Ospf6::requests(Peer key){
    auto& n=neighbors.at(key);int i=key.first;
    if(n.wanted.empty()){transition(key,Full);return;}
    auto& line=lines.at(i);Bytes body;
    n.outstanding.clear();
    for(auto& [k,_]:n.wanted){
        if(body.size()+12+56>line.mtu)break;
        n.outstanding.insert(k);add16(body,0);add16(body,k.type);add32(body,k.id);add32(body,k.adv);
    }
    send(i,3,body,n.source);
    n.req=ip.now()+line.cfg.retry*SEC;wake(n.req);
}
void Ospf6::request(Peer key,const uint8_t* p,size_t len){
    if(!len||len%12||neighbors.at(key).state<Exchange)return;
    auto& n=neighbors.at(key);int i=key.first;
    auto area=lines.at(i).cfg.area;
    for(size_t pos=0;pos<len;pos+=12){
        auto k=o6::key(area,i,p+pos);
        if(!allows(area,k.type)){++stats.badArea;transition(key,ExStart);return;}
        auto it=database.find(k);
        if(it==database.end()){transition(key,ExStart);return;}
        send(i,4,oneUpdate(instance(it->second)),n.source);
    }
}
