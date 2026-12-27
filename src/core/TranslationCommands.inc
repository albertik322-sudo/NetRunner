{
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
    c.add({"show","ip","nat","translations"},"таблица NAT",[&r](Args&,Cli&){if(r.eng)r.nat.age(r.eng->now());return r.nat.translationsStr();});
    c.add({"show","ip","nat","statistics"},"статистика NAT",[&r](Args&,Cli&){
        if(r.eng)r.nat.age(r.eng->now());
        return "Статических правил  "+std::to_string(r.nat.staticNat.size()+r.nat.forwards.size())+
               "\nДинамических записей  "+std::to_string(r.nat.table.size())+
               "\nSNAT  "+std::to_string(r.nat.outgoing)+"   DNAT  "+std::to_string(r.nat.incoming)+
               "\nИсчерпан пул  "+std::to_string(r.nat.exhausted)+"\n";
    });
    c.add({"clear","ip","nat","translation","*"},"очистить динамические записи NAT",[&r](Args&,Cli&)->std::string{
        r.nat.table.clear();return {};
    },false,1<<int(Mode::PrivExec));
}
