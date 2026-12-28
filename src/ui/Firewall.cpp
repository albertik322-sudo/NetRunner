#include "Bridge.h"
#include <QHostAddress>

namespace {
QString normalFirewallAddress(const QString& text) {
    if(text.isEmpty())return {};
    if(text.contains(':')){
        QHostAddress a(text);
        if(a.protocol()==QAbstractSocket::IPv6Protocol&&!a.isMulticast()&&a.scopeId().isEmpty()&&a!=QHostAddress::AnyIPv6)return a.toString();
    }else if(auto ip=Ipv4::parse(text.toStdString());ip&&ip->v&&(ip->v>>28)<14)return qs(ip->str());
    return {};
}
QString normalFirewallField(const QString& text){
    if(!text.contains('/'))return normalFirewallAddress(text);
    fw::Prefix value;
    if(!value.configure(text.toStdString()))return {};
    return qs(value.ipv6?value.network6.str():value.network.str())+"/"+QString::number(value.bits);
}
bool serviceRule(int proto,int port) {
    if(proto==6||proto==17)return port>=0&&port<=65535;
    return (proto==0||proto==1||proto==47||proto==50)&&port==0;
}
}
Map Device::screenInfo(bool detail)const{
    auto r=router();if(!r)return {};
    auto& screen=r->firewall;
    Map bindings;
    for(auto& [idx,z]:screen.zones)
        if(idx>=0&&idx<int(r->ports.size()))bindings[qs(r->ports[idx]->name)]=z;
    List rules;
    for(auto& rule:screen.rules){
        Map view{{"from",rule.from},{"to",rule.to},{"source",qs(rule.source)},{"target",qs(rule.target)},
                 {"proto",rule.proto},{"port",rule.port},{"action",rule.action}};
        if(rule.portEnd)view["portEnd"]=rule.portEnd;
        if(rule.tftp)view["tftp"]=true;
        if(detail)view["hits"]=qulonglong(rule.count);
        rules.append(view);
    }
    Map m{{"enabled",screen.enabled},{"zones",bindings},{"rules",rules}};
    auto t=screen.timeouts;
    if(detail||screen.maxSessions!=fw::Screen::limit||!(t==fw::Timeouts{}))
        m["timers"]=Map{{"handshake",t.handshake},{"open",t.open},{"closing",t.closing},{"udp",t.udp},
                         {"exchange",t.exchange},{"icmp",t.icmp},{"limit",int(screen.maxSessions)}};
    if(!detail)return m;
    auto now=r->eng->now();screen.expire(now);
    List ports,sessions,events;
    for(size_t i=0;i<r->ports.size();++i)
        ports<<Map{{"name",qs(r->ports[i]->name)},{"zone",r->securityZone(int(i))},{"up",r->online(int(i))},
                   {"ip",ipText(r->ifaces[i].ip)},{"inherits",r->ifaces[i].parent>=0&&!screen.zones.count(int(i))}};
    for(auto& [k,c]:screen.sessions){
        sessions<<Map{{"rule",c.rule+1},{"flow",qs(k.text())},{"state",QString::fromUtf8(c.text())},{"tx",qulonglong(c.sent)},
                      {"rx",qulonglong(c.received)},{"seconds",int((c.expires-now+SEC-1)/SEC)}};
        if(sessions.size()>=64)break;
    }
    for(auto& e:screen.events)
        events<<Map{{"rule",e.rule+1},{"flow",qs(e.key.text())},{"pass",e.pass},{"reason",qs(e.reason)},{"repeat",e.repeat},
                    {"from",e.key.src.zone},{"to",e.key.dst.zone},{"time",double(e.when)/SEC}};
    m["transfers"]=qulonglong(screen.relatedTransfers);m["expired"]=qulonglong(screen.expired);
    m["ports"]=ports;m["sessions"]=sessions;m["events"]=events;m["total"]=int(screen.sessions.size());
    m["allowed"]=qulonglong(screen.allowed);m["blocked"]=qulonglong(screen.blocked);m["answers"]=qulonglong(screen.answers);
    return m;
}
Map Bridge::firewallInfo(int id)const{
    auto d=net_->get(id);return d?d->screenInfo(true):Map{};
}
QString Device::setScreen(const Map& o){
    auto r=router();if(!r)return "Выберите межсетевой экран или маршрутизатор.";
    if(str(o,"op")=="firewall"){
        if(flag(o,"clear")){r->firewall.clear();return {};}
        if(flag(o,"defaults")){r->firewall.defaults();return {};}
    }
    if(o.value("enabled").typeId()!=QMetaType::Bool||o.value("rules").typeId()!=QMetaType::QVariantList||
       o.value("zones").typeId()!=QMetaType::QVariantMap)return "Укажите зоны и список правил.";
    auto rules=o["rules"].toList();
    auto zones=o["zones"].toMap();
    if(rules.size()>128||zones.size()>int(r->ports.size()))return "Допустимо до 128 правил и по одной зоне на порт.";
    fw::Screen next;
    next.enabled=flag(o,"enabled");
    if(o.contains("timers")){
        if(o["timers"].typeId()!=QMetaType::QVariantMap)return "Проверьте параметры отслеживания сеансов.";
        const auto values=o["timers"].toMap();
        auto& t=next.timeouts;
        for(auto pair:{std::pair<QString,uint32_t*>{"handshake",&t.handshake},{"open",&t.open},{"closing",&t.closing},
                       {"udp",&t.udp},{"exchange",&t.exchange},{"icmp",&t.icmp}}){
            if(!values.contains(pair.first))continue;
            int value=num(values,pair.first,-1);
            if(value<1||value>604800)return "Укажите время ожидания от 1 до 604800 секунд.";
            *pair.second=uint32_t(value);
        }
        int count=values.contains("limit")?num(values,"limit",-1):fw::Screen::limit;
        if(count<1||count>fw::Screen::limit)return "Допустимо от 1 до 4096 одновременных сеансов.";
        next.maxSessions=size_t(count);
    }else if(str(o,"op")=="firewall"){
        next.timeouts=r->firewall.timeouts;next.maxSessions=r->firewall.maxSessions;
    }
    for(auto it=zones.constBegin();it!=zones.constEnd();++it){
        int i=portIndex(*node,it.key().toStdString()),z=num(zones,it.key(),-1);
        if(i<0||it.key()!=qs(node->ports[i]->name)||z<0||z>fw::Guest)return "Проверьте имя порта и его зону.";
        next.zones[i]=z;
    }
    for(auto& raw:rules){
        auto v=raw.toMap();
        fw::Rule rule;
        rule.from=num(v,"from",-1);rule.to=num(v,"to",-1);
        rule.proto=num(v,"proto",-1);rule.port=num(v,"port",0);rule.action=num(v,"action",-1);
        if(rule.from<1||rule.from>fw::Guest||rule.to<1||rule.to>fw::Guest||rule.action<0||rule.action>fw::Drop)
            return "Проверьте зоны и действие правила.";
        if(!serviceRule(rule.proto,rule.port)||(v.contains("port")&&num(v,"port",-1)<0))
            return "Порт от 1 до 65535 задаётся только для TCP или UDP. Ноль означает все порты.";
        if(rule.action==fw::Inspect&&(rule.proto==47||rule.proto==50))
            return "Для ESP и GRE выберите разрешение без отслеживания или запрет.";
        rule.portEnd=v.contains("portEnd")?num(v,"portEnd",-1):0;
        if(v.contains("tftp")&&v.value("tftp").typeId()!=QMetaType::Bool)return "Проверьте параметр TFTP в правиле.";
        rule.tftp=flag(v,"tftp");
        auto s=str(v,"source"),t=str(v,"target"),src=normalFirewallField(s),dst=normalFirewallField(t);
        if((!s.isEmpty()&&src.isEmpty())||(!t.isEmpty()&&dst.isEmpty())||
           (!src.isEmpty()&&!dst.isEmpty()&&src.contains(':')!=dst.contains(':')))
            return "Укажите адреса или сети одной версии IP. Для подсети укажите её первый адрес и префикс, например 10.1.0.0/24.";
        for(auto name:{"source","target"})if(v.contains(name)&&v.value(name).typeId()!=QMetaType::QString)
            return "Адрес в правиле должен быть строкой.";
        rule.source=src.toStdString();rule.target=dst.toStdString();
        if(!rule.compile())return rule.tftp?"Отслеживание TFTP доступно для правила с ответом на UDP-порт 69.":
            "Для TCP или UDP укажите один порт или диапазон от 1 до 65535 в возрастающем порядке.";
        next.rules.push_back(rule);
    }
    r->firewall=std::move(next);return {};
}
Map Bridge::firewallTest(int id,const Map& o)const{
    auto d=net_->get(id);if(!d||!d->router())return {};
    auto& filter=d->router()->firewall;
    auto src=normalFirewallAddress(str(o,"source")),dst=normalFirewallAddress(str(o,"target"));
    bool v6=src.contains(':');
    int a=num(o,"from"),b=num(o,"to"),proto=num(o,"proto"),port=num(o,"port",-1),sport=num(o,"sport",50000);
    if(src.isEmpty()||dst.isEmpty()||v6!=dst.contains(':')||a<1||a>fw::Guest||b<1||b>fw::Guest||
       !proto||!serviceRule(proto,port)||((proto==6||proto==17)&&(!port||sport<1||sport>65535)))return {{"error","Проверьте адреса узлов и порт назначения."}};
    fw::Flow flow;
    if(v6&&proto==1)proto=58;
    flow.key={proto,{a,src.toStdString(),uint16_t(port?sport:0)},{b,dst.toStdString(),uint16_t(port)}};
    if(proto==6)flow.flags=TCP_SYN;
    if(proto==1||proto==58)flow.type=v6?128:8;
    auto result=filter.decide(flow,net_->engine.now());
    return {{"rule",result.rule+1},{"allowed",result.allow},{"result",qs(filter.explain(result))},
            {"tracked",result.change.has_value()}};
}
