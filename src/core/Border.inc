// Included inside Router. Each peer owns a TCP session and Adj-RIBs. All I/O
// goes through Router's data plane, including ARP, filters and link failures.
struct BgpBest {
    bgp::Path path;
    bgp::Endpoint from;
    Ipv4 router,next;
    bool internal=false;
    int cost=0;
};
uint32_t bgpAs=0;
Ipv4 bgpRouterId,bgpClusterId;
bgp::PrefixLists bgpFilters;
Ipv4 bgpCluster()const{return bgpClusterId.v?bgpClusterId:bgpRid();}
uint16_t bgpKeep=30,bgpHold=90;
bool bgpRequirePolicy=false,bgpCompareRouterId=false;
uint8_t bgpIbgpPaths=1,bgpEbgpPaths=1;
unsigned bgpPathLimit(bool internal)const{return internal?bgpIbgpPaths:bgpEbgpPaths;}
std::map<bgp::Endpoint,bgp::Peer> bgpPeers;
std::set<Prefix> bgpNetworks;
std::map<Prefix,BgpBest> bgpTable;
struct Bgp6Best {
    BgpBest best;
    v6::Address global,local,gateway;
    int port=-1;
};
// The optional IPv6 stack supplies connected, static and IGP routes only.
// Never resolve an MP-BGP next hop through its own advertisement.
std::function<std::vector<v6::Route>()> bgp6Inventory;
std::vector<v6::Route> bgp6Installed;
std::function<void()> changedRib6;
std::set<bgp::Prefix6> bgp6Networks;
bgp::PrefixLists6 bgp6Filters;
std::map<bgp::Prefix6,Bgp6Best> bgp6Table;
struct VpnBest {
    BgpBest best;
    uint32_t service=0;
    std::string source;
    bool matched=false,transport=false;
    std::set<std::string> active;
};
std::map<std::string,bgp::VpnPolicy> vpnPolicies;
std::map<bgp::VpnKey,VpnBest> vpnTable;
TcpStack bgpTcp;
// The IPv6 stack owns its own TCP table (native pseudo-header, NDP,
// per-route MSS and ICMPv6 PMTU). It attaches on an active/passive open
// and detaches before resetting the sockets. Unrelated services survive
// a routing protocol restart.
TcpStack* nativeBgp=nullptr;
std::function<v6::Address(v6::Address,bool,const std::string&)> bgpSource6;
std::function<bool(v6::Address)> bgpOwn6;
std::function<uint32_t(v6::Address,v6::Address)> bgpConnect6;
TcpStack* bgpSocket(const bgp::Session& s){
    return s.local.native()?nativeBgp:&bgpTcp;
}
void bgpDetach6(){
    nativeBgp=nullptr;
    for(auto& [address,p]:bgpPeers)if(address.native()){
        p.alternate={};p.session={};p.capabilityBlocked=false;
    }
}
bgp::Endpoint bgpLocal(const bgp::Endpoint& endpoint,bool internal){
    if(!endpoint.native())return bgpSource(endpoint.ip,internal);
    if(!bgpSource6)return {};
    auto it=bgpPeers.find(endpoint);
    if(it==bgpPeers.end())return {};
    return bgpSource6(endpoint.ip6,internal||it->second.routed(),it->second.source);
}
bool bgpOwn(const bgp::Endpoint& endpoint)const{
    if(endpoint.native())return bgpOwn6&&bgpOwn6(endpoint.ip6);
    if(isOwnAddress(endpoint.ip))return true;
    return endpoint.ip.v&&std::any_of(ifaces.begin(),ifaces.end(),[&](const auto& nic){return nic.ip==endpoint.ip;});
}

Ns bgpDue=0,bgpAdvertiseAt=0;
uint32_t bgpEpoch=0;
bool bgpPending=false;
uint32_t bgpRibEpoch=0;

Ipv4 bgpRid()const{
    if(bgpRouterId.v)return bgpRouterId;
    return Ipv4(autoRouterId());
}
bool bgpOriginates(Prefix key)const{
    for(size_t i=0;i<ifaces.size();++i){
        auto& f=ifaces[i];
        if(f.vrf.empty()&&online(int(i))&&f.ip.v&&f.mask.v==key.second&&(f.ip.v&key.second)==key.first)return true;
    }
    auto matches=[&](const Route& route){
        return route.net.v==key.first&&route.mask.v==key.second&&route.origin!='B'&&direct(route.nextHop)>=0;
    };
    return std::any_of(staticRoutes.begin(),staticRoutes.end(),matches)||std::any_of(learned.begin(),learned.end(),matches);
}
// Resolve the NEXT_HOP without recursive dependencies on BGP itself.
Ipv4 bgpGateway(Ipv4 hop,bool routed,int* cost=nullptr){
    if(cost)*cost=0;
    if(isOwnAddress(hop))return {};
    if(direct(hop)>=0)return hop;
    Route via;
    if(routed&&lookup(hop,via,false)&&via.prefixLen()>0){
        if(cost)*cost=via.metric;
        return via.nextHop;
    }
    return {};
}
Ipv4 bgpSource(Ipv4 peer,bool internal){
    if(isOwnAddress(peer))return {};
    auto it=bgpPeers.find(peer);
    auto hop=bgpGateway(peer,internal||(it!=bgpPeers.end()&&it->second.routed()));if(!hop.v)return {};
    if(it!=bgpPeers.end()&&!it->second.source.empty()){
        for(int j=0;j<int(ifaces.size());++j)if(ports[j]->name==it->second.source&&online(j)&&ifaces[j].vrf.empty())
            return ifaces[j].ip;
        return {};
    }
    int i=direct(hop);
    return i<0?Ipv4{}:ifaces[i].ip;
}
void bgpSchedule(Ns at){
    if(!eng||!at||(bgpDue&&bgpDue<=at))return;
    bgpDue=std::max(at,eng->now()+1);
    auto ep=++bgpEpoch;
    eng->scheduleEpochFor(this,bgpDue-eng->now(),&bgpEpoch,ep,[this](){
        bgpDue=0;auto next=bgpTcp.tick();
        if(next)bgpSchedule(next);
    });
}
void bgpWire(){
    if(!eng||bgpTcp.output)return;
    if(!ports.empty())bgpTcp.clientPorts.seed(ports.front()->mac,179,eng->now());
    bgpTcp.routeMtu=[this](Ipv4,Ipv4 dst){return localMtu(dst);};
    bgpTcp.output=[this](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,uint8_t){
        auto it=bgpPeers.find(dst);
        uint8_t ttl=it==bgpPeers.end()?255:it->second.ttl(it->second.asn==bgpAs);
        ipSendLocal(dst,PROTO_TCP,data,src,ttl,false,true,code,48);
    };
    bgpTcp.now=[this](){return eng->now();};
    bgpTcp.wakeAt=[this](Ns when){bgpSchedule(when);};
    bgpTcp.listen(bgp::port);
}
void bgpStop(bool notify=false){
    for(auto& [addr,p]:bgpPeers){
        auto stop=[&](bgp::Session& s){
            if(!s.connection||(!s.local.native()&&!(notify&&powered)))return;
            if(auto socket=bgpSocket(s))socket->abortConn(s.connection);
        };
        stop(p.session);stop(p.alternate);
        p.session={};p.alternate={};p.limitReached=p.capabilityBlocked=false;
    }
    if(nativeBgp){nativeBgp->unlisten(bgp::port);nativeBgp=nullptr;}
    auto previousPorts=bgpTcp.clientPorts;
    ++bgpEpoch;bgpDue=0;bgpTcp=TcpStack{};bgpTcp.clientPorts=previousPorts;
    ++bgpRibEpoch;bgpPending=false;bgpAdvertiseAt=0;
    bgpTable.clear();vpnTable.clear();bgp6Table.clear();bgp6Installed.clear();
    if(changedRib6)changedRib6();
    labels.vpnRoutes.clear();labels.vpnBindings.clear();
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& r){return r.origin=='B';}),learned.end());
}
void bgpRemove(){
    bgpStop(true);
    bgpAs=0;bgpPeers.clear();bgpNetworks.clear();bgp6Networks.clear();bgpRouterId={};bgpClusterId={};
    bgpKeep=30;bgpHold=90;bgpRequirePolicy=false;bgpCompareRouterId=false;
    bgpIbgpPaths=bgpEbgpPaths=1;refreshRoutingLinks();
}
void bgpChanged(){
    if(!eng||!powered||!bgpAs||bgpPending)return;
    bgpPending=true;
    eng->scheduleEpochFor(this,MS,&bgpRibEpoch,bgpRibEpoch,[this](){
        bgpPending=false;if(powered&&bgpAs)bgpChoose();
    });
}
// RFC 4271 section 9.2.1.1. Recompute the latest paths at the first
// pending deadline. One wakeup serves all families and all tied prefixes.
void bgpDefer(bgp::Session& s,Ns due){
    ++s.deferred;
    if(bgpAdvertiseAt&&bgpAdvertiseAt<=due)return;
    bgpAdvertiseAt=due;
    eng->scheduleEpochFor(this,due-eng->now(),&bgpRibEpoch,bgpRibEpoch,[this,due](){
        if(bgpAdvertiseAt!=due)return;
        bgpAdvertiseAt=0;
        if(powered&&bgpAs)bgpChoose();
    });
}
bool bgpSend(bgp::Session& s,const Bytes& msg){
    if(!s.connection||msg.empty())return false;
    auto socket=bgpSocket(s);if(!socket)return false;
    auto it=socket->conns.find(s.connection);
    if(it==socket->conns.end()||it->second.sendBuf.size()>1024*1024)return false;
    if(!socket->send(s.connection,msg.data(),msg.size()))return false;
    ++s.out;
    if(msg[18]==bgp::Update)++s.updateCount;
    if(msg[18]!=bgp::Refresh)s.lastSent=eng->now();
    return true;
}
void bgpClose(bgp::Session& s,const std::string& reason,int error=0,int subcode=0){
    if(auto socket=bgpSocket(s);s.connection&&socket){
        Bytes reasonCode{uint8_t(error),uint8_t(subcode)};
        // RFC 5492: if our required capability was absent, name it in
        // NOTIFICATION using the encoding from the OPEN parameter.
        if(error==2&&subcode==7&&s.local.native())reasonCode.insert(reasonCode.end(),{1,4,0,2,0,1});
        // A received NOTIFICATION also closes the application side. Let
        // TCP acknowledge outstanding bytes and FIN (RFC 4271 §6, RFC 9293
        // §3.6), even though the BGP routing state is released immediately.
        auto conn=socket->conns.find(s.connection);
        bool ordered=conn!=socket->conns.end()&&
            (conn->second.state==TcpState::Established||conn->second.state==TcpState::CloseWait);
        if(ordered&&(!error||bgpSend(s,bgp::record(bgp::Notification,reasonCode))))
            socket->closeConn(s.connection);
        else socket->abortConn(s.connection);
    }
    if(s.accepted())bgpChanged();
    s=bgp::Session{};s.state=bgp::Active;s.reason=reason;
    s.retry=(eng?eng->now():0)+3*SEC;
}
void bgpReset(bgp::Peer& p,const std::string& reason,int subcode=6){
    p.capabilityBlocked=false;
    if(p.alternate.connection)bgpClose(p.alternate,reason,6,subcode);
    p.alternate={};
    if(p.session.connection)bgpClose(p.session,reason,6,subcode);
    else{p.session={};p.session.reason=reason;}
}
void bgpClassic(bgp::Peer& p,bool enabled){
    if(p.noCapabilities==enabled)return;
    bgpReset(p,"Изменился режим согласования BGP");
    p.noCapabilities=enabled;
    refreshRoutingLinks();
}
void bgpTransport(bgp::Peer& p,unsigned hops,unsigned secure,bool skip,bool passive,const std::string& source){
    if(p.multihop==hops&&p.gtsm==secure&&p.skipConnected==skip&&p.passive==passive&&p.source==source)return;
    bgpReset(p,"Параметры TCP изменены");
    p.multihop=hops;p.gtsm=secure;p.skipConnected=skip;p.passive=passive;p.source=source;
    p.ttlDrops=0;
    refreshRoutingLinks();
}
void bgpSetPeer(bgp::Endpoint addr,uint32_t asn){
    auto it=bgpPeers.find(addr);
    if(it!=bgpPeers.end()&&it->second.asn!=asn){
        bgpReset(it->second,"Параметры соседа изменились",asn?6:3);
        it->second.multihop=it->second.gtsm=0;it->second.skipConnected=false;it->second.ttlDrops=0;
        it->second.ipv6=false;it->second.self6=false;it->second.noCapabilities=false;
        it->second.client=false;it->second.vpnv4=false;it->second.limitReached=false;it->second.source.clear();
    }
    if(!asn){
        bgpPeers.erase(addr);
        if(nativeBgp&&std::none_of(bgpPeers.begin(),bgpPeers.end(),[](const auto& entry){return entry.first.native();})){
            nativeBgp->unlisten(bgp::port,true);nativeBgp=nullptr;
        }
    }else bgpPeers[addr].asn=asn;
    refreshRoutingLinks();
}
// Route selection and policy are implemented separately from the TCP FSM.
static bool bgpBetter(const BgpBest& a,const BgpBest& b);
void bgpChoose();
void bgp6Choose();
void bgp6Activate(bgp::Peer& peer,bool enable){
    if(peer.ipv6==enable)return;
    bgpReset(peer,"Изменились адресные семейства BGP");
    peer.ipv6=enable;
    bgpChanged();
}
void bgp6Export(bgp::Endpoint address,bgp::Peer& peer,bool force=false);
bool bgp6Receive(bgp::Endpoint address,bgp::Peer& peer,const bgp::Delta& update,std::string reject);
std::string bgp6Why(bgp::Prefix6 key,bgp::Endpoint address,bool* resolved=nullptr);
std::string bgp6Show(bool summary=false);
bool bgp6Permits(const bgp::Peer& peer,bgp::Prefix6 key,bool inbound)const{
    auto& name=inbound?peer.inbound6:peer.outbound6;
    if(name.empty()&&bgpRequirePolicy&&peer.asn!=bgpAs)return false;
    return bgp::allows(bgp6Filters,name,key);
}
void vpnChoose();
bool vpnConfigure(const std::string& table,const bgp::VpnPolicy* rule);
bool vpnActivate(bgp::Peer& peer,bool enable);
void vpnExport(Ipv4 address,bgp::Peer& peer,bool force=false);
bool vpnReceive(bgp::Peer& peer,const bgp::Delta& update,std::string reject);
std::string vpnReason(const VpnBest& best)const;
std::string vpnShow()const;
void bgpExport(Ipv4 address,bgp::Peer& peer,bool force=false);
bool bgpRefresh(bgp::Endpoint address,bool inbound,bool only6=false);
void bgpLimit(bgp::Peer& peer);
std::string bgpWhy(Prefix key,bgp::Endpoint address);
bool bgpPermits(const bgp::Peer& peer,Prefix key,bool inbound)const{
    auto& name=inbound?peer.inbound:peer.outbound;
    if(name.empty()&&bgpRequirePolicy&&peer.asn!=bgpAs)return false;
    return bgp::allows(bgpFilters,name,key);
}
void bgpMessage(bgp::Endpoint addr,bgp::Peer& peer,uint8_t type,const uint8_t* body,size_t n,bgp::Session* source=nullptr){
    auto& s=source?*source:peer.session;
    ++s.in;
    if(type!=bgp::Refresh)s.lastRead=eng->now();
    if(type==bgp::Notification){
        std::string cause="Сосед закрыл сеанс BGP";
        if(body[0]==2&&body[1]==2)cause="Сосед ожидал другой номер AS";
        if(body[0]==2&&body[1]==7)cause="У соседа требуется другое семейство маршрутов";
        if(body[0]==6&&body[1]==1)cause="Превышен лимит префиксов у соседа";
        if(body[0]==4)cause="Сосед не получил KEEPALIVE вовремя";
        decision=cause+" ("+std::to_string(body[0])+"/"+std::to_string(body[1])+").";
        bgpClose(s,decision);return;
    }
    if(s.state==bgp::OpenSent&&type==bgp::Open){
        bgp::Offer o;int err=bgp::parseOpen(body,n,o);
        if(err){bgpClose(s,"Некорректный OPEN",2,err==255?0:err);return;}
        if(o.asn!=peer.asn){
            decision="Сосед "+addr.str()+" представился как AS "+std::to_string(o.asn)+
                     ". Ожидается AS "+std::to_string(peer.asn)+".";
            bgpClose(s,decision,2,2);return;
        }
        const auto rid=bgpRid();
        if(o.id==rid&&o.asn==bgpAs){bgpClose(s,"Совпали идентификаторы внутри AS",2,3);return;}
        auto& other=&s==&peer.session?peer.alternate:peer.session;
        if(other.connection&&(other.state==bgp::OpenConfirm||other.state==bgp::OpenSent||other.state==bgp::Established)){
            // RFC 4271 §6.8 and RFC 6286 §2.3. Never displace an established
            // session. Otherwise retain the connection initiated by the higher
            // BGP identifier, or by the higher AS if external IDs are equal.
            const bool initiate=o.id<rid||(o.id==rid&&o.asn<bgpAs);
            bool retain=other.state==bgp::Established||
                (s.initiated==other.initiated?&other==&peer.session:s.initiated!=initiate);
            ++peer.collisions;
            bgpClose(retain?s:other,"Встречное открытие TCP. Выбран другой сеанс BGP.",6,7);
            if(retain)return;
        }
        s.vpnv4=!peer.noCapabilities&&!addr.native()&&peer.vpnv4&&peer.asn==bgpAs&&o.vpnv4;
        s.ipv6=!peer.noCapabilities&&peer.ipv6&&o.ipv6;
        if(addr.native()&&!s.ipv6){
            decision="Сосед не предложил IPv6 unicast в OPEN. Включите у него IPv6 и повторите подключение.";
            bgpClose(s,decision,2,7);
            if(other.connection)bgpClose(other,decision,6,7);
            peer.session.state=bgp::Idle;peer.session.reason=decision;
            peer.capabilityBlocked=true;
            return;
        }
        s.as4=!peer.noCapabilities&&o.as4;s.refresh=!peer.noCapabilities&&o.refresh;
        s.remoteId=o.id;s.hold=std::min(bgpHold,o.hold);s.state=bgp::OpenConfirm;
        bgpSend(s,bgp::record(bgp::Keepalive));
        decision="BGP согласовал таймеры с "+addr.str()+" и отправил KEEPALIVE.";return;
    }
    if((s.state==bgp::OpenConfirm||s.state==bgp::Established)&&type==bgp::Keepalive){
        if(s.state==bgp::OpenConfirm){
            s.state=bgp::Established;s.since=eng->now();s.reason.clear();
            decision="Сессия BGP с "+addr.str()+" установлена. Начинается обмен маршрутами.";
            bgpChanged();
        }else decision="BGP получил KEEPALIVE от "+addr.str()+". Таймер ожидания обновлён.";
        return;
    }
    if(s.state==bgp::Established&&type==bgp::Refresh){
        if(n!=4||peer.noCapabilities)return;
        if(rd16(body)==2&&body[3]==1&&s.ipv6){
            ++s.refreshIn;bgp6Export(addr,peer,true);
            decision="ROUTE-REFRESH от "+addr.str()+". Повторены объявления IPv6.";return;
        }
        if(addr.native()||rd16(body)!=1)return;
        if(body[3]==128&&s.vpnv4){
            ++s.refreshIn;vpnExport(addr.ip,peer,true);
            decision="ROUTE-REFRESH от "+addr.str()+". Повторены объявления VPNv4.";return;
        }
        if(body[3]!=1)return;
        ++s.refreshIn;
        bgpExport(addr.ip,peer,true);
        decision="ROUTE-REFRESH от "+addr.str()+". Повторно объявлены разрешённые сети IPv4.";
        return;
    }
    if(s.state!=bgp::Established||type!=bgp::Update){bgpClose(s,"Неожиданное сообщение BGP",5);return;}
    bool internal=peer.asn==bgpAs;
    bgp::Delta d;
    if(!bgp::parseUpdate(body,n,d,s.as4,internal)){bgpClose(s,"Повреждённое сообщение UPDATE",3,1);return;}
    for(auto prefix:d.withdraw)s.received.erase(prefix);
    auto& path=d.path.as;
    std::string reject;
    if(d.treatAsWithdraw)reject="Неверные атрибуты UPDATE. Путь отозван.";
    else if(std::find(path.begin(),path.end(),bgpAs)!=path.end())reject="В AS_PATH есть собственная AS.";
    else if(!internal&&(path.empty()||path.front()!=peer.asn))reject="Первая AS в AS_PATH не совпала с AS соседа.";
    else if(internal&&d.path.originator==bgpRid())reject="Собственный Router ID в ORIGINATOR_ID.";
    else if(internal&&std::find(d.path.clusters.begin(),d.path.clusters.end(),bgpCluster().v)!=d.path.clusters.end())
        reject="Собственный кластер в CLUSTER_LIST.";
    if(!addr.native()&&(!d.vpnAnnounce.empty()||!d.vpnWithdraw.empty())&&!vpnReceive(peer,d,reject))return;
    if(!internal)d.path.localPref=100;
    if((!d.announce6.empty()||!d.withdraw6.empty())&&!bgp6Receive(addr,peer,d,reject))return;
    if(addr.native()){
        auto denied=d.announce.size()+d.vpnAnnounce.size();
        if(denied){
            s.rejected+=denied;
            decision=s.lastReject="Сессия обменивается только маршрутами IPv6 unicast.";
        }
        if(!d.announce6.empty()||!d.withdraw6.empty())bgpChanged();
        return;
    }
    if(!d.announce.empty()&&reject.empty()){
        if(!internal&&!peer.routed()&&direct(d.path.next)!=direct(addr.ip))reject="NEXT_HOP находится вне общей сети eBGP.";
        else if(isOwnAddress(d.path.next))reject="NEXT_HOP указывает на этот маршрутизатор.";
    }
    for(auto prefix:d.announce){
        if(!reject.empty()){
            ++s.rejected;s.lastReject=bgp::label(prefix)+" · "+reject;
            s.received.erase(prefix);
            continue;
        }
        if(!s.received.count(prefix)&&s.accepted()>=peer.maxPrefixes){bgpLimit(peer);return;}
        s.received[prefix]=d.path;
    }
    if(!d.announce.empty()){
        decision="BGP "+bgp::label(d.announce.front())+". ";
        if(!reject.empty())decision+="Маршрут отклонён. "+reject;
        else if(!bgpPermits(peer,d.announce.front(),true))decision+=peer.inbound.empty()?
            "Для приёма eBGP не задан входной список.":"Сеть отклонена входным списком "+peer.inbound+".";
        else decision+="Путь получен от "+addr.str()+", следующий переход "+d.path.next.str()+".";
    }else if(!d.withdraw.empty())decision="Сосед "+addr.str()+" отозвал "+bgp::label(d.withdraw.front())+".";
    bgpChanged();
}
void bgpBegin(bgp::Session& s,const bgp::Peer& peer){
    s.state=bgp::OpenSent;s.lastRead=eng->now();
    if(peer.noCapabilities)bgpSend(s,bgp::classicOpen(uint16_t(bgpAs),bgpRid(),bgpHold));
    else bgpSend(s,bgp::open(bgpAs,bgpRid(),bgpHold,true,!s.local.native()&&peer.vpnv4&&peer.asn==bgpAs,peer.ipv6,!s.local.native()));
}
void bgpPromote(bgp::Peer& peer){
    if(peer.session.connection)bgpClose(peer.session,"Получено входящее соединение");
    peer.session=std::move(peer.alternate);
    peer.alternate={};
}
void bgpDrain(bgp::Endpoint addr,bgp::Peer& peer,bgp::Session& s){
    if(!s.connection)return;
    auto socket=bgpSocket(s);
    if(!socket||!socket->conns.count(s.connection)){bgpClose(s,"Соединение TCP завершено");return;}
    bool closed=false;
    while(auto event=socket->pollEvent(s.connection)){
        switch(event->kind){
        case SockEvent::Connected: bgpBegin(s,peer);break;
        case SockEvent::Closed:case SockEvent::Reset:case SockEvent::PeerClosed:
        case SockEvent::ConnRefused:case SockEvent::ConnUnreachable: closed=true;break;
        default:break;
        }
    }
    auto data=socket->recv(s.connection,65536);
    s.buffer.insert(s.buffer.end(),data.begin(),data.end());
    auto active=&s;
    size_t off=0;
    while(active->buffer.size()-off>=19){
        auto p=active->buffer.data()+off;
        int n=bgp::frameSize(p,active->buffer.size()-off);
        if(n<0){bgpClose(*active,"Ошибочный заголовок BGP",1,-n);return;}
        if(!n)break;
        bgpMessage(addr,peer,p[18],p+19,n-19,active);
        if(!active->connection)return;
        off+=n;
        // A KEEPALIVE and the first UPDATE may share a TCP read, even
        // while our outbound connection is still waiting for its SYN-ACK.
        // All families and limits must see the negotiated session first.
        if(active==&peer.alternate&&active->state==bgp::Established){
            bgpPromote(peer);
            active=&peer.session;
        }
    }
    if(off)active->buffer.erase(active->buffer.begin(),active->buffer.begin()+off);
    if(closed)bgpClose(*active,"Сосед закрыл соединение TCP");
}
// RFC 4271 sections 4.4 and 8.2.2. The negotiated timers start at OPEN,
// independently of the router's periodic maintenance. Reads and writes can
// only postpone a deadline, so keep just one outstanding event per session.
void bgpTimers(bgp::Endpoint addr,bgp::Session& s){
    if(!s.connection||s.timerAt||!s.hold||
       (s.state!=bgp::OpenConfirm&&s.state!=bgp::Established))return;
    const Ns now=eng->now(),expires=s.lastRead+s.hold*SEC;
    if(now>=expires){
        bgpClose(s,"Сосед перестал отвечать. Истёк Hold Time.",4);
        return;
    }
    const Ns period=std::max(1,std::min<int>(bgpKeep,s.hold/3))*SEC;
    Ns next=s.lastSent+period;
    if(now>=next){
        bgpSend(s,bgp::record(bgp::Keepalive));
        next=now+period; // Backpressure must not cause a zero-delay retry.
    }
    const auto id=s.connection;
    const Ns due=s.timerAt=std::min(next,expires);
    eng->scheduleEpochFor(this,due-now,&bgpRibEpoch,bgpRibEpoch,[this,addr,id,due](){
        // A collision can promote the alternate socket. A removed neighbor
        // may even have been recreated at the same address.
        auto it=bgpPeers.find(addr);
        if(!powered||!bgpAs||it==bgpPeers.end()||it->second.stopped())return;
        auto& p=it->second;
        auto& live=p.session.connection==id?p.session:p.alternate;
        if(live.connection!=id||live.timerAt!=due)return;
        live.timerAt=0;
        bgpTimers(addr,live);
    });
}
void bgpPump(bgp::Endpoint addr,bgp::Peer& p){
    bgpDrain(addr,p,p.session);
    bgpDrain(addr,p,p.alternate);
    if(p.alternate.connection&&!p.session.connection)bgpPromote(p);
    bgpTimers(addr,p.session);
    bgpTimers(addr,p.alternate);
}
void bgpSegment(bgp::Endpoint src,bgp::Endpoint dst,uint8_t hops,ecn::Code code,TcpStack& socket,
                Ipv4 remote,Ipv4 local,const uint8_t* data,size_t n){
    if(!eng||!bgpAs||n<20||(rd16(data)!=bgp::port&&rd16(data+2)!=bgp::port))return;
    if(src.native()!=dst.native())return;
    auto it=bgpPeers.find(src);
    // Administrative stop / maximum-prefix / missing AFI/SAFI: deny
    // opens but allow TCP to complete an already issued close. Never
    // hand a delayed ACK to a new or unrelated peer.
    auto finish=[&](){socket.input(remote,local,data,n,code,true);};
    if(it==bgpPeers.end()){finish();return;}
    auto& p=it->second;
    if(hops<p.minTtl()){
        ++p.ttlDrops;
        decision=std::string(src.native()?"BGP · Hop Limit ":"BGP · TTL ")+std::to_string(hops)+
            " меньше порога "+std::to_string(p.minTtl())+".";
        return;
    }
    if(!bgpRid().v||p.stopped()||(src.native()&&!p.ipv6)||bgpLocal(src,p.asn==bgpAs)!=dst){
        finish();return;
    }
    if(src.native()){
        nativeBgp=&socket;
        if(!socket.listeners.count(bgp::port))socket.listen(bgp::port);
    }else bgpWire();
    if(socket.conns.size()>256&&(data[13]&TCP_SYN)&&!(data[13]&TCP_ACK))return;
    if(!socket.input(remote,local,data,n,code))return;
    while(auto id=socket.accept(bgp::port)){
        auto& tcp=socket.conns.at(*id);
        // Only this input can have completed a handshake since the
        // previous drain. Never associate an old accept with a new peer.
        if(tcp.remoteIp!=remote||tcp.localIp!=local){socket.abortConn(*id);continue;}
        auto& s=p.session.connection?p.alternate:p.session;
        if(s.connection||p.stopped()){socket.abortConn(*id);continue;}
        s={};s.connection=*id;s.local=dst;bgpBegin(s,p);
    }
    bgpPump(src,p);
}
void bgpInput(const Ipv4Hdr& h,const uint8_t* data,size_t n){
    bgpSegment(h.src,h.dst,h.ttl,ecn::get(h.tos),bgpTcp,h.src,h.dst,data,n);
}
void bgpTick(){
    if(!bgpAs||!eng||!powered)return;
    bgpWire();
    auto now=eng->now();
    for(auto& [addr,p]:bgpPeers){
        auto& s=p.session;
        if(p.stopped())continue;
        if(s.accepted()>p.maxPrefixes){bgpLimit(p);continue;}
        auto src=bgpLocal(addr,p.asn==bgpAs);
        if(!src.present()||!bgpRid().v||(s.connection&&s.local!=src)||
           (addr.native()&&(!p.ipv6||!bgpConnect6))){
            if(s.connection||p.alternate.connection)bgpReset(p,"Изменился исходящий интерфейс");
            s.state=bgp::Idle;
            if(!bgpRid().v)s.reason="Задайте уникальный 32-битный идентификатор командой bgp router-id.";
            else if(addr.native()&&!p.ipv6)s.reason="Включите IPv6 unicast для этого соседа командой neighbor "+addr.str()+" activate.";
            else s.reason=p.asn==bgpAs||p.routed()?"Нет маршрута до соседа или недоступен выбранный исходный порт":
                "Для eBGP выберите адрес из подключённой сети или настройте переходы до соседа";
            continue;
        }
        bgpPump(addr,p);
        if(p.stopped())continue;
        if(p.alternate.connection&&p.alternate.state==bgp::OpenSent&&now-p.alternate.lastRead>=15*SEC)
            bgpClose(p.alternate,"Не получен второй OPEN",4);
        if(!s.connection){
            if(now<s.retry)continue;
            s.local=src;
            if(!p.passive){
                s.state=bgp::Connect;s.initiated=true;
                s.lastRead=now;
                s.connection=addr.native()?bgpConnect6(src.ip6,addr.ip6):bgpTcp.connect(src.ip,addr.ip,bgp::port);
                if(!s.connection)bgpClose(s,"Не удалось открыть TCP на порту 179.");
            }else{s.state=bgp::Active;s.reason="Ожидание входящего соединения TCP";}
            continue;
        }
        if(s.state==bgp::Connect||s.state==bgp::OpenSent){
            if(now-s.lastRead>=15*SEC)bgpClose(s,"Нет ответа TCP или OPEN. Проверьте адрес соседа, кабель и ACL.");
            continue;
        }
    }
    bgpChoose();
}
