#include "Network.h"
#include "NatSetup.inc"
#include "BgpSetup.inc"
#include "TunnelSetup.inc"
#include "ProxySetup.inc"
#include "InteriorSetup.inc"
#include "AccessSetup.inc"

Map Device::protocolState()const{
    Map result;
    auto r=router();if(!r)return result;
    List groups;
    for(const auto& [key,g]:r->standby){
        auto ip=r->ifaces[key.first].ip;
        int version=r->ifaces[key.first].standbyVersion;
        List tracks;
        for(auto& [port,decrement]:g.tracking)
            tracks<<Map{{"port",qs(r->ports[port]->name)},{"decrement",decrement},{"up",r->online(port)}};
        auto now=r->eng?r->eng->now():0;
        auto lifetime=g.activeUntil>now&&g.active.v&&g.state!=hsrp::Active?(g.activeUntil-now+MS-1)/MS:0;
        groups<<Map{{"port",qs(r->ports[key.first]->name)},{"group",key.second},{"vip",ipText(g.vip)},
                    {"priority",g.priority},{"effective",r->standbyPriority(g)},{"preempt",g.preempt},
                    {"delay",g.preemptDelay},{"delayLeft",int(r->eng&&g.preemptAt>r->eng->now()?(g.preemptAt-r->eng->now()+SEC-1)/SEC:0)},
                    {"version",version},{"learned",!g.explicitTimers&&g.learnedHello!=0},{"leftMs",int(lifetime)},
                    {"periodMs",g.periodMs()},{"lifetimeMs",g.lifetimeMs()},{"explicitTimers",g.explicitTimers},
                    {"helloMs",g.helloMs},{"holdMs",g.holdMs},{"tracks",tracks},{"transitions",int(g.transitions)},
                    {"role",qs(hsrp::roleName(g.state))},{"mismatch",ipText(g.mismatch)},
                    {"active",ipText(g.active)},{"backup",ipText(g.backup)},{"conflict",ipText(g.disagreement)},
                    {"activeId",g.activeId.isZero()?QString{}:qs(g.activeId.str())},
                    {"backupId",g.backupId.isZero()?QString{}:qs(g.backupId.str())},
                    {"ip",ipText(ip)},{"vmac",qs(hsrp::virtualMac(key.second,version).str())}};
    }
    result["standby"]=groups;
    result["igp"]=r->eigrpAs?"eigrp":r->ospfId?"ospf":r->rip?"rip":!r->aclBind.empty()?"acl":!r->pools.empty()?"dhcp":"";
    result["nat"]=natState(*r);
    result["bgp"]=bgpState(*r);
    result["tunnels"]=tunnelState(*r);
    return result;
}
QString Device::configureProtocol(const Map& v){
    auto r=router();if(!r)return "Выберите маршрутизатор.";
    if(str(v,"kind")=="acl")return AccessEditor{*r}.change(v);
    if(auto code=Interior::protocol(str(v,"kind")))return Interior{*r,code}.change(v);
    if(str(v,"kind")=="bgp")return configureBgp(*r,v);
    if(str(v,"kind")=="nat")return configureNat(*r,v);
    if(str(v,"kind")=="hsrp"){
        int i=portIndex(*r,str(v,"port").toStdString()),id=num(v,"group",-1);
        if(i<0||r->ifaces[i].loopback||r->ifaces[i].gre)return "Выберите порт Ethernet для группы HSRP.";
        int version=v.contains("version")?num(v,"version",-1):r->ifaces[i].standbyVersion;
        if(version!=1&&version!=2)return "Укажите версию 1 или 2.";
        if(id<0||id>hsrp::limit(version))return version==1?
            "Для HSRPv1 введите число от 0 до 255. Для бо́льших номеров выберите HSRPv2 на обоих шлюзах.":
            "Укажите номер группы от 0 до 4095.";
        auto it=r->standby.find({i,id});
        if(flag(v,"remove")){
            if(it==r->standby.end())return "На этом порту нет такой группы.";
            r->configureStandby(i,id,nullptr);return {};
        }
        if(it==r->standby.end()&&r->standby.size()>=256)return "На устройстве уже 256 групп.";
        auto g=it!=r->standby.end()?it->second:hsrp::Group{};
        g.vip=address(str(v,"vip"));
        g.priority=num(v,"priority",v.contains("priority")?-1:100);g.preempt=flag(v,"preempt");
        auto timer=[&](QString key,int seconds){
            if(v.contains(key+"Ms"))return num(v,key+"Ms",-1);
            int raw=v.contains(key)?num(v,key,-1):seconds;
            return raw>=1&&raw<=255?raw*1000:-1;
        };
        g.helloMs=timer("hello",3);g.holdMs=timer("hold",10);
        g.explicitTimers=v.contains("explicitTimers")?flag(v,"explicitTimers"):g.helloMs!=3000||g.holdMs!=10000;
        if(!g.explicitTimers){g.helloMs=3000;g.holdMs=10000;}
        g.preemptDelay=!g.preempt?0:v.contains("delay")?num(v,"delay",-1):g.preemptDelay;
        if(g.preemptDelay<0||g.preemptDelay>3600)return "Задержка возврата может быть от 0 до 3600 секунд.";
        if(g.priority<0||g.priority>255)return "Приоритет выбирают от 0 до 255.";
        if(!hsrp::timers(version,g.helloMs,g.holdMs))
            return version==2?"Проверьте Hello и Hold. Для быстрых таймеров попробуйте 250 и 900 мс. Для длинных используйте целые секунды, например 3000 и 10000 мс.":
                "Укажите целые секунды до 255. Hold должен быть больше Hello.";
        if(v.contains("tracks")||v.contains("track")){
            auto tracks=v.value("tracks").toList();
            if(!v.contains("tracks")&&!str(v,"track").isEmpty())
                tracks<<Map{{"port",str(v,"track")},{"decrement",v.value("decrement",10)}};
            g.tracking.clear();
            for(auto& entry:tracks){
                auto t=entry.toMap();
                auto port=portIndex(*r,str(t,"port").toStdString());
                int decrement=num(t,"decrement",-1);
                if(port<0||port==i||!r->wirePort(port)||decrement<1||decrement>255)
                    return "Для слежения нужен другой физический порт и снижение от 1 до 255.";
                if(!g.tracking.emplace(port,decrement).second)return "Эта линия уже есть в списке.";
            }
        }
        auto& in=r->ifaces[i];
        if(!in.vrf.empty())return "Для HSRP выберите порт в общей таблице.";
        if(!in.ip.v)return "Сначала назначьте собственный адрес во вкладке «Порты».";
        if(!g.vip.v||g.vip.v>=0xe0000000||((g.vip.v^in.ip.v)&in.mask.v)||
           !(g.vip.v&~in.mask.v)||(g.vip.v&~in.mask.v)==~in.mask.v)return "Укажите свободный адрес в той же подсети, что и у порта.";
        for(auto& iface:r->ifaces)if(iface.ip==g.vip)return "Этот адрес занят физическим интерфейсом.";
        for(auto& [key,g2]:r->standby)if(key!=Router::StandbyKey{i,id}&&g.vip==g2.vip)return "На устройстве уже есть группа с этим адресом.";
        if(version!=in.standbyVersion){
            if(!r->setStandbyVersion(i,version,id))
                return "Версия меняется на всём порту. Сначала сохраните целые секунды для всех групп и уберите номера выше 255.";
            g.restart();
        }
        r->configureStandby(i,id,&g);return {};
    }
    return "Проверьте выбранный протокол.";
}

