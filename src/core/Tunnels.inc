// Policy-based site-to-site tunnels. The ordinary routing table resolves
// each public endpoint. A matching inner packet must never fall back to a
// plaintext Internet route while its configured tunnel is waiting for a peer.
std::map<int,vpn::Tunnel> tunnels;
std::shared_ptr<vpn::Keyring> tunnelKeys;
std::string checkTunnel(const vpn::Config& c)const{
    if(!c.valid())return "Проверьте сети, адреса концов и MTU. Адреса внешней линии не должны попадать в сети площадок.";
    if(c.kind!=vpn::Kind::Gre&&!vpn::wireAvailable)return "Для этого профиля нужен модуль защищённых соединений.";
    for(auto& [id,t]:tunnels)if(c.id!=id){
        auto& b=t.cfg;
        if(c.local==b.local&&c.remote==b.remote)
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
std::string setTunnel(const vpn::Config& cfg){
    auto error=checkTunnel(cfg);if(!error.empty())return error;
    tunnels[cfg.id]=vpn::Tunnel{cfg,{}};
    refreshRoutingLinks();return {};
}
void clearTunnel(int id){tunnels.erase(id);refreshRoutingLinks();}
bool tunnelOnline(const vpn::Config& cfg){
    Route r;
    return powered&&cfg.enabled&&isOwnAddress(cfg.source)&&!isOwnAddress(cfg.endpoint)&&lookup(cfg.endpoint,r);
}
vpn::Tunnel* tunnelFor(Ipv4 src,Ipv4 dst){
    vpn::Tunnel* best=nullptr;
    for(auto& [id,t]:tunnels){
        auto& c=t.cfg;
        if(!c.remote.contains(dst)||!c.local.contains(src))continue;
        if(!best||std::tie(c.remote.bits,c.local.bits)>std::tie(best->cfg.remote.bits,best->cfg.local.bits))best=&t;
    }
    return best;
}
void tunnelDrop(vpn::Tunnel& t,std::string reason){
    ++t.state.drops;t.state.issue=std::move(reason);
    decision="Tunnel"+std::to_string(t.cfg.id)+". "+t.state.issue;
}
void tunnelTransport(vpn::Tunnel& t,Bytes payload){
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
    ipSendLocal(c.endpoint,proto,payload,c.source,64,true);
}
void tunnelDeliver(vpn::Tunnel& t,const uint8_t* data,size_t n){
    auto& c=t.cfg;auto& state=t.state;
    auto h=Ipv4Hdr::parse(data,n);
    if(!h||h->totalLen!=n||n>size_t(c.mtu)||n<20||(h->flagsFrag&0x3fff)){
        tunnelDrop(t,"Проверьте размер и формат внутреннего пакета.");return;
    }
    if(!c.remote.contains(h->src)||!c.local.contains(h->dst)){
        tunnelDrop(t,"Адрес отправителя или получателя вне разрешённых сетей.");return;
    }
    ++state.ipReceived;state.issue.clear();state.lastPacket=eng->now();
    onIpv4(-c.id,data,n);
    decision=std::string(vpn::label(c.kind))+" · внутренний пакет "+h->src.str()+" → "+h->dst.str()+". "+decision;
}
// NAT-T uses UDP 4500 only after detection. IKE has a four-byte non-ESP
// marker, ESP starts with its actual SPI, and a NAT keepalive is a single FF.
bool sendIpsec(vpn::Tunnel& t,const Bytes& body,uint16_t localPort,uint16_t remotePort){
    auto& c=t.cfg;auto& s=t.state;
    if(!tunnelOnline(c)){tunnelDrop(t,"Нет внешнего маршрута к "+c.endpoint.str()+".");return false;}
    auto payload=localPort?udpPacket(c.source,c.endpoint,localPort,remotePort,body):body;
    if(payload.size()+20>1500){tunnelDrop(t,"Внешний пакет IPsec превышает MTU.");return false;}
    ++s.tx;s.txBytes+=payload.size()+20;s.lastPacket=eng->now();
    if(localPort==4500)s.lastUdpSent=s.lastPacket;
    ipSendLocal(c.endpoint,localPort?PROTO_UDP:50,payload,c.source,64,true);
    return true;
}
bool tunnelIpsec(vpn::Tunnel& t,int op,const uint8_t* data=nullptr,size_t n=0,
                 uint16_t localPort=500,uint16_t remotePort=500){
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
            tunnelDeliver(t,out.data(),out.size());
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
            if(!sendIpsec(t,out,sourcePort,targetPort))return false;
        }
        data=nullptr;n=0;op=4;
    }
    tunnelDrop(t,"Слишком много пакетов в очереди IPsec.");return false;
}
void tunnelWire(vpn::Tunnel& t,int op,const uint8_t* data=nullptr,size_t n=0,uint16_t observedPort=0){
    auto& s=t.state;
    if(!tunnelKeys||!s.create(*tunnelKeys,t.cfg,eng->now())){tunnelDrop(t,"Не удалось открыть учебный сеанс WireGuard.");return;}
    // BoringTun can release multiple queued packets upon receipt of a reply.
    // Always drain with an empty input, never resubmit a datagram.
    for(int count=0;count<=256;++count){
        Bytes output;
        int code=s.event(eng->now(),op,data,n,output);
        if(code<0){
            tunnelDrop(t,code==-2?"Сеанс прерван. Перезапустите туннель.":"WireGuard не принял сообщение. Проверьте номер пары, адрес соседа и ответ второго конца.");
            return;
        }
        if(op==1&&observedPort&&n&&vpn::wireType(data,n)!=3&&
           (s.ready||(data[0]==1&&code==1&&vpn::wireType(output.data(),output.size())==2)))
            s.peerPort=observedPort;
        if(code==2){tunnelDeliver(t,output.data(),output.size());return;}
        if(!code)return;
        tunnelTransport(t,std::move(output));
        if(op!=1)return;
        data=nullptr;n=0;
    }
}
bool tunnelInput(const Ipv4Hdr& h,const uint8_t* data,size_t n){
    if(tunnels.empty()||!eng)return false;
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
            tunnelIpsec(t,ike?1:2,data,n,localPort,remotePort);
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
            uint32_t key=0;auto off=vpn::greStart(data,n,key);if(!off||key!=c.pair)continue;
            if(!c.enabled){tunnelDrop(t,"Туннель выключен.");return true;}
            ++s.rx;s.rxBytes+=20+n;s.ready=true;
            tunnelDeliver(t,data+off,n-off);return true;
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
        tunnelWire(t,1,data+off,n-off,remotePort);return true;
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
void tunnelSend(vpn::Tunnel& t,Bytes inner,bool canIcmp=true){
    auto& c=t.cfg;auto& s=t.state;
    if(!eng||!c.enabled){tunnelDrop(t,"Туннель выключен. Для этих подсетей открытая передача запрещена.");return;}
    if(!tunnelOnline(c)){tunnelDrop(t,"Нет пути до "+c.endpoint.str()+". Проверьте внешнюю линию.");return;}
    int mtu=s.pathMtu(c);
    if(inner.size()>size_t(mtu)){
        tunnelDrop(t,"Размер "+std::to_string(inner.size())+" больше MTU "+std::to_string(mtu)+".");
        if(canIcmp)icmpSend(ICMP_DEST_UNREACH,4,Ipv4(rd32(inner.data()+12)),inner.data(),uint16_t(mtu));
        return;
    }
    ++s.ipSent;
    bool adjusted=c.clamp&&clampTcpMss(inner,mtu);
    if(adjusted)++s.clamped;
    decision=std::string(vpn::label(c.kind))+" · "+c.local.str()+" → "+c.remote.str()+". Внешний адрес "+c.endpoint.str()+".";
    if(adjusted)decision+=" Значение TCP MSS снижено до "+std::to_string(mtu-40)+".";
    if(c.kind==vpn::Kind::Gre)tunnelTransport(t,vpn::gre(inner,c.pair));
    else if(c.kind==vpn::Kind::Ipsec)tunnelIpsec(t,0,inner.data(),inner.size());
    else tunnelWire(t,0,inner.data(),inner.size());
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
