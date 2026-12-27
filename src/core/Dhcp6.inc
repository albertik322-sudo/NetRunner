// RFC 9915. One IA_NA per interface, DUID-LL, optional stateless DNS.
// Server bindings are local to the advertising interface.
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
    Bytes udp(8);
    wr16(udp.data(),response?547:546);wr16(udp.data()+2,response?546:547);
    wr16(udp.data()+4,uint16_t(msg.size()+8));
    udp.insert(udp.end(),msg.begin(),msg.end());
    output(i,dst,Header{src,dst,UDP,uint8_t(dst.multicast()?1:64)}.packet(udp));
}
void Stack::dhcp(int i,const Header& h,const Dhcp& d,bool request){
    auto& p=ports.at(i);
    if(!h.src.local()||p.link().empty()||d.client.empty())return;
    if(request&&(p.cfg.advertise==Stateful||p.cfg.advertise==Stateless))serverRequest(i,h,d);
    else if(!request&&(p.cfg.mode==Managed||p.cfg.mode==Automatic)&&d.client==duid(i))clientResponse(i,d);
}
void Stack::serverRequest(int i,const Header& h,const Dhcp& d){
    auto& p=ports.at(i);auto& cfg=p.cfg;auto server=duid(i);
    if(!p.owns(cfg.ip))return;
    bool wantsServer=d.type==3||d.type==5||d.type==8||d.type==9;
    if((wantsServer&&d.server!=server)||(!wantsServer&&!d.server.empty()))return;
    Dhcp reply;reply.type=d.type==1?2:7;reply.xid=d.xid;reply.client=d.client;reply.server=server;
    reply.dns=cfg.dns;
    if(d.type==11&&!d.ia){
        transmit(i,h.src,reply);node.decision="DHCPv6 · возвращены параметры без аренды адреса.";return;
    }
    if(!d.ia||cfg.advertise!=Stateful)return;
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
        reply.dns={};transmit(i,h.src,reply);arm(MS);
        node.decision=d.type==8?"DHCPv6 · клиент освободил аренду.":"DHCPv6 · клиент сообщил о конфликте.";return;
    }
    if(d.type==4){
        if(d.ip.empty())return;
        reply.ia=false;reply.status=cfg.ip.contains(d.ip,64)?0:4;transmit(i,h.src,reply);return;
    }
    if(d.type!=1&&d.type!=3&&d.type!=5&&d.type!=6)return;
    auto existing=pool.find(key);
    Address offered;
    if(existing!=pool.end())offered=existing->second.ip;
    auto available=[&](Address a){
        if(!cfg.ip.contains(a,64)||a==cfg.ip||p.declined.count(a)||a.network(112)!=cfg.ip.network(64))return false;
        int suffix=rd16(a.b.data()+14);if(suffix<cfg.first||suffix>cfg.last)return false;
        for(auto& [id,lease]:pool)if(id!=key&&lease.ip==a&&lease.expires>now())return false;
        return true;
    };
    if(d.type==5&&(offered.empty()||d.ip!=offered))reply.status=3;
    else if(d.type!=1&&!d.ip.empty()&&!available(d.ip))reply.status=d.type==6?3:4;
    else{
        if(offered.empty()&&!d.ip.empty()&&available(d.ip))offered=d.ip;
        if(offered.empty()){
            std::set<Address> used;
            for(auto& [_,lease]:pool)if(lease.expires>now())used.insert(lease.ip);
            for(int j=cfg.first;j<=cfg.last&&j<=65535;++j){
                auto a=cfg.ip.network(64);wr16(a.b.data()+14,uint16_t(j));
                if(a!=cfg.ip&&!used.count(a)&&!p.declined.count(a)){offered=a;break;}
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
    transmit(i,h.src,reply);arm(MS);
    node.decision=reply.status?"DHCPv6 · нет подходящей аренды.":"DHCPv6 · "+std::string(reply.type==2?"предложен ":"подтверждён ")+reply.ip.str()+".";
}
void Stack::start(int i,int type){
    auto& c=ports.at(i).client;
    c.operation=type;c.tries=0;c.xid=(++serial*0x3e32b9u+rd32(node.ports[i]->mac.b.data()+2))&0xffffff;
    c.next=c.since=now();arm(MS);
}
void Stack::clientTick(int i){
    auto& p=ports.at(i);auto& c=p.client;
    if(c.expires&&c.expires<=now()&&c.operation!=8&&c.operation!=9){
        c=Client{};p.note="Аренда истекла. Идёт поиск DHCPv6.";
        start(i,1);
    }
    if(c.released&&!c.operation)return;
    if(c.expires&&c.operation!=8&&c.operation!=9){
        if(c.t2&&c.t2<=now()&&c.operation!=6)start(i,6);
        else if(c.t1&&c.t1<=now()&&!c.operation)start(i,5);
    }
    if(!c.operation&&c.infoRefresh&&c.infoRefresh<=now())start(i,11);
    if(c.operation&&c.next<=now()){
        if((c.operation==3&&c.tries>=10)||((c.operation==8||c.operation==9)&&c.tries>=5)){
            int old=c.operation;c=Client{};c.released=old==8;
            if(!c.released)start(i,1);
            return;
        }
        Dhcp m;m.type=c.operation;m.xid=c.xid;m.client=duid(i);m.ia=m.type!=11;m.iaid=i+1;
        if(m.type!=1&&m.type!=6&&m.type!=11)m.server=c.server;
        if(m.ia&&m.type!=1)m.ip=c.ip;
        transmit(i,servers,m,uint16_t(std::min<Ns>(65535,(now()-c.since)/(10*MS))));
        auto rt=std::min<uint32_t>(m.type==1||m.type==11?3600:m.type==5||m.type==6?600:30,
                                  uint32_t(m.type==5||m.type==6?10:1)<<std::min(c.tries,12));
        c.next=now()+rt*SEC*(950+(c.xid%101))/1000;++c.tries;
        if(c.tries>1&&m.type!=8&&m.type!=9)p.note="DHCPv6 · нет ответа, повтор "+std::to_string(c.tries)+".";
    }
    delayUntil(c.t1);delayUntil(c.t2);delayUntil(c.expires);delayUntil(c.infoRefresh);delayUntil(c.next);
}
void Stack::clientResponse(int i,const Dhcp& d){
    auto& p=ports.at(i);auto& c=p.client;
    if(!c.operation||d.xid!=c.xid||d.server.empty()||(d.ia&&d.iaid!=uint32_t(i+1)))return;
    if(c.operation==1&&d.type==2){
        if(d.status==2){p.note="В пуле DHCPv6 нет свободных адресов.";return;}
        if(!d.status&&d.ia&&!d.ip.empty()&&d.valid){
            c.server=d.server;c.ip=d.ip;start(i,3);
            node.decision="DHCPv6 · получено предложение. Клиент отправит Request.";
        }
        return;
    }
    if(d.type!=7||c.operation==1||(!c.server.empty()&&d.server!=c.server&&c.operation!=6))return;
    if(c.operation==8||c.operation==9){
        bool restart=c.operation==9;c=Client{};c.released=!restart;
        if(restart)start(i,1);
        return;
    }
    if(d.status){
        p.note="DHCPv6 · сервер не подтвердил адрес, код "+std::to_string(d.status)+".";
        if(d.status==3||d.status==4){
            p.addresses.erase(std::remove_if(p.addresses.begin(),p.addresses.end(),[](auto& a){return a.origin==Lease;}),p.addresses.end());
            c=Client{};start(i,1);
        }
        return;
    }
    if(c.operation==11){
        c.infoRefresh=now()+86400*SEC;
    }else{
        if(!d.ia||!d.valid||d.ip.empty()||d.ip.local()||!d.ip.usable())return;
        auto& list=p.addresses;
        list.erase(std::remove_if(list.begin(),list.end(),[&](auto& a){return a.origin==Lease&&a.ip!=d.ip;}),list.end());
        c.ip=d.ip;c.server=d.server;
        c.t1=now()+seconds(d.t1?d.t1:d.preferred/2);c.t2=now()+seconds(d.t2?d.t2:d.preferred*4/5);
        c.expires=until(now(),d.valid);
        add(i,d.ip,128,Lease,until(now(),d.preferred),c.expires);
    }
    c.dns=d.dns;c.operation=0;c.next=0;p.note.clear();arm(MS);
    node.decision=d.ia?"DHCPv6 · клиент получил аренду "+d.ip.str()+".":"DHCPv6 · получены параметры DNS.";
}
bool Stack::renew(int i,bool release){
    if(!enabled(i))return false;
    auto& p=ports.at(i);auto& c=p.client;
    if(p.link().empty()||(p.cfg.mode!=Managed&&p.cfg.mode!=Automatic))return false;
    if(release){
        if(c.ip.empty()||!c.expires)return false;
        p.addresses.erase(std::remove_if(p.addresses.begin(),p.addresses.end(),[](auto& a){return a.origin==Lease;}),p.addresses.end());
        c.released=true;c.dns={};p.note="Аренда освобождена.";start(i,8);
    }else{
        c.released=false;p.note.clear();
        p.solicitations=0;p.rsDue=now();
        if(c.expires)start(i,5);
        else if(p.cfg.mode==Managed||p.managed)start(i,1);
        else if(p.other)start(i,11);
        arm(MS);
    }
    return true;
}
