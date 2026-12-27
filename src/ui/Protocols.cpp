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
        groups<<Map{{"port",qs(r->ports[key.first]->name)},{"group",key.second},{"vip",ipText(g.vip)},
                    {"priority",g.priority},{"effective",r->standbyPriority(g)},{"preempt",g.preempt},
                    {"hello",g.hello},{"hold",g.hold},{"track",g.track<0?QString{}:qs(r->ports[g.track]->name)},
                    {"decrement",g.decrement},{"role",qs(hsrp::roleName(g.state))},
                    {"active",ipText(g.active)},{"backup",ipText(g.backup)},{"conflict",ipText(g.disagreement)},
                    {"ip",ipText(ip)},{"vmac",qs(hsrp::virtualMac(key.second).str())}};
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
        if(i<0||id<0||id>255)return "Выберите интерфейс и укажите номер группы от 0 до 255.";
        auto it=r->standby.find({i,id});
        if(flag(v,"remove")){
            if(it==r->standby.end())return "На этом порту нет такой группы.";
            r->configureStandby(i,id,nullptr);return {};
        }
        if(it==r->standby.end()&&r->standby.size()>=256)return "На устройстве уже 256 групп.";
        auto g=it!=r->standby.end()?it->second:hsrp::Group{};
        g.vip=address(str(v,"vip"));
        g.priority=num(v,"priority",v.contains("priority")?-1:100);g.preempt=flag(v,"preempt");
        g.hello=num(v,"hello",v.contains("hello")?-1:3);g.hold=num(v,"hold",v.contains("hold")?-1:10);
        auto track=str(v,"track");
        g.track=track.isEmpty()?-1:portIndex(*r,track.toStdString());
        g.decrement=num(v,"decrement",v.contains("decrement")?-1:10);
        if(g.priority<0||g.priority>255)return "Приоритет выбирают от 0 до 255.";
        if(g.hello<1||g.hold<=g.hello||g.hold>255)return "Укажите время в секундах до 255. Hold должен быть больше Hello.";
        if(!track.isEmpty()&&(g.track<0||g.track==i||r->ifaces[g.track].parent>=0||g.decrement<1||g.decrement>255))
            return "Для слежения нужен другой физический порт и снижение от 1 до 255.";
        auto& in=r->ifaces[i];
        if(!in.vrf.empty())return "Для HSRP выберите порт в общей таблице.";
        if(!in.ip.v)return "Сначала назначьте собственный адрес во вкладке «Порты».";
        if(!g.vip.v||g.vip.v>=0xe0000000||((g.vip.v^in.ip.v)&in.mask.v)||
           !(g.vip.v&~in.mask.v)||(g.vip.v&~in.mask.v)==~in.mask.v)return "Укажите свободный адрес в той же подсети, что и у порта.";
        for(auto& iface:r->ifaces)if(iface.ip==g.vip)return "Этот адрес занят физическим интерфейсом.";
        for(auto& [key,g2]:r->standby)if(key!=Router::StandbyKey{i,id}&&g.vip==g2.vip)return "На устройстве уже есть группа с этим адресом.";
        r->configureStandby(i,id,&g);return {};
    }
    return "Проверьте выбранный протокол.";
}

