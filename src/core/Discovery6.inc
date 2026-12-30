// Neighbour discovery, DAD and router announcements (RFC 4861, RFC 4862).
void Stack::duplicate(int i,Unicast& a){
    a.state=Duplicate;a.check=0;
    auto& p=ports.at(i);
    node.decision="DAD · адрес "+a.ip.str()+" уже занят. Интерфейс не будет его использовать.";
    p.note=node.decision;
    if(log)log(node.decision);
    if(a.origin==Lease&&a.ip==p.client.ip)start(i,9);
}
void Stack::confirmNeighbor(int i,Neighbor& n){
    auto random=phy::mix((uint64_t(rd32(n.mac.b.data()+2))<<32)^rd32(node.ports[i]->mac.b.data()+2)^(now()/(3*3600*SEC)));
    auto reachable=Ns(ports.at(i).reachableMs)*MS;
    n.state=Reachable;n.tries=0;
    n.deadline=now()+reachable/2+random%(reachable+1);
    delayUntil(n.deadline);
}
void Stack::learn(int i,Address a,Mac mac,bool reply,bool isRouter,bool replace,bool advertisement){
    auto& p=ports.at(i);
    if(!a.usable()||mac.isZero()||mac.isMulticast()||p.owns(a)||
       (!p.cache.count(a)&&p.cache.size()>=1024))return;
    auto& c=p.cache[a];
    if(!replace&&c.mac!=mac&&c.state!=Incomplete){
        if(c.state==Reachable){c.state=Stale;c.deadline=now()+1200*SEC;delayUntil(c.deadline);}
        return;
    }
    if(c.router&&advertisement&&!isRouter){p.routers.erase(a);p.preferences.erase(a);c.router=false;}
    if(!reply&&c.mac==mac&&c.state!=Incomplete){
        if(isRouter)c.router=true;
        return;
    }
    if(c.state==Incomplete||c.mac!=mac){
        if(!++nextBinding)++nextBinding;
        c.binding=nextBinding;
    }
    c.mac=mac;c.tries=0;c.router=isRouter||(!advertisement&&c.router);
    if(reply)confirmNeighbor(i,c);
    else{c.state=Stale;c.deadline=now()+1200*SEC;delayUntil(c.deadline);}
    while(!c.held.empty()){
        const auto& held=c.held.front();
        const auto& packet=held.packet;
        // Measure the initial resolution at release of this very Echo
        // Request, not from all NS/NA activity visible in a capture.
        if(ping.waiting&&ping.egress==i&&!ping.nd){
            auto h=Header::parse(packet.data(),packet.size());
            if(h&&h->src==ping.source&&h->dst==ping.destination){
                auto chain=Chain::walk(packet.data(),packet.size(),Chain::Decode,true);
                if(chain.ok()&&chain.next==ICMP&&chain.at+8<=packet.size()){
                    auto p=packet.data()+chain.at;
                    if(p[0]==128&&rd16(p+4)==0x4e54&&rd16(p+6)==ping.seq)
                        ping.nd=now()-ping.since;
                }
            }
        }
        Node::Release release(node,held.parent,now()-held.since,true);
        send(i,mac,packet);
        c.held.pop_front();
    }
}
void Stack::resolve(int i,Address target,Neighbor& n){
    solicit(i,target,n.state==Probe?n.mac:Mac{});
    auto wait=Ns(ports.at(i).retransmitMs)*MS;
    n.deadline=now()+wait;n.tries++;arm(wait);
}
static void linkOption(Bytes& b,Mac mac,bool target=false){
    b.push_back(target?2:1);b.push_back(1);b.insert(b.end(),mac.b.begin(),mac.b.end());
}
void Stack::solicit(int i,Address target,Mac dest,bool dad){
    auto& p=ports.at(i);
    auto src=dad?Address{}:p.source(target);
    if(!dad&&dest.isZero()){
        // RFC 4861 §7.2.2. The selected next hop may be link-local even
        // for a global packet. Never borrow a forwarded sender's address.
        auto it=p.cache.find(target);
        if(it!=p.cache.end()&&!it->second.held.empty()){
            const auto& queued=it->second.held.front().packet;
            const auto h=Header::parse(queued.data(),queued.size());
            if(h&&p.owns(h->src))src=h->src;
        }
    }else if(!dad&&node.kind==Node::Kind::Server&&!p.link().empty()){
        // Linux uses the interface's link-local address on a timer-driven probe.
        src=p.link();
    }
    if(src.empty()&&!dad)src=p.link();
    Address dst=dest.isZero()?target.solicited():target;
    Bytes b(24);b[0]=135;target.write(b.data()+8);
    if(dad){
        auto own=p.find(target);
        if(!own||own->state!=Tentative)return;
        // Reproducible virtual randomness. The event index separates two
        // cloned interfaces probing the same address at the same instant.
        const auto seed=phy::mix(engine.steps())^phy::mix(now())^phy::macIndex(node.ports[i]->mac)
                        ^rd32(target.b.data()+12);
        uint64_t nonce=0,attempt=0;
        do {
            nonce=phy::mix(seed+attempt++)&0xffffffffffffULL;
        }while(!nonce||std::find(own->dadNonces.begin(),own->dadNonces.end(),nonce)!=own->dadNonces.end());
        own->dadNonces[own->sent++%own->dadNonces.size()]=nonce;
        b.insert(b.end(),{14,1});
        for(int shift=40;shift>=0;shift-=8)b.push_back(uint8_t(nonce>>shift));
    }else if(!tunnel(i))linkOption(b,node.ports[i]->mac);
    send(i,dest.isZero()?dst.groupMac():dest,Header{src,dst,ICMP,255}.packet(b));
}
void Stack::routerAdvertisement(int i){
    auto& p=ports.at(i);auto& cfg=p.cfg;
    bool delegated=!cfg.pdFrom.empty(),provide=delegated&&activeLan(p,now());
    if((!delegated&&!p.owns(cfg.ip))||p.link().empty()||!forwarding){
        p.raDue=now()+3*SEC;return;
    }
    Bytes b(16);b[0]=134;b[4]=64;
    if(cfg.advertise==Stateful)b[5]=0xc0;
    if(cfg.advertise==Stateless)b[5]=0x40;
    auto valid=provide?secondsLeft(now(),p.lan.valid,5400):0u;
    auto preferred=provide?secondsLeft(now(),p.lan.preferred,2700):0u;
    unsigned life=delegated?(p.routed?std::min(2700u,valid):0u):cfg.routerLife;
    if(life)b[5]|=cfg.preference>0?8:cfg.preference<0?24:0;
    wr16(b.data()+6,uint16_t(life));
    wr32(b.data()+8,cfg.reachableMs);wr32(b.data()+12,cfg.retransmitMs);
    if(!tunnel(i))linkOption(b,node.ports[i]->mac);
    b.insert(b.end(),{5,1,0,0});add32(b,p.mtu);
    auto pio=[&](Address net,unsigned end,unsigned pref){
        b.insert(b.end(),{3,4,64,uint8_t(cfg.advertise==Stateful?0x80:0xc0)});
        add32(b,end);add32(b,pref);add32(b,0);
        b.insert(b.end(),net.b.begin(),net.b.end());
    };
    if(!delegated)pio(cfg.ip.network(64),7200,3600);
    else{
        if(provide){
            pio(p.lan.network,valid,std::min(valid,preferred));
            auto& inUse=advertised[{p.lan.network,64}];
            inUse=std::max(inUse,now()+seconds(valid));
        }
        for(auto& [network,end]:p.withdrawn)if(end>now())pio(network,0,0);
    }
    // RFC 8106 allows the same resolver to be announced alongside DHCPv6.
    if(!cfg.dns.empty()&&cfg.advertise!=None){
        b.insert(b.end(),{25,3,0,0});add32(b,delegated?std::min(valid,1200u):1200u);b.insert(b.end(),cfg.dns.b.begin(),cfg.dns.b.end());
    }
    send(i,all.groupMac(),Header{p.link(),all,ICMP,255}.packet(b));
    p.raLast=now();
    auto jitter=phy::mix(uint64_t(rd32(node.ports[i]->mac.b.data()+2))^p.raLast);
    // Initial announcements are bounded by MAX_INITIAL_RTR_ADVERT_INTERVAL.
    // Later multicast RAs use MaxRtrAdvInterval=200 s and Min=~1/3.
    ++p.announcements;
    p.raDue=now()+(p.announcements<3?3*SEC+jitter%(13*SEC):67*SEC+jitter%(133*SEC));
}
void Stack::discovery(int i,const Header& h,const uint8_t* b,size_t n,Mac src){
    auto& p=ports.at(i);
    if(h.hops!=255||n<8||b[1]||h.src.multicast())return;
    auto type=b[0];auto fixed=size_t(type==133?8:type==134?16:24);
    if(n<fixed)return;
    std::optional<Mac> mac;
    std::optional<uint64_t> nonce;
    for(size_t offset=fixed;offset<n;){
        if(offset+2>n||!b[offset+1]||offset+8*b[offset+1]>n)return;
        if(type==135&&b[offset]==14){
            if(nonce)return;
            // A longer valid nonce cannot be one of our six-octet probes.
            nonce=b[offset+1]==1?(uint64_t(rd16(b+offset+2))<<32)|rd32(b+offset+4):0;
        }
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
                if(!h.src.empty())return;
                const auto& probes=mine->dadNonces;
                if(nonce&&*nonce&&std::find(probes.begin(),probes.end(),*nonce)!=probes.end()){
                    if(!mine->reflected&&log)log("DAD · вернулся собственный запрос. Повторяем проверку адреса.");
                    mine->reflected=true;
                }else duplicate(i,*mine);
                return;
            }
            if(mac&&!h.src.empty())learn(i,h.src,*mac,false,false);
            Bytes reply(24);reply[0]=136;
            // RFC 4861 §7.2.4. A unicast request already reached the right
            // MAC. As on Linux, only advertise an address for group requests.
            const bool includeMac=h.dst.multicast()&&!tunnel(i);
            reply[4]=(forwarding?0x80:0)|(h.src.empty()?0:0x40)|(includeMac?0x20:0);
            target.write(reply.data()+8);if(includeMac)linkOption(reply,node.ports[i]->mac,true);
            auto dst=h.src.empty()?all:h.src;
            send(i,h.src.empty()?all.groupMac():src,Header{target,dst,ICMP,255}.packet(reply));
            node.decision=h.src.empty()?"NDP · сообщаем, что адрес уже занят.":includeMac?"NDP · отправлен MAC владельца адреса.":"NDP · подтверждена доступность соседа.";
        }else{
            bool solicited=b[4]&0x40;
            if(h.src.empty()||(solicited&&h.dst.multicast()))return;
            if(mine&&mine->state==Tentative){duplicate(i,*mine);return;}
            if(!p.cache.count(target))return;
            if(!mac&&p.cache.at(target).state==Incomplete)return;
            learn(i,target,mac.value_or(p.cache.at(target).mac),solicited,b[4]&0x80,b[4]&0x20,true);
            node.decision="NDP · получен сосед "+target.str()+".";
        }
    }else if(type==133&&forwarding&&p.cfg.advertise){
        if(h.src.empty()&&mac)return;
        if(mac)learn(i,h.src,*mac,false,false);
        auto due=now()+1+phy::mix(now()^rd32(node.ports[i]->mac.b.data()+2))%(500*MS);
        if(p.raLast)due=std::max(due,p.raLast+3*SEC);
        if(!p.raDue||p.raDue>due)p.raDue=due;
        delayUntil(p.raDue);
        node.decision="NDP · получен запрос маршрутизатора. Запланировано объявление RA.";
    }else if(type==134&&h.src.local()&&(p.cfg.mode==Automatic||p.cfg.mode==Managed)&&!p.link().empty()){
        p.rsDue=0;p.managed=b[5]&0x80;p.other=b[5]&0x40;
        if(mac)learn(i,h.src,*mac,false,true);
        uint16_t lifetime=rd16(b+6);
        if(!lifetime){p.routers.erase(h.src);p.preferences.erase(h.src);}
        else if(p.routers.size()<32||p.routers.count(h.src)){
            p.routers[h.src]=now()+seconds(lifetime);
            auto pref=(b[5]>>3)&3;p.preferences[h.src]=pref==1?1:pref==3?-1:0;
        }
        auto reachable=rd32(b+8),retransmit=rd32(b+12);
        if(reachable&&reachable<=3600000)p.reachableMs=reachable;
        if(retransmit)p.retransmitMs=retransmit;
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
                    auto ip=derive(i,subnet);
                    if(!ip.usable())continue;
                    auto old=p.find(ip);
                    auto end=until(now(),valid);
                    if(old&&old->origin==Autoconf&&valid<=7200){
                        Ns remaining=old->valid?(old->valid>now()?old->valid-now():0):std::numeric_limits<Ns>::max();
                        if(seconds(valid)<=remaining)end=remaining<=7200*SEC?old->valid:now()+7200*SEC;
                    }
                    if(valid||old)add(i,ip,64,Autoconf,until(now(),preferred),end);
                }
            }else if(option[0]==5&&option[1]==1){
                auto mtu=rd32(option+4);
                if(mtu>=1280&&mtu<=p.cfg.mtu){p.raMtu=mtu;p.mtu=linkMtu(i);}
            }else if(option[0]==25&&option[1]>=3&&option[1]%2){
                auto secondsLeft=rd32(option+4);
                auto dns=Address::read(option+8);
                if(dns.usable()){p.rdn=secondsLeft?dns:Address{};p.rdnExpires=until(now(),secondsLeft);}
            }
        }
        auto& c=p.client;
        if(!c.released&&!c.operation&&p.cfg.pdName.empty()){
            if((p.managed||p.cfg.mode==Managed)&&c.ip.empty())start(i,1);
            else if(p.other&&!p.managed&&p.cfg.mode!=Managed&&!c.infoRefresh)start(i,11);
        }
        if(!p.cfg.pdName.empty()&&p.managed&&p.cfg.mode==Automatic&&!c.released&&!c.requestAddress&&
           (c.operation==0||c.operation==1))start(i,c.expires?5:1);
        node.decision="RA · получены сведения о сети. "+std::string(p.managed?"Адрес выдаёт сервер DHCPv6.":"Проверяем префикс для SLAAC.");
        arm(MS);
    }
}
