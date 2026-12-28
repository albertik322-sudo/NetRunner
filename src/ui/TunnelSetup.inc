namespace {
vpn::Subnet readSubnet(QString text){
    auto parts=text.split('/');bool ok=false;
    if(parts.size()!=2)return {{},-1};
    int len=parts.at(1).trimmed().toInt(&ok);
    auto ip=Ipv4::parse(parts.at(0).trimmed().toStdString());
    return ok&&ip?vpn::Subnet{*ip,len}:vpn::Subnet{Ipv4{},-1};
}
QString tagFor(uint32_t key){
    return key?QString::number(key,16).rightJustified(8,'0').toUpper():QString{};
}
Map tunnelState(Router& r){
    List profiles,ports;
    for(size_t i=0;i<r.ifaces.size();++i){
        auto& f=r.ifaces[i];if(f.gre||!f.vrf.empty()||!f.ip.v)continue;
        ports<<Map{{"name",qs(r.ports[i]->name)},{"ip",ipText(f.ip)},{"up",r.online(int(i))},
                   {"network",qs(vpn::Subnet{Ipv4(f.ip.v&f.mask.v),f.prefixLen}.str())}};
    }
    int free=1;while(r.tunnels.count(free))++free;
    for(auto& [id,t]:r.tunnels){
        auto& c=t.cfg;auto& s=t.state;
        QString neighbor;
        if(c.routed)for(auto& [key,peer]:r.neighbors)if(key.first==t.iface){
            neighbor=qs(Router::ospfStateName(peer.state));break;
        }
        profiles<<Map{{"id",id},{"protocol",vpn::type(c.kind)},{"label",vpn::label(c.kind)},
            {"source",ipText(c.source)},{"endpoint",ipText(c.endpoint)},{"local",qs(c.local.str())},{"remote",qs(c.remote.str())},
            {"routed",c.routed},{"line",c.routed&&r.online(t.iface)},{"admin",!c.routed||r.ports.at(t.iface)->up},
            {"ospfPeer",neighbor},{"ospfCost",c.routed&&r.ospfPorts.count(t.iface)?r.ospfCost(t.iface):0},
            {"checks",c.retries},{"outerDscp",c.dscp<0?QStringLiteral("inherit"):qs(ds::name(c.dscp))},
            {"probes",qulonglong(s.probes)},{"returned",qulonglong(s.returned)},{"reflected",qulonglong(s.reflected)},
            {"missed",s.missed},{"outages",qulonglong(s.lineFailures)},{"recursive",qulonglong(s.recursive)},
            {"holdLeft",r.eng&&s.retryAt>r.eng->now()?int((s.retryAt-r.eng->now()+SEC-1)/SEC):0},
            {"tx6",qulonglong(s.sent6)},{"rx6",qulonglong(s.received6)},{"outerSplits",qulonglong(s.outerSplits)},
            {"pair",c.pair},{"listen",c.listen},{"port",c.port},{"keepalive",c.keepalive},{"mtu",c.mtu},{"padding",c.padding},
            {"publicIp",c.publicIp.v?ipText(c.publicIp):QString()},{"natTraversal",s.udpEsp()||s.negotiatingNat()},
            {"localNat",s.behindNat()||bool(s.nat&0x100)},{"remoteNat",bool(s.nat&0x202)},
            {"actualPort",s.destPort(c)},{"pathMtu",r.tunnelMtu(t)},{"outerMtu",r.tunnelOuterMtu(t)},
            {"fragments",qulonglong(s.innerFragments)},{"mtuUpdates",qulonglong(s.mtuUpdates)},{"dfDrops",qulonglong(s.dfDrops)},
            {"ecnOuter",qulonglong(s.ecnOuter)},{"ecnRelayed",qulonglong(s.ecnRelayed)},{"ecnRejected",qulonglong(s.ecnRejected)},
            {"wirePadding",qulonglong(s.wirePadding)},{"natSent",qulonglong(s.natSent)},
            {"natReceived",qulonglong(s.natReceived)},{"replayDrops",qulonglong(s.replayDrops)},{"renewals",qulonglong(s.renewals)},
            {"txBytes",qulonglong(s.txBytes)},{"rxBytes",qulonglong(s.rxBytes)},
            {"overhead",c.overhead(s.udpEsp()||s.negotiatingNat())},{"enabled",c.enabled},{"clamp",c.clamp},{"ipSent",qulonglong(s.ipSent)},{"ipReceived",qulonglong(s.ipReceived)},
            {"transmitted",qulonglong(s.tx)},{"received",qulonglong(s.rx)},{"drops",qulonglong(s.drops)},{"clamped",qulonglong(s.clamped)},
            {"phase",qs(s.sa.phase())},{"spiIn",tagFor(s.sa.spiIn())},{"spiOut",tagFor(s.sa.spiOut())},
            {"inSeq",s.sa.inbound()},{"outSeq",s.sa.outbound()},{"activeSide",s.sa.initiator()},
            {"queued",s.sa.queued()},{"retries",s.sa.retries()},{"timeoutCount",s.sa.lost()},
            {"tag",tagFor(s.publicTag)},{"otherTag",tagFor(s.remoteTag)},{"ready",s.ready},{"path",r.tunnelOnline(c)},{"issue",qs(s.issue)},
            {"age",s.ready&&r.eng?int((r.eng->now()-s.lastHandshake)/SEC):-1}};
    }
    return {{"profiles",profiles},{"ports",ports},{"available",vpn::wireAvailable},{"free",free}};
}
QString tunnelFromFields(Router& r,const Map& v,vpn::Config& c){
    c.id=num(v,"id",-1);if(c.id<1||c.id>64)return "Нужен номер туннеля от 1 до 64.";
    if(flag(v,"remove"))return r.tunnels.count(c.id)?QString():"Такого туннеля нет.";
    auto mode=str(v,"protocol");
    if(mode=="gre")c.kind=vpn::Kind::Gre;
    else if(mode=="wireguard")c.kind=vpn::Kind::WireGuard;
    else if(mode=="ipsec")c.kind=vpn::Kind::Ipsec;
    else if(mode=="awg2")c.kind=vpn::Kind::AwgModel;
    else return "Выберите протокол туннеля.";
    c.source=address(str(v,"source"));c.endpoint=address(str(v,"endpoint"));
    c.local=readSubnet(str(v,"local"));c.remote=readSubnet(str(v,"remote"));
    if(auto mapped=str(v,"publicIp").trimmed();!mapped.isEmpty()){
        if(c.kind==vpn::Kind::Gre)return "Для учебного GRE выберите линию без трансляции портов.";
        c.publicIp=address(mapped);
        if(!c.publicIp.v||c.publicIp==c.source||c.publicIp==c.endpoint)
            return "Укажите адрес провайдера после NAT. Для прямого соединения оставьте поле пустым.";
    }
    c.routed=flag(v,"routed");
    if(c.routed&&!c.numbered())return "Подойдут два адреса одной сети. Например, 10.77.0.1/30 и 10.77.0.2/30. Внешние адреса должны быть за её пределами.";
    auto outer=str(v,"outerDscp").trimmed().toLower();
    if(!outer.isEmpty()&&outer!="inherit"){
        if(!c.diffserv()||(c.dscp=ds::parse(outer.toStdString()))<0)return "Внешний DSCP для GRE или ESP задают словом inherit, именем класса или числом от 0 до 63.";
    }
    if(!c.routed&&(!c.local.valid()||!c.remote.valid()))return "Введите адрес каждой сети вместе с префиксом. Например, 10.1.0.0/24.";
    if(!c.routed&&c.local.overlaps(c.remote))return "Диапазоны двух площадок пересекаются. Выберите разные подсети.";
    auto number=[&](QString key,int fallback){return v.contains(key)?num(v,key,-1):fallback;};
    c.listen=number("listen",51820);c.port=number("port",51820);c.keepalive=number("keepalive",0);
    if(c.kind==vpn::Kind::Ipsec)c.listen=c.port=500;
    if(c.routed){
        c.retries=number("checks",3);
        if(c.retries<1||c.retries>255)return "Число пропущенных проверок GRE должно быть от 1 до 255.";
    }
    c.pair=number("pair",1);c.padding=number("padding",32);
    if(c.pair>2147483647u)return "Номер пары должен быть целым числом от 0 до 2147483647.";
    if(c.listen<1||c.port<1||c.listen>65535||c.port>65535||c.keepalive<0||c.keepalive>65535)
        return "UDP-порты выбирают от 1 до 65535. Keepalive равен нулю или числу секунд до 65535.";
    if(c.padding<8||c.padding>192)return "Учебный заголовок занимает от 8 до 192 байт.";
    c.mtu=number("mtu",std::min(1420,1500-c.overhead()));
    if(c.mtu<576||c.mtu>1500-c.overhead())return "С этим заголовком укажите MTU от 576 до "+QString::number(1500-c.overhead())+" байт.";
    c.enabled=!v.contains("enabled")||flag(v,"enabled");c.clamp=!v.contains("clamp")||flag(v,"clamp");
    if(!c.source.v||std::none_of(r.ifaces.begin(),r.ifaces.end(),[&](auto& i){return i.vrf.empty()&&i.ip==c.source;}))return "Укажите адрес собственного порта со стороны провайдера.";
    return qs(r.checkTunnel(c));
}
bool siteReachable(Router& a,const vpn::Config& c){
    if(!a.tunnelOnline(c))return false;
    Route rt;
    if(!a.lookup(c.endpoint,rt))return false;
    int out=rt.connected?rt.ifIndex:a.direct(rt.nextHop);
    if(out<0)return false;
    if(c.routed)return true;
    if(a.ifaces[out].ip!=c.source)return false;
    for(int i=0;i<int(a.ifaces.size());++i){
        auto& f=a.ifaces[i];
        if(f.vrf.empty()&&a.online(i)&&f.ip.v&&f.prefixLen==c.local.bits&&c.local.contains(f.ip))return true;
    }
    return false;
}
}
Map Network::tunnelSuggestion(int id,int remoteId,bool routed){
    auto a=get(id),b=get(remoteId);
    if(!a||!b||a==b||!a->router()||!b->router())return {{"reason","Укажите второй маршрутизатор."}};
    auto l=a->router(),r=b->router();
    std::vector<vpn::Config> options;
    auto inside=[&](Router* router,Ipv4 outer){
        std::set<std::pair<uint32_t,int>> values;
        for(int i=0;i<int(router->ifaces.size());++i){
            auto& in=router->ifaces[i];
            if(!in.gre&&!in.loopback&&in.vrf.empty()&&in.ip.v&&router->online(i)&&in.ip!=outer&&in.prefixLen>0)values.emplace(in.ip.v&in.mask.v,in.prefixLen);
        }
        return values;
    };
    // Only infer a translated identity for a single, directly reachable
    // translator with an unambiguous interface rule. Never change its policy.
    auto identity=[&](Router* router,Ipv4 local,Ipv4 dest)->std::optional<Ipv4>{
        Route route;
        if(!router->lookup(dest,route))return std::nullopt;
        if(route.connected)return Ipv4();
        Router* gateway=nullptr;
        for(auto& [_,device]:devices)if(auto next=device.router();next&&next->isOwnAddress(route.nextHop)){
            if(gateway)return std::nullopt;
            gateway=next;
        }
        if(!gateway||gateway->natInside.empty())return Ipv4();
        int in=gateway->direct(local);
        if(in<0||!gateway->natInside.count(in))return Ipv4();
        auto outer=gateway->sourceFor(dest);
        if(!outer.v||!gateway->natOutside.count(gateway->direct(outer)))return Ipv4();
        auto& nat=gateway->nat;
        if(nat.staticNat.count(local.v))return nat.staticNat.at(local.v);
        if(!nat.dynamic())return Ipv4();
        if(!nat.pool.empty()||nat.insideGlobal!=outer)return std::nullopt;
        if(!gateway->natList.empty()){
            int k=gateway->findAcl(gateway->natList);
            if(k<0)return std::nullopt;
            for(int port:{500,4500,51820})if(!gateway->acls[k].permits(local,dest,PROTO_UDP,port,port,0,-1,-1))
                return std::nullopt;
        }
        for(const auto& item:nat.forwards)if(item.insideLocal==local&&item.proto==PROTO_UDP)return std::nullopt;
        return outer;
    };
    for(auto& left:l->ifaces)for(auto& right:r->ifaces){
        if(left.gre||right.gre||!left.vrf.empty()||!right.vrf.empty()||!left.ip.v||!right.ip.v||left.ip==right.ip)continue;
        if(l->sourceFor(right.ip)!=left.ip)continue;
        auto mapped=identity(l,left.ip,right.ip);
        if(!mapped)continue;
        auto visible=mapped->v?*mapped:left.ip;
        if(r->sourceFor(visible)!=right.ip)continue;
        auto opposite=identity(r,right.ip,visible);
        if(!opposite||opposite->v)continue;
        if(routed){
            if(mapped->v||!l->isOwnAddress(left.ip)||!r->isOwnAddress(right.ip))continue;
            vpn::Config c;c.routed=true;c.source=left.ip;c.endpoint=right.ip;
            if(l->tunnelOnline(c)&&r->tunnelOnline(c.mirror(1)))options.push_back(c);
            continue;
        }
        auto locals=inside(l,left.ip),remotes=inside(r,right.ip);
        if(locals.size()!=1||remotes.size()!=1)continue;
        vpn::Config cfg;cfg.source=left.ip;cfg.endpoint=right.ip;
        if(mapped->v){cfg.publicIp=*mapped;cfg.kind=vpn::Kind::WireGuard;}
        cfg.local={Ipv4(locals.begin()->first),locals.begin()->second};
        cfg.remote={Ipv4(remotes.begin()->first),remotes.begin()->second};
        if(!cfg.valid()||!siteReachable(*l,cfg)||!siteReachable(*r,cfg.mirror(1)))continue;
        // A directly attached WAN link is a valid transport. Never infer
        // inside sites from transit routers that have no local clients.
        bool local=false,remote=false;
        for(auto& [_,device]:devices)if(auto h=device.host();h&&h->powered)
            for(int i=0;i<h->adapterCount();++i){
                auto& card=h->adapter(i);
                if(!card.ip.v||!h->carrier(h->nic(i)))continue;
                local|=cfg.local.contains(card.ip)&&l->isOwnAddress(card.gateway);
                remote|=cfg.remote.contains(card.ip)&&r->isOwnAddress(card.gateway);
            }
        if(local&&remote)options.push_back(cfg);
    }
    if(options.empty()&&routed)return {{"reason","Для GRE нужны внешние адреса с прямой или маршрутизируемой связью в обе стороны без трансляции. Проверьте путь до адреса соседа."}};
    if(options.empty())return {{"reason","Нужны рабочие внешние маршруты в обе стороны и по одной внутренней сети с клиентами и шлюзом. Заполните адреса вручную, если схема сложнее."}};
    if(options.size()>1)return {{"reason","Нашлось несколько подходящих линий. Выберите адреса вручную."}};
    auto& c=options[0];
    if(routed){
        // Pick a /30 wholly outside all known addressing plans. Jump over
        // allocated ranges instead of probing millions of candidate hosts.
        std::vector<std::pair<uint32_t,uint32_t>> occupied;
        auto reserve=[&](Ipv4 ip,uint32_t mask){
            if(mask&&ip.v)occupied.emplace_back(ip.v&mask,ip.v|~mask);
        };
        for(auto& [key,device]:devices){
            if(auto router=device.router()){
                for(auto& f:router->ifaces)reserve(f.ip,f.mask.v);
                for(auto& [id,t]:router->tunnels){
                    reserve(t.cfg.local.ip,maskBits(t.cfg.local.bits));
                    reserve(t.cfg.remote.ip,maskBits(t.cfg.remote.bits));
                }
                for(auto& [name,pool]:router->pools)reserve(pool.poolStart,pool.mask.v);
                for(auto& plan:router->staticRoutes)reserve(plan.net,plan.mask.v);
                for(auto& plan:router->learned)reserve(plan.net,plan.mask.v);
            }
            if(auto host=device.host()){
                for(int i=0;i<host->adapterCount();++i){
                    auto& nic=host->adapter(i);reserve(nic.ip,maskBits(nic.prefixLen));
                }
                reserve(host->dhcpServer.poolStart,host->dhcpServer.mask.v);
            }
        }
        std::sort(occupied.begin(),occupied.end(),std::greater<>());
        uint32_t base=0;
        for(auto [first,last]:{std::pair{0x0a000000u,0x0affffffu},std::pair{0xac100000u,0xac1fffffu},std::pair{0xc0a80000u,0xc0a8ffffu}}){
            for(auto [lo,hi]:occupied){
                if(last<first)break;
                if(lo<=last&&hi>=last-3)last=lo<=first?0:(lo&~3u)-1;
            }
            if(last>=first){base=last-3;break;}
        }
        if(!base)return {{"reason","Не нашлось свободной частной сети /30. Задайте пару внутренних адресов вручную."}};
        c.local={Ipv4(base+1),30};c.remote={Ipv4(base+2),30};
        std::set<uint32_t> used;
        for(auto box:{l,r})for(auto& [id,t]:box->tunnels)if(t.cfg.kind==vpn::Kind::Gre)used.insert(t.cfg.pair);
        while(used.count(c.pair))++c.pair;
    }
    Map result{{"source",ipText(c.source)},{"endpoint",ipText(c.endpoint)},{"local",qs(c.local.str())},{"remote",qs(c.remote.str())}};
    if(routed)result["pair"]=c.pair;
    if(c.publicIp.v)result["publicIp"]=ipText(c.publicIp);
    return result;
}
QString Network::configureTunnel(int id,const Map& v){
    auto device=get(id);if(!device||!device->router())return "Выберите маршрутизатор.";
    auto r=device->router();
    if(str(v,"action")=="negotiate"){
        auto it=r->tunnels.find(num(v,"id",-1));
        if(it==r->tunnels.end()||it->second.cfg.kind!=vpn::Kind::Ipsec)return "Выберите туннель IPsec.";
        if(!r->tunnelOnline(it->second.cfg))return "Сначала проверьте питание, адреса и внешний путь.";
        if(!r->tunnelIpsec(it->second,5))return qs(it->second.state.issue);
        return {};
    }
    vpn::Config c;auto result=tunnelFromFields(*r,v,c);if(!result.isEmpty())return result;
    if(flag(v,"remove")){r->clearTunnel(c.id);return {};}
    if(flag(v,"mirror")){
        auto other=get(num(v,"peerId"));
        if(!other||other==device||!other->router())return "Выберите второй маршрутизатор.";
        auto peer=other->router();
        if(r->tunnels.count(c.id))return "Для изменения существующего туннеля настройте концы по отдельности.";
        int number=1;while(peer->tunnels.count(number))++number;
        if(number>64)return "У второго маршрутизатора уже 64 туннеля.";
        auto back=c.mirror(number);
        auto error=peer->checkTunnel(back);if(!error.empty())return other->name()+" · "+qs(error);
        if(!siteReachable(*r,c)||!siteReachable(*peer,back))
            return "Для настройки пары проверьте локальные подсети и пути до внешних адресов в обе стороны. Один конец можно настроить отдельно.";
        for(auto& [peerId,d]:devices)if(auto node=d.router()){
            for(auto& f:node->ifaces)if(f.vrf.empty()&&((f.ip==c.source&&peerId!=id)||(f.ip==c.endpoint&&d.id!=other->id)))return "Внешний адрес повторяется на нескольких маршрутизаторах.";
        }
        // Both validations precede either mutation. One edit, one Undo.
        peer->setTunnel(back);
    }
    return qs(r->setTunnel(c));
}
