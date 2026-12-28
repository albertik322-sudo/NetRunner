// Address plans use the same forwarding domains as the cable/address assistant.
// The proposal is read-only. Recompute it when applying to avoid stale ranges.
namespace planning {
struct AddressPools {
    Network& network;
    Device& owner;
    Router* router;
    Ns now;
    using Range=DhcpServer::Range;
    using Ranges=std::vector<Range>;
    static bool valid(Ipv4 ip){
        return ip.octet(0)>0&&ip.octet(0)<224&&ip.octet(0)!=127;
    }
    static bool usable(Ipv4 ip,const DhcpServer& pool){
        return valid(ip)&&ip.v>=pool.poolStart.v&&ip.v<=pool.poolEnd.v;
    }
    static bool intersect(const DhcpServer& a,const DhcpServer& b){
        return a.poolStart.v&&b.poolStart.v&&a.poolStart.v<=b.poolEnd.v&&a.poolEnd.v>=b.poolStart.v;
    }
    static QString label(Range range){
        return ipText(range.first)+(range.first==range.second?QString():" – "+ipText(range.second));
    }
    static Map rangeData(Range range){
        return {{"from",ipText(range.first)},{"to",ipText(range.second)},{"label",label(range)}};
    }
    static Map properties(const DhcpServer& pool){
        return {{"network",ipText(Ipv4(pool.poolStart.v&pool.mask.v))},{"prefix",pool.prefixLen},
                {"dhcpRoutes",dhcpRouteText(pool.routes)},{"gateway",ipText(pool.gateway)},{"dns",ipText(pool.dns)},{"minutes",int(pool.leaseTime/(60*SEC))},
                {"range",pool.poolStart.v?label({pool.poolStart,pool.poolEnd}):QString()}};
    }
    QString nextName()const{
        for(int i=1;i<130;++i)if(!router->pools.count("LAN"+std::to_string(i)))return "LAN"+QString::number(i);
        return {};
    }
    Map live(DhcpServer* p,const Map& query)const{
        if(!p||!p->poolStart.v)return {};
        if(router)router->refreshPool(*p);
        auto ranges=p->freeRanges(now);
        uint64_t count=0;List available;
        for(auto item:ranges){
            count+=uint64_t(item.second.v)-item.first.v+1;
            if(available.size()<32)available<<rangeData(item);
        }
        int bound=0,proposed=0,blocked=0;
        List leases;
        bool detail=flag(query,"detail");
        using Client=std::pair<int,QString>;
        std::map<Mac,Client> clients;
        if(detail&&!p->leases.empty())for(auto& [id,dev]:network.devices)if(auto h=dev.host())
            for(int i=0;i<h->adapterCount();++i)
                clients[h->nic(i).mac]={id,dev.name()+(h->adapterCount()>1?" · "+qs(h->nic(i).name):"")};
        auto filter=str(query,"search");
        int limit=std::clamp(num(query,"limit",32),1,2048),matches=0;
        auto add=[&](Ipv4 ip,QString mac,Ns until,QString state,Client peer){
            if(!detail)return;
            auto address=ipText(ip);
            if(!filter.isEmpty()&&!(address+" "+mac+" "+peer.second).contains(filter,Qt::CaseInsensitive))return;
            if(++matches>limit)return;
            leases<<Map{{"ip",address},{"mac",mac},{"until",until/double(SEC)},{"state",state},
                        {"device",peer.first},{"peer",peer.second}};
        };
        for(auto& [ip,until]:p->conflicts)if(until>now){
            ++blocked;add(Ipv4(ip),{},until,"conflict",{});
        }
        for(auto& [mac,l]:p->leases)if(l.expiresAt>now){
            if(l.offered)++proposed;else ++bound;
            if(detail)add(l.ip,qs(mac.str()),l.expiresAt,l.offered?"offer":"bound",clients[mac]);
        }
        return {{"free",qulonglong(count)},{"total",qulonglong(p->availableCount(now,true))},
                {"offers",proposed},{"bound",bound},{"blocked",blocked},{"records",leases},{"matches",matches},
                {"ranges",available},{"rangeCount",int(ranges.size())}};
    }
    Map read(const Map& q)const{
        if(!router){
            auto h=owner.host();
            return h&&h->dhcpServerOn?live(&h->dhcpServer,q):Map{};
        }
        auto& pools=router->pools;QString key=str(q,"name");
        auto it=pools.find(key.toStdString());
        if(str(q,"mode")=="live"){
            if(it==pools.end())return {};
            return live(&it->second,q);
        }
        if(str(q,"mode")=="suggest")return propose(str(q,"port"));
        List names,ranges,ports;
        for(auto& item:pools)names<<qs(item.first);
        if(it==pools.end())it=pools.begin();
        Map out=it==pools.end()?Map{}:properties(it->second);
        if(it!=pools.end())out["name"]=qs(it->first);
        for(auto range:router->exclusions)ranges<<rangeData(range);
        for(int i=0;i<int(router->ifaces.size());++i){
            auto& in=router->ifaces[i];if(in.loopback)continue;
            QString name=qs(router->ports[i]->name);
            auto text=name+"   "+(in.ip.v?ipText(in.ip)+"/"+QString::number(in.prefixLen):"нет IPv4");
            ports<<Map{{"name",name},{"label",text+(router->wan.count(i)?"   ·   DHCP":"")},{"client",bool(router->wan.count(i))},{"ip",ipText(in.ip)},{"up",router->online(i)},{"helper",ipText(in.helper)}};
        }
        out["ports"]=ports;out["excluded"]=ranges;out["names"]=names;out["nextName"]=nextName();
        return out;
    }
    Map propose(QString port,Ranges* extra=nullptr)const{
        int index=portIndex(*router,port.toStdString());
        auto warn=[](QString message){return Map{{"reason",message}};};
        if(index<0)return warn("Выберите порт со стороны клиентов.");
        auto& in=router->ifaces[index];
        if(router->wan.count(index))return warn("Этот порт сам получает IPv4 по DHCP. Выберите порт локальной сети со стороны клиентов.");
        if(!valid(in.ip))return warn("Сначала задайте порту адрес IPv4 и префикс.");
        if(in.prefixLen<1||in.prefixLen>30)return warn("Для клиентов нужна подсеть с префиксом от 1 до 30.");
        if(!router->online(index))return warn("Порт не передаёт данные. Проверьте кабель, питание и состояние порта.");
        if(in.helper.v)return warn("Этот порт пересылает запросы на "+ipText(in.helper)+". Проверьте удалённый сервер DHCP.");
        if(router->pools.size()>=128)return warn("На устройстве уже 128 пулов.");
        DhcpServer pool;
        auto base=in.ip.v&in.mask.v;
        pool.prefixLen=in.prefixLen;pool.mask=in.mask;
        pool.poolStart=Ipv4(base+1);pool.poolEnd=Ipv4((base|~in.mask.v)-1);
        pool.gateway=pool.serverIp=in.ip;
        router->refreshPool(pool);
        std::set<Ipv4> virtualGateways;
        for(auto& [key,group]:router->standby)
            if(key.first==index&&usable(group.vip,pool))virtualGateways.insert(group.vip);
        if(virtualGateways.size()>1)return warn("Найдено несколько виртуальных шлюзов HSRP. Выберите нужный адрес вручную.");
        if(!virtualGateways.empty())pool.gateway=*virtualGateways.begin();

        auto endpoint=router->ports[in.parent<0?index:in.parent].get();
        if(auto link=endpoint->link){
            auto peer=link->end[1-endpoint->linkEnd];
            if(auto sw=dynamic_cast<SwitchL2*>(peer->owner)){
                auto& cfg=sw->portCfg.at(peer);
                auto vlan=in.vlan?in.vlan:cfg.mode==SwitchL2::PortMode::Access?cfg.accessVlan:cfg.nativeVlan;
                if(sw->snoops(vlan)&&!cfg.dhcpTrusted)
                    return warn("DHCP Snooping отклонит ответы на "+qs(sw->hostname)+" · "+qs(peer->name)+". Проверьте доверие к порту.");
            }
        }
        Domains domains(network,false);
        const Segment* segment=nullptr;
        for(auto& item:domains.segments)for(auto [id,portIndex]:item.second.gateways)
            if(id==owner.id&&index==portIndex)segment=&item.second;
        if(!segment)return warn("Не нашёл работающий путь в VLAN. Проверьте порт, тег и состояние STP.");
        std::set<End> clients(segment->extraAdapters.begin(),segment->extraAdapters.end());
        for(int id:segment->hosts)clients.emplace(id,0);
        std::set<Ipv4> dns;
        int waiting=0;
        for(auto [id,i]:clients){
            auto d=network.get(id);auto h=d->host();auto& a=h->adapter(i);
            if(h->dhcpServerOn&&h->dhcpPort==i)
                return warn("В этой сети уже отвечает "+d->name()+". Проверьте его настройки DHCP.");
            if(a.dhcpClientOn)++waiting;
            if(a.dhcpClientOn&&a.ip.v&&a.dhcpClient.leaseExpiry>now)
                return warn(d->name()+" уже получил адрес. Проверьте действующую аренду.");
            if(!a.dhcpClientOn&&a.ip.v&&(!usable(a.ip,pool)||a.mask!=pool.mask))
                return warn("На "+d->name()+" задана другая подсеть. Проверьте IPv4 и префикс перед раздачей.");
            if(a.ip==pool.gateway||a.ip==in.ip)return warn("Адрес шлюза уже указан на "+d->name()+". Устраните конфликт.");
            if(h->dnsServerOn&&!a.dhcpClientOn&&usable(a.ip,pool))dns.insert(a.ip);
        }
        for(auto [id,i]:segment->gateways){
            if(id==owner.id&&index==i)continue;
            auto d=network.get(id);auto other=d->router();auto& iface=other->ifaces[i];
            if(iface.helper.v)return warn("На "+d->name()+" уже настроен DHCP Relay.");
            if(iface.ip==in.ip)return warn("На "+d->name()+" тот же адрес шлюза. Исправьте дубликат.");
            bool agreed=false;
            for(auto& [key,group]:other->standby)
                if(key.first==i&&!virtualGateways.empty()&&group.vip==pool.gateway)agreed=true;
            if(!agreed)return warn("Сегмент подключён и к "+d->name()+". Выберите шлюз вручную.");
        }
        if(dns.size()==1)pool.dns=*dns.begin();
        Ranges reservations;
        QStringList reasons;
        auto reserve=[&](Ipv4 first,Ipv4 last,QString name){
            if(last<pool.poolStart||pool.poolEnd<first||last<first)return;
            first=std::max(pool.poolStart,first);last=std::min(pool.poolEnd,last);
            if(first==last&&pool.reserved(first))return;
            reservations.emplace_back(first,last);
            if(reasons.size()<24)reasons<<name+"   "+label({first,last});
        };
        for(auto& [id,d]:network.devices){
            if(auto h=d.host()){
                if(h->dhcpServerOn&&intersect(pool,h->dhcpServer))return warn("Диапазон пересекается с пулом на "+d.name()+".");
                for(int i=0;i<h->adapterCount();++i){
                    auto& a=h->adapter(i);
                    if(a.dhcpClientOn)continue;
                    reserve(a.ip,a.ip,d.name());
                    reserve(a.gateway,a.gateway,"Шлюз "+d.name());
                    reserve(a.dnsServerAddr,a.dnsServerAddr,"DNS "+d.name());
                }
            }else if(auto r=d.router()){
                for(auto& [name,cfg]:r->pools)if(intersect(pool,cfg))return warn("Уже есть пул "+qs(name)+" на "+d.name()+" с пересекающейся сетью.");
                for(auto& iface:r->ifaces)reserve(iface.ip,iface.ip,d.name());
                for(auto& g:r->standby)reserve(g.second.vip,g.second.vip,"HSRP");
                for(auto& [addr,global]:r->nat.staticNat){
                    reserve(Ipv4(addr),Ipv4(addr),"NAT");reserve(global,global,"NAT");
                }
                for(auto& f:r->nat.forwards){
                    reserve(f.insideLocal,f.insideLocal,"NAT");
                    reserve(f.insideGlobal,f.insideGlobal,"NAT");
                }
                for(auto& nat:r->nat.pools)reserve(nat.second.first,nat.second.last,"NAT");
            }
        }
        // Only add parts not already reserved by the router. Adjacent
        // exclusions share one IOS line. Never rewrite a user's exclusions.
        std::sort(reservations.begin(),reservations.end());
        Ranges additions;
        size_t pos=0;
        for(auto [lo,hi]:pool.freeRanges(now)){
            while(pos<reservations.size()&&reservations[pos].second<lo)++pos;
            for(auto i=pos;i<reservations.size()&&!(hi<reservations[i].first);++i){
                auto a=std::max(lo,reservations[i].first),b=std::min(hi,reservations[i].second);
                if(b<a)continue;
                if(additions.empty()||additions.back().second.v+1<a.v)additions.emplace_back(a,b);
                else additions.back().second=std::max(additions.back().second,b);
            }
        }
        if(router->exclusions.size()+additions.size()>4096)return warn("Слишком много диапазонов исключений. Сгруппируйте соседние адреса.");
        pool.excluded.insert(pool.excluded.end(),additions.begin(),additions.end());
        uint64_t count=pool.availableCount(now);
        if(!count||count<uint64_t(waiting))return warn("После исключений адресов не хватает. Проверьте маску и выбранный порт.");
        if(extra)*extra=additions;
        auto out=properties(pool);List exclusions;
        for(auto pair:additions)exclusions<<rangeData(pair);
        auto ranges=pool.freeRanges(now);
        out["excluded"]=exclusions;out["name"]=nextName();out["free"]=qulonglong(count);
        out["first"]=ipText(ranges.front().first);out["last"]=ipText(ranges.back().second);
        out["waiting"]=waiting;out["hsrp"]=pool.gateway!=in.ip;
        out["dnsCount"]=int(dns.size());out["details"]=reasons;
        out["port"]=port;
        out["guard"]=QString::fromUtf8(QJsonDocument::fromVariant(out).toJson(QJsonDocument::Compact));
        return out;
    }
    QString change(const Map& data){
        if(!router)return "Выберите маршрутизатор.";
        auto action=str(data,"action");auto& pools=router->pools;
        if(action=="exclude"){
            auto lo=address(str(data,"from"));
            auto hi=str(data,"to").isEmpty()?lo:address(str(data,"to"));
            if(!valid(lo)||!valid(hi)||hi<lo)return "Задайте IPv4 или диапазон по возрастанию.";
            auto& excluded=router->exclusions;
            auto pair=std::make_pair(lo,hi);auto it=std::find(excluded.begin(),excluded.end(),pair);
            if(flag(data,"remove")){
                if(it==excluded.end())return "Диапазон уже изменён. Обновите список.";
                excluded.erase(it);return {};
            }
            if(it!=excluded.end())return "Это исключение уже добавлено.";
            if(excluded.size()>=4096)return "Достигнут предел в 4096 исключений.";
            excluded.push_back(pair);return {};
        }
        Map value=data;Ranges additions;
        if(action=="auto"){
            auto current=propose(str(data,"port"),&additions);
            if(current.contains("reason"))return str(current,"reason");
            if(str(data,"guard")!=str(current,"guard"))return "Схема изменилась. Проверьте обновлённый план.";
            value=current;
        }
        auto name=str(value,"name");
        auto key=name.toStdString();auto it=pools.find(key);
        if(action=="remove"){
            if(it==pools.end())return "Пул больше не существует.";
            pools.erase(it);
            if(owner.cli&&owner.cli->mode==Mode::Dhcp&&owner.cli->context==key)owner.cli->mode=Mode::Config;
            return {};
        }
        if(action!="add"&&action!="edit"&&action!="auto")return "Выберите действие для пула DHCP.";
        if(!Network::validName(name))return "Укажите имя пула до 31 символа без пробелов.";
        if(action=="edit"&&it==pools.end())return "Обновите список пулов.";
        if(action!="edit"&&it!=pools.end())return "Пул с таким именем уже есть.";
        if(it==pools.end()&&pools.size()>=128)return "На маршрутизаторе уже 128 пулов.";
        auto net=address(str(value,"network"));int bits=num(value,"prefix",-1);
        int minutes=num(value,"minutes",-1);
        if(!valid(net)||bits<1||bits>30)return "Задайте адрес сети и префикс от 1 до 30.";
        auto mask=maskBits(bits);
        if(net.v&~mask)return "Для этого префикса адрес сети "+ipText(Ipv4(net.v&mask))+".";
        if(minutes<1||minutes>527039)return "Укажите срок аренды от 1 до 527039 минут.";
        DhcpServer next;
        next.mask=Ipv4(mask);next.prefixLen=bits;next.leaseTime=Ns(minutes)*60*SEC;
        next.poolStart=Ipv4(net.v+1);next.poolEnd=Ipv4((net.v|~mask)-1);
        next.dns=address(str(value,"dns"));next.gateway=address(str(value,"gateway"));
        if(!str(value,"gateway").isEmpty()&&!usable(next.gateway,next))return "Шлюз должен находиться в сети пула.";
        if(!str(value,"dns").isEmpty()&&!valid(next.dns))return "Проверьте адрес DNS или оставьте поле пустым.";
        auto text=value.contains("dhcpRoutes")?str(value,"dhcpRoutes"):it!=pools.end()?dhcpRouteText(it->second.routes):QString();
        if(auto issue=readDhcpRoutes(text,next);!issue.isEmpty())return issue;
        for(auto& [label,pool]:pools)if(label!=key&&intersect(pool,next))return "Сеть уже используется в пуле "+qs(label)+".";
        if(it!=pools.end()){
            if(it->second.poolStart==next.poolStart&&it->second.poolEnd==next.poolEnd){
                it->second.routes=std::move(next.routes);
                it->second.leaseTime=next.leaseTime;it->second.gateway=next.gateway;it->second.dns=next.dns;
                return {};
            }
            for(auto& binding:it->second.leases)if(binding.second.expiresAt>now)
                return "Пул ещё раздаёт адреса. Освободите аренды перед изменением сети.";
        }
        pools[key]=std::move(next);
        router->exclusions.insert(router->exclusions.end(),additions.begin(),additions.end());
        return {};
    }
};
}
Map Network::dhcpInfo(int id,const Map& query){
    auto d=get(id);if(!d)return {};
    return planning::AddressPools{*this,*d,d->router(),engine.now()}.read(query);
}
QString Network::configureDhcp(int id,const Map& values){
    auto d=get(id);if(!d||!d->router())return "Выберите маршрутизатор.";
    return planning::AddressPools{*this,*d,d->router(),engine.now()}.change(values);
}

