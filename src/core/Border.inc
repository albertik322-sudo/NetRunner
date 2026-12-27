// Included inside Router. Each peer owns a TCP session and Adj-RIBs. All I/O
// goes through Router's data plane, including ARP, filters and link failures.
struct BgpBest {
    bgp::Path path;
    Ipv4 from,router,next;
    bool internal=false;
    int cost=0;
};
uint32_t bgpAs=0;
Ipv4 bgpRouterId,bgpClusterId;
bgp::PrefixLists bgpFilters;
Ipv4 bgpCluster()const{return bgpClusterId.v?bgpClusterId:bgpRid();}
uint16_t bgpKeep=30,bgpHold=90;
std::map<Ipv4,bgp::Peer> bgpPeers;
std::set<Prefix> bgpNetworks;
std::map<Prefix,BgpBest> bgpTable;
TcpStack bgpTcp;
Ns bgpDue=0;
uint32_t bgpEpoch=0;
bool bgpPending=false;
uint32_t bgpRibEpoch=0;

Ipv4 bgpRid()const{
    if(bgpRouterId.v)return bgpRouterId;
    uint32_t highest=0;
    for(const auto& iface:ifaces)if(iface.vrf.empty())highest=std::max(highest,iface.ip.v);
    return Ipv4(highest);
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
Ipv4 bgpGateway(Ipv4 hop,bool internal,int* cost=nullptr){
    if(cost)*cost=0;
    if(isOwnAddress(hop))return {};
    if(direct(hop)>=0)return hop;
    Route via;
    if(internal&&lookup(hop,via,false)&&via.prefixLen()>0){
        if(cost)*cost=via.metric;
        return via.nextHop;
    }
    return {};
}
Ipv4 bgpSource(Ipv4 peer,bool internal){
    if(isOwnAddress(peer))return {};
    auto hop=bgpGateway(peer,internal);if(!hop.v)return {};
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
    bgpTcp.output=[this](Ipv4 dst,Ipv4 src,const Bytes& data){
        auto it=bgpPeers.find(dst);
        uint8_t ttl=it!=bgpPeers.end()&&it->second.asn!=bgpAs?1:255;
        ipSendLocal(dst,PROTO_TCP,data,src,ttl);
    };
    bgpTcp.now=[this](){return eng->now();};
    bgpTcp.wakeAt=[this](Ns when){bgpSchedule(when);};
    bgpTcp.listen(bgp::port);
}
void bgpStop(bool notify=false){
    for(auto& [addr,p]:bgpPeers){
        if(notify&&p.session.connection&&powered)bgpTcp.abortConn(p.session.connection);
        p.session={};p.limitReached=false;
    }
    ++bgpEpoch;bgpDue=0;bgpTcp=TcpStack{};
    ++bgpRibEpoch;bgpPending=false;
    bgpTable.clear();
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& r){return r.origin=='B';}),learned.end());
}
void bgpRemove(){
    bgpStop(true);
    bgpAs=0;bgpPeers.clear();bgpNetworks.clear();bgpRouterId={};bgpClusterId={};
    bgpKeep=30;bgpHold=90;refreshRoutingLinks();
}
void bgpChanged(){
    if(!eng||!powered||!bgpAs||bgpPending)return;
    bgpPending=true;
    eng->scheduleEpochFor(this,MS,&bgpRibEpoch,bgpRibEpoch,[this](){
        bgpPending=false;if(powered&&bgpAs)bgpChoose();
    });
}
bool bgpSend(bgp::Session& s,const Bytes& msg){
    if(!s.connection||msg.empty())return false;
    auto it=bgpTcp.conns.find(s.connection);
    if(it==bgpTcp.conns.end()||it->second.sendBuf.size()>1024*1024)return false;
    if(!bgpTcp.send(s.connection,msg.data(),msg.size()))return false;
    ++s.out;
    if(msg[18]!=bgp::Refresh)s.lastSent=eng->now();
    return true;
}
void bgpClose(bgp::Session& s,const std::string& reason,int error=0,int subcode=0){
    if(s.connection){
        if(error&&bgpSend(s,bgp::record(bgp::Notification,{uint8_t(error),uint8_t(subcode)})))
            bgpTcp.closeConn(s.connection);
        else bgpTcp.abortConn(s.connection);
    }
    if(!s.received.empty())bgpChanged();
    s=bgp::Session{};s.state=bgp::Active;s.reason=reason;
    s.retry=(eng?eng->now():0)+3*SEC;
}
void bgpSetPeer(Ipv4 addr,uint32_t asn){
    auto it=bgpPeers.find(addr);
    if(it!=bgpPeers.end()&&it->second.asn!=asn){
        bgpClose(it->second.session,"Параметры соседа изменились",6,asn?6:3);
        it->second.client=false;it->second.limitReached=false;
    }
    if(!asn)bgpPeers.erase(addr);
    else bgpPeers[addr].asn=asn;
    refreshRoutingLinks();
}
// Route selection and policy are implemented separately from the TCP FSM.
static bool bgpBetter(const BgpBest& a,const BgpBest& b);
void bgpChoose();
void bgpExport(Ipv4 address,bgp::Peer& peer,bool force=false);
bool bgpRefresh(Ipv4 address,bool inbound);
void bgpLimit(bgp::Peer& peer);
std::string bgpWhy(Prefix key,Ipv4 address);
bool bgpPermits(const bgp::Peer& peer,Prefix key,bool inbound)const{
    return bgp::allows(bgpFilters,inbound?peer.inbound:peer.outbound,key);
}
void bgpMessage(Ipv4 addr,bgp::Peer& peer,uint8_t type,const uint8_t* body,size_t n){
    auto& s=peer.session;
    ++s.in;
    if(type!=bgp::Refresh)s.lastRead=eng->now();
    if(type==bgp::Notification){
        std::string cause="Сосед закрыл сеанс BGP";
        if(body[0]==2&&body[1]==2)cause="Сосед ожидал другой номер AS";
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
        if(o.id==bgpRid()){bgpClose(s,"Совпали идентификаторы маршрутизаторов",2,3);return;}
        s.remoteId=o.id;s.as4=o.as4;s.refresh=o.refresh;s.hold=std::min(bgpHold,o.hold);s.state=bgp::OpenConfirm;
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
        if(n!=4||rd16(body)!=1||body[3]!=1)return;
        ++s.refreshIn;
        bgpExport(addr,peer,true);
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
    else if(isOwnAddress(d.path.next))reject="NEXT_HOP указывает на этот маршрутизатор.";
    if(!internal)d.path.localPref=100;
    for(auto prefix:d.announce){
        if(!reject.empty()){
            ++s.rejected;s.lastReject=bgp::label(prefix)+" · "+reject;
            s.received.erase(prefix);
            continue;
        }
        if(!s.received.count(prefix)&&s.received.size()>=peer.maxPrefixes){bgpLimit(peer);return;}
        s.received[prefix]=d.path;
    }
    if(!d.announce.empty()){
        decision="BGP "+bgp::label(d.announce.front())+". ";
        if(!reject.empty())decision+="Маршрут отклонён. "+reject;
        else if(!bgpPermits(peer,d.announce.front(),true))decision+="Сеть отклонена входным списком "+peer.inbound+".";
        else decision+="Путь получен от "+addr.str()+", следующий переход "+d.path.next.str()+".";
    }else if(!d.withdraw.empty())decision="Сосед "+addr.str()+" отозвал "+bgp::label(d.withdraw.front())+".";
    bgpChanged();
}
void bgpBegin(bgp::Session& s){
    s.state=bgp::OpenSent;s.lastRead=eng->now();
    bgpSend(s,bgp::open(bgpAs,bgpRid(),bgpHold));
}
void bgpPump(Ipv4 addr,bgp::Peer& peer){
    auto& s=peer.session;
    if(!s.connection)return;
    if(!bgpTcp.conns.count(s.connection)){bgpClose(s,"Соединение TCP завершено");return;}
    bool closed=false;
    while(auto event=bgpTcp.pollEvent(s.connection)){
        switch(event->kind){
        case SockEvent::Connected: bgpBegin(s);break;
        case SockEvent::Closed:case SockEvent::Reset:case SockEvent::PeerClosed:
        case SockEvent::ConnRefused:case SockEvent::ConnUnreachable: closed=true;break;
        default:break;
        }
    }
    auto data=bgpTcp.recv(s.connection,65536);
    s.buffer.insert(s.buffer.end(),data.begin(),data.end());
    size_t off=0;
    while(s.buffer.size()-off>=19){
        auto p=s.buffer.data()+off;
        int n=bgp::frameSize(p,s.buffer.size()-off);
        if(n<0){bgpClose(s,"Ошибочный заголовок BGP",1,-n);return;}
        if(!n)break;
        bgpMessage(addr,peer,p[18],p+19,n-19);
        if(!s.connection)return;
        off+=n;
    }
    if(off)s.buffer.erase(s.buffer.begin(),s.buffer.begin()+off);
    if(closed)bgpClose(s,"Сосед закрыл соединение TCP");
}
void bgpInput(const Ipv4Hdr& h,const uint8_t* data,size_t n){
    if(!eng||!bgpAs||n<20||(rd16(data)!=bgp::port&&rd16(data+2)!=bgp::port))return;
    auto it=bgpPeers.find(h.src);if(it==bgpPeers.end())return;
    auto& p=it->second;
    if(p.limitReached)return;
    if(bgpSource(h.src,p.asn==bgpAs)!=h.dst)return;
    bgpWire();
    if(bgpTcp.conns.size()>256&&(data[13]&TCP_SYN)&&!(data[13]&TCP_ACK))return;
    if(!bgpTcp.input(h.src,h.dst,data,n))return;
    while(auto id=bgpTcp.accept(bgp::port)){
        auto& tcp=bgpTcp.conns.at(*id);
        auto neighbor=bgpPeers.find(tcp.remoteIp);
        if(neighbor==bgpPeers.end()){bgpTcp.abortConn(*id);continue;}
        auto& s=neighbor->second.session;
        if(s.connection||neighbor->second.limitReached){bgpTcp.abortConn(*id);continue;}
        s.connection=*id;s.local=tcp.localIp;bgpBegin(s);
    }
    bgpPump(h.src,p);
}
void bgpTick(){
    if(!bgpAs||!eng||!powered)return;
    bgpWire();
    auto now=eng->now();
    for(auto& [addr,p]:bgpPeers){
        auto& s=p.session;
        if(p.limitReached)continue;
        if(s.received.size()>p.maxPrefixes){bgpLimit(p);continue;}
        auto src=bgpSource(addr,p.asn==bgpAs);
        if(!src.v||!bgp::unicast(bgpRid())||(s.connection&&s.local!=src)){
            if(s.connection)bgpClose(s,"Изменился исходящий интерфейс");
            s.state=bgp::Idle;
            s.reason=p.asn==bgpAs?"Нет внутреннего маршрута до соседа":"Для eBGP нужен адрес соседа в подключённой сети";
            continue;
        }
        bgpPump(addr,p);
        if(!s.connection){
            if(now<s.retry)continue;
            s.local=src;
            // Both sides listen. In a pair of simulated peers only the higher
            // transport address initiates, avoiding simultaneous opens.
            if(addr<src){
                s.state=bgp::Connect;
                s.lastRead=now;s.connection=bgpTcp.connect(src,addr,bgp::port);
            }else s.state=bgp::Active;
            continue;
        }
        if(s.state==bgp::Connect||s.state==bgp::OpenSent){
            if(now-s.lastRead>=15*SEC)bgpClose(s,"Нет ответа TCP или OPEN. Проверьте адрес соседа, кабель и ACL.");
            continue;
        }
        if(s.hold&&now-s.lastRead>=s.hold*SEC){bgpClose(s,"Сосед перестал отвечать. Истёк Hold Time.",4);continue;}
        if(s.hold&&now-s.lastSent>=std::min<int>(bgpKeep,s.hold/3)*SEC)
            bgpSend(s,bgp::record(bgp::Keepalive));
    }
    bgpChoose();
}
