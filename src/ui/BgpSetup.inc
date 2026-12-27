namespace {
Map bgpState(Router& r){
    Map result{{"asn",r.bgpAs?QString::number(r.bgpAs):QString{}},{"id",ipText(r.bgpRouterId)},
               {"chosen",ipText(r.bgpRid())},{"keep",r.bgpKeep},{"hold",r.bgpHold}};
    List peers,prefixes,paths,filters;
    result["cluster"]=ipText(r.bgpClusterId);
    result["clusterUsed"]=ipText(r.bgpCluster());
    const auto now=r.eng?r.eng->now():0;
    for(const auto& [name,rules]:r.bgpFilters){
        QStringList lines;
        for(const auto& [seq,rule]:rules)lines<<"seq "+QString::number(seq)+" "+qs(rule.text());
        filters<<Map{{"name",qs(name)},{"body",lines.join('\n')},{"count",int(rules.size())}};
    }
    for(auto& [addr,p]:r.bgpPeers){
        auto& s=p.session;
        int blocked=0;
        if(!p.inbound.empty())for(auto& [key,info]:s.received)if(!r.bgpPermits(p,key,true))++blocked;
        peers<<Map{{"address",ipText(addr)},{"asn",QString::number(p.asn)},{"self",p.nextHopSelf},
                   {"client",p.client},{"maximum",p.maxPrefixes},{"limitReached",p.limitReached},
                   {"tag",p.tag?qs(bgp::communityText(*p.tag)):QString{}},{"inList",qs(p.inbound)},{"outList",qs(p.outbound)},
                   {"filtered",blocked},{"rejected",qulonglong(s.rejected)},{"lastReject",qs(s.lastReject)},
                   {"refresh",s.refresh},{"asked",qulonglong(s.refreshOut)},{"answered",qulonglong(s.refreshIn)},
                   {"uptime",s.state==bgp::Established?(now-s.since)/SEC:0},
                   {"holdLeft",s.state==bgp::Established&&s.hold?qMax(0,int(s.hold)-int((now-s.lastRead)/SEC)):0},
                   {"med",p.med},{"pref",p.preference},{"state",qs(bgp::stageName(s.state))},
                   {"received",int(s.received.size())},{"sent",int(s.sent.size())},{"reason",qs(s.reason)},
                   {"source",ipText(r.bgpSource(addr,p.asn==r.bgpAs))},{"id",ipText(s.remoteId)},
                   {"internal",p.asn==r.bgpAs},{"hold",s.hold},{"in",qulonglong(s.in)},{"out",qulonglong(s.out)}};
        for(auto& [key,info]:s.received){
            if(paths.size()>=256)break;
            auto best=r.bgpTable.find(key);
            auto tagged=info;
            if(p.tag)tagged.communities.insert(*p.tag);
            paths<<Map{{"network",qs(bgp::label(key))},{"from",ipText(addr)},{"next",ipText(info.next)},{"asPath",qs(info.pathText())},
                       {"originator",ipText(info.originator)},{"clusters",qs(info.clusterText())},{"tags",qs(tagged.tags())},
                       {"filtered",!r.bgpPermits(p,key,true)},{"explanation",qs(r.bgpWhy(key,addr))},
                       {"selected",best!=r.bgpTable.end()&&best->second.from==addr},{"med",info.med},
                       {"pref",p.preference?p.preference:info.localPref},{"resolved",r.bgpGateway(info.next,p.asn==r.bgpAs).v!=0}};
        }
    }
    for(auto k:r.bgpNetworks){
        prefixes<<Map{{"label",qs(bgp::label(k))},{"ip",qs(Ipv4(k.first).str())},{"prefix",bgp::length(k.second)},{"active",r.bgpOriginates(k)}};
    }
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
        if(!str(v,"id").isEmpty()&&!bgp::unicast(id))return "Для Router ID нужен уникальный IPv4. Оставьте поле пустым для автоматического выбора.";
        if(keep<1||hold<=keep||hold>65535||hold<3)return "Введите интервалы от 1 до 65535 с. Hold должен быть не меньше 3 с и больше Keepalive.";
        for(auto& [addr,p]:r.bgpPeers)if(p.client&&asn!=p.asn)return "Сначала отключите режим клиента отражателя для "+ipText(addr)+".";
        if(r.bgpAs!=asn||r.bgpRouterId!=id||r.bgpClusterId!=cluster||r.bgpKeep!=keep||r.bgpHold!=hold)r.bgpStop(true);
        r.bgpAs=asn;r.bgpRouterId=id;r.bgpClusterId=cluster;r.bgpKeep=keep;r.bgpHold=hold;r.refreshRoutingLinks();return {};
    }
    if(!r.bgpAs)return "Сначала укажите номер своей AS.";
    if(mode=="refresh"||mode=="reset"){
        auto addr=address(str(v,"address"));
        auto found=r.bgpPeers.find(addr);
        if(found==r.bgpPeers.end())return "Выберите настроенного соседа.";
        if(mode=="reset"){
            found->second.limitReached=false;
            r.bgpClose(found->second.session,"Ручной перезапуск",6,4);return {};
        }
        if(!r.bgpRefresh(addr,!flag(v,"outbound")))return "Для обновления нужен активный сеанс с поддержкой Route Refresh.";
        return {};
    }
    if(mode=="prefix-list"){
        auto name=str(v,"name").toStdString();
        if(!bgp::prefixName(name))return "В имени допустимы до 32 латинских букв, цифры, дефис и подчёркивание.";
        if(remove){
            for(auto& [addr,p]:r.bgpPeers)if(p.inbound==name||p.outbound==name)
                return "Сначала отвяжите список от соседа "+ipText(addr)+".";
            if(!r.bgpFilters.erase(name))return "Список уже удалён.";
        }else{
            if(!r.bgpFilters.count(name)&&r.bgpFilters.size()>=64)return "Достигнут предел в 64 списка.";
            bgp::PrefixList rules;int line=0;
            for(auto part:str(v,"body").split('\n')){
                ++line;
                if(part.trimmed().isEmpty())continue;
                auto words=splitWords(part.trimmed().toLower().toStdString());
                if(!bgp::putRule(rules,words,false))return "Строка "+QString::number(line)+". Проверьте адрес сети, длину и номер seq. Например, permit 10.0.0.0/8 le 24.";
            }
            if(rules.empty())return "Добавьте хотя бы одно правило.";
            r.bgpFilters[name]=std::move(rules);
        }
        r.bgpChanged();return {};
    }
    if(mode=="neighbor"){
        auto addr=address(str(v,"address"));auto asn=str(v,"asn").toUInt();
        if(!bgp::unicast(addr))return "Укажите IPv4 соседнего маршрутизатора.";
        if(remove){r.bgpSetPeer(addr,0);return {};}
        if(!bgp::validAs(asn))return "Нужен номер AS соседа. Для iBGP это тот же номер, что и у вашего маршрутизатора.";
        for(auto& f:r.ifaces)if(f.ip==addr)return "Это адрес своего порта. Укажите адрес на другом конце соединения.";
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
        auto tag=old?old->tag:std::optional<uint32_t>{};
        if(v.contains("tag")){
            auto text=str(v,"tag");
            tag=bgp::readCommunity(text.toStdString());
            if(!text.isEmpty()&&!tag)return "Для COMMUNITY введите метку 65001:10, no-export, local-as или no-advertise.";
        }
        bool client=v.contains("client")?flag(v,"client"):old&&old->client;
        if(client&&r.bgpAs!=asn)return "Клиент отражателя должен находиться в своей AS.";
        int limit=v.contains("maximum")?(str(v,"maximum").isEmpty()?4096:num(v,"maximum",-1)):old?int(old->maxPrefixes):4096;
        if(limit<1||limit>4096)return "Лимит сетей выбирают от 1 до 4096.";
        r.bgpSetPeer(addr,asn);auto& p=r.bgpPeers[addr];
        if(unsigned(limit)!=p.maxPrefixes)p.limitReached=false;
        p.client=client;p.inbound=in;p.outbound=out;p.tag=tag;p.maxPrefixes=unsigned(limit);
        p.nextHopSelf=flag(v,"self");p.med=num(v,"med");p.preference=num(v,"pref");r.bgpChanged();return {};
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
