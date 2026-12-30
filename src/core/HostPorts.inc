// Multihomed host. Port zero remains the source-compatible primary interface.
// Every further interface owns its DHCP machine, neighbors and pending frames.
// The node deliberately does not forward transit packets between networks.
std::vector<std::unique_ptr<HostAdapter>> adapters;
int ingress=0;
int adapterCount() const { return 1+int(adapters.size()); }
HostAdapter& adapter(int i) { return i==0?static_cast<HostAdapter&>(*this):*adapters.at(i-1); }
const HostAdapter& adapter(int i)const{ return i==0?static_cast<const HostAdapter&>(*this):*adapters.at(i-1); }
Port& nic(int i=0) { return *ports.at(i); }
const Port& nic(int i=0)const{ return *ports.at(i); }
Port* addAdapter(uint64_t speed=1'000'000'000){
    int i=adapterCount();
    auto next=std::make_unique<HostAdapter>();
    next->metric=10+i*10;
    adapters.push_back(std::move(next));
    auto p=addPort("eth"+std::to_string(i),speed);
    if(stacksWired)wireDhcp(i);
    return p;
}
int adapterIndex(const std::string& name)const{
    if(name.empty())return 0;
    for(int i=0;i<adapterCount();++i)if(nic(i).name==name)return i;
    return -1;
}
bool inMySubnet(Ipv4 a,int i=0)const{return adapter(i).subnet(a);}
bool isLocalBroadcast(Ipv4 a,int i=0)const{
    auto& port=adapter(i);
    return a.isLimitedBroadcast()||isDirectedBroadcast(a,port.ip,port.prefixLen);
}
int owns(Ipv4 address)const{
    if(address.v)for(int i=0;i<adapterCount();++i)if(adapter(i).ip==address)return i;
    return -1;
}
// Connected routes outrank gateways. Equal prefix lengths are resolved by
// administrative metric then interface order. A bound TCP tuple stays bound.
int egress(Ipv4 dst,Ipv4 bound={})const{
    if(!powered)return -1;
    int local=owns(dst);
    if(local>=0&&(!bound.v||dst==bound))return local;
    int best=-1,length=-1;
    for(int i=0;i<adapterCount();++i){
        auto& a=adapter(i);
        if(!a.ip.v||(bound.v&&a.ip!=bound)||!carrier(nic(i)))continue;
        int prefix=a.route(dst).first;
        if(prefix<0)continue;
        if(prefix>length||(prefix==length&&(best<0||a.metric<adapter(best).metric))){
            best=i;length=prefix;
        }
    }
    return best;
}
Ipv4 sourceFor(Ipv4 dst)const{
    auto index=egress(dst);
    return index<0?Ipv4():adapter(index).ip;
}
Ipv4 targetFor(Ipv4 from={})const{
    if(from.v){
        int i=egress(from);
        if(i>=0&&adapter(i).subnet(from))return adapter(i).ip;
    }
    int best=-1,backup=-1;
    for(int i=0;i<adapterCount();++i){
        auto& a=adapter(i);
        if(!a.ip.v)continue;
        if(backup<0)backup=i;
        if(carrier(nic(i))&&(best<0||a.metric<adapter(best).metric))best=i;
    }
    return best>=0?adapter(best).ip:backup>=0?adapter(backup).ip:Ipv4();
}
Ipv4 peerAddress(const Host& dest,Ipv4 bound={})const{
    Ipv4 best;
    int longest=-1,metric=0;
    for(int i=0;i<dest.adapterCount();++i){
        auto ip=dest.adapter(i).ip;
        if(!ip.v||!dest.carrier(dest.nic(i)))continue;
        int j=egress(ip,bound);
        if(j<0)continue;
        auto& outgoing=adapter(j);
        int prefix=outgoing.route(ip).first;
        if(prefix>longest||(prefix==longest&&outgoing.metric<metric)){
            best=ip;longest=prefix;metric=outgoing.metric;
        }
    }
    return best.v?best:dest.targetFor();
}
Ipv4 resolverAddress()const{
    int best=-1;
    for(int i=0;i<adapterCount();++i){
        auto& a=adapter(i);
        if(a.dnsServerAddr.v&&carrier(nic(i))&&egress(a.dnsServerAddr)>=0&&(best<0||a.metric<adapter(best).metric))best=i;
    }
    return best>=0?adapter(best).dnsServerAddr:dnsServerAddr;
}
void carrierChange() override {linksChanged();}
void linksChanged(){
    for(int i=0;i<adapterCount();++i){
        auto& a=adapter(i);bool online=carrier(nic(i));
        if(a.online==online&&a.link==nic(i).link)continue;
        a.online=online;a.link=nic(i).link;a.resetNeighbors();tcp.paths.clear();
        if(!online)fragments.reset();
        if(a.dhcpClientOn){
            if(online)dhcpStart(i,true);
            else{++a.svcEpoch;a.dhcpClient.disconnect();a.ip=a.dnsServerAddr=a.gateway=Ipv4();}
        }
    }
}
// A DHCP client can send from 0.0.0.0. Its server can answer using the
// client's known MAC before the client owns the offered IP. Neither case
// should install an ARP entry for an address still awaiting verification.
void sendLocalDhcp(int i,const DhcpPkt& pkt,Ipv4 src,Ipv4 dst,Mac direct={}){
    std::vector<uint8_t> bytes;pkt.write(bytes);
    std::vector<uint8_t> payload(UdpHdr::LEN+bytes.size());
    wr16(payload.data(),pkt.op==1?68:67);wr16(payload.data()+2,pkt.op==1?67:68);
    wr16(payload.data()+4,uint16_t(payload.size()));
    std::copy(bytes.begin(),bytes.end(),payload.begin()+UdpHdr::LEN);
    wr16(payload.data()+6,udpChecksumTx(src,dst,payload.data(),payload.size()));
    ++udp.out; // Same accounting as UdpStack::sendTo, including direct replies.
    ipSendFrom(src,dst,PROTO_UDP,payload,defaultTtl(),i,false,0,ecn::NotEct,direct);
}
void wireDhcp(int i){
    auto& a=adapter(i);
    a.dhcpClient.unicastBeforeBind=true;
    a.dhcpClient.now=[this](){return eng?eng->now():0;};
    a.dhcpClient.send=[this,i](const DhcpPkt& pkt){
        auto& local=adapter(i);
        auto src=pkt.ciaddr.v&&local.ip.v?local.ip:Ipv4();
        sendLocalDhcp(i,pkt,src,local.dhcpClient.serverDestination(pkt));
    };
    a.dhcpClient.probe=[this,i](Ipv4 candidate){
        arpSendRequest(candidate,i,true);
    };
    a.dhcpClient.announce=[this,i](Ipv4 addr,bool initial){
        arpSendRequest(addr,i);
        if(initial&&eng){
            auto assigned=adapter(i).dhcpClient.requestedAt;
            eng->scheduleFor(this,2*SEC,[this,i,addr,assigned](){
                if(!powered||i>=adapterCount())return;
                auto& local=adapter(i);
                if(local.dhcpClientOn&&local.ip==addr&&local.dhcpClient.usable()&&
                   local.dhcpClient.requestedAt==assigned)arpSendRequest(addr,i);
            });
        }
    };
    a.dhcpClient.conflict=[this,i](Ipv4 address){
        auto& local=adapter(i);
        local.ip=local.gateway=local.dnsServerAddr=Ipv4();local.resetNeighbors();
        dns.clearClient();dns.server=resolverAddress();
        if(log)log(nic(i).name+" / DHCP. На "+address.str()+" уже отвечает другое устройство. Отправлен DECLINE. Новый запрос через 10 с.");
    };
    a.dhcpClient.applyConfig=[this,i](Ipv4 addr,Ipv4 m,int prefix,Ipv4 gw,Ipv4 ns){
        auto& local=adapter(i);
        if(local.ip!=addr||local.mask!=m||local.gateway!=gw)local.resetNeighbors();
        if(local.dnsServerAddr!=ns){dns.clearClient();}
        local.ip=addr;local.mask=m;local.prefixLen=prefix;local.gateway=gw;
        local.dnsServerAddr=ns;dns.server=resolverAddress();
        if(i==dhcpPort)dhcpServer.serverIp=addr;
        if(addr.v&&pendingAddress&&eng){
            auto run=std::move(pendingAddress);
            pendingAddress={};
            eng->scheduleFor(this,1,std::move(run));
        }
        if(!log)return;
        if(!addr.v){log(nic(i).name+" / DHCP. Аренда истекла, запрашиваю адрес.");return;}
        log(nic(i).name+" / DHCP. Получен адрес "+addr.str()+"/"+std::to_string(prefix)+", шлюз "+gw.str());
    };
    a.dhcpClient.reschedule=[this,i](Ns delay){
        auto& local=adapter(i);
        auto ep=++local.svcEpoch;
        if(eng)eng->scheduleEpochFor(this,delay,&local.svcEpoch,ep,[this,i](){
            auto& it=adapter(i);
            if(powered&&it.dhcpClientOn)it.dhcpClient.tick();
        });
    };
}

void dhcpStart(int i=0,bool reconnect=false){
    wireStacks();
    auto& a=adapter(i);
    a.online=carrier(nic(i));a.link=nic(i).link;
    if(a.ip.v||a.gateway.v||a.dnsServerAddr.v){
        a.ip=a.gateway=a.dnsServerAddr=Ipv4();a.resetNeighbors();
        dns.clearClient();dns.server=resolverAddress();
        if(i==dhcpPort)dhcpServer.serverIp=Ipv4();
    }
    a.dhcpClientOn=true;a.dhcpClient.chaddr=nic(i).mac;
    a.dhcpClient.start(reconnect);
}
bool dhcpRelease(int i=0){
    auto& a=adapter(i);
    if(!a.dhcpClientOn||!a.ip.v||!a.dhcpClient.leaseExpiry)return false;
    ++a.svcEpoch;
    // Keep only the release datagram if a unicast ARP lookup is needed.
    // The address is removed immediately, before the next simulator tick.
    a.resetNeighbors();
    a.dhcpClient.release();
    a.ip=a.gateway=a.dnsServerAddr=Ipv4();
    dns.clearClient();dns.server=resolverAddress();
    if(i==dhcpPort)dhcpServer.serverIp=Ipv4();
    return true;
}
void ipSend(Ipv4 dst,uint8_t proto,const std::vector<uint8_t>& payload){
    ipSend(dst,proto,payload,defaultTtl());
}
void ipSend(Ipv4 dst,uint8_t proto,const std::vector<uint8_t>& payload,uint8_t ttl,Ipv4 bind={},bool df=false,uint8_t dscp=0,ecn::Code code=ecn::NotEct){
    if(!powered||!eng)return;
    auto i=egress(dst,bind);
    if(i<0){
        if(log)log("Нет маршрута к "+dst.str()+". Проверьте адрес, шлюз и подключение.");
        return;
    }
    ipSendFrom(adapter(i).ip,dst,proto,payload,ttl,i,df,dscp,code);
}
void ipSendFrom(Ipv4 src,Ipv4 dst,uint8_t proto,const std::vector<uint8_t>& payload,uint8_t ttl,int i=0,bool df=false,uint8_t dscp=0,ecn::Code code=ecn::NotEct,Mac direct={}){
    if(!eng||!powered||payload.size()>65515)return;
    auto& port=adapter(i);
    Ipv4 hop=direct.isZero()?port.route(dst).second:dst;
    if(!hop.v)return;
    std::vector<uint8_t> pkt(Ipv4Hdr::LEN+payload.size());
    Ipv4Hdr h;h.totalLen=uint16_t(pkt.size());h.id=ipIdCounter++;
    h.src=src;h.dst=dst;h.ttl=ttl;h.proto=proto;h.tos=ecn::set(uint8_t((dscp&63)<<2),code);h.flagsFrag=df||proto==PROTO_TCP?ip4::df:0;
    h.write(pkt.data());
    std::copy(payload.begin(),payload.end(),pkt.begin()+Ipv4Hdr::LEN);
    if(dst==port.ip&&dst.v){
        eng->scheduleFor(this,US,[this,pkt,i](){if(powered)onIpv4(pkt.data(),pkt.size(),i);});
        return;
    }
    auto forward=[&](const auto& frame){
        if(direct.isZero())ipForward(frame.data(),frame.size(),hop,i);
        else ethSend(direct,ETH_IPV4,frame.data(),frame.size(),i);
    };
    if(pkt.size()>port.ipMtu){
        if(h.flagsFrag&ip4::df){
            ++mtuErrors;
            if(proto==PROTO_TCP){
                // Local feedback must be deferred until pushData records the segment.
                pkt.resize(28);
                eng->scheduleFor(this,1,[this,src,i,mtu=port.ipMtu,pkt=std::move(pkt)](){
                    if(powered&&i<adapterCount()&&adapter(i).ip==src)tcp.tooBig(src,pkt.data(),pkt.size(),mtu);
                });
                return;
            }
            if(log)log("Пакет больше MTU порта "+nic(i).name+" ("+std::to_string(port.ipMtu)+" байт). DF запрещает фрагментацию.");
            return;
        }
        auto parts=ip4::split(pkt,port.ipMtu);fragmentsSent+=parts.size();
        for(const auto& part:parts)forward(part);
    }else forward(pkt);
}
ArpEntry* outgoingNeighbor(Ipv4 local,Ipv4 remote){
    const int i=egress(remote,local);
    if(!eng||i<0)return nullptr;
    auto& port=adapter(i);
    auto it=currentNeighbor(port.arpCache,port.route(remote).second,eng->now());
    return it==port.arpCache.end()?nullptr:&it->second;
}
ArpEntry::State neighborState(int i,const ArpEntry& row)const{
    if(kind!=Kind::Server||row.state!=ArpEntry::Reachable||!eng)return row.state;
    // Linux varies BaseReachableTime by a factor in [0.5, 1.5).
    // Stable per-interface jitter makes a saved topology reproducible.
    uint32_t mix=2166136261u;
    for(auto byte:nic(i).mac.b)mix=(mix^byte)*16777619u;
    Ns window=(15000+mix%30000)*MS;
    const Ns now=eng->now();
    return now>=row.learnedAt&&now-row.learnedAt>=window?ArpEntry::Stale:ArpEntry::Reachable;
}
void checkNeighbor(int i,Ipv4 target,uint32_t ticket,unsigned sent){
    auto& port=adapter(i);
    auto it=currentNeighbor(port.arpCache,target,eng->now());
    if(it==port.arpCache.end()||it->second.validation!=ticket)return;
    auto& row=it->second;
    if(row.state!=ArpEntry::Delay&&row.state!=ArpEntry::Probe)return;
    if(sent==3||!powered||!port.ip.v||!carrier(nic(i))){
        port.arpCache.erase(it);
        return;
    }
    row.state=ArpEntry::Probe;
    arpSendRequest(target,i,false,row.mac);
    eng->scheduleEpochFor(this,SEC,&port.epochArp,port.epochArp,[this,i,target,ticket,sent](){
        checkNeighbor(i,target,ticket,sent+1);
    });
}
void useNeighbor(int i,Ipv4 target,ArpEntry& row){
    if(!eng||neighborState(i,row)!=ArpEntry::Stale)return;
    auto& port=adapter(i);
    row.state=ArpEntry::Delay;
    row.validation=++port.arpSerial;
    eng->scheduleEpochFor(this,5*SEC,&port.epochArp,port.epochArp,[this,i,target,ticket=row.validation](){
        checkNeighbor(i,target,ticket,0);
    });
}
void ipForward(const uint8_t* pkt,size_t len,Ipv4 hop,int i=0){
    auto& a=adapter(i);
    if(isLocalBroadcast(hop,i)){ethSend(Mac::broadcast(),ETH_IPV4,pkt,len,i);return;}
    auto neighbor=currentNeighbor(a.arpCache,hop,eng?eng->now():0);
    if(neighbor!=a.arpCache.end()&&neighbor->second.complete){
        if(kind==Kind::Server)useNeighbor(i,hop,neighbor->second);
        ethSend(neighbor->second.mac,ETH_IPV4,pkt,len,i);
        return;
    }
    if(a.arpWaiters.size()>=256)return;
    a.arpWaiters.push_back({hop,{pkt,pkt+len},receiving,eng?eng->now():0});
    arpResolve(hop,1,i);
}
void arpResolve(Ipv4 target,int attempt=1,int i=0){
    auto& a=adapter(i);
    if(!eng||a.arpPending.count(target))return;
    const uint32_t ticket=++a.arpSerial;
    a.arpPending[target]=ticket;
    arpSendRequest(target,i);
    eng->scheduleEpochFor(this,SEC,&a.epochArp,a.epochArp,[this,target,attempt,i,ticket](){
        auto& port=adapter(i);
        auto it=port.arpPending.find(target);
        if(it==port.arpPending.end()||it->second!=ticket)return;
        port.arpPending.erase(it);
        if(port.arpCache.count(target))return;
        if(attempt<3)return arpResolve(target,attempt+1,i);
        port.arpWaiters.erase(std::remove_if(port.arpWaiters.begin(),port.arpWaiters.end(),
            [target](const auto& w){return w.nextHop==target;}),port.arpWaiters.end());
        if(log)log(nic(i).name+" / ARP. Нет ответа от "+target.str()+". Проверьте адрес, кабель и VLAN.");
    });
}
void arpSendRequest(Ipv4 target,int i=0,bool probe=false,Mac destination=Mac::broadcast()){
    ArpPkt a;a.op=ArpPkt::REQUEST;a.sha=nic(i).mac;a.spa=probe?Ipv4():adapter(i).ip;
    a.tha=Mac::zero();a.tpa=target;
    std::vector<uint8_t> pl(ArpPkt::LEN);a.write(pl.data());
    ethSend(destination,ETH_ARP,pl.data(),pl.size(),i);
}
void ethSend(Mac dst,uint16_t type,const uint8_t* pl,size_t len,int i=0){
    if(!eng)return;
    Frame f=makeFrame(dst,nic(i).mac,type,{pl,pl+len});
    sendFrame(*eng,nic(i),std::move(f));
}
void onArp(const uint8_t* p,size_t len,int i=0,bool unicast=true){
    auto a=ArpPkt::parse(p,len);
    if(!a||(a->op!=ArpPkt::REQUEST&&a->op!=ArpPkt::REPLY)||a->sha.isMulticast()||a->sha.isZero())return;
    auto& port=adapter(i);
    auto& dhcp=port.dhcpClient;
    if(dhcp.state==DhcpClient::State::Probing&&a->sha!=nic(i).mac&&
       (a->spa==dhcp.offered||(!a->spa.v&&a->op==ArpPkt::REQUEST&&a->tpa==dhcp.offered))){
        decision="Конфликт DHCP. Адрес "+dhcp.offered.str()+" занят. Сообщаем серверу и ждём новый адрес.";
        dhcp.decline();return;
    }
    if(a->spa.v&&a->spa==port.ip&&a->sha!=nic(i).mac){
        decision="Конфликт IPv4. На адрес "+a->spa.str()+" отвечает другой MAC.";
        if(port.dhcpClientOn&&dhcp.usable()&&dhcp.offered==a->spa)dhcp.defend();
        if(log)log(decision);
        return;
    }
    bool ours=port.ip.v&&a->tpa==port.ip;
    const Ns now=eng?eng->now():0;
    const bool weak=kind==Kind::Server&&(!unicast||a->op==ArpPkt::REQUEST||!ours||a->tha!=nic(i).mac);
    auto prior=currentNeighbor(port.arpCache,a->spa,now);
    // Repeated advertisements of the same MAC do not prove reachability
    // and must not postpone or restart a pending unicast validation.
    bool keep=weak&&prior!=port.arpCache.end()&&prior->second.mac==a->sha;
    bool learned=keep||mergeNeighbor(port.arpCache,*a,ours||port.arpPending.count(a->spa),now,ArpEntry::hostLifetime);
    if(learned){
        port.arpPending.erase(a->spa);
        if(kind==Kind::Server&&!keep){
            auto& row=port.arpCache.at(a->spa);
            row.binding=++nextBinding;
            if(weak)row.state=ArpEntry::Stale;
        }
    }
    decision=nic(i).name+(a->op==ArpPkt::REPLY?(learned?" · Получен ответ ARP. Обновлена таблица соседей.":" · Этот ответ ARP нам не нужен."):
        (ours?" · Запрошен наш IP. Отправляем свой MAC.":" · Запрошен другой IP. Ответ не нужен."));
    if(port.ip.v&&a->op==ArpPkt::REQUEST&&a->tpa==port.ip){
        ArpPkt r;r.op=ArpPkt::REPLY;r.sha=nic(i).mac;r.spa=port.ip;r.tha=a->sha;r.tpa=a->spa;
        std::vector<uint8_t> pl(ArpPkt::LEN);r.write(pl.data());
        ethSend(a->sha,ETH_ARP,pl.data(),pl.size(),i);
    }
    flushArpWaiters(i);
}
void flushArpWaiters(int i=0){
    auto& a=adapter(i);
    for(auto it=a.arpWaiters.begin();it!=a.arpWaiters.end();){
        auto e=currentNeighbor(a.arpCache,it->nextHop,eng?eng->now():0);
        if(e!=a.arpCache.end()&&e->second.complete){
            if(kind==Kind::Server)useNeighbor(i,it->nextHop,e->second);
            // Account for initial neighbour resolution only for our own
            // pending Echo Request. Do not infer this interval from unrelated
            // ARP traffic, and never subtract it from the real ping RTT.
            const auto& ip=it->ipPayload;
            if(eng&&!pings.empty()&&ip.size()>=Ipv4Hdr::LEN+8){
                auto h=Ipv4Hdr::parse(ip.data(),ip.size());
                const auto icmp=ip.data()+Ipv4Hdr::LEN;
                if(h&&!ip4::start(*h)&&h->proto==PROTO_ICMP&&icmp[0]==ICMP_ECHO&&h->src==a.ip){
                    auto found=pings.find(rd16(icmp+4));
                    if(found!=pings.end()&&found->second.running&&found->second.dst==h->dst){
                        auto& stamps=found->second.sentAt;
                        auto st=stamps.find(rd16(icmp+6));
                        if(st!=stamps.end())st->second.arp=eng->now()-st->second.sent;
                    }
                }
            }
            Release release(*this,it->parent,eng?eng->now()-it->since:0);
            ethSend(e->second.mac,ETH_IPV4,ip.data(),ip.size(),i);
            it=a.arpWaiters.erase(it);
        }else ++it;
    }
}
