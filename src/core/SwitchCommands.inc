// Commands in the interface context. Apply a range atomically so a rejected
// port does not leave half a trunk with a different native VLAN.
auto range=[&sw](Args& a,Cli& c)->std::string{
    std::vector<int> targets;
    if(a[1]=="port-channel"){
        int n=integer(a.back(),1,64);
        for(size_t i=0;i<sw.ports.size();++i)if(sw.portCfg[sw.ports[i].get()].group==n&&n>0)targets.push_back(int(i));
        if(targets.empty())return "% Укажите существующий канал из show etherchannel summary.\n";
    } else {
        std::string spec;for(size_t i=2;i<a.size();++i)spec+=a[i];
        auto dash=spec.find('-');
        if(dash==std::string::npos||dash+1>=spec.size())return invalid;
        auto start=spec.substr(0,dash),stop=spec.substr(dash+1);
        auto slash=start.rfind('/');
        if(slash==std::string::npos)return invalid;
        if(stop.find('/')==std::string::npos)stop=start.substr(0,slash+1)+stop;
        int first=portIndex(sw,start),last=portIndex(sw,stop);
        if(first<0||last<first)return "% Пример диапазона  interface range Fa0/1 - 4\n";
        for(int i=first;i<=last;++i)targets.push_back(i);
    }
    c.configIfIndex=targets.front();c.range=std::move(targets);c.mode=Mode::ConfigIf;return {};
};
cli.add({"interface","range","<порты>"},"диапазон портов Fa0/1-4",range,false,configs);
cli.add({"interface","range","<порты>","<конец>"},"диапазон портов Fa0/1 -4",range,false,configs);
cli.add({"interface","range","<порты>","<конец>","<порт>"},"диапазон портов Fa0/1 - 4",range,false,configs);
cli.add({"interface","port-channel","<группа>"},"общие настройки участников",range,false,configs);
cli.add({"show","etherchannel","summary"},"состояние агрегированных портов",[&sw](Args&,Cli&){return sw.etherSummary();});
cli.add({"show","lacp","neighbor"},"соседи LACP",[&sw](Args&,Cli&){return sw.etherSummary(true);});
cli.add({"show","lacp","internal"},"состояние участников и таймеры",[&sw](Args&,Cli&){return sw.channelDetail(true);});
cli.add({"show","lacp","counters"},"отправленные и принятые LACPDU",[&sw](Args&,Cli&){return sw.channelDetail(true,true);});
cli.add({"show","pagp","neighbor"},"соседи PAgP",[&sw](Args&,Cli&){return sw.channelDetail(false);});
cli.add({"show","pagp","counters"},"счётчики PAgP",[&sw](Args&,Cli&){return sw.channelDetail(false,true);});
auto systemPriority=[&sw](Args& a,Cli&)->std::string{
    int priority=a[0]=="no"?32768:integer(a.back(),1,65535);
    if(priority<1)return invalid;
    sw.setSystemPriority(uint16_t(priority));return {};
};
cli.add({"lacp","system-priority","<1-65535>"},"приоритет системы LACP",systemPriority,false,configs);
cli.add({"lacp","system-priority"},"сброс приоритета системы через no",systemPriority,true,configs);
auto limit=[&sw](Args& a,Cli& c)->std::string{
    if(c.range.empty())return "% Выберите interface port-channel <номер>.\n";
    auto group=sw.portCfg.at(sw.ports.at(c.range.front()).get()).group;
    for(int i:c.range){
        auto& cfg=sw.portCfg.at(sw.ports.at(i).get());
        if(!group||cfg.group!=group||!SwitchL2::ieee(cfg.channelMode))return "% Выберите одну группу LACP.\n";
    }
    bool remove=a[0]=="no",low=a[remove?1:0]=="port-channel";
    int n=remove?(low?1:8):integer(a.back(),1,8);
    if(n<1)return invalid;
    unsigned least=low?unsigned(n):sw.minimum(group),most=low?sw.maximum(group):unsigned(n);
    if(least>most)return "% Минимум активных портов превышает максимум.\n";
    sw.setLimits(group,least,most);return {};
};
cli.add({"port-channel","min-links","<1-8>"},"минимум линий для включения канала",limit,false,onlyIf);
cli.add({"port-channel","min-links"},"сброс минимума через no",limit,true,onlyIf);
cli.add({"lacp","max-bundle","<1-8>"},"число активных линий, остальные в резерве",limit,false,onlyIf);
cli.add({"lacp","max-bundle"},"сброс максимума через no",limit,true,onlyIf);
cli.add({"show","storm-control"},"ограничение широковещательного трафика",[&sw](Args&,Cli&){
    std::string s="Порт    Кадров/с   Отброшено\n";
    for(auto& p:sw.ports)if(auto pps=sw.portCfg[p.get()].stormPps)
        s+=p->name+"   "+std::to_string(pps)+"        "+std::to_string(sw.members.at(p.get()).drops)+"\n";
    return s;
});
cli.add({"show","vtp","status"},"состояние распространения VLAN",[&sw](Args&,Cli&){
    return "VTP v2\nДомен  "+sw.vtpDomain+"\nРежим  "+sw.vtpMode+"\nВерсия конфигурации  "+std::to_string(sw.vtpRevision)+"\n";
});
cli.add({"show","interfaces","switchport"},"административный и рабочий режимы",[&sw](Args&,Cli&){
    std::string r="Порт     Настройка                Рабочий режим\n";
    for(auto& p:sw.ports){
        auto& c=sw.portCfg.at(p.get());std::string type=c.mode==SwitchL2::PortMode::Trunk?"trunk":"access";
        auto mode=c.dynamic.empty()?type:"dynamic "+c.dynamic;
        r+=p->name+"    "+mode+std::string(25-mode.size(),' ')+(sw.carrier(*p)?type:"down")+"\n";
    }return r;
});
auto vtpCommand=[&sw](Args& a,Cli&)->std::string{
    if(a[1]=="domain"){
        if(a.back().size()>32)return invalid;
        if(sw.vtpDomain==a.back())return {};
        sw.vtpDomain=a.back();
    }else{
        if(a.back()!="transparent"&&a.back()!="server"&&a.back()!="client")return invalid;
        if(a.back()==sw.vtpMode)return {};
        sw.vtpMode=a.back();
    }
    sw.pendingVtp.clear();sw.vtpRevision=sw.vtpMode=="server"?1:0;sw.nextVtp=0;
    for(auto& [_,m]:sw.members)m.nextDtp=0;
    return {};
};
cli.add({"vtp","mode","<server|client|transparent>"},"роль в домене VTP",vtpCommand,false,configs);
cli.add({"vtp","domain","<имя>"},"домен обмена VLAN",vtpCommand,false,configs);

auto port=[&sw](Args& a,Cli& c)->std::string{
    auto indexes=c.range.empty()?std::vector<int>{c.configIfIndex}:c.range;
    bool no=a[0]=="no";auto& val=a.back();int n=integer(val,1,4094);
    auto& head=a[no?1:0];
    std::map<Port*,SwitchL2::PortCfg> proposal;
    for(int i:indexes){
        if(i<0||i>=int(sw.ports.size()))return invalid;
        auto p=sw.ports[i].get();auto cfg=sw.portCfg[p];
        if(head=="spanning-tree"){
            if(val=="portfast")cfg.portfast=!no;else cfg.guard=!no;
        }else if(head=="channel-group"){
            if(no){
                if(val!="channel-group" && n!=cfg.group)return invalid;
                cfg.group=0;cfg.channelMode.clear();
            }else{
                int group=integer(a[1],1,64);if(group<1)return invalid;
                cfg.group=uint16_t(group);cfg.channelMode=val;
            }
            if(!SwitchL2::ieee(cfg.channelMode)){cfg.lacpFast=false;cfg.lacpPriority=32768;}
        }else if(head=="lacp"){
            if(!cfg.group||!SwitchL2::ieee(cfg.channelMode))return "% Сначала выберите группу LACP.\n";
            if(a[no?2:1]=="rate"){
                if(!no&&val!="fast"&&val!="normal")return invalid;
                cfg.lacpFast=!no&&val=="fast";
            }else{
                int priority=no?32768:integer(val,1,65535);if(priority<1)return invalid;
                cfg.lacpPriority=uint16_t(priority);
            }
        }else if(head=="storm-control"){
            int pps=no?0:integer(val,1,10000000);if(pps<0)return invalid;
            cfg.stormPps=uint32_t(pps);
        }else if(a[no?2:1]=="nonegotiate"){
            if(!no&&!cfg.dynamic.empty())return "% Сначала выберите статический режим access или trunk.\n";
            cfg.nonegotiate=!no;
        }else if(a[no?2:1]=="port-security"){
            if(val=="port-security")cfg.secure=!no;
            else if(a[2]=="maximum"){
                if(n<1||n>128)return invalid;
                if(n<int(cfg.learned.size()))return "% Сначала освободите занятые MAC-адресами места на порту.\n";
                cfg.maximum=n;
            }
            else if(a[2]=="violation"){
                if(val!="protect"&&val!="restrict"&&val!="shutdown")return invalid;
                cfg.violation=val;
            }else if(val=="sticky")cfg.sticky=!no;
            else{
                if(!cfg.secure&&!no)return "% Сначала включите switchport port-security.\n";
                if(indexes.size()!=1)return "% Выберите один порт для MAC-адреса.\n";
                const bool sticky=a.at(no?4:3)=="sticky";
                auto text=Cli::keyword(val);
                if(text.size()==14&&text[4]=='.'&&text[9]=='.'){
                    text.erase(9,1);text.erase(4,1);
                    for(size_t k=10;k>0;k-=2)text.insert(k,1,':');
                }
                if(text.size()!=17)return invalid;
                for(size_t k=0;k<text.size();++k)if(k%3==2?text[k]!=':':
                    std::string_view("0123456789abcdef").find(text[k])==std::string_view::npos)return invalid;
                auto mac=Mac::parse(text);
                if(!mac||mac->isZero()||mac->isMulticast())return invalid;
                if(no){
                    if(!cfg.learned.count(*mac)||sticky==bool(cfg.configuredMac.count(*mac))||
                       (sticky&&!cfg.sticky))return "% Такого адреса с этим типом привязки нет на порту.\n";
                    cfg.learned.erase(*mac);cfg.configuredMac.erase(*mac);
                }else{
                    if(!cfg.learned.count(*mac)&&int(cfg.learned.size())>=cfg.maximum)
                        return "% Достигнут лимит MAC-адресов на порту. Проверьте show port-security.\n";
                    if(sticky&&cfg.configuredMac.count(*mac))return "% Этот MAC уже закреплён вручную.\n";
                    for(const auto& [other,entry]:sw.portCfg)if(other!=p&&entry.secure&&entry.learned.count(*mac)&&
                        (entry.accessVlan==cfg.accessVlan||entry.mode==SwitchL2::PortMode::Trunk||
                         cfg.mode==SwitchL2::PortMode::Trunk))
                        return "% Этот MAC уже закреплён за другим портом.\n";
                    cfg.learned.insert(*mac);
                    if(sticky)cfg.sticky=true;
                    else cfg.configuredMac.insert(*mac);
                }
            }
        }else if(a[1]=="mode"){
            if(a[2]=="dynamic"){
                if(cfg.nonegotiate||!(val=="auto"||val=="desirable"))return invalid;
                cfg.dynamic=val;cfg.mode=SwitchL2::PortMode::Access;
            }else{
                if(val!="access"&&val!="trunk")return invalid;
                cfg.dynamic.clear();cfg.mode=val=="trunk"?SwitchL2::PortMode::Trunk:SwitchL2::PortMode::Access;
            }
        }else if(a[2]=="allowed"){
            if(!parseVlans(val,cfg.trunkAllowed))return invalid;
        }else{
            if(n<1)return invalid;
            if(a[1]=="access")cfg.accessVlan=n;
            else if(a[1]=="voice")cfg.voice=n;
            else cfg.nativeVlan=n;
        }
        proposal[p]=std::move(cfg);
    }
    for(auto& [p,nc]:proposal)std::swap(sw.portCfg[p],nc);
    bool valid=true;
    for(auto& [p,_]:proposal)if(!sw.validMember(p,sw.portCfg[p]))valid=false;
    for(auto& [p,nc]:proposal)std::swap(sw.portCfg[p],nc);
    if(!valid)return "% Проверьте режим, скорость и VLAN всех участников. В канале до 8 портов без Port Security.\n";
    for(auto& [p,nc]:proposal){
        if(a[1]=="access"&&!sw.vlans.count(nc.accessVlan))sw.vlanCreate(nc.accessVlan);
        sw.setPortConfig(p,nc);
    }
    return {};
};
cli.add({"channel-group","<1-64>","mode","<режим>"},"LACP active/passive, PAgP desirable/auto или on",port,false,onlyIf);
cli.add({"lacp","rate","<fast|normal>"},"как часто сосед должен передавать LACPDU",port,false,onlyIf);
cli.add({"lacp","rate"},"сброс таймера через no",port,true,onlyIf);
cli.add({"lacp","port-priority","<1-65535>"},"приоритет выбора линии LACP",port,false,onlyIf);
cli.add({"lacp","port-priority"},"сброс приоритета через no",port,true,onlyIf);
auto removeChannel=[port](Args& a,Cli& c)->std::string{
    if(a.front()!="no")return "% Укажите mode active, passive, desirable, auto или on.\n";
    return port(a,c);
};
cli.add({"channel-group"},"убрать порт из канала через no channel-group",removeChannel,true,onlyIf);
cli.add({"channel-group","<1-64>"},"номер канала",removeChannel,true,onlyIf);
cli.add({"switchport","mode","dynamic","<desirable|auto>"},"согласовать транк через DTP",port,false,onlyIf);
cli.add({"switchport","nonegotiate"},"запретить DTP",port,true,onlyIf);
cli.add({"storm-control","broadcast","level","pps","<пакетов/с>"},"лимит широковещательных кадров",port,false,onlyIf);
cli.add({"storm-control","broadcast"},"сбросить лимит через no storm-control broadcast",port,true,onlyIf);

