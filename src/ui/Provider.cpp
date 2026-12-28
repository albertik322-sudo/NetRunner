#include "Bridge.h"

void Device::ensureLdp(){
    auto r=router();if(!r||distribution)return;
    for(auto& f:r->ifaces)if(f.ldp){
        if(!routedSockets)routedSockets=std::make_unique<StreamHub>(*r);
        distribution=std::make_unique<ldp::Service>(*r,*routedSockets);
        return;
    }
}
Map Bridge::providerInfo(int id)const{
    auto d=net_->get(id);return d?d->providerInfo():Map{};
}
Map Device::providerInfo()const{
    auto r=router();if(!r)return {};
    List domains,routes,ports,peers,bindings,mappings,vpn,policies;
    for(auto& name:r->labels.instances)domains<<qs(name);
    for(auto& [name,policy]:r->vpnPolicies){
        policies<<Map{{"name",qs(name)},{"rd",qs(policy.rd.str())},{"imports",qs(bgp::targetList(policy.imports))},{"exports",qs(bgp::targetList(policy.exports))}};
    }
    for(auto& [key,row]:r->vpnTable){
        if(vpn.size()>=256)break;
        vpn<<Map{{"network",qs(bgp::label(key.prefix))},{"rd",qs(key.rd.str())},{"source",qs(row.source)},
            {"hop",ipText(row.best.path.next)},{"targets",qs(bgp::targetList(row.best.path.targets))},{"label",row.service},
            {"active",!row.source.empty()||!row.active.empty()},{"reason",qs(r->vpnReason(row))}};
    }
    int vpnActive=0,vpnPeers=0;
    for(auto& [addr,p]:r->bgpPeers)if(p.vpnv4){++vpnPeers;vpnActive+=p.session.vpnv4&&p.session.state==bgp::Established;}
    int enabled=0,established=0;
    for(int i=0;i<int(r->ifaces.size());++i){
        auto& f=r->ifaces[i];if(f.gre)continue;enabled+=f.ldp;
        ports<<Map{{"name",qs(r->ports[i]->name)},{"vrf",qs(f.vrf)},{"ip",ipText(f.ip)},
                   {"prefix",f.prefixLen},{"mode",f.ldp?2:f.mpls?1:0},{"loopback",f.loopback},{"online",r->online(i)}};
    }
    auto route=[&](const mpls::Route& v,bool dynamic,bool mp=false){
        int i=r->direct(v.next,v.labels.empty()?v.vrf:"");
        bool usable=i>=0&&r->ifaces[i].ip!=v.next&&(v.labels.empty()||r->ifaces[i].mpls);
        routes<<Map{{"vrf",qs(v.vrf)},{"network",qs(v.prefix.network.str())},{"prefix",v.prefix.length},
                    {"hop",ipText(v.next)},{"labels",qs(mpls::list(v.labels))},{"dynamic",dynamic},{"vpn",mp},
                    {"hits",qulonglong(v.hits)},{"usable",usable},{"port",i<0?QString{}:qs(r->ports[i]->name)}};
    };
    for(auto& [key,v]:r->labels.routes)route(v,false);
    for(auto& [key,v]:r->labels.learned)route(v,true);
    for(auto& [key,v]:r->labels.vpnRoutes)route(v,true,true);
    auto binding=[&](const mpls::Binding& b,bool dynamic,bool mp=false){
        int i=r->direct(b.next);
        bool usable=b.action==mpls::Binding::Deliver||
            (i>=0&&b.next!=r->ifaces[i].ip&&(b.action!=mpls::Binding::Swap||r->ifaces[i].mpls));
        bindings<<Map{{"input",b.input},{"action",b.action==mpls::Binding::Deliver?"deliver":b.action==mpls::Binding::Swap?"swap":"pop"},
                      {"output",b.output},{"vrf",qs(b.vrf)},{"hop",ipText(b.next)},{"dynamic",dynamic},{"vpn",mp},
                      {"hits",qulonglong(b.hits)},{"usable",usable},{"port",i<0?QString{}:qs(r->ports[i]->name)}};
    };
    for(auto& [key,b]:r->labels.labels)binding(b,false);
    for(auto& [key,b]:r->labels.dynamic)binding(b,true);
    for(auto& [key,b]:r->labels.vpnBindings)binding(b,true,true);
    if(distribution){
        for(auto& [address,p]:distribution->peers){
            established+=p.ready;
            peers<<Map{{"ip",ipText(address)},{"id",ipText(p.rid)},{"port",qs(r->ports[p.index]->name)},
                       {"state",p.ready?"Обмен":p.accepted?"Инициализация":"Поиск"},{"ready",p.ready},
                       {"hello",p.helloHold},{"session",p.keep},{"pending",int(p.awaitingRelease.size())},
                       {"received",int(p.offered.size())},{"sent",int(p.advertised.size())},
                       {"expires",p.expires>r->eng->now()?int((p.expires-r->eng->now()+SEC-1)/SEC):0}};
            for(auto& [prefix,label]:p.offered){
                Route route;
                bool selected=r->lookup(prefix.network,route)&&!route.connected&&route.nextHop==address&&
                     route.prefixLen()==prefix.length&&route.net==prefix.network;
                mappings<<Map{{"ip",ipText(address)},{"network",qs(prefix.str())},{"label",label},{"selected",selected},
                              {"local",distribution->local.count(prefix)?int(distribution->local.at(prefix)):-1}};
            }
        }
    }
    return {{"vpn",vpn},{"policies",policies},{"vpnPeers",vpnPeers},{"vpnActive",vpnActive},{"vpnTotal",int(r->vpnTable.size())},
            {"domains",domains},{"ports",ports},{"routes",routes},{"peers",peers},{"bindings",bindings},
            {"mappings",mappings},{"configured",ipText(r->ldpId)},{"identifier",distribution?ipText(distribution->routerId()):QString{}},
            {"period",r->ldpHelloInterval},{"hold",r->ldpHelloHold},{"keep",r->ldpSessionHold},
            {"released",qulonglong(distribution?distribution->released:0)},{"withdrawn",qulonglong(distribution?distribution->withdrawn:0)},
            {"enabled",enabled},{"established",established}};
}
QString Device::configureProvider(const Map& o){
    auto r=router();if(!r)return "Выберите маршрутизатор.";
    auto action=str(o,"action");bool remove=flag(o,"remove");
    auto table=str(o,"vrf").toStdString();
    if(action=="domain"){
        if(remove){
            if(!r->removeDomain(table))return "Уберите порты, маршруты, метки и настройки VPNv4 этой VRF.";
        }else{
            if(r->labels.known(table)&&!table.empty())return "Такая VRF уже есть.";
            if(!r->labels.add(table))return "Введите имя VRF длиной до 24 знаков. Подойдут латинские буквы, цифры, дефис и подчёркивание.";
        }
    }else if(!r->labels.known(table))return "Сначала создайте VRF и назначьте ей нужные порты.";
    else if(action=="vpn"){
        if(table.empty())return "Выберите VRF для обмена клиентскими маршрутами.";
        if(remove)return r->vpnConfigure(table,nullptr)?QString():QStringLiteral("VPNv4 для этой VRF не настроено.");
        auto rd=bgp::routeTag(str(o,"rd").trimmed().toStdString());
        if(!rd)return "Укажите RD, например 65000:101 или 10.1.1.1:101.";
        bgp::VpnPolicy rule;rule.rd=*rd;
        auto tags=[&](QString key,bgp::Targets& set){
            return bgp::readTargets(str(o,key).trimmed().replace(" ,",",").replace(", ",",").toStdString(),set);
        };
        if(!tags("imports",rule.imports)||!tags("exports",rule.exports))return "Укажите до 64 RT через запятую, например 65000:10, 65000:20.";
        if(!r->vpnConfigure(table,&rule))return "Этот RD уже занят. Задайте другой номер после двоеточия.";
    }
    else if(action=="port"){
        int i=portIndex(*r,str(o,"port").toStdString()),mode=num(o,"mode",-1);
        if(i<0||mode<0||mode>2)return "Выберите интерфейс и способ пересылки.";
        if(r->ifaces[i].loopback&&mode)return "Loopback объявляют в OSPF. Для обмена метками выберите порт с линией связи.";
        if(!table.empty()&&mode)return "Оставьте магистральный порт в общей таблице. VRF укажите на стороне клиента.";
        if(!r->changeDomain(i,table))return "Отключите MPLS, HSRP, NAT или DHCP на этом порту и проверьте пересечение адресов внутри VRF.";
        if(!r->setLabels(i,mode>0,mode==2))return "Не удалось изменить режим порта.";
        ensureLdp();
    }else if(action=="identifier"){
        auto raw=str(o,"ip");auto id=address(raw);
        if(!raw.isEmpty()&&!mpls::hostIp(id))return "Укажите уникальный IPv4 в качестве идентификатора LDP или оставьте поле пустым.";
        auto timer=[&](QString key,int prior){return o.contains(key)?num(o,key,-1):prior;};
        int period=timer("period",r->ldpHelloInterval),hold=timer("hold",r->ldpHelloHold),keep=timer("keep",r->ldpSessionHold);
        if(period<1||period>65535||hold<3||hold>65535||keep<3||keep>65535)
            return "Период Hello начинается с 1 с, оба срока ожидания с 3 с. Максимум 65535 с.";
        r->ldpHelloInterval=uint16_t(period);r->ldpHelloHold=uint16_t(hold);r->ldpSessionHold=uint16_t(keep);
        r->ldpId=id;if(distribution)distribution->sync();
    }else if(action=="route"){
        auto network=Ipv4::parse(str(o,"network").toStdString());int length=num(o,"prefix",-1);
        if(!network||length<0||length>32)return "Нужны адрес сети и длина префикса от 0 до 32.";
        mpls::Prefix prefix{*network,length};
        if(!prefix.valid())return "Укажите начало подсети, например "+qs(Ipv4(network->v&maskBits(length)).str())+".";
        if(remove){
            if(!r->labels.routes.erase({table,prefix}))return "Такого статического маршрута уже нет.";
            return {};
        }
        mpls::Route entry{table,prefix,address(str(o,"hop")),{}};
        if(!mpls::hostIp(entry.next))return "Укажите IPv4 соседнего маршрутизатора.";
        auto text=str(o,"labels");
        if(text.isEmpty()&&table.empty())return "Введите метки по порядку, верхнюю первой. Обычный маршрут создаётся в разделе «Маршруты».";
        if(!text.isEmpty()){
            for(auto s:text.split(',')){
                bool ok;auto n=s.trimmed().toUInt(&ok);
                if(!ok||entry.labels.size()>=mpls::maxStack)return "Допустимы от одной до восьми меток через запятую.";
                entry.labels.push_back(n);
            }
            if(!mpls::validStack(entry.labels))return "Метка должна быть от 16 до 1 048 575. Для IPv4 можно указать 0 внизу стека.";
        }
        if(!r->labels.route(entry))return "Не удалось сохранить маршрут. Проверьте адрес следующего узла и число записей.";
    }else if(action=="binding"){
        int input=num(o,"input",-1),output=num(o,"output",-1);
        if(input<0||!mpls::regular(input))return "Для входящей метки выберите число от 16 до 1 048 575.";
        if(remove){
            if(!r->labels.labels.erase(input))return "Можно удалять только статические метки.";
            return {};
        }
        if(r->labels.vpnBindings.count(input))return "Эта сервисная метка занята VPNv4. Выберите другую.";
        if(r->labels.dynamic.count(input))return "Эта метка уже назначена LDP. Выберите другую.";
        mpls::Binding b;b.input=uint32_t(input);
        auto op=str(o,"operation");
        if(op=="deliver"){b.action=mpls::Binding::Deliver;b.vrf=table;}
        else if(op=="swap"||op=="pop"){
            b.action=op=="swap"?mpls::Binding::Swap:mpls::Binding::Pop;
            b.next=address(str(o,"hop"));
            if(!mpls::hostIp(b.next))return "Укажите IPv4 следующего узла.";
            if(op=="swap"){
                if(output!=0&&(output<0||!mpls::regular(output)))return "Укажите новую метку от 16 до 1 048 575 или 0 для IPv4.";
                b.output=uint32_t(output);
            }
        }else return "Выберите действие с входящей меткой.";
        if(!r->labels.bind(b))return "Не удалось сохранить действие с меткой.";
    }else return "Выберите действие с VRF или MPLS.";
    return {};
}
