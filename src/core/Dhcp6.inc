// RFC 9915. IA_NA and IA_PD, DUID-LL, optional stateless DNS.
// Each directly attached or relayed network has its own binding table.
Bytes Stack::duid(int i)const{
    Bytes id{0,3,0,1};
    (void)i;
    const auto& mac=node.ports.at(0)->mac;
    id.insert(id.end(),mac.b.begin(),mac.b.end());
    return id;
}
void Stack::transmit(int i,Address dst,const Dhcp& message,uint16_t elapsed){
    auto src=ports.at(i).link();if(src.empty())return;
    bool response=message.type==2||message.type==7;
    auto msg=message.encode(response,elapsed);
    if(msg.empty()||msg.size()>65527)return;
    Bytes udp(8);
    wr16(udp.data(),response?547:546);wr16(udp.data()+2,response?546:547);
    wr16(udp.data()+4,uint16_t(msg.size()+8));
    udp.insert(udp.end(),msg.begin(),msg.end());
    auto wire=Header{src,dst,UDP,uint8_t(dst.multicast()?1:64)}.packet(udp);
    if(wire.size()<=ports.at(i).mtu)output(i,dst,wire);
    else{
        auto parts=FragmentQueue::split(wire,ports.at(i).mtu,++fragmentId);
        if(!parts.empty())++fragmented;
        for(auto& packet:parts)output(i,dst,packet);
    }
}
void Stack::dhcp(int i,const Header& h,const Dhcp& d,bool request,Mac src){
    auto& p=ports.at(i);
    if(!h.src.local()||p.link().empty()||d.client.empty())return;
    if(request&&(p.cfg.advertise>=Stateful||p.cfg.pdPool.valid())&&p.cfg.relay.empty()&&p.owns(p.cfg.ip)){
        if(auto reply=makeLease(i,d,p,p.cfg,p.cfg.ip,h.src,src))transmit(i,h.src,*reply);
    }
    else if(!request&&(p.cfg.mode==Managed||p.cfg.mode==Automatic||!p.cfg.pdName.empty())&&d.client==duid(i))clientResponse(i,d);
}
std::optional<Dhcp> Stack::makeLease(int i,const Dhcp& d,Bindings& p,const Config& cfg,Address link,Address peer,Mac src){
    auto server=duid(i);
    bool wantsServer=d.type==3||d.type==5||d.type==8||d.type==9;
    if(d.client.empty()||(wantsServer&&d.server!=server)||(!wantsServer&&!d.server.empty()))return {};
    Dhcp reply;reply.type=d.type==1?2:7;reply.xid=d.xid;reply.client=d.client;reply.server=server;
    reply.dns=cfg.dns;
    if(d.type==1){
        reply.preference=cfg.dhcpPreference;
        reply.solMax=3600;
    }
    if(!d.pd.empty()){
        if(d.type!=1&&d.type!=3&&d.type!=5&&d.type!=6&&d.type!=8)return {};
        if(d.ia){
            Dhcp na=d;na.pd.clear();
            auto assigned=makeLease(i,na,p,cfg,link);
            if(assigned)reply=std::move(*assigned);
            else{reply.ia=true;reply.iaid=d.iaid;reply.status=d.type==8?3:2;}
        }
        if(d.type==8)reply.dns={};
        leasePrefixes(d,reply,p,cfg,peer,src);
        return reply;
    }
    if(d.type==11&&!d.ia){
        reply.infoMax=3600;reply.refresh=86400;
        node.decision="DHCPv6 · возвращены параметры без аренды адреса.";return reply;
    }
    if(!d.ia||cfg.advertise!=Stateful)return {};
    Bytes key=d.client;add32(key,d.iaid);
    auto& pool=p.pool;
    if(pool.count(key)&&pool[key].expires<=now())pool.erase(key);
    reply.iaid=d.iaid;reply.ia=true;
    if(d.type==8||d.type==9){
        if(!pool.count(key)||pool[key].ip!=d.ip)reply.status=3;
        else{
            if(d.type==9)p.declined[d.ip]=now()+600*SEC;
            pool.erase(key);
        }
        reply.dns={};arm(MS);
        node.decision=d.type==8?"DHCPv6 · клиент освободил аренду.":"DHCPv6 · клиент сообщил о конфликте.";return reply;
    }
    if(d.type==4){
        if(d.ip.empty())return {};
        reply.ia=false;reply.status=cfg.ip.contains(d.ip,64)?0:4;return reply;
    }
    if(d.type!=1&&d.type!=3&&d.type!=5&&d.type!=6)return {};
    auto existing=pool.find(key);
    Address offered;
    if(existing!=pool.end()){
        offered=existing->second.ip;
        if(offered==link){pool.erase(existing);existing=pool.end();offered={};}
    }
    auto available=[&](Address a){
        if(!cfg.ip.contains(a,64)||a==cfg.ip||a==link||p.declined.count(a)||a.network(112)!=cfg.ip.network(64))return false;
        int suffix=rd16(a.b.data()+14);if(suffix<cfg.first||suffix>cfg.last)return false;
        for(auto& [id,lease]:pool)if(id!=key&&lease.ip==a&&lease.expires>now())return false;
        return true;
    };
    // RFC 9915 §§18.3.2, 18.3.4–5. We allow a new binding on Rebind,
    // but Renew requires an existing lease, not merely an Advertise.
    bool bound=existing!=pool.end()&&!existing->second.offered;
    bool offLink=!d.ip.empty()&&!cfg.ip.contains(d.ip,64);
    if(d.type==5&&!bound)reply.status=3; // NoBinding
    else if(offLink&&(d.type==5||d.type==6)){
        if(bound&&offered==d.ip)pool.erase(existing);
        reply.ip=d.ip; // IAADDR with both lifetimes zero
        node.decision="DHCPv6 · адрес "+d.ip.str()+" не подходит для этой сети. Аренда отозвана.";
        return reply;
    }
    else if(d.type==3&&offLink)reply.status=4; // NotOnLink
    else if(d.type!=1&&!d.ip.empty()&&!available(d.ip))reply.status=2; // NoAddrsAvail
    else{
        if(offered.empty()&&!d.ip.empty()&&available(d.ip))offered=d.ip;
        if(offered.empty()){
            std::set<Address> used;
            for(auto& [_,lease]:pool)if(lease.expires>now())used.insert(lease.ip);
            for(int j=cfg.first;j<=cfg.last&&j<=65535;++j){
                auto a=cfg.ip.network(64);wr16(a.b.data()+14,uint16_t(j));
                if(a!=cfg.ip&&a!=link&&!used.count(a)&&!p.declined.count(a)){offered=a;break;}
            }
        }
        if(offered.empty())reply.status=2;
        else{
            reply.ip=offered;reply.valid=cfg.lifetime;reply.preferred=cfg.lifetime*4/5;
            reply.t1=reply.preferred/2;reply.t2=reply.preferred*4/5;
            if(d.type!=1||existing==pool.end()||existing->second.offered)
                pool[key]={offered,now()+seconds(d.type==1?60:reply.valid),d.type==1};
        }
    }
    arm(MS);
    node.decision=reply.status?"DHCPv6 · нет подходящей аренды.":"DHCPv6 · "+std::string(reply.type==2?"предложен ":"подтверждён ")+reply.ip.str()+".";
    return reply;
}
void Stack::start(int i,int type){
    auto& c=ports.at(i).client;
    c.operation=type;c.tries=0;c.xid=(++serial*0x3e32b9u+rd32(node.ports[i]->mac.b.data()+2))&0xffffff;
    c.interval=0;c.preference=-1;
    if(type==1)c.offer={};
    auto delay=(type==1||type==11)?phy::mix((uint64_t(c.xid)<<32)^now())%(SEC+1):0;
    c.since=c.next=now()+delay;arm(std::max<Ns>(delay,1));
}
void Stack::clientTick(int i){
    auto& p=ports.at(i);auto& c=p.client;
    if(c.expires&&c.expires<=now()&&c.operation!=8&&c.operation!=9){
        if(!p.cfg.pdName.empty()){
            if(c.addressUntil&&c.addressUntil<=now()){c.ip={};c.addressUntil=0;}
            if(!c.pd.live(now()))c.pd={};
            c.expires=soonest(c.addressUntil,c.pd.valid);
            if(!c.expires&&(!c.ip.empty()||c.pd.bits))c.expires=std::numeric_limits<Ns>::max();
        }
        if(c.expires>now()){c.t1=c.t2=0;start(i,6);}
        else{
            c=Client{};p.note="Аренда истекла. Идёт поиск DHCPv6.";
            start(i,1);
        }
    }
    if(c.released&&!c.operation)return;
    if(c.expires&&c.operation!=8&&c.operation!=9){
        if(c.t2&&c.t2<=now()&&c.operation!=6)start(i,6);
        else if(c.t1&&c.t1<=now()&&!c.operation)start(i,5);
    }
    if(!c.operation&&c.infoRefresh&&c.infoRefresh<=now())start(i,11);
    if(c.operation&&c.next<=now()){
        if(c.operation==1&&c.preference>=0){
            start(i,3);
            p.note.clear();
        }
        if((c.operation==3&&c.tries>=10)||((c.operation==8||c.operation==9)&&c.tries>=5)){
            int old=c.operation;
            if(!p.cfg.pdName.empty()&&old!=8&&c.pd.live(now())){
                if(old==9){c.ip={};c.addressUntil=0;}
                c.t1=c.t2=0;start(i,6);return;
            }
            c=Client{};c.released=old==8;
            if(!c.released)start(i,1);
            return;
        }
        Dhcp m;m.type=c.operation;m.xid=c.xid;m.client=duid(i);m.ia=m.type!=11;m.iaid=i+1;
        if(m.type!=1&&m.type!=6&&m.type!=11)m.server=c.server;
        if(m.ia&&m.type!=1)m.ip=c.ip;
        if(!p.cfg.pdName.empty())delegatedRequest(i,m);
        transmit(i,servers,m,uint16_t(std::min<Ns>(65535,(now()-c.since)/(10*MS))));
        // RFC 9915 §15 and §18.2.1: desynchronise each retry.
        // First Solicit has a strictly positive RAND, then -0.1..+0.1.
        Ns maxRt=seconds(m.type==1?c.solMax:m.type==11?c.infoMax:
            m.type==5||m.type==6?600:m.type==3?30:0);
        auto initial=(m.type==5||m.type==6)?10*SEC:SEC;
        auto jitter=phy::mix((uint64_t(c.xid)<<32)^uint32_t(c.tries));
        auto randomized=[&](Ns base,bool doubling){
            auto range=base/10;
            if(m.type==1&&!c.tries)return base+1+jitter%range;
            return base*(doubling?2:1)-range+jitter%(2*range+1);
        };
        c.interval=randomized(c.tries?c.interval:initial,c.tries>0);
        if(maxRt&&c.interval>maxRt)c.interval=randomized(maxRt,false);
        c.next=now()+c.interval;++c.tries;
        if(c.tries>1&&m.type!=8&&m.type!=9)p.note="DHCPv6 · нет ответа, повтор "+std::to_string(c.tries)+".";
    }
    delayUntil(c.t1);delayUntil(c.t2);delayUntil(c.expires);delayUntil(c.infoRefresh);delayUntil(c.next);
}
void Stack::clientResponse(int i,const Dhcp& d){
    auto& p=ports.at(i);auto& c=p.client;
    if(!c.operation||!c.tries||d.xid!=c.xid||d.server.empty())return;
    if(!p.cfg.pdName.empty()&&c.operation!=8&&c.operation!=9&&c.operation!=11)return delegatedReply(i,d);
    if(d.ia&&d.iaid!=uint32_t(i+1))return;
    if(c.operation==1&&d.type==2){
        if(d.solMax)c.solMax=d.solMax;
        if(d.status==2){p.note="В пуле DHCPv6 нет свободных адресов.";return;}
        if(!d.status&&d.ia&&!d.ip.empty()&&d.valid){
            auto preference=std::max(0,d.preference);
            if(preference<=c.preference)return;
            c.server=d.server;c.ip=d.ip;c.preference=preference;
            node.decision="DHCPv6 · получено предложение. Сравниваем приоритеты серверов.";
            if(preference==255||c.tries>1){p.note.clear();start(i,3);}
        }
        return;
    }
    if(d.type!=7||c.operation==1||(!c.server.empty()&&d.server!=c.server&&c.operation!=6))return;
    if(c.operation==8||c.operation==9){
        bool restart=c.operation==9;
        if(restart&&c.pd.live(now())){
            c.ip={};c.addressUntil=0;c.expires=c.pd.valid;c.t1=c.t2=0;
            start(i,5);return;
        }
        c=Client{};c.released=!restart;arm(MS);
        if(restart)start(i,1);
        return;
    }
    // dnsmasq can report NoAddrsAvail for the exchange while also
    // invalidating a specific IAADDR. The old address is still withdrawn
    // (RFC 9915 §§18.2.10, 18.3.5). The message status alone is not enough.
    bool revoked=d.messageStatus==2&&(c.operation==5||c.operation==6)&&
                 d.ia&&!d.ip.empty()&&d.ip==c.ip&&!d.valid;
    if(d.status&&!revoked){
        p.note="DHCPv6 · сервер не подтвердил адрес, код "+std::to_string(d.status)+".";
        if(d.status==3&&(c.operation==5||c.operation==6)){
            // NoBinding in Renew or Rebind: recover with a Request to
            // this server, not a new Solicit for an unrelated address.
            c.server=d.server;c.t1=c.t2=0;start(i,3);
            return;
        }
        if(d.status==3||d.status==4){
            p.addresses.erase(std::remove_if(p.addresses.begin(),p.addresses.end(),[](auto& a){return a.origin==Lease;}),p.addresses.end());
            c=Client{};start(i,1);
        }
        return;
    }
    if(c.operation==11){
        if(d.ia)return;
        if(d.infoMax)c.infoMax=d.infoMax;
        c.infoRefresh=until(now(),d.refresh?d.refresh:86400);
    }else{
        if(!d.ia||d.ip.empty()||d.ip.local()||!d.ip.usable())return;
        auto& list=p.addresses;
        // RFC 9915 §18.2.10.1: only an explicit zero for this IAADDR
        // revokes it. An omitted or unrelated address keeps its lifetime.
        if(!d.valid){
            if(d.ip!=c.ip)return;
            list.erase(std::remove_if(list.begin(),list.end(),[&](auto& a){return a.origin==Lease&&a.ip==d.ip;}),list.end());
            c.ip={};c.server.clear();c.expires=c.t1=c.t2=0;c.dns=d.dns;
            p.note="Сервер отозвал адрес "+d.ip.str()+". Идёт поиск DHCPv6.";
            node.decision="DHCPv6 · "+p.note;
            start(i,1);return;
        }
        list.erase(std::remove_if(list.begin(),list.end(),[&](auto& a){return a.origin==Lease&&a.ip!=d.ip;}),list.end());
        c.ip=d.ip;c.server=d.server;
        auto pref=d.preferred?d.preferred:d.valid;
        c.t1=until(now(),d.t1?d.t1:std::max(1u,pref/2));
        c.t2=until(now(),d.t2?d.t2:std::max(1u,uint32_t(uint64_t(pref)*4/5)));
        c.expires=until(now(),d.valid);
        add(i,d.ip,128,Lease,until(now(),d.preferred),c.expires);
    }
    c.dns=d.dns;c.operation=0;c.next=0;p.note.clear();arm(MS);
    node.decision=d.ia?"DHCPv6 · клиент получил аренду "+d.ip.str()+".":"DHCPv6 · получены параметры DNS.";
}
bool Stack::renew(int i,bool release){
    if(!enabled(i))return false;
    auto& p=ports.at(i);auto& c=p.client;
    if(p.link().empty()||(p.cfg.mode!=Managed&&p.cfg.mode!=Automatic&&p.cfg.pdName.empty()))return false;
    if(release){
        if((c.ip.empty()&&!c.pd.live(now()))||!c.expires||c.operation==8)return false;
        if(c.pd.live(now()))for(auto& [key,expires]:advertised)
            if(expires>now()&&c.pd.network.contains(key.first,c.pd.bits)){
                p.note="Блок ещё используется в локальной сети. Дождитесь окончания срока выданных адресов.";
                return false;
            }
        p.addresses.erase(std::remove_if(p.addresses.begin(),p.addresses.end(),[](auto& a){return a.origin==Lease;}),p.addresses.end());
        c.released=true;c.dns={};p.note="Аренда освобождена.";start(i,8);
    }else{
        c.released=false;p.note.clear();
        p.solicitations=0;p.rsDue=now();
        if(c.expires)start(i,5);
        else if(p.cfg.mode==Managed||p.managed||!p.cfg.pdName.empty())start(i,1);
        else if(p.other)start(i,11);
        arm(MS);
    }
    return true;
}
