#include "Bridge.h"

#include <QFutureWatcher>
#include <QSet>
#include <QtConcurrent/QtConcurrentRun>
#include <cmath>
#include <queue>

// Steps are kept in the bridge, not accepted from QML or from a project file.
// Both a trial and a commit use the same operations. A plan adds settings only.
bool Network::applyStep(const Map& item){
    const QString op=str(item,"type");
    int id=num(item,"id");
    if(op=="switch"){
        return add("switch",item.value("x").toDouble(),item.value("y").toDouble(),id)==id;
    }
    if(op=="link"){
        return link(num(item,"a"),str(item,"pa"),num(item,"b"),str(item,"pb"),
                    "auto",id)==id;
    }
    auto d=get(id);if(!d||!d->node->powered)return false;
    auto h=d->host();auto r=d->router();
    if(op=="address"&&h){
        if(h->dhcpClientOn||(h->ip.v&&(flag(item,"dhcp")||h->ip!=address(str(item,"ip"))||h->prefixLen!=num(item,"prefix")))||
           (h->gateway.v&&h->gateway!=address(str(item,"gateway")))||
           (h->dnsServerAddr.v&&h->dnsServerAddr!=address(str(item,"dns"))))return false;
        return d->configureHost(item).isEmpty();
    }
    if(op=="port"&&r){
        auto p=r->port(str(item,"port").toStdString());if(!p||!p->link)return false;
        int idx=r->ifIndexOf(*p);
        if(!r->wirePort(idx)||r->wan.count(idx)||r->ifaces[idx].ip.v)return false;
        r->setIp(idx,address(str(item,"ip")),num(item,"prefix"));p->up=true;
        peerChanged(id,p->link);linksChanged(id);return true;
    }
    if(op=="route"&&r){
        auto dest=address(str(item,"network")),hop=address(str(item,"hop"));
        if(!dest.v||!hop.v||r->direct(hop)<0)return false;
        r->addStaticRoute(dest,num(item,"prefix"),hop);return true;
    }
    if(op=="radio"&&d->type=="ap"){
        auto profile=d->radio.data(false);profile["channel"]=num(item,"channel");
        if(!d->radio.set(profile,true).isEmpty())return false;
        syncWireless();return true;
    }
    return false;
}

#include "Domains.h"
namespace planning {
// One allocator is shared by the independent broadcast domains in a proposal.
// Existing networks, DHCP pools and configured gateways are reservations.
struct Space {
    std::set<uint32_t> used,pinned;
    std::set<Prefix> taken;
    std::vector<std::pair<uint32_t,uint32_t>> ranges;
    explicit Space(Network& n){
        auto record=[&](Ipv4 ip,int bits){
            if(!ip.v)return;
            used.insert(ip.v);taken.insert(network(ip,bits));
        };
        auto pool=[&](const DhcpServer& server){
            if(!server.poolStart.v)return;
            ranges.emplace_back(server.poolStart.v,server.poolEnd.v);
            taken.insert(network(server.poolStart,server.prefixLen));
        };
        for(auto& [_,d]:n.devices){
            if(auto h=d.host()){
                for(int i=0;i<h->adapterCount();++i){
                    auto& a=h->adapter(i);
                    record(a.ip,a.prefixLen);
                    if(a.gateway.v)pinned.insert(a.gateway.v);
                    if(a.dhcpClientOn&&a.dhcpClient.usable())
                        for(auto& row:a.dhcpClient.routes)if(row.gateway.v)pinned.insert(row.gateway.v);
                    if(a.dnsServerAddr.v)pinned.insert(a.dnsServerAddr.v);
                }
                if(h->dhcpServerOn)pool(h->dhcpServer);
            }else if(auto r=d.router()){
                for(auto& in:r->ifaces)record(in.ip,in.prefixLen);
                for(auto& [index,lease]:r->wan)if(lease.client.usable())
                    for(auto& row:lease.routes)if(row.nextHop.v)pinned.insert(row.nextHop.v);
                for(auto& [_,ip]:r->nat.staticNat)used.insert(ip.v);
                for(auto& f:r->nat.forwards)used.insert(f.insideGlobal.v);
                for(auto& [_,p]:r->nat.pools)ranges.emplace_back(p.first.v,p.last.v);
                for(const auto& [key,g]:r->standby)record(g.vip,r->ifaces[key.first].prefixLen);
                for(auto& [_,v]:r->pools)pool(v);
                for(auto& v:r->staticRoutes)if(v.prefixLen())taken.insert(network(v.net,v.prefixLen()));
            }
        }
        std::sort(ranges.begin(),ranges.end());
    }
    Prefix newLan(bool transit){
        for(unsigned i=0;i<5000;++i){
            uint32_t base=transit?0x0aff0000u+4*i:
                i<254?0xc0a80000u+(((i+9)%254)+1)*256:0x0a100000u+(i-254)*256;
            Prefix pair={base,transit?30:24};
            bool free=true;
            for(auto other:taken)if(overlaps(pair,other)){free=false;break;}
            if(free){taken.insert(pair);return pair;}
        }
        return {};
    }
    Ipv4 allocate(Prefix p,bool router){
        if(p.second<1||p.second>30)return {};
        uint32_t last=p.first|~maskBits(p.second);
        uint32_t begin=p.first+(!router&&p.second<=28?10:1);
        auto find=[&](uint32_t a,uint32_t b){
            for(uint32_t n=a;n<b;){
                if(!n||used.count(n)||pinned.count(n)){++n;continue;}
                bool ranged=false;
                for(auto [lo,hi]:ranges){
                    if(lo>n)break;
                    if(n<=hi){if(hi>=b-1)return Ipv4();n=hi+1;ranged=true;break;}
                }
                if(!ranged){used.insert(n);return Ipv4(n);}
            }
            return Ipv4();
        };
        auto address=find(begin,last);
        return address.v?address:find(p.first+1,begin);
    }
};

struct Goal {
    QString name;
    int switchId=0,vlan=0;
    Ints hosts;
    bool build=false;
};

class Planner {
    const Map& doc;
    Set selected;
    std::shared_ptr<std::atomic_bool> cancelled;
    QStringList warnings;
    List options;
    bool large=false;

    bool halt()const{return cancelled&&cancelled->load();}
    void explain(const QString& why){
        if(warnings.size()<6&&!warnings.contains(why))warnings<<why;
    }
    bool run(Network& n,Ns time){
        const auto deadline=n.engine.now()+time;
        while(!halt()&&n.engine.steps()<650000)if(n.engine.runUntil(deadline,2000))return true;
        if(!halt())explain("Слишком много событий. Проверьте петли и широковещательный трафик.");
        return false;
    }
    bool prepare(Network& n){
        if(!n.restore(doc)){explain(n.error);return false;}
        if(!run(n,42*SEC))return false;
        return true;
    }
    bool allow(int id)const{return selected.empty()||selected.count(id);}
    static std::map<int,std::vector<Port*>> freeAccess(Device& d){
        std::map<int,std::vector<Port*>> slotsByVlan;
        auto sw=d.sw();if(!sw||!sw->powered)return {};
        for(auto& port:sw->ports){
            auto p=port.get();auto& c=sw->portCfg[p];
            if(p->up&&!p->link&&!p->radio&&c.mode==SwitchL2::PortMode::Access&&sw->vlans.count(c.accessVlan)&&
               !c.guard&&!c.voice&&!c.secure&&!c.group&&!c.stormPps&&c.dynamic.empty())
                slotsByVlan[c.accessVlan].push_back(p);
        }
        return slotsByVlan;
    }
    std::vector<Goal> wireGoals(Network& n){
        Ints hosts,preferred,available;
        std::set<Prefix> nets;
        for(auto& [id,d]:n.devices){
            auto h=d.host();
            if(h&&h->adapterCount()==1&&allow(id)&&h->powered&&!h->nic().link&&!h->nic().radio&&h->nic().up){
                hosts.push_back(id);
                if(h->ip.v)nets.insert(network(h->ip,h->prefixLen));
            }
            if(d.type=="switch"&&d.node->powered){
                available.push_back(id);
                if(selected.count(id))preferred.push_back(id);
            }
        }
        if(hosts.empty())return {};
        if(hosts.size()>10){
            explain("На один коммутатор здесь помещается до 10 узлов. Выделите группу, которая должна быть в одном сегменте.");return {};
        }
        if(nets.size()>1){
            explain("У свободных устройств разные подсети. Выделите только те, которые нужно соединить в один сегмент.");return {};
        }
        if(preferred.size()>1){
            explain("В выделении несколько коммутаторов. Оставьте один, к которому нужно подключить узлы.");return {};
        }
        if(!preferred.empty())available=preferred;
        // An explicit selection of standalone end hosts is a request for a
        // separate segment. Do not silently attach it to a production VLAN.
        if(preferred.empty()&&selected.size()==hosts.size()&&hosts.size()>=2)available.clear();
        if(available.empty()){
            if(hosts.size()<2){
                explain("Для подключения поставьте второй узел или выберите коммутатор со свободным портом Access.");return {};
            }
            if(selected.empty()&&n.devices.size()>hosts.size()){
                explain("Для отдельной локальной сети выделите свободные ПК. Уже проложенные линии останутся на месте.");return {};
            }
            if(hosts.size()==2)return {{"Соединить напрямую",0,0,hosts,false}};
            return {{"Добавить коммутатор",0,1,hosts,true}};
        }
        if(available.size()>4){
            explain("На схеме несколько коммутаторов. Выделите нужный вместе с неподключёнными узлами.");return {};
        }
        std::vector<Goal> goals;
        for(int id:available){
            auto d=n.get(id);auto ports=freeAccess(*d);
            for(auto& [v,list]:ports){
                if(list.size()<hosts.size())continue;
                goals.push_back({"Через "+d->name()+" · VLAN "+QString::number(v),id,v,hosts,false});
            }
        }
        if(goals.size()>6){
            explain("Слишком много вариантов. Выберите один коммутатор и группу узлов.");return {};
        }
        if(goals.empty())explain("Не хватает свободных портов Access одной VLAN. Транки и защищённые порты оставлены без изменений.");
        return goals;
    }
    static std::optional<rf::Point> location(Network& n,const Ints& hosts){
        double x=0,y=0;
        for(auto id:hosts){auto& d=*n.get(id)->node;x+=d.x;y+=d.y;}
        x=std::round(x/hosts.size()/20)*20;y=std::round(y/hosts.size()/20)*20;
        double best=1.e12;
        std::optional<rf::Point> pos;
        for(int i=-12;i<=12;++i)for(int j=-12;j<=12;++j){
            double px=x+20*i,py=y+20*j;
            if(std::abs(px)>49900||std::abs(py)>49900)continue;
            bool clear=true;
            for(auto& [_,d]:n.devices)if(std::abs(d.node->x-px)<140&&std::abs(d.node->y-py)<130){clear=false;break;}
            if(!clear)continue;
            for(const auto& entry:n.notes){
                auto m=entry.toMap();double u=m["x"].toDouble(),v=m["y"].toDouble();
                if(px>=u-70&&px<=u+(num(m,"w")?num(m,"w"):190)+70&&py>=v-96&&py<=v+(num(m,"w")?40:95)){clear=false;break;}
            }
            if(!clear)continue;
            double cost=.1*std::hypot(px-x,py-y);
            for(auto a:hosts){
                auto& node=*n.get(a)->node;
                rf::Point diff{node.x-px,node.y-py};
                cost+=diff.length();if(diff.length()>1000)clear=false;
                // Penalize overlapping cable stubs for collinear rows of PCs.
                for(auto b:hosts)if(b<a){
                    auto& peer=*n.get(b)->node;
                    rf::Point other{peer.x-px,peer.y-py};
                    double cosine=(other.x*diff.x+other.y*diff.y)/std::max(1.,other.length()*diff.length());
                    cost+=std::max(0.,cosine-.9)*1900;
                }
            }
            if(clear&&cost<best){best=cost;pos=rf::Point{px,py};}
        }
        return pos;
    }
    bool connect(Network& n,Goal& goal,List& steps){
        if(goal.hosts.empty())return true;
        if(goal.build){
            auto at=location(n,goal.hosts);
            if(!at){explain("Рядом с группой нет места для коммутатора без перекрытий. Освободите место или поставьте его вручную.");return false;}
            goal.switchId=n.next;
            Map step{{"type","switch"},{"id",n.next},{"x",at->x},{"y",at->y},
                     {"text","Установить SW"+QString::number(n.next)},{"detail","Узлы получат отдельные порты, без кольца между ними."}};
            if(!n.applyStep(step))return false;
            steps<<step;
        }
        auto cable=[&](int a,Port* p,int b,Port* q){
            auto& first=*n.get(a);auto& second=*n.get(b);
            double distance=std::max(1.,std::ceil(std::hypot(first.node->x-second.node->x,first.node->y-second.node->y)/10.));
            if(distance>100){
                explain("От "+first.name()+" до "+second.name()+" больше 100 м по масштабу схемы. Сократите расстояние или добавьте промежуточный коммутатор.");return false;
            }
            Map step{{"type","link"},{"a",a},{"b",b},{"id",n.next},{"pa",qs(p->name)},{"pb",qs(q->name)},{"length",distance},
                {"text",first.name()+" → "+second.name()+" · "+qs(q->name)},
                {"detail",QString(goal.switchId?"Прямой кабель":"Кроссовый кабель")+" · "+QString::number(distance)+" м"+
                    (goal.switchId?" · Access VLAN "+QString::number(goal.vlan):"")}};
            if(!n.applyStep(step))return false;
            steps<<step;return true;
        };
        if(!goal.switchId){
            int a=goal.hosts[0],b=goal.hosts[1];
            if(!cable(a,&n.get(a)->host()->nic(),b,&n.get(b)->host()->nic()))return false;
        }else{
            auto access=freeAccess(*n.get(goal.switchId))[goal.vlan];size_t next=0;
            if(access.size()<goal.hosts.size())return false;
            for(int id:goal.hosts)if(!cable(id,&n.get(id)->host()->nic(),goal.switchId,access[next++]))return false;
        }
        return run(n,40*SEC);
    }

    bool addressGroup(Network& n,const Segment& group,const Goal& goal,Space& space,List& steps,Set& changed){
        if(!group.touched(selected))return true;
        bool linked=!goal.hosts.empty();
        auto newHost=[&](int id){return std::find(goal.hosts.begin(),goal.hosts.end(),id)!=goal.hosts.end();};
        if(linked&&std::none_of(group.hosts.begin(),group.hosts.end(),newHost))return true;
        std::set<Prefix> nets;
        std::set<Ipv4> routers,dns,statedGateways,owners,virtuals;
        int participants=0,activeGateways=0;bool inconsistent=false;
        bool duplicate=false,relay=false;
        int dhcp=0;
        std::vector<End> blank;
        auto observe=[&](Ipv4 ip,int bits){
            if(!ip.v)return;
            nets.insert(network(ip,bits));
            if(!owners.insert(ip).second)duplicate=true;
        };
        bool transit=group.hosts.empty()&&group.extraAdapters.empty()&&group.gateways.size()==2;
        for(int id:group.hosts){
            auto h=n.get(id)->host();
            observe(h->ip,h->prefixLen);
            if(h->gateway.v)statedGateways.insert(h->gateway);
            if(h->dnsServerOn&&h->ip.v)dns.insert(h->ip);
            if(h->dhcpServerOn&&!h->dhcpPort)++dhcp;
        }
        for(auto [id,index]:group.extraAdapters){
            auto h=n.get(id)->host();
            auto& a=h->adapter(index);
            observe(a.ip,a.prefixLen);
            if(a.gateway.v)statedGateways.insert(a.gateway);
            if(h->dnsServerOn&&a.ip.v)dns.insert(a.ip);
            if(h->dhcpServerOn&&h->dhcpPort==index)++dhcp;
        }
        for(auto [id,index]:group.gateways){
            auto r=n.get(id)->router();auto& in=r->ifaces[index];
            if(r->wan.count(index)){
                if(in.ip.v)observe(in.ip,in.prefixLen);
                continue; // a provider-facing client is not a suggested gateway
            }
            if(in.ip.v){
                observe(in.ip,in.prefixLen);
                routers.insert(in.ip);relay|=in.helper.v!=0;
                for(const auto& [key,g]:r->standby)if(key.first==index){
                    ++participants;virtuals.insert(g.vip);activeGateways+=g.state==hsrp::Active;
                    inconsistent|=g.disagreement.v||g.mismatch.v||!r->standbyUsable(index,g)||g.state==hsrp::Initial;
                }
                for(auto& [_,pool]:r->pools)if(pool.poolStart.v&&belongs(network(pool.poolStart,pool.prefixLen),in.ip))++dhcp;
            }else if(freshPort(r,index))blank.emplace_back(id,index);
        }
        if(participants){
            if(virtuals.size()!=1||inconsistent||participants!=int(routers.size())||activeGateways!=1||owners.count(*virtuals.begin())){
                explain("Сначала проверьте выборы HSRP и адрес виртуального шлюза. Автоматически выбрать его пока нельзя.");
                return !linked;
            }
            routers=virtuals;
        }
        if(duplicate||nets.size()>1){
            explain(duplicate?"Найдены повторяющиеся адреса. Сначала устраните конфликт через диагностику.":
                "В одном сегменте уже есть разные сети или маски. Автоматический выбор подсети здесь ненадёжен.");
            return !linked;
        }
        if(dhcp>1||(relay&&dhcp)){
            explain("Сегмент обслуживают несколько источников DHCP. Уточните, какой пул должен выдавать адреса.");return !linked;
        }
        if(nets.empty()){
            // A task can specify the subnet without prescribing host addresses.
            auto rules=n.lesson.value("rules").toList();
            for(auto raw:rules){
                auto m=raw.toMap();
                if(str(m,"type")!="inSubnet"||std::find(group.hosts.begin(),group.hosts.end(),num(m,"id"))==group.hosts.end())continue;
                auto v=str(m,"value");nets.insert(network(address(v.section('/',0,0)),v.section('/',1).toInt()));
            }
            if(nets.size()>1)return !linked;
        }
        if(group.hosts.size()+group.gateways.size()+group.extraAdapters.size()<2)return true;
        if(!blank.empty()&&!transit&&(blank.size()>1||!routers.empty()||statedGateways.size()>1)){
            explain("В одном сегменте несколько возможных шлюзов. Укажите адрес шлюза вручную.");return !linked;
        }
        if(!blank.empty()&&(dhcp||relay)){
            explain("Источник DHCP уже существует. Проверьте незаполненные порты маршрутизатора вручную.");return !linked;
        }
        if(routers.size()>1&&!transit)explain("Несколько маршрутизаторов в одной подсети. Их адреса не будут автоматически назначены шлюзами.");
        bool emptyNet=nets.empty();
        auto subnet=emptyNet?space.newLan(transit):*nets.begin();
        if(!subnet.first||subnet.second>30){
            explain("В этом сегменте нет подходящей подсети для автоматической выдачи IPv4.");return !linked;
        }
        for(auto [id,index]:blank){
            if(linked||(!selected.empty()&&!selected.count(id)))continue;
            auto& d=*n.get(id);
            if(!transit&&group.hosts.empty())continue;
            for(auto& existing:d.router()->ifaces)if(existing.ip.v&&overlaps(subnet,network(existing.ip,existing.prefixLen))){
                explain("Сеть "+label(subnet)+" уже используется на другом порту "+d.name()+".");return false;
            }
            Ipv4 ip;
            if(!statedGateways.empty()&&!transit){
                ip=*statedGateways.begin();
                if(!belongs(subnet,ip)||ip.v==subnet.first||isDirectedBroadcast(ip,Ipv4(subnet.first),subnet.second)||space.used.count(ip.v)){
                    explain("Шлюз у ПК не согласуется со свободными адресами в "+label(subnet)+".");return false;
                }
                space.used.insert(ip.v);
            }else ip=space.allocate(subnet,true);
            if(!ip.v){explain("Подсеть "+label(subnet)+" заполнена.");return false;}
            auto port=qs(d.node->ports[index]->name);
            Map step{{"type","port"},{"id",id},{"ip",ipText(ip)},{"port",port},{"prefix",subnet.second},
                {"text",d.name()+" · "+port+"  →  "+ipText(ip)+"/"+QString::number(subnet.second)},
                {"detail",QString(d.node->ports[index]->up?"":"Включить порт. ")+(transit?"Линия между маршрутизаторами.":
                    !statedGateways.empty()?"Этот шлюз уже указан на ПК.":"Свободный адрес в сети сегмента.")}};
            if(!n.applyStep(step))return false;
            routers.insert(ip);steps<<step;changed.insert(id);
        }
        if(!transit&&routers.size()==1&&!statedGateways.empty()&&
           (statedGateways.size()!=1||!statedGateways.count(*routers.begin()))){
            explain("Шлюз на ПК отличается от найденного порта маршрутизатора. Сверьте адреса.");return false;
        }
        for(int id:group.hosts){
            if(linked?!newHost(id):(!allow(id)&&!selected.empty()&&
                std::none_of(group.switches.begin(),group.switches.end(),[&](int sw){return allow(sw);})&&
                std::none_of(group.gateways.begin(),group.gateways.end(),[&](End g){return allow(g.first);})))continue;
            auto& d=*n.get(id);auto h=d.host();
            if(h->adapterCount()>1)continue;
            if(h->dhcpClientOn)continue;
            Map step{{"type","address"},{"id",id}};
            if(!h->ip.v&&(dhcp||relay)){
                if(d.type=="server")continue;
                step["dhcp"]=true;step["text"]=d.name()+" → DHCP";
                step["detail"]=relay?"На шлюзе настроен ретранслятор.":"В сегменте один источник аренды.";
            }else{
                Ipv4 ip=h->ip,gw=h->gateway,server=h->dnsServerAddr;
                QStringList reason;
                if(!ip.v){
                    ip=space.allocate(subnet,false);
                    if(!ip.v){explain("Сеть "+label(subnet)+" заполнена. Освободите адрес или проверьте размер пула.");return false;}
                    reason<<(emptyNet?"Новая частная сеть "+label(subnet):"Свободный адрес в "+label(subnet));
                }
                if(!gw.v&&routers.size()==1&&belongs(subnet,*routers.begin())){
                    gw=*routers.begin();reason<<"Шлюз "+ipText(gw);
                }
                if(!server.v&&dns.size()==1&&*dns.begin()!=ip&&belongs(subnet,*dns.begin())){
                    server=*dns.begin();reason<<"DNS "+ipText(server);
                }
                if(reason.empty())continue;
                step["dhcp"]=false;step["ip"]=ipText(ip);step["prefix"]=subnet.second;
                step["gateway"]=ipText(gw);step["dns"]=ipText(server);
                step["text"]=d.name()+(h->ip.v?" · дополнить IPv4":" → "+ipText(ip)+"/"+QString::number(subnet.second));
                step["detail"]=reason.join(" · ");
            }
            if(!n.applyStep(step)){explain("Проверьте конфигурацию "+d.name()+".");return false;}
            steps<<step;changed.insert(id);
        }
        return true;
    }

    // Only generate routes when the unique shortest next hop is known and the
    // path contains no policy, dynamic routing or pre-existing alternate route.
    bool routes(Network& n,List& steps,Set& changed){
        struct Edge{int peer;Ipv4 ip;};
        std::map<int,std::vector<Edge>> graph;
        std::map<int,std::vector<Prefix>> advertised;
        std::map<Prefix,Set> owner;
        Domains domains(n,false);
        for(auto& [_,g]:domains.segments){
            if(g.gateways.size()==2&&g.hosts.empty()&&g.extraAdapters.empty()){
                for(int i=0;i<2;++i){
                    auto [a,x]=g.gateways[i];auto [b,y]=g.gateways[1-i];
                    auto left=n.get(a)->router(),right=n.get(b)->router();
                    if(guarded(left)||guarded(right)||a==b)continue;
                    auto hop=right->ifaces[y].ip;
                    if(left->direct(hop)!=x||right->direct(left->ifaces[x].ip)!=y)continue;
                    graph[a].push_back({b,hop});
                }
            }else if(!g.hosts.empty()&&g.gateways.size()==1){
                auto [a,x]=g.gateways.front();auto r=n.get(a)->router();
                if(guarded(r)||!r->online(x))continue;
                auto& port=r->ifaces[x];auto prefix=network(port.ip,port.prefixLen);
                bool hasPeer=false;
                for(int id:g.hosts){
                    auto h=n.get(id)->host();
                    if(h->ip.v&&h->gateway==port.ip&&belongs(prefix,h->ip))hasPeer=true;
                }
                if(!hasPeer)continue;
                advertised[a].push_back(prefix);owner[prefix].insert(a);
            }
        }
        if(graph.size()>32){explain("В проекте много маршрутизаторов. На большой сети лучше выбрать протокол маршрутизации.");return true;}
        for(auto& [id,edges]:graph){
            if(!allow(id))continue;
            std::map<int,int> depth{{id,0}};
            std::map<int,std::set<Ipv4>> hops;
            std::queue<int> queue;queue.push(id);
            while(!queue.empty()){
                auto u=queue.front();queue.pop();
                for(auto e:graph[u]){
                    int v=e.peer;
                    if(!depth.count(v)){depth[v]=depth[u]+1;queue.push(v);}
                    if(depth[v]!=depth[u]+1)continue;
                    if(u==id)hops[v].insert(e.ip);
                    else hops[v].insert(hops[u].begin(),hops[u].end());
                }
            }
            auto r=n.get(id)->router();
            for(auto& [dest,choices]:hops)for(auto prefix:advertised[dest]){
                if(choices.size()!=1||owner[prefix].size()!=1){
                    explain("Найдено несколько равноправных путей. Для "+label(prefix)+" выберите протокол или следующий узел вручную.");continue;
                }
                auto ip=Ipv4(prefix.first);
                bool conflict=false;
                for(auto& existing:r->staticRoutes)if(overlaps(prefix,network(existing.net,existing.prefixLen())))conflict=true;
                for(auto& existing:r->ifaces)if(existing.ip.v&&overlaps(prefix,network(existing.ip,existing.prefixLen)))conflict=true;
                Route present;
                if(conflict||r->lookup(ip,present))continue;
                auto hop=*choices.begin();
                Map step{{"type","route"},{"id",id},{"network",ipText(ip)},{"prefix",prefix.second},{"hop",ipText(hop)},
                         {"text",n.get(id)->name()+" → "+label(prefix)},{"detail","Статический маршрут через "+ipText(hop)+". Кратчайший путь однозначен."}};
                if(steps.size()>=128||!n.applyStep(step))return false;
                steps<<step;changed.insert(id);
            }
        }
        return true;
    }

    bool verify(Network& n,const List& steps,const Set& changed,QStringList& evidence){
        bool waitDhcp=std::any_of(steps.begin(),steps.end(),[](auto& raw){return flag(raw.toMap(),"dhcp");});
        if(!run(n,(waitDhcp?85:42)*SEC))return false;
        int leases=0,live=0,routeCount=0;Set added;
        for(auto raw:steps){
            auto step=raw.toMap();auto type=str(step,"type");int id=num(step,"id");
            if(type=="link"){
                auto p=n.cables.at(id).link->end[0];
                if(!p->owner->carrier(*p)){explain("Кабель не поднялся. Проверьте питание и режимы портов.");return false;}
                ++live;
            }
            if(type=="route")++routeCount;
            if(type=="address"&&flag(step,"dhcp")){
                auto h=n.get(id)->host();
                if(!h->ip.v||!h->dhcpClient.usable()){
                    explain(n.get(id)->name()+" не получил аренду в пробной сети. Проверьте пул, VLAN и DHCP Relay.");return false;
                }
                ++leases;
            }
            if(type=="address"||type=="port")added.insert(id);
        }
        if(live)evidence<<"Активных новых линий   "+QString::number(live);
        if(leases)evidence<<"Получено аренд DHCP   "+QString::number(leases);
        std::map<Ipv4,int> addressOwner;
        auto collision=[&](int id,Ipv4 ip){
            if(!ip.v)return false;
            auto [it,ok]=addressOwner.emplace(ip,id);
            return !ok&&(added.count(id)||added.count(it->second));
        };
        bool duplicated=false;
        for(auto& [id,d]:n.devices){
            if(auto h=d.host()){for(int i=0;i<h->adapterCount();++i)duplicated|=collision(id,h->adapter(i).ip);}
            else if(auto r=d.router())for(auto& in:r->ifaces)duplicated|=collision(id,in.ip);
        }
        if(duplicated){explain("Пробная сеть обнаружила конфликт IPv4. Изменения не предлагаются.");return false;}
        if(!added.empty())evidence<<"Новых конфликтов IPv4 нет";
        std::set<std::pair<int,Ipv4>> checks;
        std::map<int,int> local;
        for(auto& [id,d]:n.devices)if(auto h=d.host();h&&h->powered&&h->ip.v&&h->carrier(h->nic())){
            if(changed.count(id)&&h->gateway.v)checks.insert({id,h->gateway});
            if(changed.count(id)&&h->dnsServerAddr.v&&h->dnsServerAddr!=h->ip&&
                belongs(network(h->ip,h->prefixLen),h->dnsServerAddr))checks.insert({id,h->dnsServerAddr});
        }
        Domains domains(n,false);
        for(auto& [_,seg]:domains.segments){
            int peer=0;
            for(int id:seg.hosts){
                auto h=n.get(id)->host();
                if(!h->ip.v)continue;
                if(peer&&(changed.count(id)||changed.count(peer)))checks.insert({id,n.get(peer)->host()->ip});
                else if(!peer)peer=id;
                for(auto [r,i]:seg.gateways){
                    if(h->gateway==n.get(r)->router()->ifaces[i].ip){
                        local.emplace(r,id);
                        if(changed.count(r))checks.insert({id,h->gateway});
                    }
                }
            }
        }
        for(auto& [r,a]:local)for(auto& [s,b]:local){
            if(r==s||(!changed.count(r)&&!changed.count(s)))continue;
            auto target=n.get(b)->host()->ip;
            Route route;
            if(n.get(r)->router()->lookup(target,route)&&!route.connected&&route.origin=='S')checks.insert({a,target});
        }
        if(checks.size()>192){
            explain("Слишком много узлов для одной проверки. Выделите часть сети.");return false;
        }
        struct Ping {int from;Ipv4 target;uint16_t job;};
        std::vector<Ping> requests;
        for(auto [id,target]:checks){
            auto h=n.get(id)->host();
            if(h->ip==target)return false;
            requests.push_back({id,target,h->nextIdent});h->ping(target,1);
        }
        if(!run(n,4*SEC))return false;
        for(auto& tx:requests){
            auto h=n.get(tx.from)->host();
            if(!h->pings.count(tx.job)||!h->pings.at(tx.job).received){
                explain(n.get(tx.from)->name()+" не получил ответ от "+ipText(tx.target)+" в пробной сети. Проверьте ACL и обратный маршрут.");return false;
            }
        }
        if(!requests.empty())evidence<<"Все пробы ping успешны   "+QString::number(requests.size())+" из "+QString::number(requests.size());
        else if(routeCount){
            explain("Для проверки пути нужен хотя бы один узел с адресом за маршрутизатором.");return false;
        }else evidence<<"Для ping нужны два настроенных узла";
        return true;
    }
    void wired(Goal goal,bool addRoutes,bool addresses=true){
        Network n;if(!prepare(n))return;
        List steps;Set changed;
        if(!connect(n,goal,steps))return;
        changed.insert(goal.hosts.begin(),goal.hosts.end());
        auto wiring=steps.size();
        if(addresses){
            Space space(n);Domains graph(n,true);
            for(auto& [_,group]:graph.segments){
                if(!addressGroup(n,group,goal,space,steps,changed)||halt())return;
                if(steps.size()>128){
                    explain("Слишком много изменений за один раз. Выделите часть устройств для точного плана.");return;
                }
            }
            if(!run(n,9*SEC))return;
            if(addRoutes&&!routes(n,steps,changed))return;
        }
        if(steps.empty())return;
        QStringList evidence;
        if(!verify(n,steps,changed,evidence))return;
        QString name=goal.name;
        if(name.isEmpty()){
            bool route=false,dhcp=false;
            for(auto raw:steps){
                auto m=raw.toMap();
                route|=str(m,"type")=="route";dhcp|=flag(m,"dhcp");
            }
            name=route?"Связать подсети":dhcp?"Подключить к DHCP":"Дополнить IPv4";
        }
        if(wiring&&!addresses)name+=" · только кабели";
        auto why=wiring?"Соединения идут к свободным портам. Длина кабелей рассчитана по масштабу схемы.":
            "Учитываются активные порты, границы VLAN, существующие адреса, шлюзы и пулы DHCP.";
        options<<Map{{"name",name},{"why",why},{"proof",evidence},{"steps",steps},{"links",wiring},{"typed",addresses}};
    }

    // Score candidates with actual associations and channel overlap. Never
    // change the SSID, key, band, power or channel width for a client.
    void wireless(Network& initial){
        Ints ids;
        for(auto& [id,d]:initial.devices)
            if(allow(id)&&d.type=="ap"&&d.node->powered&&d.radio.enabled)ids.push_back(id);
        if(ids.empty())return;
        if(ids.size()>5){explain("Для подбора канала выберите конкретную точку доступа.");return;}
        for(int id:ids){
            if(halt())return;
            auto& base=*initial.get(id);auto& current=base.radio;
            int score=-1,channel=current.channel;
            auto choices=initial.channels(id);
            for(auto raw:choices)if(num(raw.toMap(),"channel")==channel)score=num(raw.toMap(),"score");
            if(score<0||score==100)continue;
            auto preferred=[&](int c){return current.band==24&&(c==1||c==6||c==11);};
            std::stable_sort(choices.begin(),choices.end(),[&](const QVariant& a,const QVariant& b){
                int x=num(a.toMap(),"score"),y=num(b.toMap(),"score");
                if(x!=y)return x>y;
                auto l=num(a.toMap(),"channel"),r=num(b.toMap(),"channel");
                if(preferred(l)!=preferred(r))return preferred(l);
                return std::abs(l-channel)<std::abs(r-channel);
            });
            bool found=false;
            for(auto raw:choices){
                auto info=raw.toMap();int level=num(info,"score"),ch=num(info,"channel");
                if(level<=score||halt())break;
                Map step{{"type","radio"},{"id",id},{"channel",ch},
                    {"text",base.name()+" · канал "+QString::number(channel)+" → "+QString::number(ch)},
                    {"detail",QString(current.band==24?"2,4 ГГц":current.band==60?"6 ГГц":"5 ГГц")+" · "+QString::number(current.width)+" МГц. Мощность и защита сохранятся."}};
                Network n;
                if(!n.restore(doc)||!n.applyStep(step)||!run(n,8*SEC))return;
                bool safe=true;int after=0,before=0;int faster=0;
                for(auto& [key,old]:initial.devices)if(old.radioClient()&&old.radio.enabled){
                    auto& now=n.get(key)->radio;
                    auto connected=old.radio.state=="Подключено";
                    if(connected&&(now.state!="Подключено"||now.mbps<old.radio.mbps||old.radio.ap!=now.ap))safe=false;
                    if(now.ap==id&&now.state=="Подключено"){
                        ++after;if(connected&&now.mbps>old.radio.mbps)++faster;
                    }
                    if(connected&&old.radio.ap==id)++before;
                }
                if(!safe||after<before)continue;
                QStringList evidence;
                evidence<<"Оценка канала   "+QString::number(score)+" → "+QString::number(level)+" из 100";
                if(before||after)evidence<<"Подключено клиентов   "+QString::number(before)+" → "+QString::number(after);
                if(faster)evidence<<"Скорость вырастет у "+QString::number(faster)+" клиентов";
                if(!before&&!after)evidence<<"Нет клиентов для проверки скорости";
                options<<Map{{"name","Разнести каналы · "+base.name()},
                    {"why","Меньше перекрытий с соседями. После применения клиенты на время переподключатся."},
                    {"proof",evidence},{"steps",List{step}},{"links",0}};
                found=true;break;
            }
            if(!found)explain("У "+base.name()+" нет более свободного канала без ухудшения связи клиентов.");
        }
    }

public:
    Planner(const Map& data,const List& focus,std::shared_ptr<std::atomic_bool> stop):doc(data),cancelled(std::move(stop)){
        for(const auto& item:focus)if(item.toInt()>0)selected.insert(item.toInt());
    }
    Map make(){
        Network n;
        if(!prepare(n))return {{"warnings",warnings}};
        if(halt())return {};
        bool focusValid=selected.empty();
        for(auto id:selected)if(n.get(id))focusValid=true;
        if(!focusValid)return {{"warnings",QStringList{"Выделите устройства, которые хотите настроить."}}};
        if(n.devices.size()>128&&selected.empty()){
            explain("Для большой топологии выделите устройства одного сегмента или конкретную точку доступа.");
            return {{"warnings",warnings}};
        }
        auto goals=wireGoals(n);
        if(goals.empty())wired({},true);
        else for(auto goal:goals){
            if(halt())return {};
            auto count=options.size();
            wired(goal,false);
            if(options.size()>count&&goals.size()==1&&
               options.back().toMap()["steps"].toList().size()>num(options.back().toMap(),"links"))
                wired(goal,false,false);
        }
        wireless(n);
        if(options.empty()&&warnings.empty())
            explain("Однозначных дополнений не найдено. Заданные адреса, правила и кабели остаются без изменений.");
        return {{"options",options},{"warnings",warnings}};
    }
};
} // namespace planning

#include "DhcpSetup.inc"

Map Network::suggestions(const Map& doc,const List& ids,std::shared_ptr<std::atomic_bool> cancelled){
    return planning::Planner(doc,ids,std::move(cancelled)).make();
}
void Bridge::suggest(List selected){
    closePlans();
    auto request=std::make_shared<std::atomic_bool>(false);
    planJob=request;planSource=snapshot();
    emit suggestionsChanged();
    auto watcher=new QFutureWatcher<Map>(this);
    connect(watcher,&QFutureWatcher<Map>::finished,this,[this,request,watcher](){
        watcher->deleteLater();
        if(planJob!=request||request->load())return;
        planJob.reset();
        pendingPlans=watcher->result();
        emit suggestionsChanged();
    });
    watcher->setFuture(QtConcurrent::run([doc=planSource,selected,request](){
        return Network::suggestions(doc,selected,request);
    }));
}
void Bridge::closePlans(){
    if(!planJob&&pendingPlans.empty()&&planSource.empty())return;
    if(planJob)planJob->store(true);
    planJob.reset();pendingPlans.clear();planSource.clear();emit suggestionsChanged();
}
bool Bridge::applyPlan(int index){
    auto plans=pendingPlans.value("options").toList();
    if(planning()||index<0||index>=plans.size())return fail("Сначала выберите проверенный план.");
    auto before=snapshot();
    if(before!=planSource){closePlans();return fail("Схема изменилась. Пересчитайте предложения.");}
    auto actions=plans.at(index).toMap().value("steps").toList();
    if(actions.isEmpty())return false;
    for(const auto& step:actions)if(!net_->applyStep(step.toMap())){
        replace(before);closePlans();emit changed();
        return fail("Изменения отменены. Проверьте занятые порты и адреса.");
    }
    commit(before);
    emit notice("Изменения применены. Отменить весь план можно сочетанием Ctrl+Z.");
    return true;
}
