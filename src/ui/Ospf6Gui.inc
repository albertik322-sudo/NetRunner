// Configuration is serialized separately from transient LSAs and neighbors.
// Button, terminal and project restore share the same validation path.
using O6=v6::Ospf6;
QString ospf6Id(const Device& d){
    if(d.ipv6&&d.ipv6->ospf&&d.ipv6->ospf->process)return ipText(Ipv4(d.ipv6->ospf->rid));
    auto rid=d.router()->rid();
    return ipText(Ipv4(rid?rid:0x0aff0000u|(uint32_t(d.id)&0xffff)));
}
Map line6(const O6::Config& c,int i){
    return {{"index",i},{"area",QString::number(c.area)},{"cost",c.cost},{"priority",c.priority},
        {"hello",c.hello},{"dead",c.dead},{"retry",c.retry},{"point",c.point},{"passive",c.passive},{"instance",c.instance}};
}
Map stubsView6(const O6& proc){
    Map values;
    for(auto [area,cost]:proc.stubs())values[QString::number(area)]=int(cost);
    return values;
}
QString readStubs6(const QVariant& raw,O6::StubAreas& result){
    if(raw.typeId()!=QMetaType::QVariantMap)return "Проверьте список тупиковых областей OSPFv3.";
    const auto values=raw.toMap();
    if(values.size()>8192)return "Слишком много областей OSPFv3.";
    for(auto it=values.cbegin();it!=values.cend();++it){
        auto area=Router::parseArea(it.key().toStdString());
        if(!area)return "Укажите номер области, например 10 или 0.0.0.10.";
        if(!*area)return "Магистральную область 0 нельзя сделать тупиковой.";
        const auto text=it.value().toString();
        bool ok=false;auto cost=text.toUInt(&ok);
        if(!ok||!cost||cost>=v6::o6::infinity||text.size()>8||
           std::any_of(text.begin(),text.end(),[](auto c){return c<'0'||c>'9';}))
            return "Для default-cost укажите целое число от 1 до 16 777 214.";
        if(!result.emplace(*area,cost).second)return "В списке дважды указана одна и та же область.";
    }
    return {};
}
QString stubConflict6(){
    return "Из тупиковой области нельзя объявлять внешние маршруты. Отключите перераспределение и default-information или добавьте порт в обычной области.";
}
QString exportName6(char key){
    switch(key){
    case 'B':return "bgp";
    case 'C':return "connected";
    case 'S':return "static";
    case 'D':return "default";
    default:return {};
    }
}
Map exportsView6(const O6& proc){
    Map values;
    for(auto& [key,policy]:proc.sources()){
        Map row{{"metric",int(policy.metric)},{"type",int(policy.type)}};
        if(key=='B')row["asn"]=QString::number(policy.asn);
        if(policy.tagged)row["tag"]=QString::number(policy.tag);
        if(policy.always)row["always"]=true;
        values[exportName6(key)]=row;
    }
    return values;
}
QString readExports6(const QVariant& raw,O6::Policies& result){
    if(raw.typeId()!=QMetaType::QVariantMap)return "Проверьте источники внешних маршрутов.";
    auto rules=raw.toMap();
    if(rules.size()>4)return "Для OSPFv3 доступно четыре источника маршрутов.";
    auto field=[](QVariant value,uint32_t& dst,uint32_t low,uint32_t high=0xffffffffu){
        const auto text=value.toString();
        bool ok=false;auto n=text.toUInt(&ok);
        if(!ok||text.size()>10||n<low||n>high||std::any_of(text.begin(),text.end(),[](auto c){return c<'0'||c>'9';}))return false;
        dst=n;return true;
    };
    for(auto it=rules.begin();it!=rules.end();++it){
        char id=0;for(auto key:{'B','C','S','D'})if(it.key()==exportName6(key))id=key;
        if(!id||it.value().typeId()!=QMetaType::QVariantMap)return "Проверьте источник внешних маршрутов OSPFv3.";
        auto v=it.value().toMap();auto& p=result[id];p.metric=id=='D'||id=='B'?1:20;
        if(v.contains("metric")&&!field(v.take("metric"),p.metric,0,0xfffffeu))return "Укажите метрику от 0 до 16 777 214.";
        if(v.contains("type")&&!field(v.take("type"),p.type,1,2))return "Выберите E1 или E2.";
        if(id=='B'&&!field(v.take("asn"),p.asn,1))return "Укажите номер локальной AS BGP от 1 до 4294967295.";
        if(id=='D'&&v.contains("always")){
            if(v.value("always").typeId()!=QMetaType::Bool)return "Укажите, когда объявлять маршрут по умолчанию.";
            p.always=v.take("always").toBool();
        }
        if(v.contains("tag")){
            if(!field(v.take("tag"),p.tag,0))return "Для метки нужен номер от 0 до 4294967295.";
            p.tagged=true;
        }
        if(!v.isEmpty()||!p.valid(id))return "Проверьте параметры объявления внешнего маршрута.";
    }
    return {};
}
Map databaseRow6(const O6& proc,const O6::Key& k,const O6::Advertisement& l,const Device& d){
    using namespace v6::o6;
    Map row{{"area",k.type==externalType?QString("AS"):QString::number(k.area)},{"type",qs(lsaName(k.type))},
        {"id",QString::number(k.id)},{"router",ipText(Ipv4(k.adv))},{"age",proc.age(l)},
        {"seq",QString::number(rd32(l.wire.data()+12),16)},{"port",k.port<0?QString{}:qs(d.node->ports.at(k.port)->name)}};
    External x;
    if(k.type==externalType&&external(l.wire.data(),l.wire.size(),x)){
        row["external"]=true;
        QString info=qs(x.prefix.net.str())+"/"+QString::number(x.prefix.bits)+(x.e2?"  E2  ":"  E1  ")+QString::number(x.cost);
        if(x.tagged)info+="  Tag "+QString::number(x.tag);
        if(!x.forward.empty())info+="  Через "+v6str(x.forward);
        row["description"]=info;
    }else if(k.type==interType&&l.wire.size()>=28){
        prefixes(l.wire.data()+24,l.wire.size()-24,1,[&](const v6::o6::Prefix& prefix){
            row["description"]=qs(prefix.net.str())+"/"+QString::number(prefix.bits)+
                "   Стоимость "+QString::number(rd32(l.wire.data()+20)&infinity);
        });
    }else if(k.type==asbrType&&l.wire.size()==32)
        row["description"]="К ASBR "+ipText(Ipv4(rd32(l.wire.data()+28)))+"   Стоимость "+QString::number(rd32(l.wire.data()+24)&infinity);
    return row;
}
Map process6(const Device& d,bool detail){
    auto proc=d.ipv6?d.ipv6->ospf.get():nullptr;
    Map m{{"routerId",ospf6Id(d)},{"process",proc?proc->process:0}};
    if(!proc||!proc->process)return m;
    List lines,neighbors,db;
    auto now=d.ipv6->now();
    auto until=[&](Ns t){return t<=now?0:int((t-now+SEC-1)/SEC);};
    for(auto& [i,l]:proc->lines){
        auto cfg=line6(l.cfg,i);
        if(detail){
            auto stub=proc->stubs().find(l.cfg.area);
            cfg["stub"]=stub!=proc->stubs().end();
            cfg["defaultCost"]=stub==proc->stubs().end()?1:int(stub->second);
            cfg["role"]=qs(proc->role(i));cfg["port"]=qs(d.node->ports.at(i)->name);
            cfg["dr"]=ipText(Ipv4(l.dr));cfg["bdr"]=ipText(Ipv4(l.bdr));
            cfg["id"]=i+1;cfg["next"]=until(l.hello);cfg["wait"]=until(l.wait);
            cfg["actualCost"]=int(l.cost);cfg["note"]=qs(l.note);cfg["address"]=v6str(l.address);
        }
        lines<<cfg;
    }
    m["lines"]=lines;
    if(detail||!proc->stubs().empty())m["stubs"]=stubsView6(*proc);
    if(!proc->sources().empty())m["exports"]=exportsView6(*proc);
    if(detail&&d.router()->bgpAs)m["asn"]=QString::number(d.router()->bgpAs);
    if(!detail)return m;
    for(auto& [k,r]:proc->neighbors){
        auto& l=proc->lines.at(k.first);
        auto role=l.cfg.point?"P2P":k.second==l.dr?"DR":k.second==l.bdr?"BDR":"DROTHER";
        QStringList path;for(auto& x:r.history)path<<O6::phase(x.second);
        neighbors<<Map{{"index",k.first},{"port",qs(d.node->ports.at(k.first)->name)},{"id",ipText(Ipv4(k.second))},
            {"state",O6::phase(r.state)},{"role",role},{"address",v6str(r.source)},{"mtu",int(r.mtu)},{"ifId",qint64(r.interfaceId)},
            {"seconds",until(r.expiry)},{"retry",int(r.pending.size())},{"wanted",int(r.wanted.size())},{"history",path.join(" → ")}};
    }
    for(auto& [k,l]:proc->database){
        if(db.size()>=256)break;
        db<<databaseRow6(*proc,k,l,d);
    }
    m["neighbors"]=neighbors;m["full"]=int(proc->full());m["database"]=db;
    m["total"]=int(proc->database.size());m["paths"]=int(proc->routes.size());
    m["retry"]=qint64(proc->stats.retries);m["spf"]=qint64(proc->stats.spf);
    m["mtuMismatch"]=qint64(proc->stats.badMtu);
    return m;
}
QString applyOspf6(Device& d,const Map& o,int i){
    if(!d.router())return "Для OSPFv3 выберите маршрутизатор.";
    bool global=str(o,"scope")=="process";
    auto current=d.ipv6?d.ipv6->ospf.get():nullptr;
    if(!global&&(str(o,"scope")!="port"||i<0))return "Выберите интерфейс OSPFv3.";
    if(flag(o,"remove")){
        if(!current||!current->process)return "OSPFv3 уже выключен.";
        if(global)current->stop();else if(!current->disable(i))return stubConflict6();
        return {};
    }
    int process=o.contains("process")?num(o,"process",-1):current&&current->process?current->process:1;
    auto rid=address(o.contains("routerId")?str(o,"routerId"):ospf6Id(d));
    if(process<1||process>65535)return "Номер процесса OSPFv3 от 1 до 65535.";
    if(!rid.v||rid.v==0xffffffffu)return "Введите уникальный Router ID, например 1.1.1.1.";
    if(global){
        O6::Policies policies;
        O6::StubAreas areas;
        if(o.contains("stubs")){
            auto error=readStubs6(o.value("stubs"),areas);if(!error.isEmpty())return error;
        }else if(current)areas=current->stubs();
        if(o.contains("exports")){
            auto error=readExports6(o.value("exports"),policies);if(!error.isEmpty())return error;
        }else if(current)policies=current->sources();
        // Check the final pair before changing the router ID or neighbors.
        if(current&&!policies.empty()&&!current->allowsRedistribution(areas))return stubConflict6();
        auto& p=d.attach6()->routing();
        if(!p.start(process,rid.v)||!p.setAreaPolicy(std::move(areas),std::move(policies)))
            return "Проверьте параметры процесса OSPFv3.";
        return {};
    }
    if(!d.ipv6||!d.ipv6->enabled(i))return "Сначала включите IPv6 на этом порту. Для связи маршрутизаторов достаточно link-local.";
    if(current&&current->process&&(process!=current->process||rid.v!=current->rid))
        return "Измените номер процесса и Router ID в параметрах маршрутизатора.";
    auto area=Router::parseArea(str(o,"area").toStdString());
    if(!area)return "Укажите область числом от 0 до 4294967295 или в виде 0.0.0.1.";
    O6::Config cfg;cfg.area=*area;
    auto value=[&](const char* key,int fallback){return o.contains(key)?num(o,key,-1):fallback;};
    cfg.hello=value("hello",10);cfg.dead=value("dead",40);cfg.retry=value("retry",5);
    cfg.cost=value("cost",0);cfg.priority=value("priority",1);cfg.instance=value("instance",0);
    for(auto key:{"passive","point"})if(o.contains(key)&&o.value(key).typeId()!=QMetaType::Bool)return "Укажите тип линии OSPFv3.";
    cfg.passive=flag(o,"passive")||d.ipv6->loopback(i);cfg.point=flag(o,"point")&&!cfg.passive;
    if(cfg.cost<0||cfg.cost>65535)return "Стоимость от 1 до 65535. Для расчёта по скорости линии введите 0.";
    if(cfg.priority<0||cfg.priority>255)return "Приоритет DR от 0 до 255. При 0 порт не участвует в выборах.";
    if(cfg.instance<0||cfg.instance>31)return "Instance ID для IPv6 Unicast от 0 до 31.";
    if(!cfg.valid())return "Задайте интервалы от 1 до 65535 секунд. Dead должен быть больше Hello.";
    auto& p=d.ipv6->routing();
    if(!p.sources().empty()&&!p.allowsRedistribution(p.stubs(),i,&cfg))return stubConflict6();
    if(!p.start(process,rid.v)||!p.configure(i,cfg))return "Не удалось запустить OSPFv3 на этом порту.";
    return {};
}
