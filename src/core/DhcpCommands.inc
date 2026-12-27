    c.add({"ip","dhcp","pool","<имя>"},"настроить пул адресов",[&r](Args& a,Cli& cl)->std::string{
        if(a.front()=="no"){r.pools.erase(a.back());cl.mode=Mode::Config;return {};}
        if(r.pools.size()>=128&&!r.pools.count(a.back()))return invalid;
        r.pools[a.back()];cl.context=a.back();cl.mode=Mode::Dhcp;return {};
    },true,configs);
    auto exclude=[&r](Args& a,Cli&)->std::string{
        int k=a[0]=="no";auto lo=Ipv4::parse(a[3+k]),hi=Ipv4::parse(a.back());
        if(!lo||!hi||*hi<*lo)return invalid;
        auto pair=std::make_pair(*lo,*hi);auto& items=r.exclusions;
        items.erase(std::remove(items.begin(),items.end(),pair),items.end());
        if(!k){if(items.size()>=4096)return invalid;items.push_back(pair);}
        return {};
    };
    c.add({"ip","dhcp","excluded-address","<адрес>"},"исключить адрес",exclude,true,configs);
    c.add({"ip","dhcp","excluded-address","<адрес>","<конец>"},"исключить диапазон",exclude,true,configs);
    auto dhcpNetwork=[&r](Args& a,Cli& cl)->std::string{
        if(a.front()=="no")return invalid;
        auto net=Ipv4::parse(a[1]),mask=Ipv4::parse(a[2]);
        if(!net||!mask||maskLength(*mask)<1||maskLength(*mask)>30||(net->v&~mask->v))return invalid;
        if(!r.pools.count(cl.context))return invalid;
        auto& p=r.pools.at(cl.context);
        for(auto& [key,other]:r.pools)if(key!=cl.context&&other.poolStart.v&&
           !(other.poolEnd.v<net->v+1||other.poolStart.v>(net->v|~mask->v)-1))return "% Подсеть пересекается с пулом "+key+".\n";
        if(p.poolStart.v==net->v+1&&p.mask==*mask)return {};
        p.mask=*mask;p.prefixLen=maskLength(*mask);
        p.poolStart=Ipv4(net->v+1);p.poolEnd=Ipv4((net->v|~mask->v)-1);p.taken.clear();p.leases.clear();p.conflicts.clear();return {};
    };
    auto poolParam=[&r](Args& a,Cli& cl)->std::string{
        bool reset=a.front()=="no";
        auto value=reset?std::optional<Ipv4>(Ipv4()):Ipv4::parse(a.back());
        if(!value||(!reset&&(!value->v||value->v>=0xe0000000u)))return invalid;
        if(!r.pools.count(cl.context))return invalid;
        auto& p=r.pools.at(cl.context);
        (a[reset?1:0]=="default-router"?p.gateway:p.dns)=*value;return {};
    };
    for(auto k:{"default-router","dns-server"}){
        c.add({k},"сбросить параметр DHCP",poolParam,true,onlyPool);
        c.add({k,"<адрес>"},"параметр для клиентов DHCP",poolParam,true,onlyPool);
    }
    auto lease=[&r](Args& a,Cli& cl)->std::string{
        if(!r.pools.count(cl.context))return invalid;
        auto& pool=r.pools.at(cl.context);
        if(a.front()=="no"){pool.leaseTime=86400*SEC;return {};}
        if(a.size()<2)return invalid;
        int d=integer(a[1],0,365),h=a.size()>2?integer(a[2],0,23):0,m=a.size()>3?integer(a[3],0,59):0;
        if(d<0||m<0||h<0||!(d+h+m))return invalid;
        pool.leaseTime=Ns(d*1440+h*60+m)*60*SEC;
        return {};
    };
    c.add({"lease"},"сбросить срок аренды DHCP",lease,true,onlyPool);
    c.add({"lease","<сутки>"},"дни аренды от 1 до 365",lease,false,onlyPool);
    c.add({"lease","<сутки>","<часы>"},"дни и часы",lease,false,onlyPool);
    c.add({"lease","<сутки>","<часы>","<минуты>"},"дни, часы и минуты",lease,false,onlyPool);
    c.add({"ip","helper-address","<адрес>"},"сервер для DHCP Relay",[&r](Args& a,Cli& cl)->std::string{
        auto ip=Ipv4::parse(a.back());if(!ip)return invalid;
        if(a.front()!="no"&&!r.ifaces[cl.configIfIndex].vrf.empty())return "% Для DHCP Relay нужен интерфейс в общей таблице.\n";
        r.ifaces[cl.configIfIndex].helper=a.front()=="no"?Ipv4():*ip;return {};
    },true,onlyIf);
    c.add({"show","ip","dhcp","binding"},"выданные адреса",[&r](Args&,Cli&){
        auto now=r.eng?r.eng->now():0;
        std::string t="Пул  IPv4  MAC  Осталось  Состояние\n";
        for(auto& [name,p]:r.pools)for(auto& [mac,l]:p.leases)if(l.expiresAt>now)
            t+=name+"  "+l.ip.str()+"  "+mac.str()+"  "+std::to_string((l.expiresAt-now+SEC-1)/SEC)+" с  "+(l.offered?"OFFER":"BOUND")+"\n";
        return t;
    });
    c.add({"show","ip","dhcp","pool"},"размер и заполнение пулов",[&r](Args&,Cli&){
        auto now=r.eng?r.eng->now():0;
        std::string t="Пул  Диапазон  Свободно  Всего  Аренда\n";
        for(auto& [name,p]:r.pools){
            r.refreshPool(p);
            t+=name+"  "+p.poolStart.str()+" – "+p.poolEnd.str()+"  "+std::to_string(p.availableCount(now))+"  "+
                std::to_string(p.availableCount(now,true))+"  "+std::to_string(p.leaseTime/SEC)+" с\n";
        }
        return t;
    });
    c.add({"show","ip","dhcp","conflict"},"конфликты IPv4, обнаруженные клиентами",[&r](Args&,Cli&){
        auto now=r.eng?r.eng->now():0;std::string t="Пул  IPv4  До повторной выдачи\n";
        for(auto& [name,p]:r.pools)for(auto& [addr,until]:p.conflicts)if(until>now)
            t+=name+"  "+Ipv4(addr).str()+"  "+std::to_string((until-now+SEC-1)/SEC)+" с\n";
        return t;
    });
    c.add({"clear","ip","dhcp","conflict","<адрес>"},"разрешить повторную выдачу адреса или * для всех",[&r](Args& a,Cli&)->std::string{
        auto ip=Ipv4::parse(a.back());
        if(!ip&&a.back()!="*")return invalid;
        for(auto& item:r.pools){
            auto& p=item.second;
            if(ip)p.conflicts.erase(ip->v);else p.conflicts.clear();
        }
        return {};
    },false,1<<int(Mode::PrivExec));
