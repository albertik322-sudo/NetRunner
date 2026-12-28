#include "NatSourceAdvice.h"
namespace {
Map natState(Router& r){
    auto& n=r.nat;
    if(r.eng)n.age(r.eng->now());
    List rules;
    for(auto& [a,b]:n.staticNat)rules<<Map{{"mode","static"},{"local",ipText(Ipv4(a))},{"global",ipText(b)}};
    for(auto& f:n.forwards)rules<<Map{{"mode",f.proto==PROTO_TCP?"tcp":"udp"},{"local",ipText(f.insideLocal)},{"global",ipText(f.insideGlobal)},
                                      {"internal",f.ilPort},{"external",f.igPort}};
    QString dynamic;
    if(r.natPort>=0)dynamic="PAT  ·  "+qs(r.ports[r.natPort]->name)+"  ·  ACL "+qs(r.natList);
    else if(!n.pool.empty()&&n.pools.count(n.pool)){
        auto& range=n.pools.at(n.pool);
        dynamic=QString(n.patEnabled?"PAT":"SNAT")+"  ·  "+ipText(range.first)+" – "+ipText(range.last)+"  ·  ACL "+qs(r.natList);
    }
    const auto now=r.eng?r.eng->now():0;
    Map timers;
    for(const auto& item:n.timers())timers[QString::fromLatin1(item.name)]=int(item.value/SEC);
    List active,services;
    for(auto& [key,seconds]:n.serviceTimeouts)services<<Map{{"proto",key.first},{"port",key.second},{"seconds",int(seconds/SEC)}};
    for(auto& entry:n.table){
        if(active.size()>=48)break;
        auto pair=[&](Ipv4 ip,uint16_t p){return ipText(ip)+(entry.proto?":"+QString::number(p):QString());};
        List peers;
        for(auto& [remote,f]:entry.peers){
            if(peers.size()>=8)break;
            peers<<Map{{"server",ipText(remote.first)+(remote.second?":"+QString::number(remote.second):QString())},
                       {"state",QString::fromUtf8(f.text())},{"seconds",n.remaining(n.deadline(entry,remote.second,f),now)},
                       {"tx",qulonglong(f.sent)},{"rx",qulonglong(f.received)}};
        }
        active<<Map{{"peers",peers},{"count",int(entry.peers.size())},{"seconds",n.remaining(n.lastDeadline(entry),now)},
                    {"source",pair(entry.insideLocal,entry.ilPort)},{"global",pair(entry.insideGlobal,entry.igPort)},
                    {"protocol",entry.proto==6?"TCP":entry.proto==17?"UDP":entry.proto==1?"ICMP":"IP"}};
    }
    return {{"filter",int(n.filtering)},{"preserve",n.preservePort},{"parity",n.parity},{"paired",n.paired},
            {"maximum",n.maxEntries},{"timers",timers},{"services",services},{"flows",int(n.flowCount())},
            {"filtered",qulonglong(n.rejected)},{"orphaned",qulonglong(n.orphaned)},{"expired",qulonglong(n.expired)},{"ended",qulonglong(n.ended)},
            {"created",qulonglong(n.created)},{"rules",rules},{"hairpin",n.hairpin},{"reflected",qulonglong(n.reflected)},{"dynamic",dynamic},{"advice",patAdvice(r)},{"table",active},{"count",int(n.table.size())},
            {"in",qulonglong(n.incoming)},{"out",qulonglong(n.outgoing)},{"dropped",qulonglong(n.exhausted)}};
}
QString configureNat(Router& r,const Map& v){
    QString mode=str(v,"mode");
    auto& n=r.nat;
    if(mode=="service"){
        int seconds=flag(v,"remove")?0:num(v,"seconds",-1);
        auto now=r.eng?r.eng->now():0;n.age(now);
        if((!flag(v,"remove")&&seconds<1)||!n.setService(num(v,"proto"),num(v,"port"),seconds))
            return "Для TCP или UDP укажите порт от 1 до 65535 и время от 1 до 604800 секунд. Допустимо до 256 настроек.";
        n.age(now);return {};
    }
    if(mode=="policy"){
        int maximum=v.contains("maximum")?num(v,"maximum",-1):int(n.maxEntries);
        int filter=v.contains("filter")?num(v,"filter",-1):int(n.filtering);
        if(maximum<1||maximum>8192)return "Укажите лимит от 1 до 8192 динамических записей.";
        if(filter<0||filter>2)return "Выберите режим фильтрации PAT.";
        auto timers=v.value("timers").toMap();
        if(v.contains("timers")&&v.value("timers").typeId()!=QMetaType::QVariantMap)return "Проверьте таймеры NAT.";
        Nat validate;
        for(const auto& key:timers.keys()){
            int seconds=num(timers,key,-1);
            if(seconds<1||!validate.setTimer(key.toStdString(),seconds))
                return "Проверьте таймеры NAT. Для каждого укажите целое число от 1 до 604800 секунд.";
        }
        auto now=r.eng?r.eng->now():0;n.age(now);
        n.filtering=Nat::Filter(filter);n.maxEntries=unsigned(maximum);
        if(v.contains("preserve"))n.preservePort=flag(v,"preserve");
        if(v.contains("parity"))n.parity=flag(v,"parity");
        if(v.contains("paired"))n.paired=flag(v,"paired");
        for(const auto& key:timers.keys())n.setTimer(key.toStdString(),num(timers,key));
        n.age(now);return {};
    }
    if(mode=="hairpin"){n.hairpin=flag(v,"enabled");return {};}
    const bool reassign=mode=="reassign";
    if(reassign){
        const auto hint=patAdvice(r);
        if(hint.isEmpty()||str(v,"guard")!=str(hint,"guard")||str(v,"inside")!=str(hint,"inside")||
           str(v,"outside")!=str(hint,"outside")||flag(v,"routed")||flag(v,"remove"))
            return "Порты или правило изменились. Проверьте предложение заново.";
        if(!n.table.empty())return "В таблице остались действующие трансляции. Дождитесь их завершения.";
        mode="pat";
    }
    const bool dynamic=mode=="pat"||mode=="pool";
    auto local=address(str(v,"local")),global=address(str(v,"global"));
    int proto=mode=="tcp"?6:mode=="udp"?17:0;
    int internal=num(v,"internal"),external=num(v,"external");
    if(flag(v,"remove")){
        if(mode=="dynamic"){n.clearDynamic();r.natPort=-1;r.natList.clear();}
        else if(!n.publish(local,global,proto,internal,external,true))return "Укажите существующее правило NAT.";
        return {};
    }
    int inside=portIndex(r,str(v,"inside").toStdString()),outside=portIndex(r,str(v,"outside").toStdString());
    if(inside<0||outside<0||inside==outside)return "Выберите два разных порта для внутренней и внешней сети.";
    auto& lan=r.ifaces[inside];auto& wan=r.ifaces[outside];
    if(lan.loopback||wan.loopback)return "Для NAT выберите два порта с линиями связи.";
    if(!lan.vrf.empty()||!wan.vrf.empty())return "Для NAT выберите два порта общей таблицы.";
    if(!lan.ip.v||(!wan.ip.v&&!(mode=="pat"&&r.wan.count(outside))))return "Сначала укажите адреса внутреннего и внешнего портов на вкладке «Порты».";
    if(r.natInside.count(outside)||r.natOutside.count(inside))return "Порты уже используются в обратном направлении. Проверьте их роль на вкладке «Порты».";
    auto conflict=[&](Ipv4 lo,Ipv4 hi){
        for(const auto& in:r.ifaces)if(in.ip.v>=lo.v&&in.ip.v<=hi.v)return true;
        for(const auto& [key,g]:r.standby)if(g.vip.v>=lo.v&&g.vip.v<=hi.v)return true;
        return false;
    };
    if(dynamic){
        if(!reassign&&(n.dynamic()||r.natPort>=0))return "Уже действует правило исходящей трансляции. Сначала удалите его или измените через CLI.";
        auto source=Ipv4(lan.ip.v&lan.mask.v),wild=Ipv4(~lan.mask.v);
        if(flag(v,"routed")){
            auto requested=Ipv4::parse(str(v,"sourceNetwork").toStdString());
            int bits=num(v,"sourcePrefix",-1);
            if(!requested||!Nat::addressOk(*requested)||bits<1||bits>32)
                return "Проверьте сеть отправителей и префикс 1–32.";
            uint32_t mask=maskBits(bits);
            if(requested->v&~mask)
                return "Укажите адрес сети "+qs(Ipv4(requested->v&mask).str())+" или префикс 32 для одного узла.";
            if((wan.ip.v&mask)==requested->v)
                return "Адрес внешнего порта попал в сеть отправителей. Сверьте адрес и префикс.";
            source=*requested;wild=Ipv4(~mask);
        }else if(lan.prefixLen<1||lan.prefixLen>30)return "Для автоматического списка источников нужна внутренняя подсеть с адресами узлов.";
        Nat::Pool pool{address(str(v,"first")),address(str(v,"last")),wan.mask};
        std::string poolName;
        if(mode=="pool"){
            if(((pool.first.v^wan.ip.v)&wan.mask.v)||!n.canUse(pool)||conflict(pool.first,pool.last))
                return "Проверьте границы пула. Нужны свободные адреса во внешней подсети, максимум 4096.";
            for(auto& [name,p]:n.pools)if(p.first==pool.first&&p.last==pool.last&&p.mask==pool.mask){poolName=name;break;}
            if(poolName.empty()){
                if(n.pools.size()>=128)return "Все 128 пулов заняты.";
                int i=0;do {poolName="outside"+std::to_string(++i);}while(n.pools.count(poolName));
            }
        }else for(auto& [_,a]:n.staticNat)if(a==wan.ip)return "Адрес порта занят статической трансляцией.";
        AclEntry rule;rule.src=source;rule.srcWild=wild;rule.dstWild=Ipv4(0xffffffff);
        std::string acl;
        for(auto& a:r.acls)if(!a.name.empty()&&!a.extended&&a.entries.size()==1&&a.entries.front().permit&&a.entries.front().src==rule.src&&a.entries.front().srcWild==rule.srcWild){
            acl=a.name;break;
        }
        if(acl.empty()){
            if(r.acls.size()>=512)return "Удалите неиспользуемый ACL и повторите.";
            int i=0;do{acl="lan"+std::to_string(++i);}while(r.findAcl(acl)>=0);
            Acl list;list.name=acl;list.entries.push_back(rule);r.acls.push_back(list);
        }
        if(!reassign)n.clearDynamic();
        r.natList=acl;
        if(mode=="pat"){r.natPort=outside;n.insideGlobal=wan.ip;}
        else{r.natPort=-1;n.pools[poolName]=pool;n.pool=poolName;n.patEnabled=flag(v,"overload");}
    }else{
        if(!proto&&mode!="static")return "Выберите тип трансляции.";
        if(!Nat::addressOk(local)||local==lan.ip||((local.v^lan.ip.v)&lan.mask.v)||
           !(local.v&~lan.mask.v)||(local.v&~lan.mask.v)==~lan.mask.v||conflict(local,local))
            return "Для локального адреса укажите узел внутренней сети. Для удалённой подсети используйте CLI.";
        if(!Nat::addressOk(global)||((global.v^wan.ip.v)&wan.mask.v)||
           (global!=wan.ip&&(!(global.v&~wan.mask.v)||(global.v&~wan.mask.v)==~wan.mask.v))||
           ((!proto||global!=wan.ip)&&conflict(global,global)))
            return "Для трансляции один к одному укажите отдельный свободный адрес внешней сети. Для порта можно использовать адрес интерфейса.";
        if(proto&&(internal<1||external<1||internal>65535||external>65535))return "Номера портов указываются от 1 до 65535.";
        if(!n.publish(local,global,proto,internal,external))return "Адрес или порт уже занят другим правилом трансляции. Сверьте обе стороны.";
    }
    r.natInside.insert(inside);r.natOutside.insert(outside);
    return {};
}
} // namespace

