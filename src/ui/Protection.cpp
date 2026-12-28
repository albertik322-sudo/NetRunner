#include "Bridge.h"
#include "GuardTrial.h"

Map Device::protectionState()const{
    Map result;auto s=sw();if(!s||type!="switch")return result;
    s->expireBindings();
    List snooped,inspected,bindings,events;QStringList vlans;
    for(auto& [id,v]:s->vlans)vlans<<QString::number(id);
    for(auto id:s->snoopVlans)if(s->snooping)snooped<<int(id);
    for(auto id:s->inspectVlans)inspected<<int(id);
    auto now=s->eng?s->eng->now():0;
    for(auto& [_,b]:s->bindings){
        if(bindings.size()>=256)break;
        bindings<<Map{{"mac",qs(b.mac.str())},{"ip",ipText(b.ip)},{"vlan",b.vlan},{"port",qs(b.port->name)},
                      {"fixed",!b.expires},{"seconds",qulonglong(b.expires?(b.expires-now)/SEC:0)}};
    }
    for(auto i=s->guardLog.rbegin();i!=s->guardLog.rend();++i)
        events<<Map{{"at",QString::number(double(i->when)/SEC,'f',2)},{"port",qs(i->port)},{"vlan",i->vlan},
                    {"feature",qs(i->feature)},{"detail",qs(i->detail)},{"count",qulonglong(i->count)}};
    QStringList recovery;
    for(const auto& type:s->recover)recovery<<qs(type);
    return {{"circuit",s->addCircuit},{"stamps",qulonglong(s->circuitAdds)},{"returns",qulonglong(s->circuitReturns)},
        {"skips",qulonglong(s->circuitSkipped)},{"validation",s->arpChecks},{"recovery",recovery},{"interval",s->recoveryTime},
        {"vlans",vlans},{"dhcp",snooped},{"dai",inspected},{"entries",bindings},{"total",int(s->bindings.size())},{"events",events}};
}
QString Device::protect(const Map& v){
    auto s=sw();if(!s||type!="switch")return "Выберите коммутатор.";
    int index=portIndex(*s,str(v,"port").toStdString());if(index<0)return "Выберите порт коммутатора.";
    auto p=s->ports[index].get();
    auto mode=str(v,"mode");int id=num(v,"vlan",-1);
    if(mode=="recover"){
        if(!s->recoverPort(p))return "У этого порта нет активной блокировки. Обновите список.";
        return {};
    }
    if(id<1||id>4094||!s->vlans.count(id))return "Добавьте эту VLAN или выберите существующую.";
    if(mode=="binding"){
        auto mac=Mac::parse(str(v,"mac").toStdString());
        if(!mac||qs(mac->str())!=str(v,"mac").toLower())return "Введите MAC в формате 02:00:00:00:00:01.";
        auto ip=address(str(v,"ip"));if(!bgp::unicast(ip))return "Введите IPv4 узла.";
        s->expireBindings();
        if(!flag(v,"remove")&&s->bindings.count(SwitchL2::macKey(id,*mac)))
            return "Для этого MAC уже есть запись в VLAN. Проверьте текущую привязку.";
        if(!s->setBinding(p,*mac,ip,uint16_t(id),flag(v,"remove")))return "Этот адрес занят или привязка уже изменилась.";
        return {};
    }
    if(mode!="policy")return "Выберите действие с защитой.";
    auto cfg=s->portCfg[p];
    if(v.contains("dhcpTrusted"))cfg.dhcpTrusted=flag(v,"dhcpTrusted");
    if(v.contains("arpTrusted"))cfg.arpTrusted=flag(v,"arpTrusted");
    if(v.contains("source"))cfg.sourceGuard=flag(v,"source");
    if(v.contains("bpdu"))cfg.guard=flag(v,"bpdu");
    if(v.contains("rate")){
        int n=num(v,"rate",-1);if(n<0||n>10000000)return "Лимит от 1 до 10 000 000 кадров в секунду. Ноль отключает ограничение.";
        cfg.stormPps=uint32_t(n);
    }
    if(v.contains("dhcpLimit")){
        int n=num(v,"dhcpLimit",-1);
        if(n<0||n>2048)return "Укажите от 1 до 2048 пакетов DHCP в секунду или 0 без лимита.";
        cfg.dhcpPps=unsigned(n);
    }
    if(v.contains("daiLimit")){
        int n=num(v,"daiLimit",-2);
        if(n< -1||n>2048)return "Для ARP выберите автоматический лимит, от 1 до 2048 пакетов в секунду или 0 без лимита.";
        cfg.daiPps=n;
    }
    int checks=v.contains("validation")?num(v,"validation",-1):s->arpChecks;
    if(checks<0||checks>7)return "Проверьте флаги проверки ARP.";
    int interval=v.contains("interval")?num(v,"interval",-1):s->recoveryTime;
    if(interval<30||interval>86400)return "Интервал повторного включения от 30 до 86 400 секунд.";
    auto recover=s->recover;
    if(v.contains("recovery")){
        recover.clear();
        for(const auto& name:v.value("recovery").toStringList()){
            if(!s->recoveryCauses().count(name.toStdString()))return "Выберите причину блокировки из списка.";
            recover.insert(name.toStdString());
        }
    }
    if(v.contains("circuit"))s->addCircuit=flag(v,"circuit");
    s->arpChecks=checks;
    s->recoveryPolicy(recover,interval);
    auto& old=s->portCfg[p];
    if(cfg.dhcpPps!=old.dhcpPps)s->dhcpMeter.erase(p);
    if(cfg.daiPps!=old.daiPps||cfg.arpTrusted!=old.arpTrusted)s->arpMeter.erase(p);
    if(v.contains("snooping")){
        if(flag(v,"snooping")){s->snoopVlans.insert(uint16_t(id));s->snooping=true;}
        else {s->snoopVlans.erase(uint16_t(id));if(s->snoopVlans.empty())s->snooping=false;}
    }
    if(v.contains("dai")){
        if(flag(v,"dai"))s->inspectVlans.insert(uint16_t(id));else s->inspectVlans.erase(uint16_t(id));
    }
    s->portCfg[p]=cfg;s->expireBindings();return {};
}

List Bridge::guardTest(int id,QString port)const{
    auto d=net_->get(id);if(!d||!d->sw()||d->type!="switch")return {};
    auto s=d->sw();int i=portIndex(*s,port.toStdString());if(i<0)return {};
    auto p=s->ports.at(i).get();
    struct Scenario {AccessTest kind;QString name,why,fix;};
    const Scenario list[]={
        {AccessTest::ExtraServer,"Посторонний DHCP","К порту подключили ещё один сервер выдачи адресов.","Включите DHCP Snooping для VLAN. Доверяйте только порту настоящего сервера."},
        {AccessTest::UnboundArp,"Неверная запись ARP","Устройство объявило адрес без привязки к своему MAC и порту.","Включите DAI после настройки привязок DHCP или добавьте статические записи."},
        {AccessTest::UnboundIp,"Чужой адрес отправителя","Станция передаёт IPv4 с адреса, который ей не назначали.","Примените IP Source Guard на порту клиента. Легальному узлу нужна привязка."},
        {AccessTest::Burst,"Всплеск Broadcast","За 0,64 с станция пытается передать 64 широковещательных кадра ARP.","Для опыта поставьте лимит 16 кадров/с. Проверьте, что обычный трафик проходит."},
        {AccessTest::ExtraSwitch,"Лишний коммутатор","На пользовательском порту появился управляющий кадр STP.","На клиентском порту можно включить BPDU Guard. На соединениях между коммутаторами BPDU нужны."}
    };
    List result;
    for(auto& item:list){
        auto r=checkAccess(*s,p,item.kind);
        if(!r.offered)return {};
        result<<Map{{"name",item.name},{"reason",item.why},{"action",item.fix},{"mechanism",qs(r.mechanism)},
                    {"offered",r.offered},{"passed",r.passed},{"stopped",r.stopped},{"limited",r.limited}};
    }
    return result;
}
