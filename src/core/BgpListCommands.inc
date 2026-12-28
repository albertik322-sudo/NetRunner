// Independent policy stores per address family. Keep the sequence number
// stable for save/load and when replacing one rule in a running network.
auto editFamily=[&r](Args& a,auto& lists)->std::string{
    const size_t off=a.front()=="no";
    const auto& name=a[off+2];
    if(!bgp::prefixName(name))return "% Для имени используйте до 32 латинских букв, цифры, дефис или подчёркивание.\n";
    auto found=lists.find(name);
    if(off){
        if(found==lists.end())return invalid;
        if(a.size()==off+3)lists.erase(found);
        else if(a.size()==off+5&&a[off+3]=="seq"){
            int seq=integer(a.back(),1,65535);
            if(!found->second.erase(seq))return invalid;
            if(found->second.empty())lists.erase(found);
        }else return "% Укажите no "+a[off]+" prefix-list <имя> [seq <номер>].\n";
    }else{
        if(found==lists.end()&&lists.size()>=64)return "% Не более 64 списков префиксов.\n";
        std::decay_t<decltype(found->second)> rules;
        if(found!=lists.end())rules=found->second;
        if(!bgp::putRule(rules,{a.begin()+3,a.end()}))return invalid;
        lists[name]=std::move(rules);
    }
    r.bgpChanged();
    return {};
};
auto editList=[&r,editFamily](Args& a,Cli&)->std::string{
    return a[a.front()=="no"]=="ipv6"?editFamily(a,r.bgp6Filters):editFamily(a,r.bgpFilters);
};
for(auto familyName:{"ip","ipv6"})for(bool seq:{true,false}){
    std::vector<std::string> head{familyName,"prefix-list","<имя>"};
    if(seq)head.insert(head.end(),{"seq","<номер>"});
    c.add(head,"удалить список или строку с помощью no",editList,true,configs);
    for(auto verb:{"permit","deny"}){
        auto rule=head;rule.insert(rule.end(),{verb,"<сеть/длина>"});
        c.add(rule,"точное совпадение сети и длины",editList,false,configs);
        for(auto op:{"le","ge"}){
            auto range=rule;range.insert(range.end(),{op,"<длина>"});
            c.add(range,"указать длину вложенных префиксов до (le) или от (ge)",editList,false,configs);
            if(std::string(op)=="ge"){
                range.insert(range.end(),{"le","<длина>"});
                c.add(range,"ограничить длину сверху",editList,false,configs);
            }
        }
    }
}
auto printLists=[&r](Args& a,Cli&)->std::string{
    std::ostringstream result;
    auto print=[&](auto& lists){
        for(const auto& [name,list]:lists)if(a.size()==3||name==a.back())
            for(const auto& [seq,rule]:list)result<<a[1]<<" prefix-list "<<name<<" seq "<<seq<<" "<<rule.text()<<"\n";
    };
    if(a[1]=="ipv6")print(r.bgp6Filters);else print(r.bgpFilters);
    return result.str();
};
for(auto name:{"ip","ipv6"}){
    c.add({"show",name,"prefix-list"},"списки фильтрации маршрутов",printLists);
    c.add({"show",name,"prefix-list","<имя>"},"правила выбранного списка",printLists);
}
auto routeView=[&r](Args& a,Cli&)->std::string{
    const bool v6=a[1]=="bgp";
    auto ip=bgp::Endpoint::parse(a[a.size()-2]);
    if(!ip||!r.bgpPeers.count(*ip))return invalid;
    auto& p=r.bgpPeers.at(*ip);
    bool inbound=a.back()!="advertised-routes";
    std::ostringstream text;
    if(v6){
        const auto& paths=inbound?p.session.received6:p.session.sent6;
        for(auto& [key,item]:paths){
            const bool allowed=!inbound||r.bgp6Permits(p,key,true);
            if(!allowed&&a.back()=="routes")continue;
            text<<key.str()<<"   "<<item.global.str();
            if(!item.local.empty())text<<" ("<<item.local.str()<<")";
            text<<"   "<<item.path.pathText()<<item.path.attributes();
            if(!allowed)text<<"   Фильтр "<<p.inbound6;
            if(inbound&&allowed&&p.tag)text<<"   + "<<bgp::communityText(*p.tag);
            text<<"\n";
        }
        return text.str();
    }
    if(ip->native())return "% Используйте show bgp ipv6 unicast neighbors.\n";
    auto& paths=inbound?p.session.received:p.session.sent;
    for(auto& [key,path]:paths){
        bool allowed=!inbound||r.bgpPermits(p,key,true);
        if(!allowed&&a.back()=="routes")continue;
        text<<bgp::label(key)<<"   "<<path.next.str()<<"   "<<path.pathText()<<path.attributes();
        if(!allowed)text<<"   Фильтр "<<p.inbound;
        if(inbound&&allowed&&p.tag)text<<"   + "<<bgp::communityText(*p.tag);
        text<<"\n";
    }
    return text.str();
};
for(auto view:{"advertised-routes","received-routes","routes"}){
    c.add({"show","ip","bgp","neighbors","<IPv4>",view},"показать маршруты этого соседа",routeView);
    c.add({"show","bgp","ipv6","unicast","neighbors","<IP>",view},"маршруты IPv6 этого соседа",routeView);
}
c.add({"show","ip","bgp","<сеть/длина>"},"почему выбран маршрут к сети",[&r](Args& a,Cli&)->std::string{
    auto key=bgp::parsePrefix(a.back());if(!key)return invalid;
    std::ostringstream output;
    if(r.bgpNetworks.count(*key)&&r.bgpOriginates(*key))output<<a.back()<<"  Локальное объявление\n";
    for(auto& [addr,p]:r.bgpPeers){
        auto path=p.session.received.find(*key);if(path==p.session.received.end())continue;
        auto& info=path->second;
        output<<a.back()<<"  "<<addr.str()<<"  NEXT_HOP "<<info.next.str()<<"  AS_PATH "<<info.pathText()
              <<"  LOCAL_PREF "<<(p.preference?p.preference:info.localPref)<<"  MED "<<info.med<<info.attributes()<<"\n";
        if(p.tag)output<<"  + "<<bgp::communityText(*p.tag)<<"\n";
        output<<"  "<<r.bgpWhy(*key,addr)<<"\n";
    }
    return output.str();
});
