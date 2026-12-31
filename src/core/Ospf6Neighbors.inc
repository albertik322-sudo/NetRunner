// RFC 5340 §§4.2, 4.3. All routers listen on ff02::5. Only DR and BDR
// receive ff02::6. Unlike OSPFv2, DR and BDR fields carry router IDs.
bool Ospf6::joined(int i,Address group)const{
    auto pos=lines.find(i);
    if(!process||!ip.forwarding||pos==lines.end()||!pos->second.active||pos->second.cfg.passive)return false;
    auto& l=pos->second;
    return group==allSpf||(group==allDr&&(l.dr==rid||l.bdr==rid));
}
void Ospf6::send(int i,int type,const Bytes& body,Address dst){
    auto& line=lines.at(i);
    if(!line.active||line.cfg.passive||!ip.online(i)||body.size()>65519)return;
    if(line.cfg.point||type==1)dst=allSpf;
    if(dst.empty())dst=(line.dr==rid||line.bdr==rid)?allSpf:allDr;
    Header h{line.address,dst,protocol,1};h.traffic=0xc0;
    auto p=packet(h,uint8_t(type),rid,line.cfg.area,uint8_t(line.cfg.instance),body);
    if(p.size()<=line.mtu){
        if(ip.output(i,dst,p))++stats.sent[type];
        return;
    }
    // DD, LS requests, ACKs and router prefixes are paged at source. An
    // individual network LSA or Hello cannot be paged (RFC 5340 A.1).
    auto parts=FragmentQueue::split(p,line.mtu,++ip.fragmentId);
    if(parts.empty())return;
    ++ip.fragmented;
    for(auto& part:parts)if(!ip.output(i,dst,part))return;
    ++stats.sent[type];
}
void Ospf6::hello(int i){
    auto& line=lines.at(i);auto& cfg=line.cfg;
    Bytes b;add32(b,interfaceId(i));add32(b,(uint32_t(cfg.priority)<<24)|areaOptions(cfg.area));
    add16(b,uint16_t(cfg.hello));add16(b,uint16_t(cfg.dead));add32(b,line.dr);add32(b,line.bdr);
    for(auto& [key,peer]:neighbors)if(key.first==i)add32(b,key.second);
    send(i,1,b);line.hello=ip.now()+cfg.hello*SEC;wake(line.hello);
}
void Ospf6::receive(int i,const Header& h,const uint8_t* p,size_t n){
    if(!process||!lines.count(i)||!ip.forwarding)return;
    auto& l=lines.at(i);
    if(!l.active||l.cfg.passive||!(joined(i,h.dst)||h.dst==l.address))return;
    if(!h.src.local()||h.hops!=1||n>65535||n<16||p[0]!=3||p[1]<1||p[1]>5||rd16(p+2)!=n){
        ++stats.bad;note(i,"Проверьте длину пакета, Hop Limit и адрес канала.");return;
    }
    if(h.sum(p,n)){++stats.badChecksum;note(i,"Не совпала контрольная сумма пакета.");return;}
    uint32_t id=rd32(p+4);
    if(!id||id==rid||h.src==l.address){
        ++stats.badId;note(i,"Укажите разные Router ID и адреса канала на соседних устройствах.");return;
    }
    if(l.cfg.area!=rd32(p+8)){
        ++stats.badArea;note(i,"На двух концах линии должны совпадать номера области.");return;
    }
    if(p[14]!=l.cfg.instance){
        ++stats.badInstance;note(i,"Выберите одинаковый Instance ID на этой линии.");return;
    }
    auto type=p[1];p+=16;n-=16;
    Peer key{i,id};
    ip.node.decision=std::string("OSPFv3 · ")+messageName(type)+" от "+Ipv4(id).str()+".";
    if(type==1){
        if(n<20||(n%4)){++stats.bad;return;}
        // The E/N bits distinguish normal, stub and NSSA Hellos. NSSA
        // is not supported and must never be treated as ordinary stub.
        if((p[7]&0x0a)!=(areaOptions(l.cfg.area)&0x0a)){
            ++stats.badArea;note(i,"Согласуйте тип области OSPFv3 (stub) на обоих концах линии.");return;
        }
        if(rd16(p+8)!=l.cfg.hello||rd16(p+10)!=l.cfg.dead){
            ++stats.badTime;note(i,"Согласуйте интервалы Hello и Dead на обоих концах линии.");return;
        }
        ++stats.received[type];hear(key,h.src,p,n);return;
    }
    auto peer=neighbors.find(key);
    if(peer==neighbors.end()||peer->second.source!=h.src)return;
    ++stats.received[type];
    switch(type){
        case 2:description(key,Bytes(p,p+n));break;
        case 3:request(key,p,n);break;
        case 4:update(key,p,n);break;
        case 5:ack(key,p,n);break;
    }
}
void Ospf6::hear(Peer key,Address source,const uint8_t* p,size_t n){
    auto [i,id]=key;
    auto& line=lines.at(i);
    bool two=false;
    for(size_t off=20;off<n;off+=4)if(rd32(p+off)==rid)two=true;
    bool first=!neighbors.count(key);
    if(first&&neighbors.size()>=2048)return;
    auto& peer=neighbors[key];
    if(!first&&source!=peer.source){
        ++stats.badId;note(i,"Два разных соседа используют Router ID "+Ipv4(id).str()+".");return;
    }
    auto dr=rd32(p+12),bdr=rd32(p+16);
    bool vote=dr!=peer.dr||bdr!=peer.bdr||peer.priority!=p[4];
    bool contact=first||rd32(p)!=peer.interfaceId||two!=(peer.state>=TwoWay);
    peer.expiry=ip.now()+line.cfg.dead*SEC;peer.source=source;
    peer.interfaceId=rd32(p);peer.priority=p[4];peer.dr=dr;peer.bdr=bdr;wake(peer.expiry);
    if(contact){
        transition(key,two?TwoWay:Init);
        // Share an accelerated greeting among neighbors discovered together.
        // On a large LAN replying to each arrival would multiply broadcasts.
        // A returning point-to-point peer may not be in TwoWay yet. Send
        // our Hello before sending the first DD so it can process that DD.
        if(line.cfg.point||(first&&two))hello(i);
        else if(!line.hello||line.hello>ip.now()+MS){
            line.hello=ip.now()+MS;wake(line.hello);
        }
    }
    if(line.wait&&two&&(id==bdr||(id==dr&&!bdr))){line.wait=0;vote=true;}
    if(contact||vote)election(i);
}
void Ospf6::election(int i){
    auto& l=lines.at(i);
    if(!l.active||l.cfg.passive||l.wait)return;
    if(!l.cfg.point){
        auto old=std::make_pair(l.dr,l.bdr);
        for(int round=0;round<2;++round){
            std::pair<unsigned,uint32_t> dr{},bdr{},other{};
            auto vote=[&](uint32_t id,unsigned priority,uint32_t current,uint32_t backup){
                if(!priority)return;
                auto& slot=current==id?dr:backup==id?bdr:other;
                slot=std::max(slot,std::make_pair(priority,id));
            };
            vote(rid,unsigned(l.cfg.priority),l.dr,l.bdr);
            for(auto& [k,r]:neighbors)if(k.first==i&&r.state>=TwoWay)vote(k.second,r.priority,r.dr,r.bdr);
            if(!bdr.second)bdr=other;
            if(!dr.second)dr=bdr;
            if(bdr==dr)bdr={};
            bool again=(l.dr==rid)!=(dr.second==rid)||(l.bdr==rid)!=(bdr.second==rid);
            l.dr=dr.second;l.bdr=bdr.second;
            if(!again)break;
        }
        if(std::make_pair(l.dr,l.bdr)!=old){hello(i);schedule();}
    }
    for(auto& [k,r]:neighbors)if(k.first==i&&r.state>=TwoWay){
        bool needed=l.cfg.point||l.dr==rid||l.bdr==rid||l.dr==k.second||l.bdr==k.second;
        if(needed&&r.state==TwoWay)transition(k,ExStart);
        else if(!needed&&r.state>TwoWay)transition(k,TwoWay);
    }
}
