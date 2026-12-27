#include "Bridge.h"

namespace {
using IP=v6::Address;
QString v6str(IP a){return a.empty()?QString(""):qs(a.str());}
QString v6orig(int k){return QStringList{"Link-local","Вручную","SLAAC","DHCPv6"}.value(k);}
QString v6state(int k){return QStringList{"Проверка DAD","Готов","Устарел","Конфликт"}.value(k);}
QString v6cache(int k){return QStringList{"INCOMPLETE","REACHABLE","STALE","DELAY","PROBE"}.value(k);}
QString decompose6(const Map& o,v6::Config& cfg,bool router){
    cfg.mode=num(o,"mode",-1);
    if(cfg.mode<v6::Off||cfg.mode>v6::Local||(router&&(cfg.mode==v6::Automatic||cfg.mode==v6::Managed)))
        return "Выберите режим IPv6 для этого порта.";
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
        if(cfg.advertise==v6::Stateful){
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
Map route6(const Device& d,const v6::Route& r,bool detail){
    Map m{{"index",r.port},{"prefix",r.bits},{"network",qs(r.network.str())},{"hop",v6str(r.gateway)},{"distance",r.distance}};
    if(detail){m["port"]=qs(d.node->ports.at(r.port)->name);m["origin"]=QString(QChar(r.origin));}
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
    }
    return ipv6.get();
}
Map Bridge::ipv6Info(int id)const{
    auto d=net_->get(id);return d?d->ip6Info(true):Map{};
}
Map Device::ip6Info(bool detail)const{
    if(!host()&&!router())return {};
    List config,routes,table;
    auto now=ipv6?ipv6->now():0;
    auto seconds=[&](Ns t)->qint64{return !t?-1:t<=now?0:qint64((t-now+SEC-1)/SEC);};
    for(int i=0;i<int(node->ports.size());++i){
        auto p=ipv6&&ipv6->enabled(i)?&ipv6->ports.at(i):nullptr;
        if(!detail&&!p)continue;
        v6::Config c=p?p->cfg:v6::Config{};
        Map m{{"index",i},{"mode",c.mode},{"prefix",c.prefix},{"ip",v6str(c.ip)},{"gateway",v6str(c.gateway)},{"dns",v6str(c.dns)},
              {"advertise",c.advertise},{"lifetime",int(c.lifetime)},{"first",c.first},{"last",c.last}};
        if(detail){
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
                    if(!a.ip.local()&&a.ready())m["address"]=v6str(a.ip);
                }
                for(auto& [a,n]:p->cache){
                    neighbors<<Map{{"ip",v6str(a)},{"mac",n.mac.isZero()?QString():qs(n.mac.str())},{"state",v6cache(n.state)},
                                  {"router",n.router},{"due",seconds(n.deadline)},{"pending",int(n.held.size())}};
                    if(neighbors.size()>=256)break;
                }
                for(auto& [k,l]:p->pool){
                    if(l.expires<=now)continue;
                    QByteArray raw(reinterpret_cast<const char*>(k.data()),int(k.size()));
                    leases<<Map{{"ip",v6str(l.ip)},{"duid",QString::fromLatin1(raw.chopped(4).toHex(':'))},{"seconds",seconds(l.expires)},{"offer",l.offered}};
                    if(leases.size()>=256)break;
                }
                m["dnsActive"]=v6str(!c.dns.empty()?c.dns:!dh.dns.empty()?dh.dns:p->rdn);
                m["gatewayActive"]=v6str(!c.gateway.empty()?c.gateway:!p->routers.empty()?p->routers.begin()->first:IP{});
                m["t1"]=seconds(dh.t1);m["t2"]=seconds(dh.t2);m["remaining"]=seconds(dh.expires);
                m["leased"]=dh.expires>now&&!dh.released;m["bound"]=int(p->pool.size());m["managed"]=p->managed;m["other"]=p->other;
            }
            m["addresses"]=addresses;m["neighbors"]=neighbors;m["leases"]=leases;
        }
        config<<m;
    }
    if(ipv6)for(auto& r:ipv6->statics)routes<<route6(*this,r,detail);
    Map result{{"forward",ipv6?ipv6->forwarding:bool(router())},{"ports",config},{"routes",routes}};
    if(detail&&ipv6){
        for(auto& r:ipv6->routes())table<<route6(*this,r,true);
        result["table"]=table;result["forwarded"]=qulonglong(ipv6->forwarded);result["dropped"]=qulonglong(ipv6->discards);
        auto& ping=ipv6->ping;
        result["ping"]=Map{{"target",v6str(ping.destination)},{"trace",ping.trace},{"waiting",ping.waiting},
                          {"ok",ping.success},{"lines",lines6(ping.lines)}};
    }
    return result;
}
QString Device::configure6(const Map& o){
    if(!host()&&!router())return "На устройстве нет сетевого уровня.";
    auto mode=str(o,"action");int idx=resolvePort6(*this,o);
    if(mode=="forward"){
        if(!router()||o.value("forward").typeId()!=QMetaType::Bool)return "Выберите маршрутизатор.";
        auto s=attach6();s->forwarding=flag(o,"forward");return {};
    }
    if(mode=="ping"||mode=="trace"){
        auto addr=IP::parse(str(o,"target").toStdString());
        if(!node->powered||!addr||!addr->usable())return "Включите узел и введите адрес IPv6 получателя.";
        if(!ipv6||ipv6->ports.empty())return "Сначала включите IPv6 на сетевом интерфейсе.";
        if(o.contains("index")&&num(o,"index",-1)>=0&&idx<0)return "Укажите сетевой интерфейс.";
        if(!ipv6->run(*addr,idx,mode=="trace",num(o,"limit",64)))
            return ipv6->ping.waiting?"Дождитесь предыдущего ответа.":"Укажите включённый интерфейс и лимит от 1 до 255.";
        return {};
    }
    if(idx<0)return "Выберите существующий порт.";
    if(mode=="interface"){
        v6::Config cfg;auto err=decompose6(o,cfg,bool(router()));if(!err.isEmpty())return err;
        if(ipv6&&!cfg.ip.empty())for(auto& [j,p]:ipv6->ports){
            if(j==idx||p.cfg.mode!=v6::Manual)continue;
            if(cfg.ip==p.cfg.ip)return "Этот адрес уже назначен другому порту.";
            if(router()&&cfg.ip.contains(p.cfg.ip,std::min(cfg.prefix,p.cfg.prefix)))
                return "Префикс пересекается с сетью другого порта.";
        }
        auto s=attach6();s->configure(idx,cfg);
        return {};
    }
    if(mode=="release"||mode=="renew"){
        if(!ipv6||!ipv6->renew(idx,mode=="release"))return "Проверьте связь и режим автонастройки.";
        return {};
    }
    if(mode=="flush"){
        if(!ipv6||!ipv6->enabled(idx))return "На этом порту IPv6 выключен.";
        ipv6->ports[idx].cache.clear();return {};
    }
    if(mode!="route")return "Неизвестная операция IPv6.";
    auto net=IP::parse(str(o,"network").toStdString()),hop=IP::parse(str(o,"hop").toStdString());
    int bits=num(o,"prefix",-1),distance=num(o,"distance",1);
    if(!net||net->multicast()||net->local()||bits<0||bits>128||distance<1||distance>254||
       !hop||!hop->usable()||net->network(bits)!=*net)return "Задайте адрес сети, префикс 0–128, следующий узел и дистанцию 1–254.";
    auto s=attach6();auto& routes=s->statics;
    auto match=[&](auto& r){return r.network==*net&&r.bits==bits&&r.port==idx&&r.gateway==*hop;};
    if(flag(o,"remove")){routes.erase(std::remove_if(routes.begin(),routes.end(),match),routes.end());return {};}
    if(s->enabled(idx)&&s->ports.at(idx).cfg.ip==*hop)return "Адрес следующего узла совпадает с адресом порта.";
    if(hop==IP::link(node->ports[idx]->mac))return "Укажите адрес соседнего устройства.";
    if(auto it=std::find_if(routes.begin(),routes.end(),match);it!=routes.end())it->distance=distance;
    else if(routes.size()<256)routes.push_back({*net,*hop,bits,idx,distance});
    else return "Можно задать до 256 маршрутов.";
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
    return {};
}
// Commands here and the graphical editor use the same validated configuration API.
bool Device::terminal6(QString command){
    if(!host()&&!router())return false;
    QString text=command.simplified().toLower();
    if(text.startsWith("do "))text.remove(0,3);
    auto words=text.split(' ',Qt::SkipEmptyParts);
    auto first=words.value(0);
    bool route=first=="tracert"||first=="traceroute"||first=="traceroute6";
    auto apply=[&](Map args){
        auto err=configure6(args);
        if(!err.isEmpty())append("% "+err);
        return true;
    };
    if((route||first=="ping"||first=="ping6")&&(first.endsWith("6")||text.contains(':')||words.value(1)=="-6"||words.value(1)=="ipv6")){
        auto value=words.value((words.value(1)=="-6"||words.value(1)=="ipv6")?2:1);
        auto port=value.section('%',1);
        if(!port.isEmpty()&&resolvePort6(*this,{{"port",port}})<0){append("% Порт не найден.");return true;}
        return apply({{"action",route?"trace":"ping"},{"target",value.section('%',0,0)},{"port",port}});
    }
    if(text=="ipconfig /renew6"||text=="ipconfig /release6")
        return apply({{"action",text.contains("renew")?"renew":"release"},{"index",0}});
    if(text=="ipconfig /6"||text=="ip -6 addr"||text=="ip -6 a"||text=="show ipv6 interface"||text=="show ipv6 interface brief"||
       text=="show ipv6 route"||text=="ip -6 route"||text=="route print -6"||text=="show ipv6 dhcp binding"||
       text=="show ipv6 neighbors"||text=="netsh interface ipv6 show neighbors"||text=="ip -6 neigh"){
        auto view=ip6Info(true);QStringList lines;
        if(text.contains("route")){
            for(auto raw:view["table"].toList()){
                auto item=raw.toMap();
                lines<<str(item,"origin")+"  "+str(item,"network")+"/"+str(item,"prefix")+"    "+str(item,"port")+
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
                if(!str(p,"gatewayActive").isEmpty())lines<<"  Шлюз    "+str(p,"gatewayActive");
                if(!str(p,"dnsActive").isEmpty())lines<<"  DNS     "+str(p,"dnsActive");
            }
        }
        append(lines.isEmpty()?"Нет записей IPv6.":lines.join('\n'));return true;
    }
    if(text=="ipv6 ?"||text=="ipv6 help"){
        append("ping -6 <адрес>[%порт]\ntraceroute ipv6 <адрес>\n"+
               QString(router()?"show ipv6 interface brief\nshow ipv6 neighbors\nshow ipv6 route\nshow ipv6 dhcp binding\n"
                       "ipv6 unicast-routing\nipv6 address <адрес>/<длина>\nipv6 route <сеть>/<длина> <порт> <следующий узел>":
                       "ipconfig /6\nroute print -6\nnetsh interface ipv6 show neighbors\nipconfig /renew6\nipconfig /release6"));return true;
    }
    if(!router()||!cli||!cli->config())return false;
    bool remove=first=="no";if(remove)words.removeFirst();
    if(words.value(0)!="ipv6")return false;
    auto op=words.value(1);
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
    if(op=="enable")cfg["mode"]=int(remove?v6::Off:num(cfg,"mode")?num(cfg,"mode"):int(v6::Local));
    else if(op=="address"){
        if(remove)cfg["mode"]=int(v6::Local);
        else{
            cfg["mode"]=int(v6::Manual);auto ip=words.value(2);
            cfg["ip"]=ip.section('/',0,0);cfg["prefix"]=ip.section('/',1);
            if(ip.endsWith("/64")&&!num(cfg,"advertise"))cfg["advertise"]=int(v6::Slaac);
        }
    }else if(op=="nd"&&words.value(2)=="managed-config-flag")cfg["advertise"]=int(remove?v6::Slaac:v6::Stateful);
    else if(op=="nd"&&words.value(2)=="other-config-flag")cfg["advertise"]=int(remove?v6::Slaac:v6::Stateless);
    else if(op=="nd"&&words.value(2)=="ra"&&words.value(3)=="suppress")cfg["advertise"]=int(remove?v6::Slaac:v6::None);
    else return false;
    return apply(cfg);
}