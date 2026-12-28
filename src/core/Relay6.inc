// DHCPv6 subnet selection and forwarding over the ordinary IPv6 data path.
// No out-of-band return channel. NDP, ACLs in transit, TTL and MTU still apply.
bool Stack::configurePool(Config cfg){
    if(!prefixError(-1,cfg).empty()||!cfg.ip.usable()||cfg.ip.local()||cfg.prefix!=64||cfg.ip.network(64)!=cfg.ip||
       cfg.first<1||cfg.last<cfg.first||cfg.last>65535||cfg.last-cfg.first>=4096||
       cfg.lifetime<30||cfg.lifetime>604800||cfg.dhcpPreference<0||cfg.dhcpPreference>255||
       (!cfg.dns.empty()&&(!cfg.dns.usable()||cfg.dns.local()))||
       (!remotePools.count(cfg.ip)&&remotePools.size()>=256))return false;
    cfg.advertise=Stateful;cfg.relay={};
    auto& p=remotePools[cfg.ip];p.cfg=cfg;
    trimLeases(p,cfg);arm(MS);return true;
}
void Stack::trimLeases(Bindings& p,const Config& cfg){
    for(auto it=p.prefixes.begin();it!=p.prefixes.end();){
        if(!cfg.pdPool.accepts(it->first.first,it->first.second))it=p.prefixes.erase(it);else ++it;
    }
    auto inside=[&](Address a){
        int n=rd16(a.b.data()+14);
        return a!=cfg.ip&&a.network(112)==cfg.ip.network(64)&&n>=cfg.first&&n<=cfg.last;
    };
    for(auto it=p.pool.begin();it!=p.pool.end();){
        if(!inside(it->second.ip))it=p.pool.erase(it);else ++it;
    }
    for(auto it=p.declined.begin();it!=p.declined.end();){
        if(!inside(it->first))it=p.declined.erase(it);else ++it;
    }
    expireLeases(p);
}
void Stack::expireLeases(Bindings& p){
    for(auto it=p.prefixes.begin();it!=p.prefixes.end();){
        auto end=it->second.expires;
        if(end&&end<=now())it=p.prefixes.erase(it);
        else{delayUntil(end);++it;}
    }
    for(auto it=p.pool.begin();it!=p.pool.end();){
        if(it->second.expires<=now())it=p.pool.erase(it);
        else{delayUntil(it->second.expires);++it;}
    }
    for(auto it=p.declined.begin();it!=p.declined.end();){
        if(it->second<=now())it=p.declined.erase(it);
        else{delayUntil(it->second);++it;}
    }
}
void Stack::relayDrop(const std::string& reason){
    relayReason=reason;++relayErrors;++discards;node.decision="DHCPv6 Relay · "+reason;
}
bool Stack::sendRelay(Address dst,Address src,const Bytes& data,bool client,int port){
    if(data.empty()||data.size()>65527||!dst.usable()||owns(dst))return false;
    auto r=lookup(dst,port);if(!r)return false;
    if(src.empty())src=sourceFor(r->port,dst);
    if(!src.usable()||src.local()!=dst.local()||!owns(src))return false;
    Bytes udp(8);wr16(udp.data(),547);wr16(udp.data()+2,client?546:547);
    wr16(udp.data()+4,uint16_t(data.size()+8));
    udp.insert(udp.end(),data.begin(),data.end());
    auto wire=Header{src,dst,UDP,64}.packet(std::move(udp));
    if(wire.empty())return false;
    Address next=r->gateway.empty()?dst:r->gateway;
    auto mtu=pathMtu(r->port,dst);
    if(wire.size()<=mtu)return output(r->port,next,wire);
    auto parts=FragmentQueue::split(wire,mtu,++fragmentId);
    if(parts.empty())return false;
    ++fragmented;
    for(auto& part:parts)if(!output(r->port,next,part))return false;
    return true;
}
void Stack::relayForward(int i,const Header& h,const uint8_t* bytes,size_t size,Mac src,bool nested){
    auto& p=ports.at(i);auto dst=p.cfg.relay;
    if(!dst.usable()||dst.local()||!h.src.usable()||!p.owns(p.cfg.ip))
        return relayDrop("Проверьте адреса входного порта и сервера.");
    Relay r;r.peer=h.src;add32(r.interfaceId,uint32_t(i+1));
    if(nested){
        auto m=Relay::parse(bytes,size);
        if(!m||m->type!=12)return relayDrop("Неверный Relay-forward.");
        if(m->hops>=Relay::limit)return relayDrop("Достигнут предел переходов между агентами.");
        r.hops=m->hops+1;
        if(h.src.local())r.link=p.cfg.ip;
    }else{
        if(!h.src.local()||size<4||bytes[0]==12||bytes[0]==13||bytes[0]==2||bytes[0]==7)
            return relayDrop("Ожидается запрос клиента с локального адреса.");
        r.link=p.cfg.ip;
        if(auto d=Dhcp::parse(bytes,size);d&&!d->pd.empty())prefixRequest(p,*d,h.src,src);
        if(!src.isZero()&&!src.isMulticast()){
            add16(r.linkLayer,1); // RFC 6939, Ethernet
            r.linkLayer.insert(r.linkLayer.end(),src.b.begin(),src.b.end());
        }
    }
    r.inner.assign(bytes,bytes+size);
    if(!sendRelay(dst,{},r.encode()))return relayDrop("Проверьте маршрут и адрес источника до "+dst.str()+".");
    ++relayRequests;node.decision="DHCPv6 · Relay-forward к "+dst.str()+", переход "+std::to_string(r.hops)+".";
}
void Stack::relayAnswer(int i,const Header& h,const uint8_t* bytes,size_t size){
    auto r=Relay::parse(bytes,size);
    if(!r||!h.src.usable()||r->hops>Relay::limit)return relayDrop("Неверное сообщение агента.");
    if(r->type==13)return relayReturn(h,*r);
    // Keep only the return path and the opaque options to echo. Nested
    // Relay Message fields may contain unknown client options.
    std::vector<Relay> path;
    Bytes data;
    for(;;){
        data=std::move(r->inner);
        r->linkLayer.clear();
        path.push_back(std::move(*r));
        if(data[0]!=12)break;
        if(path.size()>Relay::limit)return relayDrop("Слишком много вложенных агентов.");
        r=Relay::parse(data.data(),data.size());
        if(!r||r->hops>=Relay::limit)return relayDrop("Неверный вложенный запрос.");
    }
    auto link=path.back().link;
    auto found=remotePools.find(link.network(64));
    if(found==remotePools.end())return relayDrop("Нет пула для сети "+link.network(64).str()+"/64.");
    auto d=Dhcp::parse(data.data(),data.size());
    if(!d)return relayDrop("Повреждён запрос клиента.");
    auto& pool=found->second;
    auto reply=makeLease(i,*d,pool,pool.cfg,link);
    if(!reply)return;
    data=reply->encode(true);
    for(auto it=path.rbegin();it!=path.rend();++it){
        it->type=13;it->inner=std::move(data);
        data=it->encode();
        if(data.empty())return relayDrop("Ответ не помещается в датаграмму.");
    }
    if(!sendRelay(h.src,h.dst,data,false,h.src.local()?i:-1))
        return relayDrop("Нет обратного маршрута к агенту "+h.src.str()+".");
    ++pool.answers;
    node.decision+=" Возвращаем ответ через "+h.src.str()+".";
}
void Stack::relayReturn(const Header& h,const Relay& message){
    int port=-1;
    if(!message.interfaceId.empty()){
        if(message.interfaceId.size()==4){
            auto id=rd32(message.interfaceId.data());
            if(id&&id<=node.ports.size())port=int(id-1);
        }
    }else if(!message.link.empty()){
        for(auto& [i,p]:ports)if(p.owns(message.link)){port=i;break;}
    }
    if(!forwarding||!ports.count(port)||!online(port))return relayDrop("Не определён порт для ответа.");
    auto& p=ports.at(port);
    bool innerRelay=message.inner[0]==13;
    if(h.src!=p.cfg.relay||(!message.link.empty()&&!p.owns(message.link))||
       (!innerRelay&&message.inner[0]!=7&&message.inner[0]!=2))
        return relayDrop("Источник, сеть или тип ответа не соответствует настройке.");
    // Send the original message without re-encoding. An upstream relay
    // uses its own downstream address to reach the preceding relay.
    Address src=message.peer.local()?p.link():p.cfg.ip;
    if(!sendRelay(message.peer,src,message.inner,!innerRelay,port))
        return relayDrop("Адрес получателя недоступен через указанный порт.");
    if(!innerRelay&&message.peer.local()&&message.inner[0]==7&&!p.pendingPd.empty()){
        if(auto d=Dhcp::parse(message.inner.data(),message.inner.size()))prefixReply(p,*d,message.peer);
    }
    ++relayReplies;node.decision="DHCPv6 · "+std::string(dhcpName(message.inner[0]))+
            " через "+node.ports[port]->name+" к "+message.peer.str()+".";
}
