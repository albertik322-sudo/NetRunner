namespace {
Map bgpState(Router& r,int family=0,int page=0){
    constexpr int perPage=16;
    int total=0,total6=0;
    for(const auto& [addr,p]:r.bgpPeers){
        total+=int(p.session.received.size());total6+=int(p.session.received6.size());
    }
    const int pages=std::max(1,((family==6?total6:total)+perPage-1)/perPage);
    page=std::clamp(page,0,pages-1);
    int skip=page*perPage,skip6=skip;
    Map result{{"asn",r.bgpAs?QString::number(r.bgpAs):QString{}},{"id",ipText(r.bgpRouterId)},
               {"chosen",ipText(r.bgpRid())},{"keep",r.bgpKeep},{"hold",r.bgpHold}};
    List peers,prefixes,paths,filters,prefixes6,paths6,filters6;
    result["pages"]=pages;result["page"]=page;result["total"]=total;result["total6"]=total6;
    QStringList sources;
    for(int i=0;i<int(r.ifaces.size());++i)if(r.ifaces[i].vrf.empty())sources<<qs(r.ports[i]->name);
    result["nativeOnly"]=!r.bgpPeers.empty()&&std::all_of(r.bgpPeers.begin(),r.bgpPeers.end(),
        [](const auto& entry){return entry.first.native();});
    result["noV4"]=!r.autoRouterId();
    result["sources"]=sources;result["requirePolicy"]=r.bgpRequirePolicy;
    result["cluster"]=ipText(r.bgpClusterId);
    result["clusterUsed"]=ipText(r.bgpCluster());
    const auto now=r.eng?r.eng->now():0;
    auto readFilters=[&](const auto& lists,List& target){
        for(const auto& [name,rules]:lists){
            QStringList lines;
            for(const auto& [seq,rule]:rules)lines<<"seq "+QString::number(seq)+" "+qs(rule.text());
            target<<Map{{"name",qs(name)},{"body",lines.join('\n')},{"count",int(rules.size())}};
        }
    };
    readFilters(r.bgpFilters,filters);readFilters(r.bgp6Filters,filters6);
    for(auto& [addr,p]:r.bgpPeers){
        auto& s=p.session;
        int blocked=0,blocked6=0;
        if(!p.inbound6.empty()||r.bgpRequirePolicy)for(auto& [key,info]:s.received6)if(!r.bgp6Permits(p,key,true))++blocked6;
        if(!p.inbound.empty()||r.bgpRequirePolicy)for(auto& [key,info]:s.received)if(!r.bgpPermits(p,key,true))++blocked;
        peers<<Map{{"address",ipText(addr)},{"native6",addr.native()},{"asn",QString::number(p.asn)},{"self",p.nextHopSelf},
                   {"multihop",p.multihop},{"gtsm",p.gtsm},{"skipConnected",p.skipConnected},{"passive",p.passive},
                   {"sentTtl",int(p.ttl(p.asn==r.bgpAs))},{"minTtl",p.minTtl()},{"ttlDrops",qulonglong(p.ttlDrops)},
                   {"collisions",qulonglong(p.collisions)},{"initiated",s.initiated},
                   {"missingIn",!addr.native()&&r.bgpRequirePolicy&&r.bgpAs!=p.asn&&p.inbound.empty()},
                   {"missingOut",!addr.native()&&r.bgpRequirePolicy&&r.bgpAs!=p.asn&&p.outbound.empty()},
                   {"ipv6",p.ipv6},{"family6",s.ipv6},{"self6",p.self6},{"filtered6",blocked6},
                   {"received6",int(s.received6.size())},{"sent6",int(s.sent6.size())},
                   {"inList6",qs(p.inbound6)},{"outList6",qs(p.outbound6)},
                   {"missing6",r.bgpRequirePolicy&&r.bgpAs!=p.asn&&p.ipv6&&(p.inbound6.empty()||p.outbound6.empty())},
                   {"vpnv4",p.vpnv4},{"vpnActive",s.vpnv4},{"vpnReceived",int(s.vpnReceived.size())},{"vpnSent",int(s.vpnSent.size())},
                   {"client",p.client},{"interval",p.interval},{"fromPort",qs(p.source)},{"deferred",s.deferred},
                   {"updates",qulonglong(s.updateCount)},{"maximum",p.maxPrefixes},{"limitReached",p.limitReached},{"capabilityBlocked",p.capabilityBlocked},
                   {"tag",p.tag?qs(bgp::communityText(*p.tag)):QString{}},{"inList",qs(p.inbound)},{"outList",qs(p.outbound)},
                   {"filtered",blocked},{"rejected",qulonglong(s.rejected)},{"lastReject",qs(s.lastReject)},
                   {"classic",p.noCapabilities},{"as4",s.as4},
                   {"refresh",s.refresh},{"asked",qulonglong(s.refreshOut)},{"answered",qulonglong(s.refreshIn)},
                   {"uptime",s.state==bgp::Established?(now-s.since)/SEC:0},
                   {"holdLeft",s.state==bgp::Established&&s.hold?qMax(0,int(s.hold)-int((now-s.lastRead)/SEC)):0},
                   {"med",p.med},{"pref",p.preference},{"state",qs(bgp::stageName(s.state))},
                   {"received",int(s.received.size())},{"sent",int(s.sent.size())},{"reason",qs(s.reason)},
                   {"source",ipText(r.bgpLocal(addr,p.asn==r.bgpAs))},{"id",ipText(s.remoteId)},
                   {"internal",p.asn==r.bgpAs},{"hold",s.hold},{"in",qulonglong(s.in)},{"out",qulonglong(s.out)}};
        if(family==6||!family)for(auto& [key,info]:s.received6){
            if(paths6.size()>=perPage)break;
            if(skip6>0){--skip6;continue;}
            auto best=r.bgp6Table.find(key);
            auto tagged=info.path;
            if(p.tag)tagged.communities.insert(*p.tag);
            bool resolved=false;
            auto why=qs(r.bgp6Why(key,addr,&resolved));
            paths6<<Map{{"network",qs(key.str())},{"from",ipText(addr)},{"next",qs(info.global.str())},
                       {"linkLocal",info.local.empty()?QString{}:qs(info.local.str())},{"asPath",qs(tagged.pathText())},
                       {"originator",ipText(tagged.originator)},{"clusters",qs(tagged.clusterText())},{"tags",qs(tagged.tags())},
                       {"filtered",!r.bgp6Permits(p,key,true)},{"explanation",why},
                       {"selected",best!=r.bgp6Table.end()&&best->second.best.from==addr},{"med",tagged.med},
                       {"pref",p.preference?p.preference:tagged.localPref},{"resolved",resolved}};
        }
        if(family==4||!family)for(auto& [key,info]:s.received){
            if(paths.size()>=perPage)break;
            if(skip>0){--skip;continue;}
            auto best=r.bgpTable.find(key);
            auto tagged=info;
            if(p.tag)tagged.communities.insert(*p.tag);
            paths<<Map{{"network",qs(bgp::label(key))},{"from",ipText(addr)},{"next",ipText(info.next)},{"asPath",qs(info.pathText())},
                       {"originator",ipText(info.originator)},{"clusters",qs(info.clusterText())},{"tags",qs(tagged.tags())},
                       {"filtered",!r.bgpPermits(p,key,true)},{"explanation",qs(r.bgpWhy(key,addr))},
                       {"selected",best!=r.bgpTable.end()&&best->second.from==addr},{"med",info.med},
                       {"pref",p.preference?p.preference:info.localPref},{"resolved",r.bgpGateway(info.next,p.asn==r.bgpAs||p.routed()).v!=0}};
        }
    }
    for(auto k:r.bgpNetworks){
        prefixes<<Map{{"label",qs(bgp::label(k))},{"ip",qs(Ipv4(k.first).str())},{"prefix",bgp::length(k.second)},{"active",r.bgpOriginates(k)}};
    }
    const auto inventory=r.bgp6Inventory&&!r.bgp6Networks.empty()?r.bgp6Inventory():std::vector<v6::Route>{};
    std::set<bgp::Prefix6> present;
    for(auto& route:inventory)present.insert({route.network,route.bits});
    for(auto& k:r.bgp6Networks){
        prefixes6<<Map{{"label",qs(k.str())},{"ip",qs(k.network.str())},{"prefix",k.bits},{"active",present.count(k)>0}};
    }
    result["filters6"]=filters6;result["networks6"]=prefixes6;result["paths6"]=paths6;
    result["filters"]=filters;result["peers"]=peers;result["networks"]=prefixes;result["paths"]=paths;
    return result;
}
QString configureBgp(Router& r,const Map& v){
    auto mode=str(v,"mode");bool remove=flag(v,"remove");
    if(mode=="process"){
        if(remove){r.bgpRemove();return {};}
        auto asn=str(v,"asn").toUInt();auto id=address(str(v,"id"));
        auto cluster=v.contains("cluster")?address(str(v,"cluster")):r.bgpClusterId;
        if(!str(v,"cluster").isEmpty()&&!cluster.v)return "Нужен ненулевой идентификатор кластера, например 10.77.0.1.";
        int keep=num(v,"keep",v.contains("keep")?-1:30),hold=num(v,"hold",v.contains("hold")?-1:90);
        if(!bgp::validAs(asn))return "Укажите номер автономной системы. Для учебной сети подойдёт 65001.";
        if(!str(v,"id").isEmpty()&&!id.v)return "Укажите Router ID в виде четырёх чисел через точку. Например, 192.0.2.1. У каждого узла своей AS должен быть свой номер.";
        if(!bgp::validTimers(keep,hold))return "Укажите Keepalive от 1 с и Hold от 3 до 65535 с, больше Keepalive. Два нуля отключают оба таймера.";
        for(auto& [addr,p]:r.bgpPeers){
            if(p.noCapabilities&&asn>65535)return "В настройках соседа "+ipText(addr)+" откройте «Подключение к соседу» и снимите «BGP без расширений».";
            if(p.vpnv4&&asn!=p.asn)return "В этой модели для VPNv4 нужны соседи одной AS. Сначала отключите VPNv4 у соседа "+ipText(addr)+".";
            if(p.client&&asn!=p.asn)return "Сначала уберите роль клиента отражателя для "+ipText(addr)+".";
            if((p.multihop||p.gtsm||p.skipConnected)&&asn==p.asn)return "Сначала уберите настройки переходов eBGP для "+ipText(addr)+".";
        }
        if(v.contains("requirePolicy"))r.bgpRequirePolicy=flag(v,"requirePolicy");
        if(r.bgpAs!=asn||r.bgpRouterId!=id||r.bgpClusterId!=cluster||r.bgpKeep!=keep||r.bgpHold!=hold)r.bgpStop(true);
        r.bgpAs=asn;r.bgpRouterId=id;r.bgpClusterId=cluster;r.bgpKeep=keep;r.bgpHold=hold;r.refreshRoutingLinks();return {};
    }
    if(!r.bgpAs)return "Сначала укажите номер своей AS.";
    if(mode=="refresh"||mode=="reset"){
        auto addr=bgp::Endpoint::parse(str(v,"address").toStdString()).value_or(bgp::Endpoint{});
        auto found=r.bgpPeers.find(addr);
        if(found==r.bgpPeers.end())return "Выберите настроенного соседа.";
        if(mode=="reset"){
            found->second.limitReached=false;
            r.bgpReset(found->second,"Ручной перезапуск",4);return {};
        }
        if(!r.bgpRefresh(addr,!flag(v,"outbound")))return "Для обновления нужен активный сеанс с поддержкой Route Refresh.";
        return {};
    }
    if(mode=="prefix-list"){
        auto name=str(v,"name").toStdString();
        if(!bgp::prefixName(name))return "В имени допустимы до 32 латинских букв, цифры, дефис и подчёркивание.";
        bool ip6=flag(v,"ipv6");
        auto change=[&](auto& lists)->QString{
            if(remove){
                for(auto& [addr,p]:r.bgpPeers)if(ip6?(p.inbound6==name||p.outbound6==name):(p.inbound==name||p.outbound==name))
                    return "Сначала отвяжите список от соседа "+ipText(addr)+".";
                if(!lists.erase(name))return "Список уже удалён.";
            }else{
                if(!lists.count(name)&&lists.size()>=64)return "Достигнут предел в 64 списка.";
                std::decay_t<decltype(lists[name])> rules;int line=0;
                for(auto part:str(v,"body").split('\n')){
                    ++line;
                    if(part.trimmed().isEmpty())continue;
                    auto words=splitWords(part.trimmed().toLower().toStdString());
                    if(!bgp::putRule(rules,words,false))
                        return "Строка "+QString::number(line)+". Проверьте адрес сети, длину и номер seq. Например, "+
                            (ip6?"permit 2001:db8::/32 le 64.":"permit 10.0.0.0/8 le 24.");
                }
                if(rules.empty())return "Добавьте хотя бы одно правило.";
                lists[name]=std::move(rules);
            }
            r.bgpChanged();return {};
        };
        return ip6?change(r.bgp6Filters):change(r.bgpFilters);
    }
    if(mode=="neighbor"){
        auto addr=bgp::Endpoint::parse(str(v,"address").toStdString()).value_or(bgp::Endpoint{});auto asn=str(v,"asn").toUInt();
        if(!addr.present())return str(v,"address").contains(':')?
            "Для BGP нужен IPv6 соседа из общей сети, например 2001:db8:11::2. Адреса fe80:: в этом режиме не используются.":
            "Укажите адрес соседнего маршрутизатора. Можно ввести IPv4 или IPv6.";
        if(remove){r.bgpSetPeer(addr,0);return {};}
        if(!bgp::validAs(asn))return "Нужен номер AS соседа. Для iBGP это тот же номер, что и у вашего маршрутизатора.";
        if(r.bgpOwn(addr))return "Это адрес своего порта. Укажите адрес на другом конце соединения.";
        auto pref=str(v,"pref"),med=str(v,"med");
        if((!pref.isEmpty()&&num(v,"pref",-1)<0)||(!med.isEmpty()&&num(v,"med",-1)<0))
            return "Для LOCAL_PREF и MED нужны целые неотрицательные числа до 2147483647.";
        if(!r.bgpPeers.count(addr)&&r.bgpPeers.size()>=64)return "На устройстве уже 64 соседа.";
        auto found=r.bgpPeers.find(addr);
        auto old=found==r.bgpPeers.end()?nullptr:&found->second;
        auto get=[&](const QString& name,std::string bgp::Peer::*member){
            return v.contains(name)?str(v,name).toStdString():old?old->*member:std::string{};
        };
        auto in=get("inList",&bgp::Peer::inbound),out=get("outList",&bgp::Peer::outbound);
        if((!in.empty()&&!r.bgpFilters.count(in))||(!out.empty()&&!r.bgpFilters.count(out)))
            return "Сначала создайте выбранный список во вкладке «Фильтры».";
        auto in6=get("inList6",&bgp::Peer::inbound6),out6=get("outList6",&bgp::Peer::outbound6);
        if((!in6.empty()&&!r.bgp6Filters.count(in6))||(!out6.empty()&&!r.bgp6Filters.count(out6)))
            return "Сначала создайте список на вкладке «Фильтры» для IPv6.";
        bool ip6=addr.native()||(v.contains("ipv6")?flag(v,"ipv6"):old&&old->ipv6);
        bool self6=v.contains("self6")?flag(v,"self6"):old&&old->self6;
        auto tag=old?old->tag:std::optional<uint32_t>{};
        if(v.contains("tag")){
            auto text=str(v,"tag");
            tag=bgp::readCommunity(text.toStdString());
            if(!text.isEmpty()&&!tag)return "Для COMMUNITY введите метку 65001:10, no-export, local-as или no-advertise.";
        }
        bool client=v.contains("client")?flag(v,"client"):old&&old->client;
        bool vpn=v.contains("vpnv4")?flag(v,"vpnv4"):old&&old->vpnv4;
        bool classic=v.contains("classic")?flag(v,"classic"):old&&old->asn==asn&&old->noCapabilities;
        if(classic&&(ip6||vpn||r.bgpAs>65535||asn>65535))
            return "BGP без расширений доступен только для IPv4 с двухбайтовыми номерами обеих AS. Снимите отметку в разделе «Подключение к соседу».";
        if(addr.native()&&(vpn||!in.empty()||!out.empty()||flag(v,"self")))
            return "Для этого сеанса доступны маршруты и фильтры IPv6. Для IPv4 и VPNv4 укажите IPv4 соседа.";
        if(vpn&&r.bgpAs!=asn)return "Для VPNv4 выберите соседа в своей AS.";
        if(client&&r.bgpAs!=asn)return "Клиент отражателя должен находиться в своей AS.";
        int limit=v.contains("maximum")?(str(v,"maximum").isEmpty()?4096:num(v,"maximum",-1)):old?int(old->maxPrefixes):4096;
        if(limit<1||limit>4096)return "Лимит сетей выбирают от 1 до 4096.";
        auto from=get("fromPort",&bgp::Peer::source);
        if(!from.empty()){
            int i=portIndex(r,from);
            if(i<0||!r.ifaces[i].vrf.empty())return "Для BGP выберите свой порт в общей таблице маршрутизации.";
            from=r.ports[i]->name;
        }
        int interval=v.contains("interval")?(str(v,"interval").isEmpty()?0:num(v,"interval",-1)):old?int(old->interval):0;
        if(interval<0||interval>600)return "Интервал обновлений от 0 до 600 секунд.";
        int hops=v.contains("multihop")?num(v,"multihop",-1):old?int(old->multihop):0;
        int gtsm=v.contains("gtsm")?num(v,"gtsm",-1):old?int(old->gtsm):0;
        bool skip=v.contains("skipConnected")?flag(v,"skipConnected"):old&&old->skipConnected;
        bool passive=v.contains("passive")?flag(v,"passive"):old&&old->passive;
        if(hops<0||hops>255||gtsm<0||gtsm>255)return "Число переходов должно быть целым от 1 до 255.";
        if(hops&&gtsm)return "Выберите один режим. TTL Security и eBGP Multihop несовместимы.";
        if((hops||gtsm||skip)&&r.bgpAs==asn)return "Число переходов задаётся для внешнего соседа eBGP.";
        r.bgpSetPeer(addr,asn);auto& p=r.bgpPeers[addr];p.interval=unsigned(interval);
        r.bgpClassic(p,classic);
        r.bgpTransport(p,unsigned(hops),unsigned(gtsm),skip,passive,from);
        r.vpnActivate(p,vpn);
        p.self6=self6;p.inbound6=in6;p.outbound6=out6;
        r.bgp6Activate(p,ip6);
        if(unsigned(limit)!=p.maxPrefixes)p.limitReached=false;
        p.client=client;p.inbound=in;p.outbound=out;p.tag=tag;p.maxPrefixes=unsigned(limit);
        p.nextHopSelf=flag(v,"self");p.med=num(v,"med");p.preference=num(v,"pref");r.bgpChanged();return {};
    }
    if(mode=="network"&&flag(v,"ipv6")){
        auto ip=v6::Address::parse(str(v,"ip").toStdString());int bits=num(v,"prefix",-1);
        if(!ip||bits<0||bits>128)return "Укажите адрес сети IPv6 и длину префикса от 0 до 128.";
        auto network=ip->network(bits);
        if(network!=*ip)return "Адрес сети с этим префиксом будет "+qs(network.str())+".";
        bgp::Prefix6 key{*ip,bits};
        if(!key.valid())return "Нужна маршрутизируемая сеть IPv6, например 2001:db8:20::/64.";
        if(remove)r.bgp6Networks.erase(key);
        else if(r.bgp6Networks.size()<512||r.bgp6Networks.count(key))r.bgp6Networks.insert(key);
        else return "На устройстве уже 512 объявлений IPv6.";
        r.bgpChanged();return {};
    }
    if(mode=="network"){
        auto ip=Ipv4::parse(str(v,"ip").toStdString());int bits=num(v,"prefix",-1);
        if(!ip||ip->v>=0xe0000000||bits<0||bits>32)return "Нужен IPv4 сети и префикс от 0 до 32.";
        auto mask=maskBits(bits);
        if(ip->v&~mask)return "Адрес сети с этим префиксом будет "+qs(Ipv4(ip->v&mask).str())+".";
        bgp::Prefix key{ip->v,mask};
        if(remove)r.bgpNetworks.erase(key);
        else if(r.bgpNetworks.size()<512||r.bgpNetworks.count(key))r.bgpNetworks.insert(key);
        else return "На устройстве уже 512 объявлений.";
        r.bgpChanged();return {};
    }
    return "Проверьте параметры BGP.";
}
}
