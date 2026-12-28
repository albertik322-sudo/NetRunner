// Numbered GRE, RFC 2784 and RFC 2890. A point-to-point port has
// no ARP, Ethernet header or artificial zero-delay link. Only the outer
// packet competes for bandwidth on the physical path.
void greOut(int i,const Bytes& packet){
    auto it=tunnels.find(ifaces[i].gre);
    if(it==tunnels.end()||it->second.iface!=i||packet.size()<20)return;
    auto& t=it->second;
    auto& port=*ports[i];
    auto before=t.state.tx;
    tunnelSend(t,packet);
    if(before==t.state.tx){++port.txDrops;return;}
    ++port.txFrames;port.txBytes+=packet.size();
    if(packet[16]>>4==14)++port.txMulticast;else ++port.txUnicast;
}
void greProbe(vpn::Tunnel& t){
    // Cisco GRE keepalive. The reply is built by the initiating router.
    // The other end forwards it as an ordinary IPv4 packet. Its TTL,
    // input/output filters and return route therefore matter.
    auto& c=t.cfg;auto& state=t.state;
    auto response=vpn::gre({},c.pair,0);
    Bytes packet(20+response.size());
    Ipv4Hdr ip;ip.src=c.endpoint;ip.dst=c.source;ip.proto=47;ip.ttl=255;
    ip.totalLen=uint16_t(packet.size());ip.id=ipIdCounterLocal++;
    ip.write(packet.data());std::copy(response.begin(),response.end(),packet.begin()+20);
    tunnelTransport(t,vpn::gre(packet,c.pair),ecn::NotEct);
    ++state.probes;state.missed=std::min(255,state.missed+1);
    state.probeAt=eng->now()+SEC*c.keepalive;
}
bool greLine(vpn::Tunnel& t){
    auto& c=t.cfg;auto& s=t.state;
    const auto now=eng->now();
    if(!ports[t.iface]->up||!c.enabled){
        s.missed=0;s.keepDown=false;s.probeAt=0;s.retryAt=0;
        return false;
    }
    if(s.retryAt>now)return false;
    auto path=tunnelPath(c);
    if(path==Underlay::Recursive){
        ++s.recursive;s.retryAt=now+60*SEC;
        s.issue="Путь к "+c.endpoint.str()+" ведёт обратно в туннель. Задайте маршрут /32 через провайдера. Следующая попытка через 60 с.";
        if(log)log("%TUN-5-RECURDOWN: "+ports[t.iface]->name+". "+s.issue+"\n");
    }
    if(path!=Underlay::Available){
        s.missed=0;s.keepDown=false;s.probeAt=0;
        return false;
    }
    if(s.retryAt){s.retryAt=0;s.issue.clear();}
    if(c.keepalive&&now>=s.probeAt){
        if(!s.keepDown&&s.missed>=c.retries){
            s.keepDown=true;++s.lineFailures;
            s.issue="Нет ответа на "+std::to_string(c.retries)+" проверок GRE подряд. Проверьте путь в обе стороны и фильтры IP 47.";
        }
        greProbe(t);
    }
    return !s.keepDown;
}
// Periodic routing work may restart on an unrelated link change. Preserve
// the exact next keepalive/retry deadline instead of rounding it up.
void greTick(bool deadline=false){
    bool changed=false;
    const auto now=eng->now();Ns next=now+SEC;
    for(auto& [id,t]:tunnels)if(t.iface>=0){
        auto& s=t.state;
        bool up=greLine(t);
        auto mtu=up&&changedGre6?gre6Mtu(t.iface):0u;
        if(up!=s.line||s.lastMtu6!=mtu){
            s.lastMtu6=mtu;if(changedGre6)changedGre6(t.iface);
        }
        if(up!=s.line){
            changed=true;s.line=up;
            if(!up)s.ready=false;
            if(log)log("%LINEPROTO-5-UPDOWN: "+ports[t.iface]->name+(up?" up\n":" down\n"));
        }
        if(s.probeAt>now)next=std::min(next,s.probeAt);
        if(s.retryAt>now)next=std::min(next,s.retryAt);
    }
    if(changed&&deadline)refreshRoutingLinks();
    else if(next<now+SEC)
        eng->scheduleEpochFor(this,next-now,&routingEpoch,routingEpoch,[this](){if(powered)greTick(true);});
}
bool greResponse(vpn::Tunnel& t,const uint8_t* data,size_t n){
    uint32_t key=0;auto off=vpn::greStart(data,n,key,0);
    if(!off||key!=t.cfg.pair||n!=off)return false;
    auto& s=t.state;
    if(!t.cfg.keepalive||!s.missed||!t.cfg.enabled||!ports[t.iface]->up||
        s.retryAt>eng->now()||!tunnelOnline(t.cfg)){
        decision="GRE · ответ без активного запроса.";return true;
    }
    ++s.rx;s.rxBytes+=20+n;++s.returned;s.lastReturn=s.lastPacket=eng->now();
    s.missed=0;s.ready=true;s.issue.clear();
    if(s.keepDown){s.keepDown=false;s.line=true;refreshRoutingLinks();
        if(changedGre6)changedGre6(t.iface);
        if(log)log("%LINEPROTO-5-UPDOWN: "+ports[t.iface]->name+" up\n");}
    decision="GRE · ответ на проверку "+ports[t.iface]->name+". Путь в обе стороны работает.";
    return true;
}
bool greReflection(const vpn::Config& c,const Ipv4Hdr& h,const uint8_t* data,size_t n)const{
    if(n<24||h.proto!=47||ip4::fragmented(h)||h.src!=c.source||h.dst!=c.endpoint)return false;
    uint32_t key=0;size_t off=vpn::greStart(data+20,n-20,key,0);
    return off&&off+20==n&&key==c.pair;
}
// RFC 7676 section 3. IPv6 requires at least a 1280-byte link MTU.
// A smaller delivery path must fragment the OUTER IPv4 datagram only.
std::function<void(int)> changedGre6;
unsigned gre6Mtu(int i){
    auto it=tunnels.find(ifaces.at(i).gre);
    if(it==tunnels.end()||it->second.iface!=i)return 1280;
    return unsigned(std::max(1280,tunnelMtu(it->second)));
}
void gre6Out(int i,const uint8_t* data,size_t n){
    auto it=tunnels.find(ifaces.at(i).gre);
    if(it==tunnels.end()||it->second.iface!=i||!online(i))return;
    auto& t=it->second;auto& c=t.cfg;auto& state=t.state;
    auto& port=*ports[i];
    auto h=v6::Header::parse(data,n);
    int mtu=tunnelMtu(t);
    if(!h||h->length+40u!=n||n>size_t(std::max(1280,mtu))||!tunnelOnline(c)){
        ++port.txDrops;tunnelDrop(t,"Проверьте длину IPv6, MTU и внешний путь GRE.");return;
    }
    bool split=n>size_t(mtu);
    auto payload=vpn::gre(Bytes(data,data+n),c.pair,ETH_IPV6);
    ++state.ipSent;++state.sent6;++state.tx;
    state.txBytes+=payload.size()+20;state.lastPacket=eng->now();
    if(split)++state.outerSplits;
    ++port.txFrames;port.txBytes+=n;
    if(h->dst.multicast())++port.txMulticast;else ++port.txUnicast;
    decision="IPv6 через "+port.name+" · "+h->src.str()+" → "+h->dst.str()+".";
    tunnelOuter(t,47,payload,!split,ecn::get(h->traffic),c.outerClass(h->traffic),
                split?unsigned(mtu+c.overhead()):0u);
}
void gre6In(vpn::Tunnel& t,const uint8_t* data,size_t n,ecn::Code outer){
    auto& s=t.state;
    if(!online(t.iface)||!tunnelOnline(t.cfg)){
        ++s.drops;decision="Интерфейс GRE выключен или недоступен.";return;
    }
    auto h=v6::Header::parse(data,n);
    if(!h||n!=40u+h->length||n>1500||!receive6){
        tunnelDrop(t,"Некорректный пакет или стек IPv6 выключен.");return;
    }
    uint8_t ds=h->traffic;
    if(!ecn::decapsulate(ds,outer)){
        ++s.ecnRejected;tunnelDrop(t,"Метка CE не совместима с внутренним IPv6 без ECN.");return;
    }
    auto& port=*ports[t.iface];
    ++port.rxFrames;port.rxBytes+=n;
    if(h->dst.multicast())++port.rxMulticast;else ++port.rxUnicast;
    ++s.ipReceived;++s.received6;s.lastPacket=eng->now();s.issue.clear();s.ready=true;
    if(ds!=h->traffic){
        Bytes adjusted(data,data+n);
        ecn::set6(adjusted.data(),ecn::get(ds));
        if(outer==ecn::Ce)++s.ecnRelayed;
        receive6(t.iface,adjusted.data(),n,{});
    }else receive6(t.iface,data,n,{});
    decision="GRE · IPv6 "+h->src.str()+" → "+h->dst.str()+". "+decision;
}
