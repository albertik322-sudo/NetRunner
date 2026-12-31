#include "Bridge.h"
#include "Transport6.h"
#include "Ospf6.h"

namespace {
using IP=v6::Address;
QString v6str(IP a){return a.empty()?QString(""):qs(a.str());}
QString v6orig(int k){return QStringList{"Link-local","Вручную","SLAAC","DHCPv6","Из блока DHCPv6-PD"}.value(k);}
QString v6state(int k){return QStringList{"Проверка DAD","Готов","Устарел","Конфликт"}.value(k);}
QString v6cache(int k){return QStringList{"INCOMPLETE","REACHABLE","STALE","DELAY","PROBE"}.value(k);}
#include "Prefix6Gui.inc"
QString decompose6(const Map& o,v6::Config& cfg,bool router){
    cfg.mode=num(o,"mode",-1);
    if(cfg.mode<v6::Off||cfg.mode>v6::Local||(router&&str(o,"pdName").trimmed().isEmpty()&&(cfg.mode==v6::Automatic||cfg.mode==v6::Managed)))
        return "Выберите режим IPv6 для этого порта.";
    auto value=[&](QString key,int fallback){return o.contains(key)?num(o,key,-2):fallback;};
    int mtu=value("mtu",1500);
    if(mtu<1280||mtu>1500)return "MTU IPv6 для Ethernet от 1280 до 1500 байт.";
    cfg.mtu=unsigned(mtu);
    if(auto error=parsePrefix6(o,cfg,router);!error.isEmpty())return error;
    if(cfg.mode!=v6::Manual)return {};
    auto ip=IP::parse(str(o,"ip").toStdString());cfg.prefix=num(o,"prefix",-1);
    if(!ip||!ip->usable()||ip->local()||cfg.prefix<1||cfg.prefix>128)return "Укажите адрес IPv6 и длину префикса от 1 до 128. Локальный адрес создаётся автоматически.";
    cfg.ip=*ip;
    if(!router&&!str(o,"gateway").isEmpty()){
        auto gw=IP::parse(str(o,"gateway").toStdString());
        if(!gw||!gw->usable()||*gw==*ip||(!gw->local()&&!ip->contains(*gw,cfg.prefix)))return "Укажите другой адрес из этой подсети или link-local адрес шлюза.";
        cfg.gateway=*gw;
    }
    if(!str(o,"dns").isEmpty()){
        auto dns=IP::parse(str(o,"dns").toStdString());if(!dns||!dns->usable())return "Проверьте IPv6-адрес DNS-сервера.";
        cfg.dns=*dns;
    }
    if(router){
        cfg.advertise=o.contains("advertise")?num(o,"advertise",-1):0;
        if(cfg.advertise<0||cfg.advertise>3)return "Выберите способ объявления сети.";
        if(cfg.advertise&&cfg.prefix!=64)return "Для автонастройки этой сети укажите префикс 64.";
        int life=value("routerLife",1800),reachable=value("reachableMs",0),retransmit=value("retransmitMs",0);
        cfg.preference=value("preference",0);cfg.dhcpPreference=value("dhcpPreference",0);
        if((life&&life<200)||life>9000)return "Срок действия шлюза от 200 до 9000 с. Значение 0 отзывает маршрут.";
        if(reachable<0||reachable>3600000||retransmit<0||retransmit>3600000)return "Таймер NDP от 0 до 3 600 000 мс.";
        if(cfg.preference< -1||cfg.preference>1)return "Проверьте приоритет шлюза.";
        if(cfg.dhcpPreference<0||cfg.dhcpPreference>255)return "Приоритет DHCPv6 от 0 до 255.";
        cfg.routerLife=unsigned(life);cfg.reachableMs=unsigned(reachable);cfg.retransmitMs=unsigned(retransmit);
        if(!str(o,"relay").isEmpty()){
            auto relay=IP::parse(str(o,"relay").toStdString());
            if(!relay||!relay->usable()||relay->local()||*relay==cfg.ip||cfg.prefix>127)
                return "Задайте IPv6-адрес удалённого DHCPv6-сервера или следующего агента.";
            cfg.relay=*relay;
        }
        if(cfg.advertise==v6::Stateful&&cfg.relay.empty()){
            cfg.first=num(o,"first",-1);cfg.last=num(o,"last",-1);
            auto duration=num(o,"lifetime",-1);
            if(cfg.first<1||cfg.first>cfg.last||cfg.last>65535||cfg.last-cfg.first>=4096)
                return "Задайте до 4096 адресов. Последняя группа от 1 до ffff в шестнадцатеричной записи.";
            if(cfg.first==cfg.last&&cfg.ip.network(112)==cfg.ip.network(64)&&rd16(cfg.ip.b.data()+14)==cfg.first)
                return "Единственный адрес в пуле уже занят самим маршрутизатором.";
            if(duration<30||duration>604800)return "Срок аренды от 30 секунд до недели.";
            cfg.lifetime=uint32_t(duration);
        }
    }
    return {};
}
int resolvePort6(const Device& d,const Map& m){
    auto port=str(m,"port");
    if(m.contains("index")){
        int n=num(m,"index",-1);
        return n>=0&&n<int(d.node->ports.size())?n:-1;
    }
    if(port.isEmpty()&&d.node->ports.size()==1)return 0;
    for(int i=0;i<int(d.node->ports.size());++i)
        if(qs(d.node->ports[i]->name).compare(port,Qt::CaseInsensitive)==0)return i;
    return -1;
}
#include "Ospf6Gui.inc"
#include "Access6Gui.inc"
Map route6(const Device& d,const v6::Route& r,bool detail){
    Map m{{"index",r.port},{"prefix",r.bits},{"network",qs(r.network.str())},{"hop",v6str(r.gateway)},{"distance",r.distance}};
    if(detail){m["port"]=qs(d.node->ports.at(r.port)->name);m["origin"]=QString(QChar(r.origin));m["metric"]=int(r.metric);
        if(r.origin=='1'||r.origin=='2'){
            m["origin"]=r.origin=='1'?"E1":"E2";m["internal"]=int(r.internal);
            if(r.tagged)m["tag"]=QString::number(r.tag);
        }
    }
    return m;
}
QStringList lines6(const std::vector<std::string>& v){
    QStringList out;for(auto& line:v)out<<qs(line);return out;
}
}
v6::Stack* Device::attach6(){
    if(!ipv6&&(router()||host())){
        auto eng=router()?router()->eng:host()->eng;
        ipv6=std::make_unique<v6::Stack>(*node,*eng);
        ipv6->log=[this](const std::string& line){append(qs(line));};
        ipv6->onServices=[this](v6::Transport& t){
            if(apps)apps->serveNative(t.streams);
            if(perfEnabled)makePerf6(t);
        };
    }
    return ipv6.get();
}
Map Bridge::access6Info(int id,QString name,Map query)const{
    auto d=net_->get(id);return d?readFilter(*d,name,query):Map{};
}
Map Bridge::ipv6Info(int id)const{
    auto d=net_->get(id);return d?d->ip6Info(true):Map{};
}
Map Device::ip6Info(bool detail)const{
    if(!host()&&!router())return {};
    List config,routes,table;
    auto now=ipv6?ipv6->now():0;
    auto seconds=[&](Ns t)->qint64{return !t?-1:t<=now?0:qint64((t-now+SEC-1)/SEC);};
    auto bindings=[&](const v6::Bindings& p,int limit){
        List leases;
        for(auto& [k,l]:p.pool){
            if(l.expires<=now||k.size()<4)continue;
            QByteArray raw(reinterpret_cast<const char*>(k.data()),int(k.size()));
            leases<<Map{{"ip",v6str(l.ip)},{"duid",QString::fromLatin1(raw.chopped(4).toHex(':'))},{"seconds",seconds(l.expires)},{"offer",l.offered}};
            if(leases.size()>=limit)break;
        }
        return leases;
    };
    for(int i=0;i<int(node->ports.size());++i){
        auto p=ipv6&&ipv6->enabled(i)?&ipv6->ports.at(i):nullptr;
        if(!detail&&!p)continue;
        v6::Config c=p?p->cfg:v6::Config{};
        Map m{{"index",i},{"mode",c.mode},{"prefix",c.prefix},{"ip",v6str(c.ip)},{"gateway",v6str(c.gateway)},{"dns",v6str(c.dns)},
              {"advertise",c.advertise},{"lifetime",int(c.lifetime)},{"first",c.first},{"last",c.last}};
        if(detail||c.mtu!=1500)m["mtu"]=int(c.mtu);
        if(router()){
            prefixSettings(m,c);
            if(detail||!c.relay.empty())m["relay"]=v6str(c.relay);
            if(detail||c.preference)m["preference"]=c.preference;
            if(detail||c.dhcpPreference)m["dhcpPreference"]=c.dhcpPreference;
            if(detail||c.routerLife!=1800)m["routerLife"]=int(c.routerLife);
            if(detail||c.reachableMs)m["reachableMs"]=int(c.reachableMs);
            if(detail||c.retransmitMs)m["retransmitMs"]=int(c.retransmitMs);
        }
        if(detail){
            m["loopback"]=router()&&router()->ifaces[i].loopback;
            m["gre"]=router()&&router()->ifaces[i].gre;
            auto& nic=*node->ports[i];m["port"]=qs(nic.name);m["up"]=nic.up;m["online"]=router()?router()->online(i):node->carrier(nic);
            m["linkLocal"]=qs(IP::link(nic.mac).str());
            m["status"]=p?qs(ipv6->status(i)):"IPv6 выключен.";
            List addresses,neighbors,leases;
            if(p){
                auto& dh=p->client;
                for(auto& a:p->addresses){
                    addresses<<Map{{"ip",v6str(a.ip)},{"prefix",a.bits},{"origin",v6orig(a.origin)},
                        {"state",v6state(a.state)},{"ready",a.ready()},{"duplicate",a.state==v6::Duplicate},
                        {"valid",seconds(a.valid)},{"preferred",seconds(a.preferred)},{"local",a.ip.local()}};
                }
                auto active=ipv6->primaryAddress(i);
                if(!active.empty())m["address"]=v6str(active);
                for(auto& [a,n]:p->cache){
                    neighbors<<Map{{"ip",v6str(a)},{"mac",n.mac.isZero()?QString():qs(n.mac.str())},{"state",v6cache(n.state)},
                                  {"router",n.router},{"due",seconds(n.deadline)},{"pending",int(n.held.size())}};
                    if(neighbors.size()>=256)break;
                }
                leases=bindings(*p,256);
                if(c.pdPool.valid()||!p->prefixes.empty()||c.pdGuard){
                    m["pdLeases"]=prefixBindings(*p,now);
                    m["pdCount"]=int(p->prefixes.size());
                    m["pdDrops"]=qulonglong(p->guardDrops);
                }
                if(dh.pd.live(now)){
                    m["block"]=qs(dh.pd.str());m["pdValid"]=seconds(dh.pd.valid);
                    m["pdPreferred"]=seconds(dh.pd.preferred);
                }
                if(p->lan.live(now))m["subnet"]=qs(p->lan.str());
                m["dnsActive"]=v6str(!c.dns.empty()?c.dns:!dh.dns.empty()?dh.dns:p->rdn);
                auto gateway=ipv6->lookup(IP{},i);
                m["gatewayActive"]=v6str(gateway&&gateway->bits==0?gateway->gateway:IP{});
                m["activeMtu"]=int(p->mtu);
                List paths;
                for(auto& [dst,path]:p->paths)if(path.expires>now)
                    paths<<Map{{"target",v6str(dst)},{"mtu",int(path.mtu)},{"remaining",seconds(path.expires)}};
                m["paths"]=paths;
                m["t1"]=seconds(dh.t1);m["t2"]=seconds(dh.t2);m["remaining"]=seconds(dh.expires);
                m["leased"]=dh.expires>now&&!dh.released;m["bound"]=int(p->pool.size());m["managed"]=p->managed;m["other"]=p->other;
            }
            m["addresses"]=addresses;m["neighbors"]=neighbors;m["leases"]=leases;
        }
        config<<m;
    }
    if(ipv6)for(auto& r:ipv6->statics)routes<<route6(*this,r,detail);
    Map result{{"forward",ipv6?ipv6->forwarding:bool(router())},{"ports",config},{"routes",routes}};
    if(router()&&(detail||(ipv6&&ipv6->dynamicRouting())))result["ospf"]=process6(*this,detail);
    if(ipv6&&!ipv6->access.lists.empty()){
        if(!detail)result["filters"]=saveAccess6(ipv6->access);
        else result["filterCount"]=int(ipv6->access.lists.size());
    }
    if(ipv6&&!ipv6->remotePools.empty()){
        List pools;
        for(auto& [network,p]:ipv6->remotePools){
            auto& c=p.cfg;
            Map m{{"network",v6str(network)},{"first",c.first},{"last",c.last},{"dns",v6str(c.dns)},
                  {"lifetime",int(c.lifetime)},{"dhcpPreference",c.dhcpPreference}};
            prefixSettings(m,c);
            if(detail){
                if(c.pdPool.valid()){m["pdLeases"]=prefixBindings(p,now,32);m["pdCount"]=int(p.prefixes.size());}
                m["answers"]=qulonglong(p.answers);m["bound"]=int(p.pool.size());
                m["leases"]=bindings(p,32);
            }
            pools<<m;
        }
        result["pools"]=pools;
    }
    if(detail&&ipv6){
        result["relayRequests"]=qulonglong(ipv6->relayRequests);
        result["relayReplies"]=qulonglong(ipv6->relayReplies);
        result["relayErrors"]=qulonglong(ipv6->relayErrors);
        result["relayReason"]=qs(ipv6->relayReason);
        for(auto& r:ipv6->routes())table<<route6(*this,r,true);
        result["table"]=table;result["forwarded"]=qulonglong(ipv6->forwarded);result["dropped"]=qulonglong(ipv6->discards);
        result["fragmented"]=qulonglong(ipv6->fragmented);result["reassembled"]=qulonglong(ipv6->reassembled);
        result["extensions"]=qulonglong(ipv6->extensionPackets);
        result["paramErrors"]=qulonglong(ipv6->parameterProblems);
        result["limitedErrors"]=qulonglong(ipv6->limitedErrors);
        result["tooBig"]=qulonglong(ipv6->tooBig);result["timeouts"]=qulonglong(ipv6->timeouts);
        auto& ping=ipv6->ping;
        result["ping"]=Map{{"target",v6str(ping.destination)},{"trace",ping.trace},{"waiting",ping.waiting},
            {"traffic",int(ping.traffic)},
                          {"ok",ping.success},{"lines",lines6(ping.lines)},{"ndNs",qulonglong(ping.nd)},
                          {"rttNs",qulonglong(ping.success?ping.elapsed:0)},{"egress",ping.egress}};
    }
    return result;
}
QString Device::configure6(const Map& o){
    if(!host()&&!router())return "На устройстве нет сетевого уровня.";
    auto mode=str(o,"action");int idx=resolvePort6(*this,o);
    if(mode=="filter")return filterChange(*this,o,idx);
    if(mode=="ospf")return applyOspf6(*this,o,idx);
    if(mode=="pool"){
        if(!router()&&type!="server")return "Добавлять пулы DHCPv6 можно на сервере и маршрутизаторе.";
        auto ip=IP::parse(str(o,"network").toStdString());
        if(!ip||!ip->usable()||ip->local()||ip->network(64)!=*ip)return "Укажите адрес сети /64, например 2001:db8:10::.";
        if(flag(o,"remove")){
            if(!ipv6||!ipv6->removePool(*ip))return "Этот пул уже удалён.";
            return {};
        }
        v6::Config cfg;cfg.ip=*ip;cfg.first=num(o,"first",-1);cfg.last=num(o,"last",-1);
        cfg.dhcpPreference=num(o,"dhcpPreference",0);cfg.lifetime=uint32_t(num(o,"lifetime",3600));
        if(cfg.first<1||cfg.last<cfg.first||cfg.last>65535||cfg.last-cfg.first>=4096)
            return "Укажите от 1 до 4096 адресов. Последняя группа от 1 до ffff.";
        if(cfg.lifetime<30||cfg.lifetime>604800)return "Срок аренды от 30 секунд до недели.";
        if(cfg.dhcpPreference<0||cfg.dhcpPreference>255)return "Приоритет DHCPv6 от 0 до 255.";
        if(!str(o,"dns").isEmpty()){
            auto dns=IP::parse(str(o,"dns").toStdString());
            if(!dns||!dns->usable()||dns->local())return "Клиенту нужен доступный из его сети адрес DNS-сервера.";
            cfg.dns=*dns;
        }
        if(auto error=parsePool6(o,cfg);!error.isEmpty())return error;
        auto stack=attach6();
        if(auto error=stack->prefixError(-1,cfg);!error.empty())return qs(error);
        if(!stack->configurePool(cfg))return "Сервер поддерживает до 256 удалённых сетей.";
        return {};
    }
    if(mode=="forward"){
        if(!router()||o.value("forward").typeId()!=QMetaType::Bool)return "Выберите маршрутизатор.";
        auto s=attach6();s->forwarding=flag(o,"forward");s->linksChanged();return {};
    }
    if(mode=="ping"||mode=="trace"){
        auto addr=IP::parse(str(o,"target").toStdString());
        if(!node->powered||!addr||!addr->usable())return "Включите узел и введите адрес IPv6 получателя.";
        if(!ipv6||ipv6->ports.empty())return "Сначала включите IPv6 на сетевом интерфейсе.";
        if(o.contains("index")&&num(o,"index",-1)>=0&&idx<0)return "Укажите сетевой интерфейс.";
        int size=o.contains("bytes")?num(o,"bytes",-1):32;
        if(size<0||size>65527)return "Размер данных ping от 0 до 65 527 байт.";
        bool dest=flag(o,"destinationOptions");
        if(dest&&size>65519)return "С заголовком Destination Options остаётся до 65 519 байт данных.";
        auto traffic=pingTraffic(o.value("traffic",0).toString().toStdString());
        if(!traffic)return "Укажите класс трафика от 0 до 255. Например, -Q 0xB8.";
        if(!ipv6->run(*addr,idx,mode=="trace",o.contains("limit")?num(o,"limit",-1):64,size,dest,*traffic))
            return ipv6->ping.waiting?"Дождитесь предыдущего ответа.":"Укажите включённый интерфейс и лимит от 1 до 255.";
        return {};
    }
    if(idx<0)return "Выберите существующий порт.";
    if(mode=="interface"){
        v6::Config cfg;auto err=decompose6(o,cfg,bool(router()));if(!err.isEmpty())return err;
        if(cfg.mode==v6::Off&&ipv6&&ipv6->ospf){
            const auto& p=*ipv6->ospf;
            if(p.lines.count(idx)&&!p.sources().empty()&&!p.allowsRedistribution(p.stubs(),idx))return stubConflict6();
        }
        if(auto r=router();r&&r->ifaces[idx].loopback&&cfg.mode&&
           (cfg.mode!=v6::Manual||cfg.prefix!=128||cfg.advertise))return "Для Loopback задайте один адрес IPv6 /128 без объявлений RA.";
        if(ipv6&&!cfg.ip.empty())for(auto& [j,p]:ipv6->ports){
            if(j==idx||p.cfg.mode!=v6::Manual)continue;
            if(cfg.ip==p.cfg.relay||cfg.relay==p.cfg.ip)return "Адрес агента или сервера совпадает с адресом самого маршрутизатора.";
            if(cfg.ip==p.cfg.ip)return "Этот адрес уже назначен другому порту.";
            if(router()&&cfg.ip.contains(p.cfg.ip,std::min(cfg.prefix,p.cfg.prefix)))
                return "Префикс пересекается с сетью другого порта.";
        }
        auto s=attach6();
        if(auto error=s->prefixError(idx,cfg);!error.empty())return qs(error);
        if(cfg.mode==v6::Manual)for(auto& [j,p]:s->ports)
            if(idx!=j&&p.cfg.pdPool.valid()&&p.cfg.pdPool.network.contains(cfg.ip,p.cfg.pdPool.bits))
                return "Адрес попадает в диапазон делегирования другого порта.";
        s->configure(idx,cfg);
        if(s->ports.empty()&&str(webStatus,"state")=="wait"&&str(webStatus,"family")=="IPv6"){
            ++webEpoch;web="IPv6 отключён. Включите интерфейс и обновите страницу.";webStatus["state"]="error";
        }
        return {};
    }
    if(mode=="release"||mode=="renew"){
        if(!ipv6||!ipv6->renew(idx,mode=="release")){
            if(ipv6&&ipv6->enabled(idx)&&!ipv6->ports[idx].note.empty())return qs(ipv6->ports[idx].note);
            return "Проверьте связь и режим автонастройки.";
        }
        return {};
    }
    if(mode=="flush"){
        if(!ipv6||!ipv6->enabled(idx))return "На этом порту IPv6 выключен.";
        ipv6->ports[idx].cache.clear();return {};
    }
    if(mode!="route")return "Неизвестная операция IPv6.";
    if(auto r=router();r&&r->ifaces[idx].loopback)return "Выберите интерфейс, через который доступен следующий узел.";
    auto net=IP::parse(str(o,"network").toStdString()),hop=IP::parse(str(o,"hop").toStdString());
    int bits=num(o,"prefix",-1),distance=num(o,"distance",1);
    if(!net||net->multicast()||net->local()||bits<0||bits>128||distance<1||distance>254||
       !hop||!hop->usable()||net->network(bits)!=*net)return "Задайте адрес сети, префикс 0–128, следующий узел и дистанцию 1–254.";
    auto s=attach6();auto& routes=s->statics;
    auto match=[&](auto& r){return r.network==*net&&r.bits==bits&&r.port==idx&&r.gateway==*hop;};
    if(flag(o,"remove")){routes.erase(std::remove_if(routes.begin(),routes.end(),match),routes.end());if(s->ospf)s->ospf->ribChanged();return {};}
    if(s->enabled(idx)&&s->ports.at(idx).cfg.ip==*hop)return "Адрес следующего узла совпадает с адресом порта.";
    if(hop==IP::link(node->ports[idx]->mac))return "Укажите адрес соседнего устройства.";
    if(auto it=std::find_if(routes.begin(),routes.end(),match);it!=routes.end())it->distance=distance;
    else if(routes.size()<256)routes.push_back({*net,*hop,bits,idx,distance});
    else return "Можно задать до 256 маршрутов.";
    if(s->ospf)s->ospf->ribChanged();
    return {};
}
QString Device::restore6(const Map& o){
    const QString bad="Повреждены настройки IPv6.";
    if((!host()&&!router())||o.value("forward").typeId()!=QMetaType::Bool||
       o.value("ports").typeId()!=QMetaType::QVariantList||o.value("routes").typeId()!=QMetaType::QVariantList||
       (!router()&&flag(o,"forward")))return bad;
    auto ports=o["ports"].toList(),routes=o["routes"].toList();
    if(ports.size()>int(node->ports.size())||routes.size()>256)return bad;
    auto s=attach6();s->forwarding=flag(o,"forward");std::set<int> seen;
    for(auto raw:ports){
        auto item=raw.toMap();
        if(!item.contains("index")||!seen.insert(num(item,"index",-1)).second||num(item,"mode")<1)return bad;
        item["action"]="interface";auto err=configure6(item);if(!err.isEmpty())return err;
    }
    for(auto raw:routes){
        auto item=raw.toMap();if(!item.contains("index")||item.contains("remove"))return bad;
        item["action"]="route";auto err=configure6(item);if(!err.isEmpty())return err;
    }
    if(o.contains("filters")&&(o.value("filters").typeId()!=QMetaType::QVariantList||
       !loadAccess6(*this,o.value("filters").toList())))return bad;
    if(o.contains("pools")){
        if(o.value("pools").typeId()!=QMetaType::QVariantList||o.value("pools").toList().size()>256)return bad;
        for(auto raw:o.value("pools").toList()){
            auto item=raw.toMap();if(item.contains("remove"))return bad;
            auto size=s->remotePools.size();
            item["action"]="pool";auto err=configure6(item);if(!err.isEmpty())return err;
            if(s->remotePools.size()!=size+1)return bad;
        }
    }
    if(o.contains("ospf")){
        if(!router()||o.value("ospf").typeId()!=QMetaType::QVariantMap)return bad;
        auto settings=o.value("ospf").toMap();
        if(settings.value("lines").typeId()!=QMetaType::QVariantList||settings.contains("remove")||
           !settings.contains("process")||!settings.contains("routerId"))return bad;
        settings["scope"]="process";
        // An ABR may list its stub ports first. Validate redistribution
        // against the complete interface set, independent of file order.
        const bool deferExports=settings.contains("stubs")&&settings.contains("exports");
        const auto exports=deferExports?settings.take("exports"):QVariant{};
        auto err=applyOspf6(*this,settings,-1);
        if(!err.isEmpty())return err;
        std::set<int> enabled;
        auto entries=settings.value("lines").toList();
        if(entries.size()>int(ports.size()))return bad;
        for(auto raw:entries){
            auto item=raw.toMap();int idx=num(item,"index",-1);
            if(!seen.count(idx)||!enabled.insert(idx).second||item.contains("remove")||!item.contains("area"))return bad;
            item["scope"]="port";err=applyOspf6(*this,item,idx);
            if(!err.isEmpty())return err;
        }
        if(deferExports){
            settings["exports"]=exports;
            err=applyOspf6(*this,settings,-1);if(!err.isEmpty())return err;
        }
    }
    return {};
}
// Commands here and the graphical editor use the same validated configuration API.
#include "Ipv6Services.inc"
bool Device::terminal6(QString command){
    if(!host()&&!router())return false;
    QString text=command.simplified().toLower();
    if(text.startsWith("do "))text.remove(0,3);
    auto words=text.split(' ',Qt::SkipEmptyParts);
    auto first=words.value(0);
    if(host()&&terminalSockets6(*this,command,words))return true;
    bool route=first=="tracert"||first=="traceroute"||first=="traceroute6";
    auto apply=[&](Map args){
        auto err=configure6(args);
        if(!err.isEmpty())append("% "+err);
        return true;
    };
    #include "Access6Cli.inc"
    #include "Ospf6Cli.inc"
    if((route||first=="ping"||first=="ping6")&&(first.endsWith("6")||text.contains(':')||words.contains("-6")||words.value(1)=="ipv6"||
       (host()&&ipv6&&host()->targetFor().isZero()&&ipv6->sockets().ready()&&words.size()>1&&
        !Ipv4::parse(words.last().toStdString())&&dnsValid(words.last().toStdString())))){
        QString value;
        Map args{{"action",route?"trace":"ping"}};
        for(int k=1;k<words.size();++k){
            auto word=words[k];
            if(word=="-6"||word=="ipv6")continue;
            if(!route&&word=="--dstopt"){args["destinationOptions"]=true;continue;}
            if(!route&&word=="-q"){
                auto field=pingTraffic(words.value(++k).toStdString());
                if(!field){append("% ping -6 -Q 0..255 <адрес>");return true;}
                args["traffic"]=int(*field);continue;
            }
            if(!route&&(word=="-l"||word=="-i"||word=="size")){
                args[word=="-i"?"limit":"bytes"]=words.value(++k);continue;
            }
            if(word.startsWith('-')||!value.isEmpty()){append("% ping -6 [-l байт] [-i лимит] [-Q 0..255] [--dstopt] <адрес>[%порт]");return true;}
            value=word;
        }
        auto port=value.section('%',1);
        if(!port.isEmpty()&&resolvePort6(*this,{{"port",port}})<0){append("% Порт не найден.");return true;}
        args["target"]=value.section('%',0,0);args["port"]=port;
        if(host()&&port.isEmpty()&&!value.contains(':')&&!Ipv4::parse(value.toStdString())&&dnsValid(value.toStdString())){
            resolveHost6(*this,value,[this,args,value](IP ip)mutable{
                append(value+"  →  "+v6str(ip));
                args["target"]=v6str(ip);auto err=configure6(args);if(!err.isEmpty())append("% "+err);
            });
            return true;
        }
        return apply(args);
    }
    if(text=="ipconfig /renew6"||text=="ipconfig /release6")
        return apply({{"action",text.contains("renew")?"renew":"release"},{"index",0}});
    if(text=="show ipv6 traffic"||text=="show ipv6 mtu"||text=="netsh interface ipv6 show destinationcache"){
        auto view=ip6Info(true);QStringList lines;
        if(text=="show ipv6 traffic"){
            lines<<"Разделено    "+str(view,"fragmented")<<"Собрано    "+str(view,"reassembled")
                 <<"Срок сборки истёк    "+str(view,"timeouts")<<"Packet Too Big    "+str(view,"tooBig")
                 <<"С расширениями    "+str(view,"extensions")<<"Parameter Problem    "+str(view,"paramErrors")
                 <<"Подавлено лимитом ICMPv6    "+str(view,"limitedErrors");
        }
        for(auto raw:view["ports"].toList()){
            auto port=raw.toMap();if(!num(port,"mode"))continue;
            lines<<str(port,"port")+"   MTU "+str(port,"activeMtu");
            for(auto entry:port["paths"].toList()){
                auto path=entry.toMap();lines<<"  "+str(path,"target")+"   PMTU "+str(path,"mtu")+"   "+str(path,"remaining")+" с";
            }
        }
        append(lines.isEmpty()?"Нет записей IPv6.":lines.join('\n'));return true;
    }
    #include "Prefix6Show.inc"
    if(text=="show ipv6 dhcp relay"||text=="show ipv6 dhcp pool"){
        auto view=ip6Info(true);QStringList lines;
        if(text.endsWith("relay")){
            for(auto raw:view["ports"].toList()){
                auto item=raw.toMap();
                if(!str(item,"relay").isEmpty())lines<<str(item,"port")+"  →  "+str(item,"relay");
            }
            if(ipv6){
                lines<<"Переслано запросов  "+str(view,"relayRequests")+"    ответов  "+str(view,"relayReplies")+
                       "    ошибок  "+str(view,"relayErrors");
                if(!ipv6->relayReason.empty())lines<<"Последний отказ  "+qs(ipv6->relayReason);
            }
        }else for(auto raw:view["pools"].toList()){
            auto m=raw.toMap();
            lines<<str(m,"network")+"/64    "+QString::number(num(m,"first"),16)+"–"+QString::number(num(m,"last"),16)+
                   "    занято  "+str(m,"bound")+"    ответов  "+str(m,"answers")+
                   (str(m,"dns").isEmpty()?"":"    DNS  "+str(m,"dns"));
        }
        append(lines.isEmpty()?"Нет записей DHCPv6.":lines.join('\n'));return true;
    }
    if(text=="ipconfig /6"||text=="ip -6 addr"||text=="ip -6 a"||text=="show ipv6 interface"||text=="show ipv6 interface brief"||
       text=="show ipv6 route"||text=="show ipv6 route ospf"||text=="show ipv6 route bgp"||text=="ip -6 route"||text=="route print -6"||text=="show ipv6 dhcp binding"||
       text=="show ipv6 neighbors"||text=="netsh interface ipv6 show neighbors"||text=="ip -6 neigh"){
        auto view=ip6Info(true);QStringList lines;
        if(text.contains("route")){
            for(auto raw:view["table"].toList()){
                auto item=raw.toMap();
                auto origin=str(item,"origin");
                bool external=origin=="E1"||origin=="E2";
                bool learned=origin=="O"||origin=="I"||external;
                if(text.endsWith(" ospf")&&!learned)continue;
                if(text.endsWith(" bgp")&&origin!="B")continue;
                auto cost=(learned||origin=="B")?"  ["+str(item,"distance")+"/"+str(item,"metric")+"]":QString{};
                if(external)origin="O "+origin;
                lines<<(origin=="I"?"O IA":origin)+"  "+str(item,"network")+"/"+str(item,"prefix")+cost+"    "+str(item,"port")+
                    (str(item,"hop").isEmpty()?"":"  via "+str(item,"hop"));
            }
        }else for(auto raw:view["ports"].toList()){
            auto p=raw.toMap();auto name=str(p,"port");
            if(text.contains("neigh")){
                for(auto n:p["neighbors"].toList()){
                    auto e=n.toMap();lines<<name+"  "+str(e,"ip")+"  "+str(e,"mac")+"  "+str(e,"state");
                }
            }else if(text.contains("binding")){
                for(auto lease:p["leases"].toList()){
                    auto e=lease.toMap();lines<<name+"  "+str(e,"ip")+"  "+str(e,"duid")+"  "+str(e,"seconds")+" с";
                }
            }else{
                lines<<name+"  "+str(p,"status");
                for(auto addr:p["addresses"].toList()){
                    auto a=addr.toMap();lines<<"  "+str(a,"ip")+"/"+str(a,"prefix")+"  "+str(a,"origin")+"  "+str(a,"state");
                }
                if(num(p,"activeMtu"))lines<<"  MTU     "+str(p,"activeMtu");
                if(!str(p,"gatewayActive").isEmpty())lines<<"  Шлюз    "+str(p,"gatewayActive");
                if(!str(p,"dnsActive").isEmpty())lines<<"  DNS     "+str(p,"dnsActive");
            }
        }
        if(text.contains("binding")&&ipv6){
            for(auto& [i,p]:ipv6->ports)lines<<prefixLines(qs(node->ports[i]->name),p,ipv6->now());
            for(auto& [net,p]:ipv6->remotePools)lines<<prefixLines(v6str(net)+"/64",p,ipv6->now());
            for(auto& [net,p]:ipv6->remotePools)for(auto& [k,l]:p.pool)if(l.expires>ipv6->now()){
                QByteArray raw(reinterpret_cast<const char*>(k.data()),int(k.size()));
                lines<<v6str(net)+"/64  "+v6str(l.ip)+"  "+QString::fromLatin1(raw.chopped(4).toHex(':'))+
                    "  "+QString::number((l.expires-ipv6->now()+SEC-1)/SEC)+" с"+(l.offered?"  предложение":"");
            }
        }
        append(lines.isEmpty()?"Нет записей IPv6.":lines.join('\n'));return true;
    }
    if(text=="ipv6 ?"||text=="ipv6 help"){
        append("ping -6 [-l байт] [-i лимит] [-Q 0..255] [--dstopt] <адрес>[%порт]\ntraceroute ipv6 <адрес>\nshow ipv6 mtu\nshow ipv6 traffic\n"+
               QString(router()?"show ipv6 interface brief\nshow ipv6 neighbors\nshow ipv6 route [ospf|bgp]\nshow bgp ipv6 unicast [summary]\nshow ipv6 prefix-list\nshow ipv6 access-list\nipv6 access-list ?\nshow ipv6 dhcp binding|relay|pool|interface\nshow ipv6 general-prefix\nipv6 dhcp client pd <имя>\nipv6 dhcp client pd hint ::/<длина>\nipv6 address <имя> ::1:0:0:0:1/64\nipv6 dhcp relay destination <адрес сервера>\n"
                       "show ipv6 ospf [neighbor|interface|database]\nipv6 router ospf <процесс>\nipv6 ospf <процесс> area <область>\nipv6 ospf ?\n"
                       "ipv6 unicast-routing\nipv6 mtu <1280..1500>\nipv6 nd router-preference high|medium|low\nipv6 nd ra lifetime <секунды>\nipv6 address <адрес>/<длина>\nipv6 route <сеть>/<длина> <порт> <следующий узел>":
                       "show ipv6 dhcp pool\nshow ipv6 dhcp binding\nipconfig /6\nroute print -6\nnetsh interface ipv6 show neighbors\nipconfig /renew6\nipconfig /release6\n"
                       "nslookup -6 [-vc] [-type=AAAA] <имя> [сервер]\nping -6 <имя>\ncurl -6 -I https://portal.test\nnetstat -6"));return true;
    }
    if(!router()||!cli||!cli->config())return false;
    bool remove=first=="no";if(remove)words.removeFirst();
    if(words.value(0)!="ipv6")return false;
    auto op=words.value(1);
    if(op=="prefix-list")return false; // handled by the core CLI and configuration loader
    if(op=="unicast-routing")return apply({{"action","forward"},{"forward",!remove}});
    if(op=="route"){
        auto net=words.value(2);
        auto hop=words.value(4);
        int i=resolvePort6(*this,{{"port",words.value(3)}});
        if(hop.isEmpty()&&ipv6){
            hop=words.value(3);auto gw=IP::parse(hop.toStdString());
            if(gw&&!gw->local())for(auto& [j,p]:ipv6->ports)
                if(!p.cfg.ip.empty()&&p.cfg.ip.contains(*gw,p.cfg.prefix)){i=j;break;}
        }
        return apply({{"action","route"},{"network",net.section('/',0,0)},{"prefix",net.section('/',1)},{"hop",hop},
                      {"index",i},{"distance",words.value(5,"1")},{"remove",remove}});
    }
    if(cli->mode!=Cli::Mode::ConfigIf||cli->configIfIndex<0){append("% Выберите интерфейс.");return true;}
    int i=cli->configIfIndex;
    auto cfg=ip6Info(true)["ports"].toList().value(i).toMap();
    cfg["action"]="interface";cfg["index"]=i;
    #include "Prefix6Cli.inc"
    if(op=="enable")cfg["mode"]=int(remove?v6::Off:num(cfg,"mode")?num(cfg,"mode"):int(v6::Local));
    else if(op=="address"){
        cfg.remove("pdName");cfg.remove("pdFrom");
        if(remove)cfg["mode"]=int(router()->ifaces[i].loopback?v6::Off:v6::Local);
        else{
            cfg["mode"]=int(v6::Manual);auto ip=words.value(2);
            cfg["ip"]=ip.section('/',0,0);cfg["prefix"]=ip.section('/',1);
            if(ip.endsWith("/64")&&!num(cfg,"advertise"))cfg["advertise"]=int(v6::Slaac);
        }
    }else if(op=="dhcp"&&words.value(2)=="relay"&&words.value(3)=="destination"){
        if(num(cfg,"mode")!=v6::Manual){append("% Сначала задайте IPv6-адрес порта.");return true;}
        if(words.size()>5||(!remove&&words.size()!=5)){append("% ipv6 dhcp relay destination <адрес сервера>");return true;}
        if(remove&&words.size()==5){
            auto address=IP::parse(words.value(4).toStdString());
            if(!address||v6str(*address)!=str(cfg,"relay")){append("% Такого адреса у агента нет.");return true;}
        }
        cfg["relay"]=remove?QString():words.value(4);
    }else if(op=="mtu"){
        if(!num(cfg,"mode"))cfg["mode"]=int(v6::Local);
        cfg["mtu"]=remove?"1500":words.value(2);
    }else if(op=="nd"&&words.value(2)=="router-preference"){
        int index=QStringList{"low","medium","high"}.indexOf(words.value(3));
        if(!remove&&index<0){append("% Выберите low, medium или high.");return true;}
        cfg["preference"]=remove?0:index-1;
    }else if(op=="nd"&&words.value(2)=="ra"&&words.value(3)=="lifetime"){
        cfg["routerLife"]=remove?"1800":words.value(4);
    }else if(op=="nd"&&(words.value(2)=="reachable-time"||words.value(2)=="ns-interval")){
        cfg[words.value(2)=="reachable-time"?"reachableMs":"retransmitMs"]=remove?"0":words.value(3);
    }else if(op=="nd"&&words.value(2)=="managed-config-flag")cfg["advertise"]=int(remove?v6::Slaac:v6::Stateful);
    else if(op=="nd"&&words.value(2)=="other-config-flag")cfg["advertise"]=int(remove?v6::Slaac:v6::Stateless);
    else if(op=="nd"&&words.value(2)=="ra"&&words.value(3)=="suppress")cfg["advertise"]=int(remove?v6::Slaac:v6::None);
    else return false;
    return apply(cfg);
}
