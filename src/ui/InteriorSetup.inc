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
                    {"enabled",it!=nullptr},{"area",selected.area},{"cost",r.ospfCost(i)},{"autoCost",!a.manualCost&&a.cost==1},{"mtu",a.ipMtu},{"priority",a.priority},
                    {"media",a.ospfMode},{"point",r.pointToPoint(i)},{"hello",a.helloInterval},{"dead",a.deadInterval},{"retransmit",a.retransmit},
                    {"stub",bool(r.stubAreas.count(selected.area))},{"nssa",bool(r.nssaAreas.count(selected.area))},
                    {"horizon",int(r.horizon(i))},{"eiHello",r.eigrpTimers(i).hello},{"eiHold",r.eigrpTimers(i).hold},
                    {"delay",a.delay},{"bandwidth",a.bandwidth},{"loopback",a.loopback},{"passive",a.loopback||bool(passive().count(i))},
                    {"network",qs(selected.base.str())},{"wild",qs(selected.wild.str())},{"names",interfaces(selected).join(", ")}};
            }
            Map out{{"process",process()},{"rid",ipText(r.routerId)},{"automatic",ipText(Ipv4(r.rid()))},
                    {"ports",ports},{"selectors",selectors}};
            if(ospf())OspfEditor{r}.settings(out);
            if(rip()){
                const auto& p=r.ripPolicy;
                out["paths"]=p.paths;out["update"]=p.update;out["invalid"]=p.invalid;out["hold"]=p.hold;out["flush"]=p.flush;
                out["originate"]=p.originate;out["summary"]=p.summary;
            }
            if(enhanced()){
                out["paths"]=r.eigrpPaths;out["variance"]=r.eigrpVariance;
                out["minimum"]=r.eigrpMinimum;out["activeMinutes"]=r.eigrpActiveMinutes;
                out["role"]=!r.eigrpStub?0:r.eigrpStub&eigrp::receiveOnly?2:1;
            }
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
                QString note=peer.stub?(peer.stub&eigrp::receiveOnly?"Только приём":"Филиал"):"";
                if(!note.isEmpty())note+="   ·   ";
                peers<<Map{{"port",portName(key.first)},{"ip",ipText(key.second)},{"state",peer.ready()?"Up":"Init"},
                    {"note",note+"Без ACK  "+QString::number(peer.pending.size())},
                    {"srtt",int((peer.srtt+MS-1)/MS)},{"rto",int(peer.rto/MS)},
                    {"hold",std::max(0,peer.hold-int((now-peer.seen)/SEC))}};
            }
            for(auto& [net,t]:r.eigrpTable){
                if(t.local>=0||alternatives.size()>=40)continue;
                List paths;QStringList wait;
                for(auto& [k,watch]:t.sia){
                    auto state=ipText(k.second);
                    if(watch.probes)state+="   ·   SIA "+QString::number(watch.probes)+(watch.pending?" без ответа":" в работе");
                    wait<<state;
                }
                // Report the same integer shares used by the forwarding table.
                unsigned maximum=t.best.value(),shares=0;
                if(!t.active&&!r.eigrpMinimum)for(auto& k:t.unequal)
                    maximum=std::max(maximum,t.reports.at(k).via(r.eigrpCost(k.first)).value());
                for(auto& [k,metric]:t.reports){
                    auto total=metric.via(r.eigrpCost(k.first)).value();
                    auto installed=!t.active&&t.uses(k);
                    auto share=installed&&(!r.eigrpMinimum||total==t.best.value())?maximum/std::max(total,1u):0u;
                    shares+=share;
                    const bool spare=!t.active&&t.successor.first>=0&&metric.value()<t.fd&&
                            r.physical(k.first)!=r.physical(t.successor.first);
                    paths<<Map{{"ip",ipText(k.second)},{"rd",metric.value()},{"total",total},{"share",share},{"spare",spare},
                               {"role",t.active?"Ожидание":t.successor==k?"Основной":
                                  installed?(total==t.best.value()?"Равноценный":share?"Дополнительный":"Резерв"):
                                  metric.value()<t.fd?"Запасной":"Нужен запрос"}};
                }
                alternatives<<Map{{"prefix",qs(eigrp::destination(net))},{"fd",t.fd},{"active",t.active},{"paths",paths},
                                  {"shares",shares},{"waiting",wait.join("\n")}};
            }
        }
        Map out{{"neighbors",peers},{"count",count},{"learned",learned},{"alternatives",alternatives},
                {"queries",qint64(r.eigrpQueries)},{"replies",qint64(r.eigrpReplies)},{"retries",qint64(r.eigrpRetransmits)}};
        if(ospf())OspfEditor{r}.overview(out);
        if(rip()){
            List speakers,db;
            const auto& p=r.ripPolicy;
            auto left=[&](Ns expiry){return expiry>now?int((expiry-now+SEC-1)/SEC):0;};
            auto network=[](Router::Prefix k){return qs(Ipv4(k.first).str())+"/"+QString::number(eigrp::prefixLength(k.second));};
            for(auto& [key,peer]:r.ripSources){
                if(speakers.size()>=32)break;
                speakers<<Map{{"from",ipText(key.second)},{"port",portName(key.first)},{"responses",qint64(peer.replies)},
                             {"age",int((now-peer.last)/SEC)}};
            }
            int entries=0;
            for(auto& [prefix,entry]:r.ripRib){
                entries+=int(entry.paths.size());
                for(auto& path:entry.paths){
                    if(db.size()>=64)break;
                    const auto& rt=path.route;
                    auto poison=entry.metric()==16;
                    auto expire=path.refreshed+(poison?p.garbage():p.invalid*SEC);
                    db<<Map{{"prefix",network(prefix)},{"next",ipText(rt.nextHop)},{"from",ipText(path.sender)},
                            {"port",portName(rt.ifIndex)},{"metric",rt.metric},{"tag",path.tag},{"gone",poison},
                            {"seconds",left(expire)},{"age",int((now-path.refreshed)/SEC)},
                            {"hold",poison?left(std::min(expire,path.refreshed+p.hold*SEC)):0}};
                }
            }
            entries+=int(r.ripWithdrawn.size());
            for(auto& [prefix,expiry]:r.ripWithdrawn){
                if(db.size()>=64)break;
                db<<Map{{"prefix",network(prefix)},{"metric",16},{"gone",true},{"seconds",left(expiry)}};
            }
            out["database"]=db;out["entries"]=entries;out["sources"]=speakers;
            out["full"]=qint64(r.ripFull);out["triggered"]=qint64(r.ripTriggered);
            out["next"]=left(r.nextRip);
        }
        if(enhanced()){
            out["probes"]=qint64(r.eigrpSiaQueries);out["answers"]=qint64(r.eigrpSiaReplies);
            out["resets"]=qint64(r.eigrpSiaResets+r.eigrpRetryResets);
        }
        return out;
    }
    QString policy(const Map& v){
        if(!r.eigrpAs)return "Сначала включите EIGRP на порту.";
        int limit=num(v,"paths",-1),scale=num(v,"variance",-1),active=num(v,"activeMinutes",-1);
        int role=num(v,"role",-1);
        if(limit<1||limit>16||scale<1||scale>128)return "Количество путей от 1 до 16, множитель variance от 1 до 128.";
        if(active<0||active>65535)return "Укажите время поиска в минутах от 1 до 65535. Ноль отключит проверку SIA.";
        if(role<0||role>2)return "Выберите роль этого маршрутизатора.";
        auto next=role==0?0:role==2?eigrp::receiveOnly:
            eigrp::connected|(r.eigrpStub&eigrp::summary);
        if(next!=r.eigrpStub){r.eigrpGoodbye();r.eigrpStop();r.eigrpStub=uint16_t(next);}
        r.eigrpPaths=unsigned(limit);r.eigrpVariance=unsigned(scale);
        r.eigrpSetActive(unsigned(active));r.eigrpMinimum=flag(v,"minimum");
        r.updateIgp('D');return {};
    }
    QString change(const Map& v){
        if(!origin)return "Выберите протокол маршрутизации.";
        auto op=str(v,"action");
        auto& nets=prefixes();
        if(op=="stop"){
            if(ospf())r.clearOspfConfig();
            if(rip()){r.disableRip();return {};}
            if(enhanced())r.eigrpDisable();
            nets.clear();passive().clear();r.updateIgp(origin);return {};
        }
        if(enhanced()&&op=="policy")return policy(v);
        if(rip()&&op=="policy"){
            if(!r.rip)return "Сначала включите RIPv2 на порту.";
            auto read=[&](QString k,int old){return v.contains(k)?num(v,k,-1):old;};
            auto next=r.ripPolicy;
            next.paths=read("paths",next.paths);
            next.update=read("update",next.update);next.invalid=read("invalid",next.invalid);
            next.hold=read("hold",next.hold);next.flush=read("flush",next.flush);
            if(v.contains("originate"))next.originate=flag(v,"originate");
            if(v.contains("summary"))next.summary=flag(v,"summary");
            if(next.paths<1||next.paths>16)return "Укажите от 1 до 16 путей для одной сети.";
            if(!r.setRipPolicy(next))return "Укажите время в секундах до 65535. Обновление должно быть раньше тайм-аута, удаление позже него.";
            return {};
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
            bool automatic=v.contains("cost")?str(v,"cost").trimmed().isEmpty():(!a.manualCost&&a.cost==1);
            int mtu=number("mtu",int(a.ipMtu));
            if(mtu<576||mtu>1500)return "MTU от 576 до 1500 байт. Укажите одинаковое значение у соседей.";
            if(v.contains("mtu")&&a.parent>=0&&mtu>int(r.ipMtu(a.parent))&&mtu!=int(a.ipMtu))return "На основном порту MTU меньше. Увеличьте его или выберите меньшее значение.";
            int cost=automatic?1:number("cost",a.cost),priority=number("priority",a.priority),mode=number("media",a.ospfMode);
            int hello=number("hello",a.helloInterval),dead=number("dead",a.deadInterval),retry=number("retransmit",a.retransmit);
            if(cost<1||cost>65535||priority<0||priority>255)return "Стоимость от 1 до 65535, приоритет от 0 до 255.";
            if(mode<0||mode>2)return "Выберите тип сети для этого порта.";
            if(hello<1||hello>65534||dead<=hello||dead>65535||retry<1||retry>65535)
                return "Таймеры указывают в секундах от 1 до 65535. Dead должен быть больше Hello. Для начала подойдут 10, 40 и 5.";
            if(v.contains("stub")||v.contains("nssa")){
                const bool stub=flag(v,"stub"),nssa=flag(v,"nssa");
                if(stub&&nssa)return "Выберите один тип области OSPF.";
                if(!*area&&(stub||nssa))return "Область 0 соединяет остальные области. Для stub или NSSA нужен другой номер.";
                if(stub&&!r.stubAreas.count(*area)&&r.stubAreas.size()>=256)return "Достигнут предел в 256 тупиковых областей.";
                if(nssa&&!r.nssaAreas.count(*area)&&r.nssaAreas.size()>=256)return "Достигнут предел в 256 областей NSSA.";
                if(nssa){
                    int mode=num(v,"nssaDefault",0);
                    if(mode<0||mode>2)return "Выберите, как передавать маршрут по умолчанию в NSSA.";
                    r.nssaAreas[*area]={mode==2,mode==1,flag(v,"translateAlways")};
                }else if(v.contains("nssa")||stub){
                    r.nssaAreas.erase(*area);r.translators.erase(*area);
                }
                if(stub)r.stubAreas.insert(*area);else r.stubAreas.erase(*area);
            }
            selector.area=*area;a.cost=cost;a.manualCost=!automatic;a.ipMtu=unsigned(mtu);a.priority=priority;r.ospfId=processId;r.routerId=id;
            a.ospfMode=mode;a.helloInterval=hello;a.deadInterval=dead;a.retransmit=retry;
        }else if(enhanced()){
            auto read=[&](QString k,unsigned initial){return v.contains(k)?(str(v,k).isEmpty()?0:num(v,k,-1)):int(initial);};
            int bw=read("bandwidth",a.bandwidth),delay=read("delay",a.delay);
            if(bw<0||bw>1000000000||delay<0||delay>16777215)return "Проверьте значения пропускной способности и задержки. Пустое поле вернёт значение по умолчанию.";
            auto key=std::make_pair(i,uint16_t(processId));
            auto prior=r.eigrpIntervals.count(key)?r.eigrpIntervals.at(key):Router::EigrpTimers{};
            int hello=read("eiHello",prior.hello),hold=read("eiHold",prior.hold);
            if(hello<1||hello>65535||hold<1||hold>65535)return "Таймеры Hello и Hold задаются в секундах от 1 до 65535.";
            bool ordinary=hello==5&&hold==15;
            if(!ordinary&&!r.eigrpIntervals.count(key)&&r.eigrpIntervals.size()>=256)return "Достигнут предел числа настроек таймеров.";
            if(int(r.eigrpAs)!=processId){r.eigrpGoodbye();r.eigrpStop();}
            if(ordinary)r.eigrpIntervals.erase(key);
            else r.eigrpIntervals[key]={uint16_t(hello),uint16_t(hold)};
            a.bandwidth=unsigned(bw);a.delay=unsigned(delay);r.eigrpAs=uint16_t(processId);
        }else{
            int h=num(v,"horizon",v.contains("horizon")?-1:int(r.horizon(i)));
            if(h<0||h>2||(a.loopback&&h!=0))return "Выберите режим обратного объявления для порта с линией.";
            if(h!=int(r.horizon(i)))r.setHorizon(i,Router::RipHorizon(h));
            r.rip=true;
        }
        if(found==nets.end())nets.push_back(selector);else *found=selector;
        if(flag(v,"passive"))passive().insert(i);else passive().erase(i);
        r.updateIgp(origin);
        return {};
    }
};
}
Map Device::routingInfo(QString kind,bool live)const{
    auto r=router();if(!r)return {};
    if(kind.startsWith("bgp/")){
        auto fields=kind.split('/');if(fields.size()!=3)return {};
        bool valid=false;int page=fields.at(2).toInt(&valid);
        if(!valid||page<0||(fields.at(1)!="4"&&fields.at(1)!="6"))return {};
        return bgpState(*r,fields.at(1).toInt(),page);
    }
    if(kind=="ospf-db")return OspfEditor{*r}.database();
    if(kind.startsWith("ospf-db/")){
        auto fields=kind.split('/');if(fields.size()<3||fields.size()>4)return {};
        bool valid=false;int type=fields.at(1).toInt(&valid);
        if(!valid||type<0||type>7||type==6)return {};
        int page=fields.at(2).toInt(&valid);
        if(!valid||page<0)return {};
        std::optional<uint32_t> area;
        if(fields.size()==4){
            area=Router::parseArea(fields.at(3).toStdString());if(!area)return {};
        }
        return OspfEditor{*r}.database(type,page,area);
    }
    return Interior{*r,Interior::protocol(kind)}.state(live);
}
