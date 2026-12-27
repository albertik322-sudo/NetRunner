#include "Network.h"
#include <QUrl>
#include <cmath>

namespace {
Mac localMac(int id,int index){
    return Mac{{2,0x1a,uint8_t(id>>16),uint8_t(id>>8),uint8_t(id),uint8_t(index)}};
}
bool validPoint(double x,double y){
    return std::isfinite(x)&&std::isfinite(y)&&std::abs(x)<=50000&&std::abs(y)<=50000;
}
QString state(Port* p){
    if(p->radio&&p->link&&!p->link->authorized)return "joining";
    if(!p->owner->carrier(*p))return "down";
    if(auto sw=dynamic_cast<SwitchL2*>(p->owner)){
        if(!sw->selected(p))return "pending";
        if(sw->stpEnabled)return stpStateName(sw->stpState.at(p));
    }
    return "forwarding";
}
QString fieldError(const QString& s,int prefix){
    auto ip=Ipv4::parse(s.toStdString());
    if(!ip||!ip->octet(0)||ip->octet(0)>=224||ip->octet(0)==127)
        return "Введите IPv4 узла, например 192.168.10.2.";
    uint32_t mask=maskBits(prefix);
    if(prefix<31 && (ip->v&~mask)==0)return "Это адрес сети. Выберите первый доступный адрес узла.";
    if(prefix<31 && (ip->v&~mask)==~mask)return "Это широковещательный адрес. Возьмите адрес на единицу меньше.";
    return {};
}
bool dnsName(const QString& s){
    static const QRegularExpression re(R"(^[A-Za-z0-9_][A-Za-z0-9_.-]{0,251}$)");
    if(!re.match(s).hasMatch())return false;
    for(auto part:s.split('.'))if(part.isEmpty()||part.size()>63)return false;
    return true;
}
}
QString portState(Port* p){return state(p);}
bool Network::validName(const QString& name){
    static const QRegularExpression re(R"(^[\p{L}\d][\p{L}\d_.-]{0,30}$)");
    return re.match(name).hasMatch()&&name.toUtf8().size()<=90&&!name.contains('\n');
}
int Network::allocate(int custom){
    int i=custom?custom:next;
    if(i<=0||i>0xffffff||devices.count(i)||cables.count(i))return -1;
    for(auto& note:notes)if(num(note.toMap(),"id")==i)return -1;
    for(auto& w:walls)if(num(w.toMap(),"id")==i)return -1;
    next=std::max(next,i+1);return i;
}
void Device::append(const QString& line){
    if(line.isEmpty())return;
    if(!console.isEmpty()&&!console.endsWith('\n'))console+='\n';
    console+=line;
    if(console.size()>64000)console=console.right(56000);
}
void Device::addModule(){
    ++modules;
    auto name="Fa"+std::to_string(modules)+"/0";
    auto p=host()?host()->addAdapter():sw()?sw()->addSwitchPort(name):router()->addIface(name);
    p->mac=localMac(id,200+modules);
}
int Network::add(QString type,double x,double y,int custom){
    if(devices.size()>=2048||!validPoint(x,y))return fail("Проверьте координаты и число устройств.");
    int i=allocate(custom);if(i<1)return fail("Повторяется номер устройства.");
    Device d;d.id=i;d.type=type;
    QString label;
    if(type=="pc"||type=="server"||d.radioClient()){
        bool server=type=="server";
        auto h=std::make_unique<Host>(server?Node::Kind::Server:Node::Kind::Pc);
        h->eng=&engine;d.node=std::move(h);
        label=server?"Сервер":type=="pc"?"ПК":type=="printer"?"Принтер":type=="camera"?"Камера":
              type=="phone"?"Телефон":type=="iot"?"Датчик":"Ноутбук";
    }else if(type=="router"||type=="firewall"){
        auto r=std::make_unique<Router>();r->eng=&engine;r->tunnelKeys=tunnelKeys;
        for(int p=0;p<4;++p)r->addIface("Gi0/"+std::to_string(p),1000000000);
        for(auto& port:r->ports)port->up=false;
        if(type=="firewall")r->firewall.defaults();
        d.node=std::move(r);label=type=="firewall"?"FW":"R";
    }else if(type=="ap"){
        auto sw=std::make_unique<SwitchL2>();sw->eng=&engine;sw->stpEnabled=false;
        sw->addSwitchPort("Gi0/0",1000000000);
        for(int p=1;p<=16;++p)sw->addSwitchPort("WiFi"+std::to_string(p),54000000)->radio=true;
        d.node=std::move(sw);label="AP";d.radio.enabled=true;d.radio.ssid="NetRunner-"+QString::number(i);
    }else if(type=="switch"){
        auto sw=std::make_unique<SwitchL2>();sw->eng=&engine;
        for(int p=1;p<=8;++p)sw->addSwitchPort("Fa0/"+std::to_string(p));
        for(int p=1;p<=2;++p)sw->addSwitchPort("Gi0/"+std::to_string(p),1000000000);
        d.node=std::move(sw);label="SW";
    }else return fail("Неизвестный тип устройства.");
    d.node->x=x;d.node->y=y;d.node->hostname=(label+QString::number(i)).toStdString();
    int idx=0;for(auto& p:d.node->ports)p->mac=localMac(i,++idx);
    if(d.radioClient())d.radio.band=0;
    auto& dev=devices[i];dev=std::move(d);
    auto logger=[&dev](const std::string& line){dev.append(qs(line));};
    if(auto h=dev.host()){h->log=logger;if(dev.accessory())dev.attachStation();}
    else if(type=="ap"){dev.sw()->log=logger;}
    else{
        dev.cli=std::make_unique<Cli>();
        if(auto r=dev.router()){r->log=logger;setupRouterCli(*dev.cli,*r);}
        if(auto sw=dev.sw()){sw->log=logger;setupSwitchCli(*dev.cli,*sw);sw->boot(engine);}
    }
    return i;
}
int Network::note(QString body,double x,double y,int custom,double w,double h){
    if(!validPoint(x,y)||((w>0||h>0)&&(w<100||h<80))||body.trimmed().isEmpty()||body.size()>300||notes.size()>=512 ||
       !std::isfinite(w)||!std::isfinite(h)||w<0||h<0||w>5000||h>5000)return fail("Проверьте текст или размер заметки.");
    int id=allocate(custom);if(id<1)return fail("Неверный номер заметки.");
    notes<<Map{{"id",id},{"text",body},{"x",x},{"y",y},{"w",w},{"h",h}};return id;
}
void Network::linksChanged(int id){
    auto d=get(id);if(!d)return;
    if(auto sw=d->sw())sw->linksChanged();
    if(auto r=d->router()){
        r->refreshRoutingLinks();
        for(auto& in:r->ifaces){in.arp.clear();in.arpPending.clear();}
        r->waiters.clear();
    }
    if(auto h=d->host())h->linksChanged();
    if(d->ipv6)d->ipv6->linksChanged();
    if(d->monitor)d->monitor->linksChanged();
}
int Network::link(int a,QString pa,int b,QString pb,QString kind,int custom,double length,bool fixed){
    if(!get(a)||!get(b)||a==b)return fail("Укажите два разных устройства.");
    if(cables.size()>=4096)return fail("В схеме уже 4096 линий.");
    if(length<1||length>100||!std::isfinite(length))return fail("Длина медной линии должна быть от 1 до 100 м.");
    auto freePort=[](Device* d,const QString& name)->Port*{
        for(auto& p:d->node->ports){
            if(p->radio||(!name.isEmpty()&&qs(p->name)!=name))continue;
            if(auto r=d->router();r && r->ifaces[r->ifIndexOf(*p)].parent>=0)continue;
            if(!p->link)return p.get();
        }
        return nullptr;
    };
    auto p=freePort(get(a),pa),q=freePort(get(b),pb);
    if(!p||!q)return fail("Нет свободного порта. Выберите другой порт или установите модуль.");
    bool cross=bool(get(a)->sw())==bool(get(b)->sw());
    QString expected=cross?"cross":"straight";
    if(kind!="auto"&&kind!=expected)return fail(cross?"Для этих портов выберите кроссовый кабель или «Авто».":"Здесь нужен прямой кабель. Можно выбрать «Авто».");
    int id=allocate(custom);if(id<1)return fail("Повторяется номер кабеля.");
    auto& c=cables[id];c.id=id;c.a=a;c.b=b;c.kind=expected;
    c.link=net::connect(p,q);c.link->lengthM=length;
    // v1 projects had a five-metre default. Other lengths were individually
    // specified (including the unequal DHCP paths in the clinic exercise).
    c.fixed=fixed||length!=5.;
    c.measure();
    attachCapture(c);
    linksChanged(a);linksChanged(b);return id;
}
void Cable::measure(){
    if(fixed||kind=="wifi")return;
    const auto p=link->end[0]->owner,q=link->end[1]->owner;
    link->lengthM=std::hypot(p->x-q->x,p->y-q->y)/10.;
}
bool Network::setCableLength(int id,bool fixed,double length){
    auto it=cables.find(id);
    if(it==cables.end()||it->second.kind=="wifi"){fail("Выберите проводную линию.");return false;}
    if(fixed&&(!std::isfinite(length)||length<1||length>100)){fail("Введите длину от 1 до 100 м.");return false;}
    auto& line=it->second;
    line.fixed=fixed;
    if(fixed)line.link->lengthM=length;
    else line.measure();
    return true;
}
void Network::flushLine(Cable& line){
    line.link->flush();
    if(interrupted)interrupted(line.id);
}
void Network::peerChanged(int id,Link* link){
    if(!link)return;
    for(auto& [_,line]:cables)if(line.link.get()==link){
        flushLine(line);
        linksChanged(line.a==id?line.b:line.a);break;
    }
}
bool Network::lineStatus(int id,bool enabled){
    auto it=cables.find(id);
    if(it==cables.end()||it->second.kind=="wifi"){fail("Выберите проводную линию.");return false;}
    auto& line=it->second;
    if(line.link->signal==enabled)return true;
    line.link->signal=enabled;
    flushLine(line);
    linksChanged(line.a);linksChanged(line.b);
    return true;
}
void Network::attachCapture(Cable& c){
    int id=c.id;
    c.link->observe=[this,id](const FrameSight& s){if(capture)capture(id,s);};
    c.link->delivered=[this,id](uint64_t seq,const std::string& why){if(delivery)delivery(id,seq,why);};
}
void Network::remove(int id){
    if(cables.count(id)){
        auto& c=cables.at(id);
        if(c.kind=="wifi"){detachRadio(id);return;}
        flushLine(c);engine.cancel(c.link.get());
        for(int n=0;n<2;++n){
            auto p=c.link->end[n];p->link=nullptr;p->linkEnd=-1;c.link->detach(n);
        }
        linksChanged(c.a);linksChanged(c.b);cables.erase(id);
    }else if(auto d=get(id)){
        std::vector<int> drop;
        for(auto& [key,c]:cables)if(c.a==id||c.b==id)drop.push_back(key);
        for(int key:drop)remove(key);
        engine.cancel(d->node.get());if(d->host())engine.cancel(&d->host()->tcp);
        devices.erase(id);
    }else{
        for(int j=0;j<walls.size();++j)if(num(walls.at(j).toMap(),"id")==id){walls.removeAt(j);return;}
        for(int j=0;j<notes.size();++j)if(num(notes.at(j).toMap(),"id")==id){notes.removeAt(j);break;}
    }
}
Map Cable::data(bool detail) const{
    auto p=link->end[0],q=link->end[1];
    Map result{{"id",id},{"a",a},{"b",b},{"pa",qs(p->name)},{"pb",qs(q->name)},{"kind",kind}};
    // The positions are authoritative for automatic lengths. Preserve the v1
    // fallback in the document (including its original lesson fingerprint).
    result["length"]=detail||fixed||kind=="wifi"?link->lengthM:5.;
    if(kind!="wifi"){
        if(detail||(link->lengthM==5.&&fixed))result["fixed"]=fixed;
        if(detail)result["propagationNs"]=qulonglong(link->propDelay());
    }
    if(!link->signal)result["cut"]=true;
    if(detail){
        result["left"]=state(p);result["right"]=state(q);
        result["speed"]=int(std::min(p->speed,q->speed)/1000000);
        result["frames"]=qulonglong(p->txFrames+q->txFrames);
        result["bytes"]=qulonglong(p->txBytes+q->txBytes);
    }
    return result;
}
QString Device::running()const{
    if(type=="ap")return "SSID "+radio.ssid+"\n"+(radio.band==60?"6 ГГц":radio.band==50?"5 ГГц":"2,4 ГГц")+"  "+QString::number(radio.width)+" МГц\nКанал "+QString::number(radio.channel)+"\nМощность "+QString::number(radio.power,'f',1)+" дБм\n";
    if(cli)return qs(cli->running());
    auto h=host();
    QString output=name();
    for(int i=0;i<h->adapterCount();++i){
        auto& a=h->adapter(i);
        output+="\n"+qs(h->nic(i).name)+"  "+qs(h->nic(i).mac.str())+"\nIPv4 "+qs(a.ip.str())+"/"+QString::number(a.prefixLen)
           +"\nШлюз "+ipText(a.gateway)+"\nDNS "+ipText(a.dnsServerAddr)+"\nМетрика "+QString::number(a.metric)+"\n";
    }
    return output;
}
#include "SwitchSetup.inc"
#include "Utilities.inc"

QString Device::layerSettings(const Map& v){
    if(str(v,"op")=="switching"&&type=="switch")return switchSettings(*sw(),v);
    if(str(v,"op")=="dot1q"&&router())return taggedInterface(*router(),v);
    return "Проверьте тип устройства.";
}
Map Device::data(bool detail)const{
    Map m{{"id",id},{"type",type},{"name",name()},{"x",node->x},{"y",node->y},{"power",node->powered},{"modules",modules}};
    if(auto h=host()){
        bool hide=h->dhcpClientOn&&!detail;
        m["ip"]=hide?QString(""):ipText(h->ip);m["prefix"]=hide?24:h->prefixLen;
        m["gateway"]=hide?QString(""):ipText(h->gateway);m["dns"]=hide?QString(""):ipText(h->dnsServerAddr);
        m["dhcp"]=h->dhcpClientOn;m["services"]=service;
        if(h->webProxy.profile.mode!=proxy::Mode::Off)m["proxy"]=proxyState(detail);
        if(detail)m["bound"]=h->dhcpClient.state==DhcpClient::State::Bound;
        if(h->metric!=10||detail)m["metric"]=h->metric;
        if(detail)m["primary"]=ipText(h->targetFor());
        if(h->services.clock.peer.v)m["ntpPeer"]=ipText(h->services.clock.peer);
        if(h->adapterCount()>1){
            List adapters;
            for(int j=1;j<h->adapterCount();++j){
                auto& a=h->adapter(j);bool lease=a.dhcpClientOn&&!detail;
                adapters<<Map{{"ip",lease?QString():ipText(a.ip)},{"prefix",lease?24:a.prefixLen},{"dhcp",a.dhcpClientOn},
                              {"gateway",lease?QString():ipText(a.gateway)},{"dns",lease?QString():ipText(a.dnsServerAddr)},{"metric",a.metric}};
            }
            m["adapters"]=adapters;
        }
    }else if(!detail&&cli)m["config"]=running();
    if(detail)if(auto stack=servicesStack())
        m["utilities"]=Map{{"peer",ipText(stack->clock.peer)},{"level",int(stack->clock.master)},{"collector",ipText(stack->collector)}};
    if(auto s=sw();s&&s->vtpRevision)m["vtpRevision"]=s->vtpRevision;
    if(type=="ap"||radioClient())m["radio"]=radio.data(detail);
    if(monitor){auto v=monitoringInfo(false);if(!v.isEmpty())m["monitoring"]=v;}
    if(apps){auto v=applicationInfo(false);if(!v.isEmpty())m["applications"]=v;}
    if(ipv6&&(!ipv6->ports.empty()||!ipv6->statics.empty()||ipv6->forwarding!=bool(router())))m["ipv6"]=ip6Info(false);
    if(accessory())m["equipment"]=stationInfo(false);
    if(auto r=router();r&&(type=="firewall"||r->firewall.enabled||!r->firewall.zones.empty()))m["screen"]=screenInfo(false);
    if(auto stack=servicesStack();stack&&!stack->disk.files.empty()){
        List files;
        for(auto& [key,content]:stack->disk.files){
            Map item{{"name",qs(key)},{"size",int(content.size())}};
            if(!detail)item["bytes"]=QString::fromLatin1(QByteArray::fromStdString(content).toBase64());
            files<<item;
        }
        m["files"]=files;
    }
    if(!detail)return m;
    List ports;int i=0;
    for(auto& pp:node->ports){
        auto p=pp.get();
        Map port{{"name",qs(p->name)},{"mac",qs(p->mac.str())},{"up",p->up},{"used",bool(p->link)},{"state",state(p)},{"speed",int(p->speed/1000000)},{"rx",qulonglong(p->rxFrames)},{"tx",qulonglong(p->txFrames)}};
        port["radio"]=p->radio;
        if(auto h=host()){
            auto& a=h->adapter(i);
            port["ip"]=ipText(a.ip);port["prefix"]=a.prefixLen;port["metric"]=a.metric;
            port["gateway"]=ipText(a.gateway);port["dns"]=ipText(a.dnsServerAddr);
            port["dhcp"]=a.dhcpClientOn;port["bound"]=a.dhcpClient.state==DhcpClient::State::Bound;
            if(a.dhcpClientOn){
                auto& dhcp=a.dhcpClient;
                port["dhcpStage"]=int(dhcp.state);
                port["dhcpServer"]=ipText(dhcp.serverId);
                port["offered"]=ipText(dhcp.offered);
                port["leaseExpiry"]=dhcp.leaseExpiry/double(SEC);
                port["t1"]=dhcp.t1/double(SEC);port["t2"]=dhcp.t2/double(SEC);
                port["retryAt"]=dhcp.retryAt/double(SEC);
            }
        }
        if(p->link){
            auto other=p->link->end[1-p->linkEnd];port["peer"]=qs(other->owner->hostname)+" · "+qs(other->name);
        }
        if(auto r=router()){
            auto& in=r->ifaces[i];port["ip"]=ipText(in.ip);port["prefix"]=in.prefixLen?in.prefixLen:24;
            port["vlan"]=in.vlan;port["sub"]=in.parent>=0;if(in.parent>=0)port["parent"]=qs(r->ports[in.parent]->name);port["helper"]=ipText(in.helper);
            port["state"]=r->online(i)?"forwarding":"down";
            port["vrf"]=qs(in.vrf);port["mpls"]=in.mpls;port["ldp"]=in.ldp;
            port["nat"]=r->natInside.count(i)?1:r->natOutside.count(i)?2:0;
        }
        if(auto s=sw()){
            auto& cfg=s->portCfg[p];port["trunk"]=cfg.mode==SwitchL2::PortMode::Trunk;
            port["vlan"]=cfg.accessVlan;port["native"]=cfg.nativeVlan;port["allowed"]=qs(vlanList(cfg.trunkAllowed));
            port["dynamic"]=qs(cfg.dynamic);port["group"]=cfg.group;
            port["channelMode"]=qs(cfg.channelMode);port["storm"]=cfg.stormPps;
            port["stormDrops"]=qulonglong(s->members.at(p).drops);
            port["active"]=s->selected(p);port["nonegotiate"]=cfg.nonegotiate;
            port["dhcpTrusted"]=cfg.dhcpTrusted;port["arpTrusted"]=cfg.arpTrusted;port["source"]=cfg.sourceGuard;
            if(auto cnt=s->blocked.find(p);cnt!=s->blocked.end()){
                port["dhcpDrops"]=qulonglong(cnt->second.dhcp);port["arpDrops"]=qulonglong(cnt->second.dai);port["ipDrops"]=qulonglong(cnt->second.source);
            }
            port["voice"]=cfg.voice;port["maximum"]=cfg.maximum;port["sticky"]=cfg.sticky;
            port["violation"]=qs(cfg.violation);port["violations"]=cfg.violations;
            QStringList saved;for(auto& mac:cfg.learned)saved<<qs(mac.str());port["learned"]=saved;
            port["guard"]=cfg.guard;port["edge"]=cfg.portfast;port["secure"]=cfg.secure;
        }
        ports<<port;++i;
    }
    m["ports"]=ports;m["mac"]=ports.front().toMap().value("mac");
    if(auto r=router()){
        m["table"]=qs(r->routeTableStr());List routes;
        for(auto& rt:r->staticRoutes)routes<<Map{{"network",qs(rt.net.str())},{"prefix",rt.prefixLen()},{"hop",ipText(rt.nextHop)},{"distance",rt.distance}};
        m["routes"]=routes;
        m.insert(protocolState());
    }
    if(type=="switch"){m["protection"]=protectionState();m["switching"]=switchingSnapshot(*sw());}
    if(auto s=sw())m["table"]=qs(s->vlanStr()+"\n"+s->macTableStr()+"\n"+s->stpStr()+(s->hasBundles?"\n"+s->etherSummary():""));
    return m;
}
QString Device::configureHost(const Map& v,bool start){
    auto h=host();if(!h)return "Выберите ПК или сервер.";
    int i=h->adapterIndex(str(v,"port").toStdString());
    if(i<0)return "Выберите установленную сетевую карту.";
    auto& a=h->adapter(i);
    int metric=num(v,"metric",v.contains("metric")?0:a.metric);
    if(metric<1||metric>9999)return "Укажите метрику от 1 до 9999. Меньшее число предпочтительнее.";
    bool dhcp=flag(v,"dhcp");int prefix=num(v,"prefix",-1);
    QString ip=str(v,"ip"),gw=str(v,"gateway"),dns=str(v,"dns");
    if(!dhcp){
        if(prefix<1||prefix>32)return "Длина префикса должна быть от 1 до 32.";
        if(!ip.isEmpty())if(auto err=fieldError(ip,prefix);!err.isEmpty())return err;
        if(!gw.isEmpty()){
            if(auto err=fieldError(gw,prefix);!err.isEmpty())return "Шлюз. "+err;
            if(ip==gw)return "У ПК и шлюза должны быть разные адреса.";
            if(((address(ip).v^address(gw).v)&maskBits(prefix)))return "Шлюз должен находиться в сети ПК. Проверьте маску и адрес шлюза.";
        }
        if(!dns.isEmpty()&&!fieldError(dns,32).isEmpty())return "Укажите IPv4 DNS-сервера или очистите поле.";
    }
    if(!dhcp&&!ip.isEmpty())for(int k=0;k<h->adapterCount();++k)if(k!=i&&h->adapter(k).ip==address(ip))
        return "Этот адрес уже назначен карте "+qs(h->nic(k).name)+".";
    ++a.svcEpoch;a.metric=metric;a.resetNeighbors();++webEpoch;
    h->pendingAddress={};
    if(webStatus.value("state")=="wait"){
        webStatus["state"]="error";web="Сетевые настройки изменились. Обновите страницу.";
    }
    a.dhcpClientOn=dhcp;a.dhcpClient.state=DhcpClient::State::Idle;a.dhcpClient.leaseExpiry=0;
    a.ip=dhcp?Ipv4():address(ip);a.prefixLen=dhcp?24:prefix;a.mask=Ipv4(maskBits(a.prefixLen));
    a.gateway=dhcp?Ipv4():address(gw);a.dnsServerAddr=dhcp?Ipv4():address(dns);
    h->dns.server=h->resolverAddress();
    if(h->dhcpPort==i)h->dhcpServer.serverIp=a.ip;
    h->dns.cache.clear();h->dns.pending.clear();
    if(dhcp&&start&&node->powered)h->dhcpStart(i);
    return {};
}
QString Device::services(const Map& v){
    if(type!="server")return "Службы доступны на сервере.";
    auto h=host();DhcpServer pool;DnsServer dns;
    int dhcpPort=h->adapterIndex(str(v,"dhcpPort").toStdString());
    if(dhcpPort<0)return "Укажите порт, который будет обслуживать DHCP.";
    if(flag(v,"dhcp")){
        auto lo=str(v,"from"),hi=str(v,"to"),gw=str(v,"gateway"),ns=str(v,"dns");
        int prefix=num(v,"prefix",-1);
        if(prefix<1||prefix>30)return "Для пула задайте префикс от 1 до 30.";
        if(!fieldError(lo,prefix).isEmpty()||!fieldError(hi,prefix).isEmpty())return "Укажите первый и последний адрес узла в пуле.";
        pool.poolStart=address(lo);pool.poolEnd=address(hi);pool.mask=Ipv4(maskBits(prefix));pool.prefixLen=prefix;
        if(pool.poolEnd<pool.poolStart||((pool.poolStart.v^pool.poolEnd.v)&pool.mask.v))return "Диапазон должен идти по возрастанию в пределах одной подсети.";
        if(!gw.isEmpty()&&(!fieldError(gw,prefix).isEmpty()||((address(gw).v^pool.poolStart.v)&pool.mask.v)))return "Шлюз должен быть в сети пула.";
        if(!ns.isEmpty()&&!fieldError(ns,32).isEmpty())return "Проверьте адрес DNS.";
        pool.serverIp=h->adapter(dhcpPort).ip;pool.gateway=address(gw);pool.dns=address(ns);
        auto minutes=num(v,"lease",v.contains("lease")?-1:1440);
        if(minutes<1||minutes>527039)return "Срок аренды от одной минуты до 365 суток и 23 ч 59 мин.";
        pool.leaseTime=Ns(minutes)*60*SEC;
    }
    if(v.value("page").toString().toUtf8().size()>32000||v.value("zone").toString().size()>8192)return "Страница или зона слишком велика.";
    if(flag(v,"dnsOn")){
        int n=0;
        for(auto line:str(v,"zone").split('\n')){
            ++n;if(line.trimmed().isEmpty())continue;
            auto parts=line.toLower().simplified().split(' ');
            if(parts.size()==2)parts.prepend("a");
            QString err=QString("Строка %1. Пример записи: A lab.local 192.168.10.2").arg(n);
            if(parts.size()!=3||!dnsName(parts[1]))return err;
            auto name=parts[1].toStdString(),target=parts[2].toStdString();
            if(parts[0]=="a"&&Ipv4::parse(target))dns.addA(name,address(parts[2]));
            else if(parts[0]=="cname"&&dnsName(parts[2]))dns.addCname(name,target);
            else if(parts[0]=="ptr"&&dnsName(parts[2]))dns.addPtr(name,target);
            else return err;
        }
    }
    h->wireStacks();
    if(dhcpPort!=h->dhcpPort||!h->dhcpServerOn || flag(v,"dhcp")!=h->dhcpServerOn || pool.poolStart!=h->dhcpServer.poolStart || pool.poolEnd!=h->dhcpServer.poolEnd)
        h->dhcpServer=std::move(pool);
    else {h->dhcpServer.gateway=pool.gateway;h->dhcpServer.dns=pool.dns;h->dhcpServer.mask=pool.mask;h->dhcpServer.prefixLen=pool.prefixLen;h->dhcpServer.leaseTime=pool.leaseTime;}
    h->dhcpPort=dhcpPort;
    h->dhcpServerOn=flag(v,"dhcp");h->dnsServerOn=flag(v,"dnsOn");h->dnsServer=std::move(dns);
    if(flag(v,"ntp")||h->services.clock.master)h->services.configureTime(flag(v,"ntp")?2:0,{});
    h->services.collect(flag(v,"syslog"));
    h->services.serveFiles(flag(v,"tftp"),flag(v,"write"));
    h->httpServerOn=flag(v,"http");h->httpServer.pages["/"]=v.value("page").toString().toStdString();
    if(h->httpServerOn)h->httpServer.pump(h->tcp,h->eng);
    else{h->tcp.unlisten(80);h->httpServer.running=false;h->httpServer.conns.clear();}
    service=v;
    return {};
}
void Device::request(QString input,bool addHistory){
    auto h=host();if(!h||!h->powered)return;
    auto token=++webEpoch;h->pendingAddress={};
    webStatus={{"url",input},{"state","error"},{"route",""}};
    if(input.size()>2048){web="Слишком длинная ссылка. Используйте адрес до 2048 символов.";return;}
    QUrl u(input.contains("://")?input:"http://"+input);
    if(!u.isValid()||(u.scheme()!="http"&&u.scheme()!="https")||!dnsName(u.host())||u.port(80)<1||u.port(80)>65535||!u.userInfo().isEmpty()){
        web="Введите адрес HTTP или HTTPS в виртуальной сети, например https://lab.local/.";return;
    }
    if(addHistory&&visits.value(visitIndex)!=input){
        while(visits.size()>visitIndex+1)visits.removeLast();
        visits<<input;if(visits.size()>50)visits.removeFirst();
        visitIndex=visits.size()-1;
    }
    if(h->targetFor().isZero()){
        bool automatic=false;
        for(int i=0;i<h->adapterCount();++i)automatic|=h->adapter(i).dhcpClientOn;
        if(!automatic){web="Сначала настройте IPv4.";return;}
        web="Жду адрес от DHCP. Когда он появится, страница откроется автоматически.";
        webStatus["state"]="wait";
        h->pendingAddress=[this,token,input](){if(token==webEpoch)request(input,false);};
        h->eng->scheduleFor(h,45*SEC,[this,h,token]{
            if(token!=webEpoch||!h->pendingAddress)return;
            h->pendingAddress={};webStatus["state"]="error";
            web="Нет ответа DHCP. Проверьте подключение и доступность сервера, затем обновите страницу.";
        });
        return;
    }
    h->wireStacks();
    web="Ожидание ответа от "+u.host()+"…";
    webStatus["state"]="wait";
    webStatus["start"]=qint64(h->eng->now());
    auto get=[this,h,u,token](std::optional<Ipv4> ip){
        if(token!=webEpoch)return;
        if(!ip){webStatus["state"]="error";web="DNS не вернул адрес. Проверьте запись и адрес сервера.";return;}
        auto path=u.path().isEmpty()?QString("/"):u.path(QUrl::FullyEncoded);
        if(u.hasQuery())path+="?"+u.query(QUrl::FullyEncoded);
        auto& p=h->webProxy.profile;
        auto route=p.is(proxy::Mode::Client)?p.route(*ip):proxy::Path::Direct;
        int n=0;if(p.is(proxy::Mode::Client))for(const auto& r:p.rules){++n;if(r.matches(*ip)){webStatus["rule"]=n;break;}}
        webStatus["route"]=route==proxy::Path::Direct?"Напрямую":route==proxy::Path::Via?"Через "+ipText(p.relay):"Запрещено";
        webStatus["target"]=ipText(*ip);
        if(u.scheme()=="https"){
            webStatus["tls"]=true;
            auto a=applications();
            a->browse(*ip,uint16_t(u.port(443)),u.host().toStdString(),path.toStdString(),
                [this,token](bool ok,const std::string& data,const std::string& cert){
                    if(token!=webEpoch)return;
                    auto fields=qs(cert).split('\n');auto text=qs(data);
                    webStatus["ms"]=double(host()->eng->now()-webStatus.value("start").toLongLong())/MS;
                    webStatus["state"]=ok&&text.startsWith("HTTP/1.1 200")?"ok":"error";
                    webStatus["verified"]=ok;
                    webStatus["status"]=ok?text.section(' ',1,1):QString();
                    if(fields.size()>=6)webStatus["certificate"]=Map{{"name",fields[0]},{"issuer",fields[1]},
                        {"start",fields[2]},{"end",fields[3]},{"fingerprint",fields[4]},{"faults",fields[5].toInt()}};
                    web=ok?text.section("\r\n\r\n",1):text;
                    if(text.startsWith("HTTP/1.1 404"))web="HTTPS 404\n"+web;
                });
            return;
        }
        h->webGet(*ip,u.host().toStdString(),path.toStdString(),
            [this,token](bool ok,const std::string& data){
                if(token!=webEpoch)return;
                webStatus["ms"]=double(host()->eng->now()-webStatus.value("start").toLongLong())/MS;
                auto text=qs(data);
                webStatus["state"]=ok&&text.startsWith("HTTP/1.1 200")?"ok":"error";
                webStatus["status"]=ok?text.section(' ',1,1):QString();
                web=ok?text.section("\r\n\r\n",1):text;
                if(text.startsWith("HTTP/1.1 404"))web="HTTP 404\n"+web;
            },uint16_t(u.port(80)));
    };
    if(auto ip=Ipv4::parse(u.host().toStdString()))get(ip);
    else if(h->resolverAddress().isZero()){webStatus["state"]="error";web="В настройках ПК укажите адрес DNS-сервера.";}
    else{h->dns.server=h->resolverAddress();h->dns.resolve(u.host().toStdString(),get);}
}
void Device::power(bool on){
    node->powered=on;
    if(cli)cli->mode=Mode::UserExec;
    for(auto& p:node->ports)if(p->link){++p->link->epoch[0];++p->link->epoch[1];}
    if(auto h=host()){
        h->eng->cancel(h);h->eng->cancel(&h->tcp);
        h->services.reset();h->pendingAddress={};
        // Keep the ephemeral port cursor over a power cycle. A peer can
        // still hold the previous tuple in TIME_WAIT for several minutes.
        auto nextPort=h->tcp.nextEphemeral;
        h->tcp=TcpStack();h->tcp.nextEphemeral=nextPort;
        h->webProxy.apply(h->tcp,h->webProxy.profile);
        h->udp=UdpStack();h->stacksWired=false;h->dns=DnsResolver();
        ++webEpoch;web.clear();webStatus.clear();visits.clear();visitIndex=-1;
        h->pings.clear();h->traces.clear();h->httpServer.running=false;h->httpServer.conns.clear();
        for(int i=0;i<h->adapterCount();++i){
            auto& a=h->adapter(i);a.dhcpClient=DhcpClient();a.resetNeighbors();a.online=false;a.link=nullptr;
            if(a.dhcpClientOn)a.ip=a.gateway=a.dnsServerAddr=Ipv4();
        }
        if(station)station->reset();
        if(on && !service.isEmpty())services(service);
        if(on&&h->services.clock.peer.v){h->wireStacks();h->services.configureTime(h->services.clock.master,h->services.clock.peer);}
    }
    if(auto s=sw()){
        s->eng->cancel(s);s->bestBpdu.clear();s->macTable.clear();if(on)s->boot(*s->eng);
    }
    if(auto r=router()){
        r->eng->cancel(r);r->labels.reset();r->pingJobs.clear();r->nat.table.clear();r->firewall.clear();
        for(auto& list:r->acls)list.clearCounters();
        r->services.reset();r->udp=UdpStack();
        if(on){r->wireServices();r->services.configureTime(r->services.clock.master,r->services.clock.peer);}
    }
    pendingLogin.clear();
    if(distribution)distribution->stop();
    if(routedSockets)routedSockets->reset();
    if(svi)svi->reset();
    if(monitor)monitor->reboot();
    if(apps)apps->restart();
    if(distribution&&on)distribution->sync();
    if(ipv6)ipv6->linksChanged();
    append(on?"Питание включено.":"Питание отключено.");
}
Map Network::snapshot()const{
    List ds,cs;
    for(auto& [_,d]:devices)ds<<d.data();
    for(auto& [_,c]:cables)if(c.kind!="wifi")cs<<c.data(false);
    return {{"format","nettracer"},{"version",1},{"title",title},{"devices",ds},{"cables",cs},{"notes",notes},{"walls",walls},{"lesson",lesson}};
}
namespace {
bool scalarNumber(const QVariant& v){
    if(v.typeId()==QMetaType::Double||v.typeId()==QMetaType::Int||v.typeId()==QMetaType::UInt||v.typeId()==QMetaType::LongLong||v.typeId()==QMetaType::ULongLong)return std::isfinite(v.toDouble());
    return false;
}
bool typed(const Map& m,const QStringList& keys,int type,bool optional=false){
    for(auto& k:keys)if((!optional||m.contains(k))&&(type==QMetaType::Double?!scalarNumber(m[k]):m[k].typeId()!=type))return false;
    return true;
}
bool validService(const Map& service){
    if(!typed(service,{"dnsOn","http","dhcp","ntp","syslog","tftp","write"},QMetaType::Bool,true)||
       !typed(service,{"from","to","gateway","dns","zone","page","dhcpPort"},QMetaType::QString,true))return false;
    for(auto it=service.begin();it!=service.end();++it){
        if(it.key().size()>64||(!scalarNumber(it.value())&&it.value().typeId()!=QMetaType::QString&&it.value().typeId()!=QMetaType::Bool))return false;
        if(it.key()!="page"&&it.key()!="zone"&&it.value().toString().size()>1024)return false;
    }
    return service.size()<=64;
}
}
bool Network::accepted(const Map& m){
    return m.value("format")=="nettracer"&&scalarNumber(m.value("version"))&&num(m,"version")==1&&
        typed(m,{"title"},QMetaType::QString)&&typed(m,{"devices","cables"},QMetaType::QVariantList)&&
        typed(m,{"notes","walls"},QMetaType::QVariantList,true)&&m.value("walls").toList().size()<=256&&typed(m,{"lesson"},QMetaType::QVariantMap,true)&&
        m.value("devices").toList().size()<=2048&&m.value("cables").toList().size()<=4096&&m.value("notes").toList().size()<=512;
}
QString Network::configure(Device& d,QString text){
    if(!d.cli||text.size()>256000)return "Проверьте размер конфигурации.";
    Cli c;if(d.sw())setupSwitchCli(c,*d.sw());else setupRouterCli(c,*d.router());
    c.mode=Mode::Config;int n=0;
    static const QRegularExpression allowed(R"(^(?:no +)?(?:vrf|mpls|bandwidth|delay|tunnel|neighbor|bgp|timers|standby|channel-group|storm-control|vtp|ntp|logging|interface|ip|hostname|exit|end|shutdown|switchport|spanning-tree|vlan|name|encapsulation|(?:[0-9]{1,10} +)?(?:permit|deny|remark)|access-list|router|network|version|auto-summary|passive-interface|router-id|area|maximum-paths|redistribute|default-information|default-metric|default-router|dns-server|lease)(?: |$))");
    for(auto raw:text.split('\n')){
        ++n;QString line=raw.simplified();if(line.isEmpty()||line.startsWith('!'))continue;
        if(!allowed.match(line).hasMatch()||line.contains('?'))return QString("Строка %1 не входит в конфигурацию.").arg(n);
        QString reply=qs(c.execute(line.toStdString()));
        if(!reply.isEmpty())return QString("Строка %1 · %2\n%3").arg(n).arg(line,reply);
    }
    if(!validName(d.name()))return "Используйте буквы, цифры, дефис или точку в имени.";
    d.ensureLdp();
    d.cli->hostname=d.node->hostname;d.cli->mode=Mode::UserExec;return {};
}
bool Network::restore(const Map& doc){
    error="Файл повреждён или создан в другой версии тренажёра.";
    if(!accepted(doc)||!devices.empty())return false;
    title=str(doc,"title");if(title.isEmpty()||title.size()>120)return false;
    for(auto item:doc.value("devices").toList()){
        auto m=item.toMap();int id=num(m,"id"),count=num(m,"modules");
        if(!typed(m,{"id","x","y"},QMetaType::Double)||!typed(m,{"type","name"},QMetaType::QString)||
           !typed(m,{"dhcp","power"},QMetaType::Bool,true)||!typed(m,{"modules","prefix"},QMetaType::Double,true)||
           !typed(m,{"config","ip","gateway","dns"},QMetaType::QString,true)||!typed(m,{"services"},QMetaType::QVariantMap,true)||
           (m.contains("modules")&&num(m,"modules",-1)<0)||!validService(m.value("services").toMap())||
           id<=0||count<0||count>4||!validName(str(m,"name"))||
           add(str(m,"type"),m["x"].toDouble(),m["y"].toDouble(),id)<0)return false;
        auto& d=devices.at(id);d.node->hostname=str(m,"name").toStdString();
        QString err;
        if(m.contains("radio")){
            if((d.type!="ap"&&!d.radioClient())||!typed(m,{"radio"},QMetaType::QVariantMap))return false;
            err=d.radio.set(m.value("radio").toMap(),d.type=="ap");
            if(!err.isEmpty()){error=d.name()+" · "+err;return false;}
            if(d.radioClient()&&d.radio.enabled){d.host()->nic().name="wlan0";d.host()->nic().radio=true;}
        }
        if(m.contains("proxy")&&(!d.host()||!typed(m,{"proxy"},QMetaType::QVariantMap)))return false;
        if(d.host()){
            auto extras=m.value("adapters").toList();
            if((d.radioClient()&&count)||extras.size()!=count||
                !typed(m,{"metric"},QMetaType::Double,true)||!typed(m,{"adapters"},QMetaType::QVariantList,true))return false;
            m.remove("port");
            err=d.configureHost(m,false);
            for(auto raw:extras){
                auto values=raw.toMap();
                if(!typed(values,{"ip","gateway","dns"},QMetaType::QString)||!typed(values,{"dhcp"},QMetaType::Bool)||
                   !typed(values,{"prefix","metric"},QMetaType::Double))return false;
                d.addModule();values["port"]=qs(d.host()->nic(d.modules).name);
                if(err.isEmpty())err=d.configureHost(values,false);
            }
            if(m.contains("equipment")){
                if(!typed(m,{"equipment"},QMetaType::QVariantMap)||!d.accessory())return false;
                auto values=m["equipment"].toMap();values["action"]="settings";
                if(err.isEmpty())err=d.stationAction(values);
            }
            auto svc=m["services"].toMap();
            if(err.isEmpty()&&!svc.isEmpty())err=d.services(svc);
            if(err.isEmpty()&&m.contains("ntpPeer")){
                auto peer=str(m,"ntpPeer");
                if(!typed(m,{"ntpPeer"},QMetaType::QString)||flag(svc,"ntp")||!fieldError(peer,32).isEmpty())return false;
                d.host()->wireStacks();d.host()->services.configureTime(0,address(peer));
            }
            if(err.isEmpty()&&m.contains("proxy")){
                auto p=m["proxy"].toMap();
                if(!typed(p,{"enabled"},QMetaType::Bool)||!typed(p,{"mode","uuid","relay"},QMetaType::QString)||
                    !typed(p,{"port"},QMetaType::Double)||!typed(p,{"rules"},QMetaType::QVariantList))return false;
                for(auto row:p["rules"].toList())if(!typed(row.toMap(),{"cidr","action"},QMetaType::QString))return false;
                err=d.configureProxy(p);
            }
        }else if(d.type=="ap"){if(count)return false;}
        else{
            for(int k=0;k<count;++k)d.addModule();
            err=configure(d,str(m,"config"));
            if(auto s=d.sw();s&&m.contains("vtpRevision")){
                auto rev=num(m,"vtpRevision",-1);
                if(rev<0 || !typed(m,{"vtpRevision"},QMetaType::Double))return false;
                s->vtpRevision=uint32_t(rev);
            }
        }
        if(!err.isEmpty()){error=d.name()+" · "+err;return false;}
        if(m.contains("monitoring")){
            if(!typed(m,{"monitoring"},QMetaType::QVariantMap))return false;
            auto v=m["monitoring"].toMap();v["action"]="settings";
            err=d.setMonitoring(v);if(!err.isEmpty()){error=d.name()+" · "+err;return false;}
        }
        if(m.contains("applications")){
            if(!typed(m,{"applications"},QMetaType::QVariantMap))return false;
            auto v=m["applications"].toMap();v["action"]="settings";
            err=d.configureApps(v);if(!err.isEmpty()){error=d.name()+" · "+err;return false;}
        }
        if(m.contains("ipv6")){
            if((!d.host()&&!d.router())||!typed(m,{"ipv6"},QMetaType::QVariantMap))return false;
            err=d.restore6(m["ipv6"].toMap());
            if(!err.isEmpty()){error=d.name()+" · "+err;return false;}
        }
        if(m.contains("screen")){
            if(!d.router()||!typed(m,{"screen"},QMetaType::QVariantMap))return false;
            err=d.setScreen(m["screen"].toMap());
            if(!err.isEmpty()){error=d.name()+" · "+err;return false;}
        }
        if(m.contains("files")){
            auto stack=d.servicesStack();auto files=m["files"].toList();
            if(!stack||!typed(m,{"files"},QMetaType::QVariantList)||files.size()>64)return false;
            for(auto& raw:files){
                auto file=raw.toMap();
                if(!typed(file,{"name","bytes"},QMetaType::QString)||file["bytes"].toString().size()>90000)return false;
                auto base64=file["bytes"].toString().toLatin1();
                auto bytes=QByteArray::fromBase64Encoding(base64,QByteArray::AbortOnBase64DecodingErrors);
                auto name=str(file,"name").toStdString();
                if(!bytes||bytes.decoded.size()!=num(file,"size",-1)||stack->disk.files.count(name)||!stack->disk.write(name,bytes.decoded.toStdString()))return false;
            }
        }
        if(!m.value("power",true).toBool())d.power(false);
    }
    for(auto item:doc.value("cables").toList()){
        auto m=item.toMap();int id=num(m,"id");
        if(!typed(m,{"id","a","b","length"},QMetaType::Double)||!typed(m,{"pa","pb","kind"},QMetaType::QString)||
           !typed(m,{"fixed"},QMetaType::Bool,true)||str(m,"pa").isEmpty()||str(m,"pb").isEmpty()||id<=0||
           link(num(m,"a"),str(m,"pa"),num(m,"b"),str(m,"pb"),str(m,"kind"),id,m["length"].toDouble(),flag(m,"fixed"))<0)return false;
        if(m.contains("cut")&&!typed(m,{"cut"},QMetaType::Bool))return false;
        if(flag(m,"cut")&&!lineStatus(id,false))return false;
    }
    for(auto item:doc.value("notes").toList()){
        auto m=item.toMap();int id=num(m,"id");
        if(!typed(m,{"id","x","y","w","h"},QMetaType::Double)||!typed(m,{"text"},QMetaType::QString)||id<=0||note(str(m,"text"),m["x"].toDouble(),m["y"].toDouble(),id,m["w"].toDouble(),m["h"].toDouble())<0)return false;
    }
    for(auto raw:doc.value("walls").toList()){
        auto m=raw.toMap();int id=num(m,"id");
        if(m.contains("specimen")&&!typed(m,{"specimen"},QMetaType::Double))return false;
        if((m.contains("db6")&&!typed(m,{"db6"},QMetaType::Double))||(m.contains("rough")&&!typed(m,{"rough"},QMetaType::Double)))return false;
        if(id<=0||!typed(m,{"id","x","y","x2","y2","db24","db5"},QMetaType::Double)||
            !typed(m,{"material"},QMetaType::QString)||setWall(m,id)<0)return false;
    }
    lesson=doc.value("lesson").toMap();
    if(!lesson.isEmpty()){auto reason=validateLesson(lesson);if(!reason.isEmpty()){error=reason;return false;}}
    syncWireless();error.clear();return true;
}

