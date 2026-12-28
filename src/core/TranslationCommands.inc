{
    c.add({"ip","nat","hairpin"},"доступ к внешним адресам NAT из своей сети",[&r](Args& a,Cli&)->std::string{
        r.nat.hairpin=a.front()!="no";return {};
    },true,configs);
    c.add({"ip","nat","inside","source","static","<локальный>","<глобальный>"},"двусторонняя трансляция адреса",[&r](Args& a,Cli&)->std::string{
        auto from=Ipv4::parse(a[a.size()-2]),to=Ipv4::parse(a.back());
        if(!from||!to||!r.nat.publish(*from,*to,0,0,0,a.front()=="no"))return "% Проверьте адреса и конфликты с другими правилами NAT.\n";
        return {};
    },true,configs);
    for(auto proto:{"tcp","udp"})c.add({"ip","nat","inside","source","static",proto,"<локальный>","<порт>","<глобальный>","<порт>"},
        "опубликовать один порт внутреннего сервера",[&r](Args& a,Cli&)->std::string{
        auto k=a.size()-4;
        auto from=Ipv4::parse(a[k]),to=Ipv4::parse(a[k+2]);
        int local=integer(a[k+1],1,65535),global=integer(a[k+3],1,65535);
        if(!from||!to||!r.nat.publish(*from,*to,a[k-1]=="tcp"?6:17,local,global,a.front()=="no"))
            return "% Проверьте порты, адреса и конфликты с другими правилами NAT.\n";
        return {};
    },true,configs);
    c.add({"ip","nat","pool","<имя>","<начало>","<конец>","netmask","<маска>"},"диапазон внешних адресов",[&r](Args& a,Cli&)->std::string{
        auto start=Ipv4::parse(a[4]),end=Ipv4::parse(a[5]),mask=Ipv4::parse(a[7]);
        if(!start||!end||!mask||a[3].size()>64||(r.nat.pools.size()>=128&&!r.nat.pools.count(a[3])))return invalid;
        Nat::Pool pool{*start,*end,*mask};
        if(!r.nat.canUse(pool))return "% Нужен диапазон до 4096 свободных адресов в одной подсети.\n";
        for(auto& iface:r.ifaces)if(iface.ip.v>=start->v&&iface.ip.v<=end->v)return "% В диапазоне есть адрес маршрутизатора.\n";
        r.nat.pools[a[3]]=pool;
        if(r.nat.pool==a[3])r.nat.table.clear();
        return {};
    },false,configs);
    c.add({"ip","nat","pool","<имя>"},"no ip nat pool удаляет неиспользуемый пул",[&r](Args& a,Cli&)->std::string{
        if(a.front()!="no")return "% Укажите первый и последний адреса, затем netmask и маску.\n";
        if(r.nat.pool==a.back())return "% Сначала снимите активное правило для этого пула.\n";
        r.nat.pools.erase(a.back());return {};
    },true,configs);
    auto dynamic=[&r](Args& a,Cli&)->std::string{
        auto off=size_t(a.front()=="no");
        bool pat=a.back()=="overload",usePool=a[6+off]=="pool";
        auto& name=a[7+off];auto& acl=a[5+off];
        int i=usePool?-1:portIndex(r,name);
        if(off){
            if(r.natList!=acl||(usePool?r.nat.pool!=name:r.natPort!=i)||pat!=r.nat.patEnabled)return invalid;
            r.natList.clear();r.natPort=-1;r.nat.clearDynamic();return {};
        }
        if(r.findAcl(acl)<0)return "% Сначала создайте список доступа для выбора источников.\n";
        if(usePool){
            auto it=r.nat.pools.find(name);
            if(it==r.nat.pools.end()||!r.nat.canUse(it->second))return "% Укажите существующий пул без конфликтов.\n";
        }else if(i<0||!pat)return "% Проверьте имя внешнего интерфейса.\n";
        r.nat.clearDynamic();r.natPort=i;r.natList=acl;
        if(usePool)r.nat.pool=name;else r.nat.insideGlobal=r.ifaces[i].ip;
        r.nat.patEnabled=pat;return {};
    };
    c.add({"ip","nat","inside","source","list","<ACL>","interface","<порт>","overload"},"PAT через адрес внешнего порта",dynamic,true,configs);
    c.add({"ip","nat","inside","source","list","<ACL>","pool","<имя>"},"SNAT с адресом из пула",dynamic,true,configs);
    c.add({"ip","nat","inside","source","list","<ACL>","pool","<имя>","overload"},"PAT с адресами из пула",dynamic,true,configs);
    auto policy=[&r](Args& a,Cli&)->std::string{
        auto& n=r.nat;bool off=a.front()=="no";
        auto field=a[3+int(off)];
        auto now=r.eng?r.eng->now():0;
        n.age(now);
        if(field=="filtering"){
            if(!off&&a.back()==field)return invalid;
            n.filtering=off||a.back()=="endpoint-independent"?Nat::Independent:
                        a.back()=="address-dependent"?Nat::Address:Nat::Endpoint;
        }else if(field=="max-entries"){
            int limit=off?8192:integer(a.back(),1,8192);
            if(limit<1)return "% Лимит динамических записей от 1 до 8192.\n";
            n.maxEntries=unsigned(limit);
        }else if(field=="port-timeout"){
            if(a.size()<7)return invalid;
            int port=integer(a[5+int(off)],1,65535);
            int seconds=off?0:integer(a.back(),1,604800);
            if(!n.setService(a[4+int(off)]=="tcp"?6:17,port,seconds))return invalid;
        }else if(field=="preserve-port")n.preservePort=!off;
        else if(field=="parity")n.parity=!off;
        else if(field=="paired-pool")n.paired=!off;
        else if(!n.setTimer(field,off?0:integer(a.back(),1,604800)))return "% Интервал от 1 до 604800 секунд.\n";
        n.age(now);return {};
    };
    for(auto timer:r.nat.timers()){
        c.add({"ip","nat","translation",timer.name,"<секунды>"},"срок хранения трансляции при простое",policy,true,configs);
        c.add({"ip","nat","translation",timer.name},"с no вернуть стандартное время",policy,true,configs);
    }
    for(auto proto:{"tcp","udp"}){
        c.add({"ip","nat","translation","port-timeout",proto,"<порт>","<секунды>"},"таймер конкретной внешней службы",policy,true,configs);
        c.add({"ip","nat","translation","port-timeout",proto,"<порт>"},"с no снять таймер для порта",policy,true,configs);
    }
    c.add({"ip","nat","translation","max-entries","<1-8192>"},"лимит динамических записей",policy,true,configs);
    c.add({"ip","nat","translation","max-entries"},"с no снять ограничение числа трансляций",policy,true,configs);
    for(auto type:{"endpoint-independent","address-dependent","address-port-dependent"})
        c.add({"ip","nat","translation","filtering",type},"выбор фильтра входящих TCP и UDP в PAT",policy,true,configs);
    c.add({"ip","nat","translation","filtering"},"с no разрешить все источники для действующей записи PAT",policy,true,configs);
    c.add({"ip","nat","translation","preserve-port"},"пытаться сохранить свободный порт от 1024",policy,true,configs);
    c.add({"ip","nat","translation","parity"},"сохранять чётность при замене порта UDP",policy,true,configs);
    c.add({"ip","nat","translation","paired-pool"},"выдавать одному узлу один и тот же адрес пула PAT",policy,true,configs);
    c.add({"show","zone","security"},"зоны и привязка портов",[&r](Args&,Cli&){
        std::ostringstream o;
        o<<"Зонный экран  "<<(r.firewall.enabled?"включён":"выключен")<<"\n";
        for(int i=0;i<int(r.ports.size());++i)o<<r.ports.at(i)->name<<"    "<<fw::name(r.securityZone(i))<<"\n";
        return o.str();
    });
    c.add({"show","policy-map","type","inspect","zone-pair","sessions"},"сеансы между зонами и оставшееся время",[&r](Args&,Cli&){
        auto& f=r.firewall;auto now=r.eng?r.eng->now():0;f.expire(now);
        std::ostringstream o;
        o<<"Сеансы  "<<f.sessions.size()<<" / "<<f.maxSessions<<"    Истекло  "<<f.expired
         <<"    Передачи TFTP  "<<f.relatedTransfers<<"\n";
        for(auto& [key,s]:f.sessions)
            o<<fw::name(key.src.zone)<<" → "<<fw::name(key.dst.zone)<<"    № "<<s.rule+1<<"    "<<key.text()<<"    "
             <<s.text()<<"    "<<s.sent<<" / "<<s.received<<"    "<<(s.expires-now+SEC-1)/SEC<<" с\n";
        return o.str();
    });
    c.add({"show","ip","nat","translations","verbose"},"внешние узлы, состояние и время до удаления",[&r](Args&,Cli&){
        auto now=r.eng?r.eng->now():0;r.nat.age(now);return r.nat.report(now);
    });
    c.add({"show","ip","nat","translations"},"таблица NAT",[&r](Args&,Cli&){if(r.eng)r.nat.age(r.eng->now());return r.nat.translationsStr();});
    c.add({"show","ip","nat","statistics"},"статистика NAT",[&r](Args&,Cli&){
        if(r.eng)r.nat.age(r.eng->now());
        return "Статических правил  "+std::to_string(r.nat.staticNat.size()+r.nat.forwards.size())+
               "\nДинамических записей  "+std::to_string(r.nat.table.size())+
               " / "+std::to_string(r.nat.maxEntries)+"   Сеансов  "+std::to_string(r.nat.flowCount())+
               "\nСоздано  "+std::to_string(r.nat.created)+"   Истекло  "+std::to_string(r.nat.expired)+
               "\nФильтр PAT  "+r.nat.filterName(r.nat.filtering)+"   Отклонено  "+std::to_string(r.nat.rejected)+
               "\nFIN или RST без сеанса  "+std::to_string(r.nat.orphaned)+
               "\nSNAT  "+std::to_string(r.nat.outgoing)+"   DNAT  "+std::to_string(r.nat.incoming)+
               "\nHairpin NAT  "+(r.nat.hairpin?"включён":"выключен")+"   Пакетов  "+std::to_string(r.nat.reflected)+
               "\nИсчерпан пул  "+std::to_string(r.nat.exhausted)+"\n";
    });
    c.add({"clear","ip","nat","translation","*"},"очистить динамические записи NAT",[&r](Args&,Cli&)->std::string{
        r.nat.table.clear();return {};
    },false,1<<int(Mode::PrivExec));
}
