// DHCPv6-PD, RFC 9915. The client never assigns the delegated aggregate
// to the WAN. A /64 goes to each selected downstream link, after DAD.
static Address subprefix(Address net,int bits,uint32_t index){
    for(int bit=bits-1;index&&bit>=0;--bit,index>>=1)
        if(index&1)net.b[bit/8]|=uint8_t(128u>>(bit%8));
    return net;
}
static Bytes pdKey(const Bytes& duid,uint32_t iaid){
    auto id=duid;add32(id,iaid);return id;
}
static bool overlaps(const PrefixPool& a,const PrefixPool& b){
    return a.valid()&&b.valid()&&a.network.contains(b.network,std::min(a.bits,b.bits));
}
static uint32_t secondsLeft(Ns now,Ns end,uint32_t cap){
    return !end?cap:end<=now?0:uint32_t(std::min<Ns>((end-now)/SEC,cap));
}
std::string Stack::prefixError(int i,const Config& cfg)const{
    auto& pool=cfg.pdPool;
    if(i>=0&&cfg.mode==Off)return {};
    if(cfg.dhcpTimers&&!cfg.dhcpTimers->fits(cfg.lifetime))
        return "Проверьте сроки DHCPv6. Требуется 0 < T1 < T2 < предпочтительный срок ≤ срок действия.";
    if(!pool.enabled()&&cfg.pdName.empty()&&cfg.pdFrom.empty()&&!cfg.pdGuard)return {};
    if(i>=0&&(node.kind!=Node::Kind::Router||loopback(i)))return "Для делегирования выберите порт маршрутизатора.";
    if(pool.enabled()){
        if(!pool.valid())return "Задайте сеть /32…/64 и длину выдаваемого блока. В пуле может быть до 4096 блоков.";
        if((i>=0&&cfg.mode!=Manual)||!cfg.relay.empty()||pool.network.contains(cfg.ip,pool.bits)||
            cfg.lifetime<30||cfg.lifetime>604800)
            return "Пулу нужен отдельный диапазон за пределами сети порта и срок от 30 секунд до недели.";
        for(auto& [j,p]:ports)if(j!=i){
            if(overlaps(pool,p.cfg.pdPool)||(p.cfg.mode==Manual&&pool.network.contains(p.cfg.ip,pool.bits)))
                return "Диапазон пересекается с сетью или пулом другого порта.";
        }
        for(auto& [net,p]:remotePools)if((i>=0||net!=cfg.ip)&&overlaps(pool,p.cfg.pdPool))
            return "Диапазон пересекается с другим пулом для агента.";
    }
    if(cfg.pdGuard&&!pool.enabled()&&cfg.relay.empty())return "Проверка источника требует пула или агента DHCPv6.";
    if(cfg.pdName.empty()&&cfg.pdFrom.empty())return {};
    auto& label=cfg.pdName.empty()?cfg.pdFrom:cfg.pdName;
    if(label.size()>32||std::any_of(label.begin(),label.end(),[](unsigned char c){return c<=32||c==127;}))
        return "Введите короткое имя блока без пробелов.";
    if(i<0||pool.enabled()||!cfg.relay.empty()||(!cfg.pdName.empty()&&!cfg.pdFrom.empty()))
        return "У порта может быть только одна роль DHCPv6-PD.";
    if(!cfg.pdName.empty()&&(cfg.advertise||(cfg.pdHint&&(cfg.pdHint<32||cfg.pdHint>64))))
        return "Для внешнего порта отключите свои RA и укажите желаемую длину /32…/64.";
    if(!cfg.pdFrom.empty()&&(cfg.mode!=Local||cfg.advertise!=Slaac))
        return "Для внутреннего порта выберите локальный адрес и объявления SLAAC.";
    for(auto& [j,p]:ports)if(j!=i){
        if(!cfg.pdName.empty()&&cfg.pdName==p.cfg.pdName)return "На другом внешнем порту уже есть блок с таким именем.";
        if(!cfg.pdFrom.empty()&&cfg.pdFrom==p.cfg.pdFrom&&cfg.pdIndex==p.cfg.pdIndex)
            return "Эту подсеть уже использует соседний порт. Выберите другой номер.";
    }
    return {};
}
void Stack::leasePrefixes(const Dhcp& d,Dhcp& reply,Bindings& p,const Config& cfg,Address peer,Mac src){
    auto& range=cfg.pdPool;
    expireLeases(p);
    for(auto& query:d.pd){
        auto id=pdKey(d.client,query.iaid);
        reply.pd.push_back({query.iaid,0,0,0,{}});
        auto& a=reply.pd.back();
        auto it=std::find_if(p.prefixes.begin(),p.prefixes.end(),[&](auto& kv){return kv.second.id==id;});
        bool known=it!=p.prefixes.end(),bound=known&&!it->second.offered;
        auto requested=[&](const Block& block){
            for(auto& h:query.prefixes)if(h.network==block.first&&h.bits==block.second)return true;
            return false;
        };
        if(d.type==8){
            if(!bound||!requested(it->first))a.status=3;
            else p.prefixes.erase(it);
            continue;
        }
        if((d.type==5||d.type==6)&&!bound&&!query.prefixes.empty()&&!query.prefixes.front().network.empty()){
            a.status=3;continue; // recover a lost binding by Request
        }
        if(!range.valid()){a.status=6;continue;}
        Address net;
        if(known)net=it->first.first;
        else{
            for(auto& hint:query.prefixes)
                if(range.accepts(hint.network,hint.bits)&&!p.prefixes.count({hint.network,hint.bits})){
                    net=hint.network;break;
                }
            for(unsigned index=0;net.empty()&&index<(1u<<(range.length-range.bits));++index){
                auto candidate=subprefix(range.network,range.length,index);
                if(!p.prefixes.count({candidate,range.length}))net=candidate;
            }
        }
        if(net.empty()){a.status=6;continue;}
        const auto times=cfg.leaseTimers();
        a.t1=times.t1;a.t2=times.t2;
        if(d.type==5||d.type==6||d.type==3){
            for(auto& h:query.prefixes)if(h.network.usable()&&
                (h.network!=net||h.bits!=range.length)&&h.bits)
                a.prefixes.push_back({h.network,h.bits,0,0});
        }
        a.prefixes.push_back({net,range.length,times.preferred,cfg.lifetime});
        // Advertising never changes the active next hop or extends a lease.
        if(d.type!=1||!bound)
            p.prefixes[{net,range.length}]={id,peer,src,now()+seconds(d.type==1?60:cfg.lifetime),d.type==1};
    }
    node.decision=reply.pd.front().status?"DHCPv6-PD · код "+std::to_string(reply.pd.front().status)+".":
        d.type==8?"DHCPv6-PD · блок освобождён.":"DHCPv6-PD · "+std::string(d.type==1?"предложен ":"выдан ")+
        reply.pd.front().prefixes.back().str()+".";
    arm(MS);
}
// RFC 8987. Track each client exchange on the access relay. Never use
// Advertise, an unmatched Reply or a downstream relay as a client binding.
void Stack::prefixRequest(PortState& p,const Dhcp& d,Address peer,Mac src){
    if(d.client.empty()||src.isZero()||src.isMulticast())return;
    if(d.type!=3&&d.type!=5&&d.type!=6&&d.type!=8)return;
    for(auto& q:d.pd){
        auto id=pdKey(d.client,q.iaid);
        if(d.type==8){
            for(auto it=p.prefixes.begin();it!=p.prefixes.end();){
                auto& b=it->second;
                if(b.id==id&&b.mac==src&&b.via==peer)it=p.prefixes.erase(it);else ++it;
            }
            p.pendingPd.erase(id);
        }else if(p.pendingPd.size()<4096||p.pendingPd.count(id)){
            p.pendingPd[id]={d.xid,peer,src,now()+60*SEC};arm(60*SEC);
        }
    }
}
void Stack::prefixReply(PortState& p,const Dhcp& d,Address peer){
    if(d.type!=7||d.client.empty()||d.server.empty())return;
    // NoAddrsAvail concerns addresses. A successful IA_PD in that same
    // Reply still needs its return route and source guard on the relay.
    if(d.messageStatus&&d.messageStatus!=2)return;
    for(auto& a:d.pd){
        auto id=pdKey(d.client,a.iaid);
        auto it=p.pendingPd.find(id);
        if(it==p.pendingPd.end())continue;
        auto& pending=it->second;
        if(pending.peer!=peer||pending.until<=now()||pending.xid!=d.xid)continue;
        if(!a.status)for(auto& block:a.prefixes){
            if(block.bits<1||!block.network.usable()||block.network.local())continue;
            Block key{block.network,block.bits};
            auto old=p.prefixes.find(key);
            if(!block.valid){
                if(old!=p.prefixes.end()&&old->second.id==id)p.prefixes.erase(old);
            }else if(old!=p.prefixes.end()||p.prefixes.size()<4096){
                auto expires=until(now(),block.valid);
                p.prefixes[key]={id,peer,pending.mac,expires,false};
                delayUntil(expires);
            }
        }
        p.pendingPd.erase(it);
    }
}
bool Stack::prefixAllowed(int i,Address address,Mac src){
    auto& p=ports.at(i);
    if(!p.cfg.pdGuard||address.empty()||address.local()||p.cfg.ip.contains(address,p.cfg.prefix))return true;
    for(auto& [key,v]:p.prefixes)if(!v.offered&&v.mac==src&&(!v.expires||v.expires>now())&&
        key.first.contains(address,key.second))return true;
    ++p.guardDrops;++discards;
    node.decision="DHCPv6-PD · адрес "+address.str()+" не входит в блок, выданный этому клиенту.";
    return false;
}
static bool activeLan(const PortState& p,Ns at){
    if(!p.lan.live(at))return false;
    for(auto& a:p.addresses)if(a.origin==Delegated&&a.ready()&&a.ip.network(64)==p.lan.network)return true;
    return false;
}
void Stack::syncDelegated(){
    for(auto it=advertised.begin();it!=advertised.end();){
        if(it->second<=now())it=advertised.erase(it);else ++it;
    }
    for(auto& [i,lan]:ports)if(!lan.cfg.pdFrom.empty()){
        for(auto it=lan.withdrawn.begin();it!=lan.withdrawn.end();){
            if(it->second<=now())it=lan.withdrawn.erase(it);else{delayUntil(it->second);++it;}
        }
        Delegation next;
        bool routed=false;
        for(auto& [j,wan]:ports)if(wan.cfg.pdName==lan.cfg.pdFrom){
            auto& block=wan.client.pd;
            if(!block.live(now()))break;
            if(block.bits>64||(block.bits>32&&lan.cfg.pdIndex>=(1u<<(64-block.bits))))break;
            next={subprefix(block.network,64,lan.cfg.pdIndex),64,block.preferred,block.valid};
            if(wan.online&&forwarding){
                routed=!wan.cfg.gateway.empty()||!wan.routers.empty();
                if(!routed)for(auto& s:statics)if(!s.bits&&s.port==j){routed=true;break;}
            }
            break;
        }
        auto& old=lan.lan;
        bool changed=old.network!=next.network||old.valid!=next.valid||old.preferred!=next.preferred||routed!=lan.routed;
        if(old.bits&&old.network!=next.network){
            // Preserve a stale PIO long enough to reach sleeping clients.
            if(lan.withdrawn.size()>=24)lan.withdrawn.erase(lan.withdrawn.begin());
            lan.withdrawn[old.network]=now()+5400*SEC;
            auto& list=lan.addresses;
            list.erase(std::remove_if(list.begin(),list.end(),[](auto& a){return a.origin==Delegated;}),list.end());
        }
        lan.lan=next;lan.routed=routed;
        if(next.bits&&lan.online){
            lan.withdrawn.erase(next.network);
            auto gateway=next.network;gateway.b[15]=1;
            add(i,gateway,64,Delegated,next.preferred,next.valid);
        }
        if(changed&&lan.online)lan.raDue=lan.raLast?std::max(now(),lan.raLast+3*SEC):now();
    }
}
// RFC 9915 §18.2. A CE uses one transaction for IA_NA and IA_PD. A
// usable delegation remains valid even when there is no WAN address.
static Ns soonest(Ns a,Ns b){return !a?b:!b?a:std::min(a,b);}
void Stack::delegatedRequest(int i,Dhcp& d){
    auto& p=ports.at(i);auto& c=p.client;
    if(d.type==11||d.type==9)return;
    d.ia=d.type==8?!c.ip.empty():p.cfg.mode==Managed||
        (p.cfg.mode==Automatic&&p.managed)||!c.ip.empty();
    c.requestAddress=d.ia;
    if(d.type==8&&!c.pd.live(now()))return;
    IaPd request;request.iaid=i+1;
    if(d.type==3&&!c.offer.network.empty())request.prefixes.push_back({c.offer.network,c.offer.bits});
    else if(c.pd.live(now()))request.prefixes.push_back({c.pd.network,c.pd.bits});
    else if((d.type==1||d.type==3)&&p.cfg.pdHint){
        // Request enough space to cover even a sparsely numbered LAN.
        int hint=p.cfg.pdHint;
        for(auto& [j,q]:ports)if(q.cfg.pdFrom==p.cfg.pdName)
            while(hint>32&&q.cfg.pdIndex>=(1u<<(64-hint)))hint=std::max(32,((hint-1)/4)*4);
        request.prefixes.push_back({{},hint});
    }
    d.pd.push_back(std::move(request));
}
void Stack::delegatedReply(int i,const Dhcp& d){
    auto& p=ports.at(i);auto& c=p.client;
    bool address=c.requestAddress&&d.ia&&d.iaid==uint32_t(i+1);
    bool updateAddress=address&&!d.status&&!d.addressStatus&&!d.ip.empty();
    bool gotAddress=updateAddress&&d.valid;
    const IaPd* a=nullptr;
    for(auto& ia:d.pd)if(ia.iaid==uint32_t(i+1))a=&ia;
    if(!a&&!address)return;
    // Without Prefix Exclude, no retained or proposed WAN address may
    // belong to the downstream block. Apply exact IAADDR withdrawals
    // before comparing prefixes. Advertise only proposes an address.
    if(c.operation!=1&&updateAddress){
        applyLeaseAddress(i,d);
        gotAddress=gotAddress&&c.ip==d.ip;
    }
    IaPrefix prefix;
    bool withdraw=gotAddress&&c.pd.bits&&c.pd.network.contains(d.ip,c.pd.bits);
    if(a&&!a->status)for(auto& block:a->prefixes){
        if(!block.network.usable()||block.bits<=0||block.bits>64||block.network.local())continue;
        if(!block.valid){
            if(block.network==c.pd.network&&block.bits==c.pd.bits)withdraw=true;
            continue;
        }
        if(block.network.contains(p.cfg.ip,block.bits)||(gotAddress&&block.network.contains(d.ip,block.bits)))continue;
        bool conflict=false;
        for(auto& u:p.addresses)if(u.origin!=Link&&block.network.contains(u.ip,block.bits))conflict=true;
        if(conflict)continue;
        if(!prefix.bits||block.preferred>prefix.preferred)prefix=block;
    }
    if(c.operation==1){
        if(!prefix.bits&&!gotAddress){
            if(a&&a->status==6&&c.preference<0)p.note="DHCPv6-PD · у провайдера нет свободных блоков.";
            return;
        }
        auto pref=std::max(0,d.preference);
        if(c.preference>=0){
            if(!prefix.bits&&c.offer.bits)return;
            if((bool(prefix.bits)==bool(c.offer.bits))&&pref<=c.preference)return;
        }
        c.server=d.server;c.offer=prefix;c.ip=gotAddress?d.ip:Address{};c.preference=pref;
        node.decision="DHCPv6-PD · получено предложение. Ждём подтверждения сервера.";
        if((pref==255||c.tries>1)&&prefix.bits){p.note.clear();start(i,3);}
        return;
    }
    bool lost=(a&&a->status==3)||(address&&d.status==3);
    Ns renewAt=0,rebindAt=0;
    auto timers=[&](uint32_t t1,uint32_t t2,uint32_t preferred,uint32_t valid){
        auto life=preferred?preferred:valid;
        renewAt=soonest(renewAt,until(now(),t1?t1:std::max(1u,life/2)));
        rebindAt=soonest(rebindAt,until(now(),t2?t2:std::max(1u,uint32_t(uint64_t(life)*4/5))));
    };
    if(gotAddress)timers(d.t1,d.t2,d.preferred,d.valid);
    else if(!updateAddress&&!c.addressUntil&&!p.owns(c.ip))c.ip={};
    if(withdraw)c.pd={};
    if(prefix.bits){
        c.pd={prefix.network,prefix.bits,until(now(),prefix.preferred),until(now(),prefix.valid)};
        timers(a->t1,a->t2,prefix.preferred,prefix.valid);
    }
    c.offer={};c.expires=soonest(c.addressUntil,c.pd.valid);
    if(!c.expires&&(c.pd.bits||!c.ip.empty()))c.expires=std::numeric_limits<Ns>::max();
    if(lost&&(c.operation==5||c.operation==6)){
        c.server=d.server;c.t1=c.t2=0;start(i,3);return;
    }
    // RFC 9915 §18.2.10.1. A partial Renew/Rebind extends only the
    // returned IA. Keep the original XID, T2 and ordinary retry deadline.
    if((c.operation==5||c.operation==6)&&(!a||(c.requestAddress&&!address))&&c.expires){
        // A Rebind can change the issuer of the address before we hear
        // about IA_PD. DAD must send Decline to this issuer (§18.2.8).
        if(c.operation==6&&gotAddress)c.server=d.server;
        arm(MS);return;
    }
    if(!gotAddress&&!prefix.bits){
        if(withdraw)arm(MS);
        if(!c.expires){c=Client{};start(i,1);}
        p.note=a&&a->status==6?"DHCPv6-PD · у провайдера нет свободных блоков.":"DHCPv6-PD · сервер не подтвердил аренду.";
        return;
    }
    c.server=d.server;c.t1=renewAt;c.t2=rebindAt;
    c.dns=d.dns;c.operation=0;c.next=0;p.note.clear();arm(MS);
    if(!c.pd.bits)p.note="Адрес WAN получен. Провайдер пока не выдал блок для внутренних сетей.";
    node.decision=c.pd.bits?"DHCPv6-PD · получен блок "+c.pd.str()+".":p.note;
    if(log)log(node.decision);
}
