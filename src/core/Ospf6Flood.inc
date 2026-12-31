// LS Update, explicit and implicit ACKs, scoped flooding and LS age.
namespace {
constexpr uint32_t firstSequence=0x80000001u,maxSequence=0x7fffffffu;
}
int Ospf6::age(const Advertisement& item)const{
    return int(std::min<Ns>(maxAge,rd16(item.wire.data())+(ip.now()-item.install)/SEC));
}
Bytes Ospf6::instance(const Advertisement& item,bool transmit)const{
    auto raw=item.wire;wr16(raw.data(),uint16_t(std::min(maxAge,age(item)+(transmit?1:0))));
    return raw;
}
void Ospf6::ack(Peer key,const uint8_t* p,size_t n){
    auto& peer=neighbors.at(key);
    if(!n||n%20||peer.state<Exchange)return;
    for(size_t off=0;off<n;off+=20){
        auto h=p+off;
        auto k=o6::key(lines.at(key.first).cfg.area,key.first,h);
        auto it=peer.pending.find(k);
        if(it!=peer.pending.end()&&!compare(h,it->second.wire.data())){
            peer.pending.erase(it);
            if(k.adv==rid&&rd16(h)==maxAge&&rd32(h+12)==maxSequence)schedule();
        }
    }
}
void Ospf6::flood(Key k,const Bytes& b,Peer from){
    auto body=oneUpdate(b);
    for(auto& [i,l]:lines){
        if(!l.active||!k.scope(l.cfg.area,i)||!allows(l.cfg.area,k.type)||l.cfg.passive)continue;
        if(i==from.first&&(l.cfg.point||l.dr!=rid||from.second==l.bdr))continue;
        bool needed=false;
        for(auto& [key,neighbor]:neighbors){
            if(key.first!=i||from==key||neighbor.state<Exchange)continue;
            auto prior=neighbor.pending.find(k);
            if(prior==neighbor.pending.end()){
                if(neighbor.pending.size()>=limit)continue;
            }else if(compare(b.data(),prior->second.wire.data())<0)continue;
            auto dueAt=ip.now()+l.cfg.retry*SEC;
            neighbor.pending[k]={b,dueAt};wake(dueAt);needed=true;
        }
        if(needed)send(i,4,body);
    }
}
void Ospf6::flush(Key k){
    auto it=database.find(k);
    if(it==database.end())return;
    auto b=it->second.wire;wr16(b.data(),maxAge);flood(k,b);database.erase(it);
}
void Ospf6::originate(Key k,const Bytes& body){
    auto it=database.find(k);
    if(it==database.end()&&database.size()>=limit)return;
    owned.insert(k);
    if(it!=database.end()&&age(it->second)<refreshAt&&it->second.wire.size()==body.size()+20&&
       std::equal(body.begin(),body.end(),it->second.wire.begin()+20))return;
    if(it!=database.end()){
        const auto dueAt=it->second.install+ospf_wire::minInterval*SEC;
        if(ip.now()<dueAt){
            if(!calculate||calculate>dueAt)calculate=dueAt;
            wake(calculate);
            return;
        }
    }
    // RFC 5340 §4.4 retains the signed sequence space of RFC 2328 §12.1.6.
    // Zero is a valid instance. At the positive limit, flush the last
    // instance and await every acknowledgment before issuing a new one.
    auto seq=firstSequence;
    auto previous=sequences.find(k);
    if(previous!=sequences.end()){
        if(previous->second==maxSequence){
            if(it!=database.end()){flush(k);schedule();return;}
            for(const auto& [id,peer]:neighbors){
                if(peer.state==Exchange||peer.state==Loading)return;
                auto pending=peer.pending.find(k);
                if(pending!=peer.pending.end()&&rd32(pending->second.wire.data()+12)==maxSequence)return;
            }
        }else seq=previous->second+1;
    }
    sequences[k]=seq;
    auto wire=lsa(k,seq,body);
    database[k]={wire,ip.now()};wr16(wire.data(),1);flood(k,wire);
    wake(ip.now()+refreshAt*SEC);
}
void Ospf6::update(Peer source,const uint8_t* p,size_t n){
    auto& peer=neighbors.at(source);auto i=source.first;
    if(n<4||peer.state<Exchange)return;
    auto area=lines.at(i).cfg.area;auto count=rd32(p);
    if(!count||count>(n-4)/24){++stats.bad;return;}
    size_t off=4;
    for(unsigned a=0;a<count;++a){
        if(n-off<20){++stats.bad;return;}
        auto len=rd16(p+off+18);
        if(len<24||len>n-off){++stats.bad;return;}
        off+=len;
    }
    if(off!=n){++stats.bad;return;}
    Bytes reply;
    for(off=4;off<n;){
        auto h=p+off;auto len=rd16(h+18);off+=len;
        if(!valid(h,len)){
            ++stats.bad;
            if(!ospf_wire::validChecksum(h,len))++stats.badChecksum;
            note(i,"Неверная длина, структура или контрольная сумма LSA.");continue;
        }
        auto k=o6::key(area,i,h);
        // Check the receiving area before the database lookup. AS-scoped
        // keys have area 0 even when the packet arrived from a stub.
        if(!allows(area,k.type)){++stats.badArea;continue;}
        auto wanted=peer.wanted.find(k);
        if(wanted!=peer.wanted.end()&&compare(h,wanted->second.data())<0){
            transition(source,ExStart);return;
        }
        auto current=database.find(k);
        auto newer=current==database.end()?1:compare(h,instance(current->second,false).data());
        if(newer>0&&current!=database.end()&&k.adv!=rid&&
           ip.now()<current->second.install+ospf_wire::minArrival*SEC)continue;
        if(wanted!=peer.wanted.end()){
            peer.outstanding.erase(k);peer.wanted.erase(wanted);
        }
        auto pending=peer.pending.find(k);
        if(pending!=peer.pending.end()&&compare(h,pending->second.wire.data())>=0){
            peer.pending.erase(pending);
            if(k.adv==rid&&rd16(h)==maxAge&&rd32(h+12)==maxSequence)schedule();
        }
        if(newer<0){send(i,4,oneUpdate(instance(current->second)),peer.source);continue;}
        if(reply.size()+20+56>lines.at(i).mtu){
            send(i,5,reply,peer.source);reply.clear();
        }
        reply.insert(reply.end(),h,h+20);
        if(!newer)continue;
        auto withdraw=rd16(h)==maxAge;
        if(k.adv==rid){
            // A neighbor may remember our pre-restart instance. Take the next
            // sequence number or flush an advertisement no longer originated.
            auto last=sequences.find(k);
            if(last!=sequences.end()&&int32_t(last->second)>int32_t(rd32(h+12)))continue;
            sequences[k]=rd32(h+12);
            if(owned.count(k)){
                // Preserve the exact retained instance, including its body and
                // checksum. Rebuild the replacement from local configuration.
                if(!withdraw&&rd32(h+12)==maxSequence){
                    Bytes last(h,h+len);wr16(last.data(),maxAge);flood(k,last);
                }
                database.erase(k);schedule();
            }
            else if(!withdraw){Bytes b(h,h+len);wr16(b.data(),maxAge);flood(k,b);}
            continue;
        }
        if(current==database.end()&&(withdraw||database.size()>=limit))continue;
        Bytes b(h,h+len);
        if(withdraw)database.erase(k);
        else{
            database[k]={b,ip.now()};
            wake(ip.now()+(maxAge-rd16(h))*SEC);
        }
        wr16(b.data(),uint16_t(std::min(maxAge,int(rd16(h))+1)));
        flood(k,b,source);schedule();
    }
    if(!reply.empty())send(i,5,reply,peer.source);
    if(peer.state==Loading&&peer.outstanding.empty())requests(source);
}
