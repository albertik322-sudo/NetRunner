// Neighbour discovery, DAD and router announcements (RFC 4861, RFC 4862).
void Stack::duplicate(int i,Unicast& a){
    a.state=Duplicate;a.check=0;
    auto& p=ports.at(i);
    node.decision="DAD · адрес "+a.ip.str()+" уже занят. Интерфейс не будет его использовать.";
    p.note=node.decision;
    if(log)log(node.decision);
    if(a.origin==Lease&&a.ip==p.client.ip)start(i,9);
}
void Stack::learn(int i,Address a,Mac mac,bool reply,bool isRouter,bool replace){
    auto& p=ports.at(i);
    if(!a.usable()||mac.isZero()||mac.isMulticast()||p.owns(a)||
       (!p.cache.count(a)&&p.cache.size()>=1024))return;
    auto& c=p.cache[a];
    if(!replace&&c.mac!=mac&&c.state!=Incomplete){
        if(c.state==Reachable)c.state=Stale;
        return;
    }
    if(!reply&&c.mac==mac&&c.state!=Incomplete){
        if(isRouter)c.router=true;
        return;
    }
    if(c.router&&reply&&!isRouter)p.routers.erase(a);
    c.mac=mac;c.state=reply?Reachable:Stale;c.tries=0;c.router=isRouter;
    c.deadline=now()+(reply?(15+(rd32(mac.b.data()+2)%31))*SEC:1200*SEC);
    while(!c.held.empty()){
        send(i,mac,c.held.front());
        c.held.pop_front();
    }
    delayUntil(c.deadline);
}
void Stack::resolve(int i,Address target,Neighbor& n){
    solicit(i,target,n.state==Probe?n.mac:Mac{});
    n.deadline=now()+SEC;n.tries++;arm(SEC);
}
static void linkOption(Bytes& b,Mac mac,bool target=false){
    b.push_back(target?2:1);b.push_back(1);b.insert(b.end(),mac.b.begin(),mac.b.end());
}
void Stack::solicit(int i,Address target,Mac dest,bool dad){
    auto& p=ports.at(i);
    auto src=dad?Address{}:p.source(target);
    if(src.empty()&&!dad)src=p.link();
    Address dst=dest.isZero()?target.solicited():target;
    Bytes b(24);b[0]=135;target.write(b.data()+8);
    if(!dad)linkOption(b,node.ports[i]->mac);
    send(i,dest.isZero()?dst.groupMac():dest,Header{src,dst,ICMP,255}.packet(b));
}
void Stack::routerAdvertisement(int i){
    auto& p=ports.at(i);auto& cfg=p.cfg;
    if(!p.owns(cfg.ip)||p.link().empty()||!forwarding){
        p.raDue=now()+3*SEC;return;
    }
    Bytes b(16);b[0]=134;b[4]=64;
    if(cfg.advertise==Stateful)b[5]=0xc0;
    if(cfg.advertise==Stateless)b[5]=0x40;
    wr16(b.data()+6,1800);
    linkOption(b,node.ports[i]->mac);
    b.insert(b.end(),{5,1,0,0});add32(b,1500);
    b.insert(b.end(),{3,4,64,uint8_t(cfg.advertise==Stateful?0x80:0xc0)});
    add32(b,7200);add32(b,3600);add32(b,0);
    auto net=cfg.ip.network(64);b.insert(b.end(),net.b.begin(),net.b.end());
    if(!cfg.dns.empty()&&cfg.advertise==Slaac){
        b.insert(b.end(),{25,3,0,0});add32(b,1200);b.insert(b.end(),cfg.dns.b.begin(),cfg.dns.b.end());
    }
    send(i,all.groupMac(),Header{p.link(),all,ICMP,255}.packet(b));
    p.raLast=now();
    p.raDue=now()+(14+uint32_t(node.ports[i]->mac.b[5]+p.raLast/SEC)%7)*SEC;
}
void Stack::discovery(int i,const Header& h,const uint8_t* b,size_t n,Mac src){
    auto& p=ports.at(i);
    if(h.hops!=255||n<8||b[1]||h.src.multicast())return;
    auto type=b[0];auto fixed=size_t(type==133?8:type==134?16:24);
    if(n<fixed)return;
    std::optional<Mac> mac;
    for(size_t offset=fixed;offset<n;){
        if(offset+2>n||!b[offset+1]||offset+8*b[offset+1]>n)return;
        if(b[offset]==(type==136?2:1)){
            if(b[offset+1]!=1||mac)return;
            Mac link;std::copy_n(b+offset+2,6,link.b.begin());
            if(link.isZero()||link.isMulticast()||link!=src)return;
            mac=link;
        }
        offset+=8*b[offset+1];
    }
    if(type==135||type==136){
        auto target=Address::read(b+8);
        if(!target.usable())return;
        auto mine=p.find(target);
        if(type==135){
            if(h.src.empty()&&(mac||h.dst!=target.solicited()))return;
            if(!mine||mine->state==Duplicate)return;
            if(mine->state==Tentative){
                if(h.src.empty()&&src!=node.ports[i]->mac)duplicate(i,*mine);
                return;
            }
            if(mac&&!h.src.empty())learn(i,h.src,*mac,false,false);
            Bytes reply(24);reply[0]=136;
            reply[4]=(forwarding?0x80:0)|(h.src.empty()?0:0x40)|0x20;
            target.write(reply.data()+8);linkOption(reply,node.ports[i]->mac,true);
            auto dst=h.src.empty()?all:h.src;
            send(i,h.src.empty()?all.groupMac():src,Header{target,dst,ICMP,255}.packet(reply));
            node.decision=h.src.empty()?"NDP · сообщаем, что адрес уже занят.":"NDP · отправлен MAC владельца адреса.";
        }else{
            bool solicited=b[4]&0x40;
            if(h.src.empty()||(solicited&&h.dst.multicast()))return;
            if(mine&&mine->state==Tentative){duplicate(i,*mine);return;}
            if(!p.cache.count(target))return;
            if(!mac&&p.cache.at(target).state==Incomplete)return;
            learn(i,target,mac.value_or(p.cache.at(target).mac),solicited,b[4]&0x80,b[4]&0x20);
            node.decision="NDP · получен сосед "+target.str()+".";
        }
    }else if(type==133&&forwarding&&p.cfg.advertise){
        if(h.src.empty()&&mac)return;
        if(mac)learn(i,h.src,*mac,false,false);
        auto due=now()+MS*(5+node.ports[i]->mac.b[5]);
        if(p.raLast)due=std::max(due,p.raLast+3*SEC);
        if(!p.raDue||p.raDue>due)p.raDue=due;
        delayUntil(p.raDue);
        node.decision="NDP · получен запрос маршрутизатора. Запланировано объявление RA.";
    }else if(type==134&&h.src.local()&&(p.cfg.mode==Automatic||p.cfg.mode==Managed)&&!p.link().empty()){
        p.rsDue=0;p.managed=b[5]&0x80;p.other=b[5]&0x40;
        if(mac)learn(i,h.src,*mac,false,true);
        uint16_t lifetime=rd16(b+6);
        if(!lifetime)p.routers.erase(h.src);
        else if(p.routers.size()<32||p.routers.count(h.src))p.routers[h.src]=now()+seconds(lifetime);
        for(size_t off=16;off<n;off+=8*b[off+1]){
            auto option=b+off;
            if(option[0]==3&&option[1]==4&&option[2]<=128){
                int prefix=option[2];auto subnet=Address::read(option+16).network(prefix);
                if(subnet.multicast()||subnet.local())continue;
                auto valid=rd32(option+4),preferred=rd32(option+8);
                if(option[3]&0x80){
                    auto key=std::make_pair(subnet,prefix);
                    if(!valid)p.onlink.erase(key);
                    else if(p.onlink.size()<32||p.onlink.count(key))p.onlink[key]=until(now(),valid);
                }
                if((option[3]&0x40)&&prefix==64&&preferred<=valid&&p.cfg.mode==Automatic){
                    auto ip=subnet.eui(node.ports[i]->mac);
                    if(!ip.usable())continue;
                    auto old=p.find(ip);
                    auto end=until(now(),valid);
                    if(old&&old->origin==Autoconf&&valid<=7200){
                        Ns remaining=old->valid?(old->valid>now()?old->valid-now():0):std::numeric_limits<Ns>::max();
                        if(seconds(valid)<=remaining)end=remaining<=7200*SEC?old->valid:now()+7200*SEC;
                    }
                    if(valid||old)add(i,ip,64,Autoconf,until(now(),preferred),end);
                }
            }else if(option[0]==25&&option[1]>=3&&option[1]%2){
                auto secondsLeft=rd32(option+4);
                auto dns=Address::read(option+8);
                if(dns.usable()){p.rdn=secondsLeft?dns:Address{};p.rdnExpires=until(now(),secondsLeft);}
            }
        }
        auto& c=p.client;
        if(!c.released&&!c.operation){
            if((p.managed||p.cfg.mode==Managed)&&c.ip.empty())start(i,1);
            else if(p.other&&!p.managed&&p.cfg.mode!=Managed&&!c.infoRefresh)start(i,11);
        }
        node.decision="RA · получены сведения о сети. "+std::string(p.managed?"Адрес выдаёт сервер DHCPv6.":"Проверяем префикс для SLAAC.");
        arm(MS);
    }
}
