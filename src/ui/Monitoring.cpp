#include "Bridge.h"

namespace {
bool allowedGroup(QString s){
    static const QRegularExpression allowed(R"(\A[A-Za-z0-9._-]{1,32}\z)");
    return allowed.match(s).hasMatch();
}
bool destination(Ipv4 ip){
    return ip.octet(0)>0&&ip.octet(0)!=127&&ip.octet(0)<224;
}
Map pointInfo(const snmp::Point& v){
    return {{"time",double(v.when)/SEC},{"ok",v.valid},{"in",v.inBps},{"out",v.outBps}};
}
}
snmp::Service* Device::monitoring(){
    if(monitor)return monitor.get();
    auto h=host();
    if(auto swt=sw()){
        if(!svi){
            Mac mac=node->ports[0]->mac;mac.b.back()=246;
            svi=std::make_unique<Management>(*swt,mac);
        }
        h=&svi->host;
    }
    if(h){
        h->wireStacks();
        monitor=std::make_unique<snmp::Service>(*node,*h->eng,h->udp,[h](Ipv4 dst){return h->sourceFor(dst);});
    }else if(auto r=router()){
        r->wireServices();
        monitor=std::make_unique<snmp::Service>(*node,*r->eng,r->udp,[r](Ipv4 dst){return r->sourceFor(dst);});
    }
    if(monitor)monitor->mtuOf=[this](int i){
        if(auto h=host();h&&i<h->adapterCount())return h->adapter(i).ipMtu;
        if(auto r=router();r&&i<int(r->ifaces.size()))return r->ipMtu(i);
        return 1500u;
    };
    return monitor.get();
}
Map Device::monitoringInfo(bool detail)const{
    Map m;snmp::AgentOptions c;
    if(monitor)c=monitor->options;
    if(!detail&&!c.enabled&&!c.receiver&&c.community=="lab"&&c.contact.empty()&&c.location.empty()&&
       !c.target.v&&!c.source.v&&!c.prefix&&(!svi||!svi->host.ip.v))return {};
    m={{"enabled",c.enabled},{"receiver",c.receiver},{"community",qs(c.community)},{"contact",qs(c.contact)},
       {"location",qs(c.location)},{"traps",ipText(c.target)},{"allowed",c.prefix?ipText(c.source)+"/"+QString::number(c.prefix):""}};
    if(c.inform)m["inform"]=true;
    if(svi){
        m["ip"]=ipText(svi->host.ip);m["prefix"]=svi->host.prefixLen;m["gateway"]=ipText(svi->host.gateway);m["vlan"]=svi->vlan;
    }
    if(!detail)return m;
    List ports;int i=0;
    for(const auto& p:node->ports)ports<<Map{{"name",qs(p->name)},{"index",++i},{"up",node->carrier(*p)}};
    m["ports"]=ports;
    if(auto s=sw()){
        QStringList ids;
        for(auto& [key,v]:s->vlans)ids<<QString::number(key);
        m["vlans"]=ids;
        if(!svi)m["vlan"]=1;
    }
    if(!monitor)return m;
    auto& a=*monitor;
    m["polling"]=a.polling;m["pending"]=a.pending;m["state"]=qs(a.state);m["good"]=a.good;
    m["interval"]=a.interval;m["index"]=a.ifIndex;m["target"]=ipText(a.target);
    m["accepted"]=qulonglong(a.accepted);m["filtered"]=qulonglong(a.filtered);m["bad"]=qulonglong(a.bad);
    m["confirmed"]=qulonglong(a.confirmed);m["noticeRetries"]=qulonglong(a.noticeRetries);m["expired"]=qulonglong(a.expired);
    m["sent"]=qulonglong(a.sent);m["lost"]=qulonglong(a.lost);m["replies"]=qulonglong(a.replies);
    List points,results,traps;
    for(const auto& p:a.chart)points<<pointInfo(p);
    if(!a.chart.empty()){
        auto& p=a.chart.back();
        Map current=pointInfo(p);
        current["name"]=qs(p.name);current["host"]=qs(p.host);current["uptime"]=qint64(p.uptime/100);
        current["ports"]=int(p.ports);current["admin"]=p.admin;current["oper"]=p.oper;
        current["mbps"]=int(p.mbps);current["rx"]=QString::number(p.rx);current["tx"]=QString::number(p.tx);
        current["errors"]=p.errors;current["discards"]=p.discards;current["failed"]=p.retriesFailed;
        current["broadcast"]=QString::number(p.broadcastIn);current["multicast"]=QString::number(p.multicastIn);
        current["mtu"]=p.mtu;
        m["latest"]=current;
    }
    for(auto& field:a.results){
        auto name=qs(snmp::label(field.name));
        auto text=name.startsWith("ifPhysAddress")?QString::fromLatin1(QByteArray::fromStdString(field.value.bytes).toHex(':')):qs(field.value.show());
        results<<Map{{"name",name},{"oid",qs(snmp::dotted(field.name))},{"value",text},{"end",field.value.tag==snmp::End}};
    }
    for(const auto& t:a.notices)traps<<Map{{"time",double(t.when)/SEC},{"address",ipText(t.peer)},{"kind",t.kind},{"inform",t.inform},{"index",t.index},{"port",qs(t.name)}};
    m["results"]=results;m["samples"]=points;m["notices"]=traps;
    return m;
}
Map Bridge::monitoringInfo(int id)const{
    auto d=net_->get(id);return d?d->monitoringInfo(true):Map{};
}
QString Device::setMonitoring(const Map& o){
    auto action=str(o,"action");using namespace snmp;
    if(action=="stop"||action=="clear"){
        if(monitor){if(action=="stop")monitor->stop();else monitor->notices.clear();}
        return {};
    }
    if(action=="settings"){
        auto c=monitor?monitor->options:AgentOptions{};
        if(o.contains("enabled"))c.enabled=flag(o,"enabled");
        if(o.contains("inform"))c.inform=flag(o,"inform");
        if(o.contains("receiver"))c.receiver=flag(o,"receiver");
        if(o.contains("location"))c.location=str(o,"location").toStdString();
        if(o.contains("contact"))c.contact=str(o,"contact").toStdString();
        if(c.location.size()>96||c.contact.size()>96)return "Сократите место и контакт до 96 байт каждый.";
        if(o.contains("community"))c.community=str(o,"community").toStdString();
        if(!allowedGroup(qs(c.community)))return "В имени группы допустимы до 32 латинских букв, цифры и знаки . _ -";
        if(o.contains("traps")){
            auto endpoint=str(o,"traps");c.target=address(endpoint);
            if(!endpoint.isEmpty()&&!destination(c.target))return "Укажите IPv4 получателя уведомлений или оставьте поле пустым.";
        }
        if(o.contains("allowed")){
            auto allowed=str(o,"allowed");
            c.source={};c.prefix=0;
            if(!allowed.isEmpty()){
                bool ok=true;
                auto network=Ipv4::parse(allowed.section('/',0,0).toStdString());
                int prefix=allowed.contains('/')?allowed.section('/',1).toInt(&ok):32;
                if(!network||!ok||prefix<0||prefix>32)return "Укажите IPv4 или сеть источника, например 10.1.0.0/24.";
                c.source=Ipv4(network->v&maskBits(prefix));c.prefix=prefix;
            }
        }
        if(auto s=sw()){
            auto ip=o.contains("ip")?str(o,"ip"):svi?ipText(svi->host.ip):QString();
            auto gw=o.contains("gateway")?str(o,"gateway"):svi?ipText(svi->host.gateway):QString();
            auto vlan=num(o,"vlan",svi?svi->vlan:1),prefix=num(o,"prefix",svi?svi->host.prefixLen:24);
            auto addr=address(ip),via=address(gw);
            if(vlan<1||vlan>4094||!s->vlans.count(vlan))return "Выберите существующую VLAN управления.";
            if(prefix<1||prefix>30)return "Для интерфейса управления задайте префикс от 1 до 30.";
            auto usable=[&](Ipv4 value){
                auto host=value.v&~maskBits(prefix);
                return destination(value)&&host&&host!=~maskBits(prefix);
            };
            if((c.enabled||c.receiver||!ip.isEmpty())&&!usable(addr))return "Назначьте интерфейсу управления свободный IPv4 в выбранной VLAN.";
            if(!gw.isEmpty()&&(!usable(via)||addr==via||((via.v^addr.v)&maskBits(prefix))))return "Укажите шлюз в той же сети, что и интерфейс управления.";
            monitoring();svi->configure(uint16_t(vlan),addr,prefix,via);
        }
        auto a=monitoring();if(!a)return "У устройства нет интерфейса управления.";
        a->configure(c);return {};
    }
    if(!node->powered)return "Включите питание устройства.";
    if(sw()&&(!svi||!svi->host.ip.v))return "Сначала укажите адрес управления на вкладке «Агент».";
    auto dst=address(str(o,"address"));auto group=str(o,"group");
    if(!destination(dst))return "Укажите IPv4 опрашиваемого узла.";
    if(!allowedGroup(group))return "Укажите имя группы, как на агенте.";
    if(action=="start"){
        if(!monitoring()->start(dst,group.toStdString(),num(o,"index",-1),num(o,"interval",-1)))return "Номер интерфейса начинается с 1. Задайте интервал от 1 до 3600 секунд.";
        return {};
    }
    if(action=="query"){
        int method=num(o,"method",-1);
        auto path=oid(str(o,"oid").toStdString());
        if(method<0||method>3||path.empty())return "Проверьте тип запроса и OID. Для имени узла введите 1.3.6.1.2.1.1.5.0";
        if(method==3){
            if(!monitoring()->walk(dst,group.toStdString(),path,num(o,"rows",16)))
                return "Задайте от 1 до 64 строк на один запрос.";
            return {};
        }
        if(!monitoring()->query(dst,group.toStdString(),path,method==0?Get:method==1?GetNext:Bulk,num(o,"rows",10)))
            return "Для GetBulk выберите от 1 до 64 строк.";
        return {};
    }
    return "Неизвестный режим SNMP.";
}
