// Read and edit exactly the selectors used by the CLI. Keep this table out
// of the hot path for devices on the canvas. Read only the active process.
namespace {
#include "OspfSetup.inc"
struct Interior {
    Router& r;
    char origin;
    bool ospf()const{return origin=='O';}
    bool rip()const{return origin=='R';}
    bool enhanced()const{return origin=='D';}
    int process()const{return ospf()?r.ospfId:rip()?int(r.rip):r.eigrpAs;}
    std::vector<Router::Network>& prefixes()const{return ospf()?r.ospfNetworks:rip()?r.ripNetworks:r.eigrpNetworks;}
    std::set<int>& passive()const{return ospf()?r.passiveOspf:rip()?r.passiveRip:r.passiveEigrp;}
    static char protocol(QString kind){return kind=="ospf"?'O':kind=="rip"?'R':kind=="eigrp"?'D':0;}
    static bool belongs(Ipv4 ip,const Router::Network& n){
        return ip.v&&!((ip.v^n.base.v)&~n.wild.v);
    }
    Router::Network target(int port)const{
        auto& in=r.ifaces.at(port);
        int first=int(in.ip.v>>24);
        auto mask=rip()?maskBits(first<128?8:first<192?16:24):in.mask.v;
        return {Ipv4(in.ip.v&mask),Ipv4(~mask),0};
    }
    QStringList interfaces(const Router::Network& n)const{
        QStringList list;
        for(int i=0;i<int(r.ifaces.size());++i)if(belongs(r.ifaces[i].ip,n))list<<qs(r.ports[i]->name);
        return list;
    }
    Map state(bool live)const{
        if(!origin)return {};
        List ports,selectors,learned,peers,alternatives;
        auto& nets=prefixes();
        auto portName=[&](int i){return qs(r.ports.at(i)->name);};
        if(!live){
            for(auto& n:nets)selectors<<Map{{"network",qs(n.base.str())},{"wild",qs(n.wild.str())},
                {"area",n.area},{"names",interfaces(n).join(", ")}};
            for(int i=0;i<int(r.ifaces.size());++i){
                auto& a=r.ifaces[i];
                if(!a.ip.v||!a.vrf.empty())continue;
                auto proposed=target(i);
                auto it=r.bestSelector(a.ip,nets);
                auto& selected=!it?proposed:*it;
                ports<<Map{{"name",portName(i)},{"ip",ipText(a.ip)},{"prefix",a.prefixLen},{"used",r.online(i)},
                    {"enabled",it!=nullptr},{"area",selected.area},{"cost",a.cost},{"priority",a.priority},
                    {"media",a.ospfMode},{"point",r.pointToPoint(i)},{"hello",a.helloInterval},{"dead",a.deadInterval},{"retransmit",a.retransmit},
                    {"stub",bool(r.stubAreas.count(selected.area))},
                    {"delay",a.delay},{"bandwidth",a.bandwidth},{"passive",bool(passive().count(i))},
                    {"network",qs(selected.base.str())},{"wild",qs(selected.wild.str())},{"names",interfaces(selected).join(", ")}};
            }
            Map out{{"process",process()},{"rid",ipText(r.routerId)},{"automatic",ipText(Ipv4(r.rid()))},
                    {"ports",ports},{"selectors",selectors}};
            if(ospf())OspfEditor{r}.settings(out);
            return out;
        }
        int count=0;
        for(auto& rt:r.learned)if(rt.origin==origin){
            ++count;if(learned.size()>=64)continue;
            learned<<Map{{"prefix",qs(rt.net.str())+"/"+QString::number(rt.prefixLen())},
                         {"next",ipText(rt.nextHop)},{"distance",rt.distance},{"metric",rt.metric},{"code",ospf()?qs(r.ospfRouteName(rt)):QString()}};
        }
        Ns now=r.eng?r.eng->now():0;
        if(ospf()){
            OspfEditor{r}.neighbors(peers,now);
        }else if(enhanced()){
            for(auto& [key,peer]:r.eigrpPeers){
                peers<<Map{{"port",portName(key.first)},{"ip",ipText(key.second)},{"state",peer.ready()?"Up":"Init"},
                    {"note","Ожидают ACK   "+QString::number(peer.pending.size())},
                    {"hold",std::max(0,peer.hold-int((now-peer.seen)/SEC))}};
            }
            for(auto& [net,t]:r.eigrpTable){
                if(t.local>=0||alternatives.size()>=40)continue;
                List paths;
                for(auto& [k,metric]:t.reports){
                    paths<<Map{{"ip",ipText(k.second)},{"rd",metric.value()},{"total",metric.via(r.eigrpCost(k.first)).value()},
                               {"role",t.active?"Ожидание":t.successor==k?"Основной":metric.value()<t.fd?"Запасной":"Нужен запрос"}};
                }
                alternatives<<Map{{"prefix",qs(eigrp::destination(net))},{"fd",t.fd},{"active",t.active},{"paths",paths}};
            }
        }
        Map out{{"neighbors",peers},{"count",count},{"learned",learned},{"alternatives",alternatives},
                {"queries",qint64(r.eigrpQueries)},{"replies",qint64(r.eigrpReplies)},{"retries",qint64(r.eigrpRetransmits)}};
        if(ospf())OspfEditor{r}.overview(out);
        return out;
    }
    QString change(const Map& v){
        if(!origin)return "Выберите протокол маршрутизации.";
        auto op=str(v,"action");
        auto& nets=prefixes();
        if(op=="stop"){
            if(ospf())r.clearOspfConfig();
            if(rip())r.rip=false;
            if(enhanced())r.eigrpAs=0;
            nets.clear();passive().clear();r.updateIgp(origin);return {};
        }
        if(ospf()&&(op=="export"||op=="range"))return OspfEditor{r}.change(v);
        if(op=="remove"){
            auto it=std::find_if(nets.begin(),nets.end(),[&](const auto& n){
                return str(v,"network")==qs(n.base.str())&&str(v,"wild")==qs(n.wild.str())&&(!ospf()||Router::parseArea(str(v,"area").toStdString())==n.area);
            });
            if(it==nets.end())return "Объявление уже изменено. Откройте настройки заново.";
            nets.erase(it);
            for(auto itp=passive().begin();itp!=passive().end();){
                auto ip=r.ifaces.at(*itp).ip;
                if(std::none_of(nets.begin(),nets.end(),[&](const auto& n){return belongs(ip,n);}))itp=passive().erase(itp);
                else ++itp;
            }
            r.updateIgp(origin);return {};
        }
        if(op!="port")return "Проверьте выбранное действие.";
        int i=portIndex(r,str(v,"port").toStdString());
        if(i<0||!r.ifaces.at(i).ip.v)return "Сначала укажите IPv4 на порту.";
        int processId=rip()?1:num(v,"process",-1);
        if(processId<1||processId>65535)return "Номер процесса или AS должен быть от 1 до 65535.";
        auto& a=r.ifaces.at(i);
        if(!a.vrf.empty())return "Выберите порт в общей таблице маршрутизации.";
        auto match=r.bestSelector(a.ip,nets);
        auto found=std::find_if(nets.begin(),nets.end(),[&](auto& n){return &n==match;});
        auto selector=found==nets.end()?target(i):*found;
        if(found==nets.end()&&nets.size()>=256)return "Достигнут предел в 256 объявлений.";
        if(ospf()){
            auto id=address(str(v,"rid"));
            if(!str(v,"rid").isEmpty()&&(!id.v||id.v>=0xe0000000u))return "Для Router ID укажите уникальный адрес или оставьте поле пустым.";
            auto area=Router::parseArea(str(v,"area").toStdString());
            if(!area)return "Укажите номер области от 0 до 4294967295. Подойдёт и запись вида 0.0.0.1.";
            auto number=[&](QString k,int value){return v.contains(k)?num(v,k,-1):value;};
            int cost=number("cost",a.cost),priority=number("priority",a.priority),mode=number("media",a.ospfMode);
            int hello=number("hello",a.helloInterval),dead=number("dead",a.deadInterval),retry=number("retransmit",a.retransmit);
            if(cost<1||cost>65535||priority<0||priority>255)return "Стоимость от 1 до 65535, приоритет от 0 до 255.";
            if(mode<0||mode>2)return "Выберите тип сети для этого порта.";
            if(hello<1||hello>65534||dead<=hello||dead>65535||retry<1||retry>65535)
                return "Таймеры указывают в секундах от 1 до 65535. Dead должен быть больше Hello. Для начала подойдут 10, 40 и 5.";
            if(v.contains("stub")){
                if(flag(v,"stub")){
                    if(!*area)return "Область 0 соединяет остальные области. Выберите для тупиковой области другой номер.";
                    if(!r.stubAreas.count(*area)&&r.stubAreas.size()>=256)return "Достигнут предел в 256 тупиковых областей.";
                    r.stubAreas.insert(*area);
                }else r.stubAreas.erase(*area);
            }
            selector.area=*area;a.cost=cost;a.priority=priority;r.ospfId=processId;r.routerId=id;
            a.ospfMode=mode;a.helloInterval=hello;a.deadInterval=dead;a.retransmit=retry;
        }else if(enhanced()){
            auto read=[&](QString k,unsigned initial){return v.contains(k)?(str(v,k).isEmpty()?0:num(v,k,-1)):int(initial);};
            int bw=read("bandwidth",a.bandwidth),delay=read("delay",a.delay);
            if(bw<0||bw>1000000000||delay<0||delay>16777215)return "Проверьте значения пропускной способности и задержки. Пустое поле вернёт значение по умолчанию.";
            if(int(r.eigrpAs)!=processId)r.eigrpStop();
            a.bandwidth=unsigned(bw);a.delay=unsigned(delay);r.eigrpAs=uint16_t(processId);
        }else r.rip=true;
        if(found==nets.end())nets.push_back(selector);else *found=selector;
        if(flag(v,"passive"))passive().insert(i);else passive().erase(i);
        r.updateIgp(origin);
        return {};
    }
};
}
Map Device::routingInfo(QString kind,bool live)const{
    auto r=router();if(!r)return {};
    if(kind=="ospf-db")return OspfEditor{*r}.database();
    return Interior{*r,Interior::protocol(kind)}.state(live);
}
