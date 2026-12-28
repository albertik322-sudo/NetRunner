// Configuration shared by the interface inspector and the interactive CLI.
// Do not save counters, temporary packet probes or a second copy in IPv4 CLI.
List saveAccess6(const v6::Access6& rules){
    List result;
    for(auto& [key,filter]:rules.lists){
        List entries,bindings;
        for(auto& [n,e]:filter.entries)entries<<QString::number(n)+" "+qs(e.text());
        for(auto& [port,name]:rules.bindings)if(name==key)
            bindings<<Map{{"index",port.first},{"in",port.second}};
        result<<Map{{"name",qs(key)},{"entries",entries},{"ports",bindings}};
    }
    return result;
}
bool loadAccess6(Device& d,const List& state){
    if(!d.router()||state.size()>int(v6::Access6::listLimit))return false;
    v6::Access6 parsed;
    for(auto raw:state){
        auto m=raw.toMap();auto key=str(m,"name").toUpper().toStdString();
        if(!parsed.create(key)||m.value("entries").typeId()!=QMetaType::QVariantList||
           m.value("ports").typeId()!=QMetaType::QVariantList)return false;
        auto& list=parsed.lists.at(key);
        for(auto item:m["entries"].toList()){
            auto entry=v6::Rule6::parse(item.toString().toStdString());
            if(!entry||!entry->sequence||!list.insert(*entry))return false;
        }
        for(auto item:m["ports"].toList()){
            auto row=item.toMap();int idx=resolvePort6(d,row);
            bool in=flag(row,"in");
            if(idx<0||d.router()->ifaces[idx].loopback||row.value("in").typeId()!=QMetaType::Bool||
               !parsed.bound(idx,in).empty()||!parsed.bind(idx,in,key))return false;
        }
    }
    d.attach6()->access=std::move(parsed);return true;
}
QString filterChange(Device& d,const Map& m,int idx){
    if(!d.router())return "Выберите маршрутизатор.";
    auto cmd=str(m,"edit");
    auto name=str(m,"name").trimmed().toUpper().toStdString();
    if(!v6::Access6::valid(name))return "Назовите список латинскими буквами, цифрами, точкой, дефисом или подчёркиванием. До 64 символов.";
    if(cmd=="create"){
        if(!d.attach6()->access.create(name))return "Имя уже занято или достигнут предел 128 списков.";
        return {};
    }
    if(!d.ipv6||!d.ipv6->access.lists.count(name))return "Сначала создайте список IPv6.";
    auto& access=d.ipv6->access;auto& list=access.lists.at(name);
    if(cmd=="drop"){access.remove(name);return {};}
    if(cmd=="clear"){list.clear();return {};}
    if(cmd=="bind"){
        if(idx<0||d.router()->ifaces[idx].loopback||m.value("in").typeId()!=QMetaType::Bool)
            return "Выберите физический порт или подынтерфейс и направление.";
        bool in=flag(m,"in"),remove=flag(m,"remove");
        if(remove&&access.bound(idx,in)!=name)return "На этом порту такого списка нет.";
        access.bind(idx,in,remove?"":name);return {};
    }
    if(cmd=="delete"){
        if(!list.entries.erase(num(m,"sequence",-1)))return "Такой строки нет.";
        return {};
    }
    if(cmd!="add"&&cmd!="replace")return "Неизвестная операция ACL IPv6.";
    auto rule=v6::Rule6::parse(str(m,"line").toStdString());
    if(!rule)return "Проверьте протокол, префиксы, порты и параметры. Пример правила — permit tcp any host 2001:db8::5 eq 443.";
    if(cmd=="replace"&&(!rule->sequence||!list.entries.count(rule->sequence)))return "Этой строки уже нет. Обновите список.";
    if(!list.insert(*rule,cmd=="replace"))return "Проверьте номер строки. В списке может быть до 512 правил.";
    return {};
}
Map readFilter(const Device& d,QString selected,const Map& query){
    if(!d.router()||!d.ipv6)return {};
    auto& acl=d.ipv6->access;
    QStringList names;for(auto& [name,_]:acl.lists)names<<qs(name);
    if(!names.contains(selected))selected=names.value(0);
    Map view{{"names",names},{"name",selected}};
    if(selected.isEmpty())return view;
    auto& filter=acl.lists.at(selected.toStdString());
    List entries,ports;
    for(auto& [n,e]:filter.entries){
        Map r{{"sequence",n},{"text",qs(e.text())},{"permit",e.permit},{"remark",qs(e.remark)},{"hits",qulonglong(e.hits)}};
        entries<<r;
    }
    for(int i=0;i<int(d.node->ports.size());++i)if(!d.router()->ifaces[i].loopback){
        ports<<Map{{"port",qs(d.node->ports[i]->name)},{"index",i},{"in",qs(acl.bound(i,true))},
                   {"out",qs(acl.bound(i,false))},{"enabled",d.ipv6->enabled(i)}};
    }
    view["entries"]=entries;view["ports"]=ports;
    view["implicit"]=qulonglong(filter.implicitDeny);view["discovery"]=qulonglong(filter.discovery);
    if(!query.isEmpty()){
        v6::Flow6 flow;
        auto from=IP::parse(str(query,"src").toStdString()),to=IP::parse(str(query,"dst").toStdString());
        flow.protocol=num(query,"next",-1);flow.dscp=num(query,"dscp",0);flow.label=num(query,"label",0);
        flow.sport=num(query,"sport",50000);flow.dport=num(query,"dport",443);
        flow.type=num(query,"type",128);flow.code=num(query,"code",0);flow.flags=flag(query,"ack")?16:2;
        if(!from||!to||flow.protocol<0||flow.protocol>255||flow.dscp<0||flow.dscp>63||
           flow.label<0||flow.label>1048575||flow.sport<0||flow.sport>65535||flow.dport<0||flow.dport>65535||
           flow.type<0||flow.type>255||flow.code<0||flow.code>255){
            view["error"]="Проверьте IPv6-адреса и числовые поля.";
        }else{
            flow.src=*from;flow.dst=*to;
            auto result=filter.check(flow);
            view["permit"]=result.permit;
            view["reason"]=result.reason==v6::Decision6::Empty?"Пустой список":
                           result.reason==v6::Decision6::Discovery?"Автоматическое правило NS и NA":
                           result.reason==v6::Decision6::Deny?"Неявный запрет":"Строка "+QString::number(result.sequence);
        }
    }
    return view;
}
