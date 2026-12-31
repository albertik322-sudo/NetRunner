// Policy-based site-to-site tunnels. The ordinary routing table resolves
// each public endpoint. A matching inner packet must never fall back to a
// plaintext Internet route while its configured tunnel is waiting for a peer.
std::map<int,vpn::Tunnel> tunnels;
std::shared_ptr<vpn::Keyring> tunnelKeys;
std::string checkTunnel(const vpn::Config& c)const{
    if(c.routed&&!c.numbered())return "Для GRE укажите два разных адреса узлов одной внутренней сети с префиксом до /31. Внешние адреса должны быть за её пределами.";
    if(!c.valid())return "Проверьте сети, адреса концов и MTU. Адреса внешней линии не должны попадать в сети площадок.";
    if(c.kind!=vpn::Kind::Gre&&!vpn::wireAvailable)return "Для этого профиля нужен модуль защищённых соединений.";
    if(c.routed&&greIndex(c.id)<0&&ports.size()>=128)return "У маршрутизатора уже 128 интерфейсов.";
    for(int i=0;i<int(ifaces.size());++i){
        auto& f=ifaces[i];if(!f.ip.v||!f.vrf.empty())continue;
        if(f.gre&&c.source==f.ip)return "Для внешней линии выберите адрес вне туннеля.";
        if(c.routed&&f.gre!=c.id&&!((f.ip.v^c.local.ip.v)&maskBits(std::min(f.prefixLen,c.local.bits))))
            return "Внутренняя сеть туннеля пересекается с сетью "+ports[i]->name+".";
    }
    for(auto& [id,t]:tunnels)if(c.id!=id){
        auto& b=t.cfg;
        if(!c.routed&&!b.routed&&c.local==b.local&&c.remote==b.remote)
            return "Для этой пары сетей уже задан Tunnel"+std::to_string(id)+".";
        if(c.source==b.source&&c.endpoint==b.endpoint){
            if(c.kind==vpn::Kind::Ipsec&&b.kind==vpn::Kind::Ipsec)return "Эти внешние адреса уже используются одним профилем IPsec.";
            if(c.kind!=vpn::Kind::Gre&&b.kind!=vpn::Kind::Gre&&
               ((c.kind==vpn::Kind::Ipsec&&(b.listen==500||b.listen==4500))||
                (b.kind==vpn::Kind::Ipsec&&(c.listen==500||c.listen==4500))))
                return "Порты UDP 500 и 4500 этой линии заняты IPsec.";
            if(c.kind==vpn::Kind::Gre&&b.kind==vpn::Kind::Gre&&c.pair==b.pair)
                return "Укажите другой номер GRE для этой линии.";
            if(c.kind!=vpn::Kind::Gre&&b.kind!=vpn::Kind::Gre&&c.listen==b.listen&&c.port==b.port)
                return "Эта пара UDP-портов уже занята на линии.";
        }
    }
    return {};
}
// A tunnel keeps its interface number across reconfiguration so that
// protocol tables, counters and callbacks never point to a different port.
int greIndex(int id)const{
    if(id>0)for(int i=0;i<int(ifaces.size());++i)if(ifaces[i].gre==id)return i;
    return -1;
}
int grePort(int id){
    if(id<1||id>64)return -1;
    if(int i=greIndex(id);i>=0)return i;
    if(ports.size()>=128)return -1;
    auto& port=*addIface("Tunnel"+std::to_string(id),100'000'000);
    port.mac={};port.up=false;
    ifaces.back().gre=id;
    return int(ifaces.size())-1;
}
void detachGre(int id){
    int i=greIndex(id);if(i<0)return;
    ports[i]->up=false;
    ifaces[i].ip={};ifaces[i].mask={};ifaces[i].prefixLen=0;
    ports[i]->clearCounters(eng?eng->now():0);
    if(changedGre6)changedGre6(i);
}
bool greUp(int i)const{
    auto t=tunnels.find(ifaces[i].gre);
    return powered&&t!=tunnels.end()&&t->second.iface==i&&t->second.cfg.enabled&&t->second.state.line;
}
std::string setTunnel(const vpn::Config& cfg){
    auto error=checkTunnel(cfg);if(!error.empty())return error;
    int i=-1;
    if(cfg.routed){
        i=grePort(cfg.id);
        if(i<0)return "На маршрутизаторе может быть до 128 интерфейсов.";
        auto& f=ifaces[i];
        if(!f.ip.v)ports[i]->up=true;
        f.ip=cfg.local.ip;f.prefixLen=cfg.local.bits;f.mask=Ipv4(maskBits(f.prefixLen));
    }else detachGre(cfg.id);
    tunnels[cfg.id]=vpn::Tunnel{cfg,{},i};
    if(i>=0&&changedGre6)changedGre6(i);
    refreshRoutingLinks();return {};
}
void clearTunnel(int id){
    detachGre(id);
    tunnels.erase(id);refreshRoutingLinks();
}
enum class Underlay { Available, Offline, Recursive };
Underlay tunnelPath(const vpn::Config& cfg){
    Route r;
    if(!powered||!cfg.enabled||!isOwnAddress(cfg.source)||isOwnAddress(cfg.endpoint)||!lookup(cfg.endpoint,r))
        return Underlay::Offline;
    auto hop=r.connected?r.ifIndex:direct(r.nextHop);
    if(hop<0||ifaces[hop].loopback)return Underlay::Offline;
    // Do not encapsulate the outer packet back into a tunnel. This profile
    // requires an independent physical route to the remote endpoint.
    return ifaces[hop].gre?Underlay::Recursive:Underlay::Available;
}
bool tunnelOnline(const vpn::Config& cfg){return tunnelPath(cfg)==Underlay::Available;}
vpn::Tunnel* tunnelFor(Ipv4 src,Ipv4 dst){
    vpn::Tunnel* best=nullptr;
    for(auto& [id,t]:tunnels){
        auto& c=t.cfg;
        if(c.routed||!c.remote.contains(dst)||!c.local.contains(src))continue;
        if(!best||std::tie(c.remote.bits,c.local.bits)>std::tie(best->cfg.remote.bits,best->cfg.local.bits))best=&t;
    }
    return best;
}
void tunnelDrop(vpn::Tunnel& t,std::string reason){
    ++t.state.drops;t.state.issue=std::move(reason);
    decision="Tunnel"+std::to_string(t.cfg.id)+". "+t.state.issue;
}
int tunnelOuterMtu(const vpn::Tunnel& t){
    Route route;
    int mtu=1500;
    if(lookup(t.cfg.endpoint,route)){
        auto i=route.connected?route.ifIndex:direct(route.nextHop);
        mtu=int(ipMtu(i));
    }
    if(eng&&t.state.mtuExpires>eng->now())mtu=std::min(mtu,t.state.outerMtu);
    return mtu;
}
int tunnelMtu(const vpn::Tunnel& t){
    auto link=tunnelOuterMtu(t);
    // The total ESP wire length in this profile is a multiple of four.
    if(t.cfg.kind==vpn::Kind::Ipsec)link&=~3;
    return std::min(t.cfg.mtu,link-t.cfg.overhead(t.state.udpEsp()||t.state.negotiatingNat()));
}
void tunnelOuter(vpn::Tunnel& t,uint8_t proto,const Bytes& payload,bool df,ecn::Code code,uint8_t dscp,unsigned splitAt=0){
    auto& c=t.cfg;
    if(df&&payload.size()>=8){
        auto& pending=t.state.recent;
        while(!pending.empty()&&(pending.size()>=128||eng->now()>=pending.front().when+60*SEC))
            pending.pop_front();
        vpn::State::SentOuter packet{eng->now(),ipIdCounterLocal,uint16_t(payload.size()+20),proto,{}};
        std::copy_n(payload.begin(),8,packet.start.begin());
        pending.push_back(packet);
    }
    if(code!=ecn::NotEct)++t.state.ecnOuter;
    ipSendLocal(c.endpoint,proto,payload,c.source,64,true,df,code,dscp,splitAt);
}
bool tunnelMtuFeedback(const Ipv4Hdr& h,const uint8_t* data,size_t n){
    if(n<36||data[0]!=ICMP_DEST_UNREACH||data[1]!=4||ipChecksum(data,n))return false;
    auto q=Ipv4Hdr::parse(data+8,n-8);
    if(!q||q->src!=h.dst||!(q->flagsFrag&ip4::df)||q->totalLen<28)return false;
    auto mtu=rd16(data+6);
    if(mtu<576||mtu>=q->totalLen)return false;
    for(auto& [id,t]:tunnels){
        auto& s=t.state;
        if(!t.cfg.enabled||t.cfg.endpoint!=q->dst||t.cfg.source!=q->src)continue;
        auto found=std::find_if(s.recent.begin(),s.recent.end(),[&](const auto& sent){
            return sent.id==q->id&&sent.proto==q->proto&&sent.size==q->totalLen&&
                sent.when+60*SEC>eng->now()&&std::equal(sent.start.begin(),sent.start.end(),data+28);
        });
        if(found==s.recent.end())continue;
        s.recent.erase(found);
        if(mtu>=tunnelOuterMtu(t))return true;
        s.outerMtu=mtu;s.mtuExpires=eng->now()+600*SEC;++s.mtuUpdates;
        if(t.iface>=0&&changedGre6)changedGre6(t.iface);
        decision="Tunnel"+std::to_string(id)+" · ICMP 3/4. MTU внешнего пути "+std::to_string(mtu)+
            " байт, для внутреннего IPv4 доступно "+std::to_string(tunnelMtu(t))+".";
        return true;
    }
    return false;
}
void tunnelTransport(vpn::Tunnel& t,Bytes payload,ecn::Code code,uint8_t dscp=0){
    auto& c=t.cfg;
    if(!tunnelOnline(c)){tunnelDrop(t,"Нет пути к внешнему адресу "+c.endpoint.str()+".");return;}
    uint8_t proto=47;
    if(c.kind!=vpn::Kind::Gre){
        proto=PROTO_UDP;
        if(c.kind==vpn::Kind::AwgModel){
            // Preserve a visibly synthetic envelope for the overhead lab.
            // No traffic classification, camouflage or system proxy settings.
            payload.insert(payload.begin(),size_t(c.padding),0);
            wr32(payload.data(),0x4e545732);wr16(payload.data()+4,uint16_t(c.padding));
        }
        payload=udpPacket(c.source,c.endpoint,c.listen,t.state.destPort(c),payload);
    }
    if(payload.size()+20>1500){tunnelDrop(t,"Внешний пакет больше 1500 байт.");return;}
    ++t.state.tx;t.state.txBytes+=payload.size()+20;t.state.lastPacket=eng->now();
    tunnelOuter(t,proto,payload,c.kind==vpn::Kind::Gre,code,dscp);
}
#include "Gre.inc"

void tunnelDeliver(vpn::Tunnel& t,const uint8_t* data,size_t n,ecn::Code outer){
    auto& c=t.cfg;auto& state=t.state;
    auto h=Ipv4Hdr::parse(data,n);
    // The tunnel MTU limits transmission. A peer can use another MTU.
    if(!h||h->totalLen!=n||n>1500||n<20||!ip4::valid(*h)){
        tunnelDrop(t,"Проверьте размер и формат внутреннего пакета.");return;
    }
    int inbound=-c.id;
    if(c.routed){
        inbound=t.iface;
        bool probe=greReflection(c,*h,data,n);
        if(inbound<0||!ports[inbound]->up||!c.enabled||!tunnelOnline(c)||
            (!online(inbound)&&!(probe&&state.keepDown))){
            if(!state.keepDown&&!state.retryAt)tunnelDrop(t,"Линия GRE не работает.");
            else ++state.drops;
            return;
        }
        // Only a valid, empty reverse GRE probe may reflect an outer
        // endpoint address. Ordinary routed traffic is not a keepalive.
        if(probe)++state.reflected;
        else if(h->src==c.source||h->dst==c.endpoint||h->dst==c.source||h->src==c.endpoint){
            tunnelDrop(t,"Во внутреннем пакете указан внешний адрес GRE.");return;
        }
        if(!probe){
            auto& port=*ports[inbound];
            ++port.rxFrames;port.rxBytes+=n;
            if(h->dst.v>>28==14)++port.rxMulticast;else ++port.rxUnicast;
            ++state.ipReceived;
        }
    }else if(!c.remote.contains(h->src)||!c.local.contains(h->dst)){
        tunnelDrop(t,"Адрес отправителя или получателя вне разрешённых сетей.");return;
    }
    // Do this only after checking the original packet. IPsec/WireGuard
    // have already validated the authenticated inner packet at this point.
    uint8_t ds=h->tos;
    if(!ecn::decapsulate(ds,outer)){
        ++state.ecnRejected;
        tunnelDrop(t,"Внешний заголовок помечен CE, а внутренний пакет не поддерживает ECN.");return;
    }
    if(!c.routed)++state.ipReceived;
    if(!state.keepDown)state.issue.clear();
    state.lastPacket=eng->now();
    if(ds!=h->tos){
        Bytes adjusted(data,data+n);adjusted[1]=ds;
        wr16(adjusted.data()+10,0);
        wr16(adjusted.data()+10,ipChecksum(adjusted.data(),Ipv4Hdr::LEN));
        if(outer==ecn::Ce)++state.ecnRelayed;
        onIpv4(inbound,adjusted.data(),n);
    }else onIpv4(inbound,data,n);
    decision=std::string(vpn::label(c.kind))+" · внутренний пакет "+h->src.str()+" → "+h->dst.str()+". "+decision;
}
// NAT-T uses UDP 4500 only after detection. IKE has a four-byte non-ESP
// marker, ESP starts with its actual SPI, and a NAT keepalive is a single FF.
bool sendIpsec(vpn::Tunnel& t,const Bytes& body,uint16_t localPort,uint16_t remotePort,uint8_t dsByte=0){
    auto& c=t.cfg;auto& s=t.state;
    if(!tunnelOnline(c)){tunnelDrop(t,"Нет внешнего маршрута к "+c.endpoint.str()+".");return false;}
    auto payload=localPort?udpPacket(c.source,c.endpoint,localPort,remotePort,body):body;
    if(payload.size()+20>1500){tunnelDrop(t,"Внешний пакет IPsec превышает MTU.");return false;}
    ++s.tx;s.txBytes+=payload.size()+20;s.lastPacket=eng->now();
    if(localPort==4500)s.lastUdpSent=s.lastPacket;
    bool esp=!localPort||(localPort==4500&&body.size()>=8&&rd32(body.data()));
    tunnelOuter(t,localPort?PROTO_UDP:50,payload,esp,esp?ecn::get(dsByte):ecn::NotEct,esp?c.outerClass(dsByte):0);
    return true;
}
bool tunnelIpsec(vpn::Tunnel& t,int op,const uint8_t* data=nullptr,size_t n=0,
                 uint16_t localPort=500,uint16_t remotePort=500,ecn::Code outer=ecn::NotEct){
    auto& c=t.cfg;auto& state=t.state;
    if(!tunnelKeys||!state.createIpsec(*tunnelKeys,c)){
        tunnelDrop(t,"Недоступен модуль IPsec.");return false;
    }
    state.setPath(c,localPort,remotePort);
    const bool incomingInit=op==1&&n>=28&&data[18]==34;
    for(int count=0;count<=70;++count){
        vpn::Bytes out;
        auto before=state.sa.spiIn();
        int result=state.ipsecEvent(eng->now(),op,data,n,out);
        if(op==0&&result>=0&&n>=20&&state.pendingDs.size()<64)
            state.pendingDs.push_back(data[1]);
        if(result==-6&&!state.sa.queued())state.pendingDs.clear();
        if(result<0){
            switch(result){
                case -3:tunnelDrop(t,"Пакет не прошёл проверку целостности IPsec.");break;
                case -4:++state.replayDrops;tunnelDrop(t,"Повторный или устаревший пакет IPsec. Проверьте номер последовательности.");break;
                case -5:tunnelDrop(t,"Селекторы не совпали. Внутренние сети площадок должны быть зеркальными.");break;
                case -6:tunnelDrop(t,"Нет ответа IKEv2. Проверьте путь, UDP 500 и 4500 и настройку второго конца.");break;
                case -7:tunnelDrop(t,"Не пройдена проверка IKE_AUTH. Сверьте номер учебной пары.");break;
                case -8:tunnelDrop(t,"Пока идёт согласование, очередь пакетов заполнена.");break;
                case -9:tunnelDrop(t,"Неизвестный сеанс IPsec. Повторите согласование IKEv2.");break;
                default:tunnelDrop(t,"Ошибка обработки сообщения IKEv2 или ESP.");break;
            }
            return false;
        }
        // Reply to a translated source port. Never learn a route from a
        // keepalive, failed validation or the unauthenticated first exchange.
        if(state.ready&&localPort==4500&&((op==2&&result==3)||(op==1&&n>=28&&
           ((data[18]==35&&(before!=state.sa.spiIn()||result==1))||data[18]==37))))
            state.peerPort=remotePort;
        if(!state.ready||!state.udpEsp())state.peerPort=0;
        if(!state.ready&&op==5)state.issue.clear();
        if(state.ready&&before!=state.sa.spiIn())state.issue.clear();
        if(!result)return true;
        if(result==3){
            tunnelDeliver(t,out.data(),out.size(),outer);
        }else{
            const bool ike=result==1;
            const bool initial=ike&&out.size()>=28&&out[18]==34;
            const bool response=initial&&(out[19]&0x20)&&incomingInit;
            const bool encapsulated=initial?(response&&localPort==4500):
                (ike&&out.size()>=28&&out[18]==35?state.negotiatingNat():state.udpEsp());
            if(ike&&encapsulated)out.insert(out.begin(),4,0);
            uint16_t sourcePort=encapsulated?4500:ike?500:0;
            uint16_t targetPort=response?remotePort:initial?500:encapsulated?
                (state.peerPort?state.peerPort:4500):500;
            auto code=ike?0:state.nextDs();
            if(!sendIpsec(t,out,sourcePort,targetPort,code))return false;
        }
        data=nullptr;n=0;op=4;
    }
    tunnelDrop(t,"Слишком много пакетов в очереди IPsec.");return false;
}
void tunnelWire(vpn::Tunnel& t,int op,const uint8_t* data=nullptr,size_t n=0,uint16_t observedPort=0,ecn::Code outer=ecn::NotEct){
    auto& s=t.state;
    if(!tunnelKeys||!s.create(*tunnelKeys,t.cfg,eng->now())){tunnelDrop(t,"Не удалось открыть учебный сеанс WireGuard.");return;}
    // BoringTun can release multiple queued packets upon receipt of a reply.
    // Always drain with an empty input, never resubmit a datagram.
    // Must track MAX_QUEUE_DEPTH in the pinned BoringTun 0.7.1. Excess
    // packets are dropped there without an error code. Record the loss
    // locally without displacing an older packet's ECN tag.
    constexpr size_t wireQueueDepth=256;
    Bytes confirmation,received;
    for(size_t count=0;count<=wireQueueDepth;++count){
        Bytes output;
        int code=s.event(eng->now(),op,data,n,output);
        const bool packet=code==1&&output.size()>32&&vpn::wireType(output.data(),output.size())==4;
        if(!confirmation.empty()){
            // The first queued transport packet confirms the new session.
            // Keep the original confirmation if the queue produced no data.
            // Never modify an authenticated message or reuse its counter.
            if(!packet)tunnelTransport(t,std::move(confirmation),ecn::NotEct);
            confirmation.clear();
        }
        if(code<0){
            if(op==2||code==-2)s.pendingDs.clear();
            tunnelDrop(t,code==-2?"Сеанс прерван. Перезапустите туннель.":"WireGuard не принял сообщение. Проверьте номер пары, адрес соседа и ответ второго конца.");
            return;
        }
        if(op==1&&observedPort&&n&&vpn::wireType(data,n)!=3&&
           (s.ready||(data[0]==1&&code==1&&vpn::wireType(output.data(),output.size())==2)))
            s.peerPort=observedPort;
        // A crossed type 1 only asks us to respond. Polling BoringTun before
        // the session is confirmed requeues the oldest packet at the tail,
        // separating it from its ECN tag. Flush only on an accepted response
        // (type 2) or transport packet (type 4, including keepalive).
        const bool drain=op==1&&s.ready&&!s.pendingDs.empty()&&
            (n?(data[0]==2||data[0]==4):packet);
        if(code==2){
            // Older outbound packets must precede any synchronous reply.
            received=std::move(output);
        }else if(drain&&n&&data[0]==2&&code==1&&output.size()==32&&
                 vpn::wireType(output.data(),output.size())==4){
            // BoringTun prepares an empty keepalive before it drains data.
            // As in Linux, transmit it only if there is no data to send.
            confirmation=std::move(output);
        }else{
            auto sent=ecn::NotEct;
            if(op==0&&n>=20){
                if(packet)sent=ecn::get(data[1]);
                else if(s.pendingDs.size()<wireQueueDepth)s.pendingDs.push_back(data[1]);
                else tunnelDrop(t,"Переполнена очередь ожидания сеанса WireGuard. Пакет отброшен.");
            }else if(packet)sent=ecn::get(s.nextDs());
            if(code)tunnelTransport(t,std::move(output),sent);
        }
        if(!drain||s.pendingDs.empty())break;
        data=nullptr;n=0;
    }
    if(!received.empty())tunnelDeliver(t,received.data(),received.size(),outer);
}
bool tunnelInput(const Ipv4Hdr& h,const uint8_t* data,size_t n){
    if(tunnels.empty()||!eng)return false;
    if(h.proto==PROTO_ICMP)return tunnelMtuFeedback(h,data,n);
    bool gre=h.proto==47;
    if(!gre&&h.proto!=50&&(h.proto!=PROTO_UDP||n<8))return false;
    bool matched=false;
    for(auto& [id,t]:tunnels){
        auto& c=t.cfg;auto& s=t.state;
        if(c.endpoint!=h.src||c.source!=h.dst)continue;
        if(c.kind==vpn::Kind::Ipsec){
            const bool udp=h.proto==PROTO_UDP;
            uint16_t localPort=udp?rd16(data+2):0,remotePort=udp?rd16(data):0;
            if(h.proto!=50&&(!udp||(localPort!=500&&localPort!=4500)))continue;
            if(!c.enabled){tunnelDrop(t,"Туннель выключен.");return true;}
            if(udp&&(!remotePort||rd16(data+4)!=n||(rd16(data+6)&&udpChecksum(h.src,h.dst,data,n)!=0))){
                tunnelDrop(t,"Повреждён заголовок UDP.");return true;
            }
            ++s.rx;s.rxBytes+=n+20;s.lastPacket=eng->now();
            if(udp){data+=8;n-=8;}
            bool ike=localPort==500;
            if(localPort==4500){
                if(n==1&&data[0]==0xff){
                    ++s.natReceived;
                    decision="NAT-T · служебный пакет поддерживает запись трансляции. Ответ не нужен.";
                    return true;
                }
                if(n<4){tunnelDrop(t,"Неполный заголовок NAT-T.");return true;}
                ike=!rd32(data);
                if(ike){data+=4;n-=4;}
            }
            decision=std::string(ike?"IKEv2":"ESP")+(localPort==4500?" · NAT-T":"")+" · получено от "+h.src.str()+".";
            tunnelIpsec(t,ike?1:2,data,n,localPort,remotePort,ecn::get(h.tos));
            return true;
        }
        if(h.proto==50||(c.kind==vpn::Kind::Gre)!=gre)continue;
        uint16_t remotePort=gre?0:rd16(data);
        if(!gre&&(!remotePort||rd16(data+2)!=c.listen))continue;
        if(!gre&&remotePort!=c.port&&remotePort!=s.peerPort){
            // A translated source port may move. Do not guess if multiple
            // policies on this local socket share the same remote address.
            bool ambiguous=false;
            for(auto& [key,other]:tunnels)if(key!=id&&other.cfg.kind!=vpn::Kind::Gre&&
                other.cfg.endpoint==c.endpoint&&other.cfg.source==c.source&&other.cfg.listen==c.listen){
                ambiguous=true;break;
            }
            if(ambiguous)continue;
        }
        matched=true;
        if(gre){
            if(c.routed&&greResponse(t,data,n))return true;
            uint32_t key=0;
            if(c.routed&&n>=4&&rd16(data+2)==ETH_IPV6){
                auto off=vpn::greStart(data,n,key,ETH_IPV6);
                if(!off||key!=c.pair)continue;
                ++s.rx;s.rxBytes+=20+n;gre6In(t,data+off,n-off,ecn::get(h.tos));return true;
            }
            auto off=vpn::greStart(data,n,key);if(!off||key!=c.pair)continue;
            if(!c.enabled){tunnelDrop(t,"Туннель выключен.");return true;}
            ++s.rx;s.rxBytes+=20+n;
            if(!c.routed||online(t.iface))s.ready=true;
            tunnelDeliver(t,data+off,n-off,ecn::get(h.tos));return true;
        }
        if(!c.enabled){tunnelDrop(t,"Туннель выключен.");return true;}
        if(rd16(data+4)!=n||(rd16(data+6)&&udpChecksum(h.src,h.dst,data,n)!=0)){
            tunnelDrop(t,"Повреждён заголовок UDP.");return true;
        }
        data+=8;n-=8;
        auto off=vpn::modelOffset(data,n);
        if((c.kind==vpn::Kind::AwgModel&&off!=size_t(c.padding))||(c.kind==vpn::Kind::WireGuard&&off)){
            tunnelDrop(t,"Не совпадают профили или размер заголовка двух площадок.");return true;
        }
        if(!vpn::wireType(data+off,n-off)){tunnelDrop(t,"Неизвестный формат сообщения.");return true;}
        ++s.rx;s.rxBytes+=28+n;s.lastPacket=eng->now();
        decision="WireGuard · принято служебное сообщение от "+h.src.str()+".";
        tunnelWire(t,1,data+off,n-off,remotePort,ecn::get(h.tos));return true;
    }
    if(matched)decision="GRE · у получателя нет туннеля с таким номером.";
    return matched;
}
static bool clampTcpMss(Bytes& pkt,int mtu){
    if(pkt.size()<44||pkt[9]!=PROTO_TCP||!(pkt[33]&TCP_SYN))return false;
    auto tcp=pkt.data()+20;auto end=size_t(tcp[12]>>4)*4;
    if(end<24||end>pkt.size()-20)return false;
    Ipv4 src(rd32(pkt.data()+12)),dst(rd32(pkt.data()+16));
    if(tcpChecksum(src,dst,tcp,pkt.size()-20))return false;
    for(size_t i=20;i<end;){
        int kind=tcp[i];if(!kind)break;
        if(kind==1){++i;continue;}
        if(i+1>=end||tcp[i+1]<2||i+tcp[i+1]>end)break;
        if(kind==2&&tcp[i+1]==4&&rd16(tcp+i+2)>mtu-40){
            wr16(tcp+i+2,mtu-40);wr16(tcp+16,0);
            wr16(tcp+16,tcpChecksum(src,dst,tcp,pkt.size()-20));return true;
        }
        i+=tcp[i+1];
    }
    return false;
}
void tunnelSend(vpn::Tunnel& t,Bytes inner,bool canIcmp=true,int ingress=-1){
    auto& c=t.cfg;auto& s=t.state;
    if(!eng||!c.enabled){tunnelDrop(t,"Туннель выключен. Для этих подсетей открытая передача запрещена.");return;}
    if(c.routed&&!online(t.iface)){++s.drops;decision="Tunnel"+std::to_string(c.id)+" выключен или ждёт ответ.";return;}
    if(!tunnelOnline(c)){tunnelDrop(t,"Нет пути до "+c.endpoint.str()+". Проверьте внешнюю линию.");return;}
    auto header=Ipv4Hdr::parse(inner.data(),inner.size());
    if(!header||header->totalLen!=inner.size()||!ip4::valid(*header)){
        tunnelDrop(t,"Недопустимый пакет IPv4.");return;
    }
    int mtu=tunnelMtu(t);
    if(inner.size()>size_t(mtu)){
        if(!(header->flagsFrag&ip4::df)){
            auto parts=ip4::split(inner,unsigned(mtu));
            if(parts.empty()){tunnelDrop(t,"Не удалось разделить внутренний пакет.");return;}
            s.innerFragments+=parts.size();fragmentsSent+=parts.size();
            for(auto& part:parts)tunnelSend(t,std::move(part),false);
            decision+=" Фрагментов перед инкапсуляцией "+std::to_string(parts.size())+".";
            return;
        }
        ++s.dfDrops;++mtuErrors;
        tunnelDrop(t,"Размер "+std::to_string(inner.size())+" больше MTU "+std::to_string(mtu)+".");
        if(canIcmp)decision+=icmpSend(ICMP_DEST_UNREACH,4,header->src,inner.data(),inner.size(),uint16_t(mtu),ingress)?
            " Отправлено ICMP 3/4.":" Ответ ICMP 3/4 подавлен. Отправитель не узнает MTU туннеля.";
        return;
    }
    ++s.ipSent;
    bool adjusted=c.clamp&&!ip4::fragmented(*header)&&clampTcpMss(inner,mtu);
    if(adjusted)++s.clamped;
    decision=std::string(vpn::label(c.kind))+" · "+(c.routed?ports[t.iface]->name+" · "+header->src.str()+" → "+header->dst.str():
        c.local.str()+" → "+c.remote.str())+". Внешний адрес "+c.endpoint.str()+".";
    if(adjusted)decision+=" Значение TCP MSS снижено до "+std::to_string(mtu-40)+".";
    if(c.kind==vpn::Kind::Gre)tunnelTransport(t,vpn::gre(inner,c.pair),ecn::get(header->tos),c.outerClass(header->tos));
    else if(c.kind==vpn::Kind::Ipsec)tunnelIpsec(t,0,inner.data(),inner.size());
    else{
        // BoringTun 0.7 leaves transport padding to its caller. Match the
        // wireguard-go rule: up to the next 16-byte boundary, capped by MTU.
        auto padded=std::min(size_t(mtu),(inner.size()+15)&~size_t(15));
        s.wirePadding+=padded-inner.size();
        inner.resize(padded,0);
        tunnelWire(t,0,inner.data(),inner.size());
    }
}
void tunnelTick(){
    for(auto& [_,t]:tunnels){
        if(!t.cfg.enabled||t.cfg.kind==vpn::Kind::Gre)continue;
        if(!t.state.tx&&!t.state.rx&&!t.cfg.keepalive)continue;
        if(t.cfg.kind==vpn::Kind::Ipsec){
            tunnelIpsec(t,3);
            auto& s=t.state;
            if(s.ready&&s.behindNat()&&eng->now()-s.lastUdpSent>=20*SEC&&tunnelOnline(t.cfg)){
                if(sendIpsec(t,{0xff},4500,uint16_t(s.destPort(t.cfg))))++s.natSent;
            }
        }
        else tunnelWire(t,2);
    }
}
