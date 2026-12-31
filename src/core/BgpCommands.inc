// IOS-compatible core commands. local-preference and med here are direct
// simulator controls, equivalent to applying a simple policy on a neighbor.
{
    constexpr auto only=1<<int(Mode::Bgp);
    auto parseAs=[](const std::string& str){
        uint32_t n=0;auto end=str.data()+str.size();
        auto rc=std::from_chars(str.data(),end,n);
        return rc.ec==std::errc{}&&rc.ptr==end&&bgp::validAs(n)?n:0u;
    };
    c.add({"router","bgp","<AS>"},"настроить BGP для автономной системы",[&r,parseAs](Args& a,Cli& cl)->std::string{
        auto asn=parseAs(a.back());
        if(!asn)return "% Укажите допустимый номер AS. Например, 65001.\n";
        if(r.bgpAs&&r.bgpAs!=asn)return "% Сначала удалите процесс командой no router bgp "+std::to_string(r.bgpAs)+".\n";
        if(a.front()=="no"){r.bgpRemove();cl.mode=Mode::Config;return {};}
        r.bgpAs=asn;cl.mode=Mode::Bgp;r.refreshRoutingLinks();return {};
    },true,configs);
    c.add({"bgp","ebgp-requires-policy"},"отдельно разрешать импорт и экспорт eBGP списками префиксов",[&r](Args& a,Cli&)->std::string{
        r.bgpRequirePolicy=a.front()!="no";r.bgpChanged();return {};
    },true,only);
    c.add({"bgp","bestpath","compare-routerid"},"при равных внешних путях выбирать меньший Router ID",[&r](Args& a,Cli&)->std::string{
        r.bgpCompareRouterId=a.front()!="no";r.bgpChanged();return {};
    },true,only);
    auto internalPaths=[&r](Args& a,Cli&)->std::string{
        const int paths=a.front()=="no"?1:integer(a.back(),1,16);
        if(paths<1)return "% Укажите число равных путей от 1 до 16.\n";
        r.bgpIbgpPaths=uint8_t(paths);
        r.bgpChanged();return {};
    };
    c.add({"maximum-paths","ibgp","<1–16>"},"равные пути iBGP для IPv4 и IPv6",internalPaths,true,only);
    c.add({"maximum-paths","ibgp"},"no возвращает один путь iBGP",internalPaths,true,only);
    c.add({"bgp","router-id","<IPv4>"},"уникальный идентификатор маршрутизатора",[&r](Args& a,Cli&)->std::string{
        auto id=Ipv4::parse(a.back());if(!id||!id->v)return invalid;
        r.bgpRouterId=a.front()=="no"?Ipv4{}:*id;r.bgpStop(true);r.refreshRoutingLinks();return {};
    },true,only);
    c.add({"bgp","cluster-id","<IPv4>"},"идентификатор кластера отражателей iBGP",[&r](Args& a,Cli&)->std::string{
        auto id=Ipv4::parse(a.back());if(!id||!id->v)return invalid;
        r.bgpClusterId=a.front()=="no"?Ipv4{}:*id;r.bgpStop(true);r.refreshRoutingLinks();return {};
    },true,only);
    c.add({"timers","bgp","<Keepalive>","<Hold>"},"интервалы в секундах, 0 0 отключает оба таймера BGP",[&r](Args& a,Cli&)->std::string{
        int keep=integer(a[a.size()-2],0,65535),hold=integer(a.back(),0,65535);
        if(!bgp::validTimers(keep,hold))return invalid;
        r.bgpKeep=a.front()=="no"?30:keep;r.bgpHold=a.front()=="no"?90:hold;
        r.bgpStop(true);r.refreshRoutingLinks();return {};
    },true,only);
    constexpr int only6=1<<int(Mode::Bgp6);
    auto family6=[](Args&,Cli& cl)->std::string{cl.mode=Mode::Bgp6;return {};};
    c.add({"address-family","ipv6"},"выбрать семейство IPv6",family6,false,only);
    c.add({"address-family","ipv6","unicast"},"маршруты IPv6 по соединению BGP",family6,false,only);
    c.add({"show","bgp","ipv6","unicast"},"полученные пути IPv6 и причины выбора",[&r](Args&,Cli&){return r.bgp6Show();});
    c.add({"show","bgp","ipv6","unicast","summary"},"согласование IPv6 и число маршрутов",[&r](Args&,Cli&){return r.bgp6Show(true);});
    constexpr int onlyVpn=1<<int(Mode::BgpVpn);
    auto family=[](Args&,Cli& cl)->std::string{cl.mode=Mode::BgpVpn;return {};};
    c.add({"address-family","vpnv4"},"выбрать семейство VPN-IPv4",family,false,only);
    c.add({"address-family","vpnv4","unicast"},"маршруты VPNv4 по iBGP",family,false,only);
    c.add({"exit-address-family"},"вернуться к параметрам BGP",[](Args&,Cli& cl)->std::string{cl.mode=Mode::Bgp;return {};},false,onlyVpn|only6);
    c.add({"neighbor","<IP>","activate"},"включить обмен выбранным семейством с соседом",[&r](Args& a,Cli& cl)->std::string{
        auto ip=bgp::Endpoint::parse(a[a.size()-2]);
        if(!ip||!r.bgpPeers.count(*ip))return "% Сначала настройте соседа в router bgp.\n";
        if(a.front()!="no"&&r.bgpPeers.at(*ip).noCapabilities)
            return "% Сначала верните обмен возможностями командой no neighbor "+ip->str()+" dont-capability-negotiate.\n";
        if(cl.mode==Mode::Bgp6){r.bgp6Activate(r.bgpPeers.at(*ip),a.front()!="no");return {};}
        if(ip->native())return "% Для VPNv4 выберите соединение по IPv4.\n";
        return r.vpnActivate(r.bgpPeers.at(*ip),a.front()!="no")?"":"% Для VPNv4 выберите соседа в своей AS.\n";
    },true,onlyVpn|only6);
    c.add({"show","bgp","vpnv4","unicast","all"},"VPNv4, сервисные метки и импорт в VRF",[&r](Args&,Cli&){return r.vpnShow();});
    c.add({"show","ip","bgp","vpnv4","all"},"сети клиентов и причины выбора",[&r](Args&,Cli&){return r.vpnShow();});
    auto neighbor=[&r,parseAs](Args& a,Cli& cl)->std::string{
        int off=a.front()=="no";
        auto addr=bgp::Endpoint::parse(a[off+1]);if(!addr)return invalid;
        if(!off&&r.bgpOwn(*addr))return "% Это собственный адрес маршрутизатора. Укажите адрес соседа.\n";
        auto peer=r.bgpPeers.find(*addr);
        if(int(a.size())==off+2){
            if(!off)return "% Допишите remote-as и номер AS соседа.\n";
            r.bgpSetPeer(*addr,0);return {};
        }
        auto& op=a[off+2];
        if(op=="remote-as"){
            auto asn=parseAs(a.back());if(!asn)return invalid;
            if(!off&&peer==r.bgpPeers.end()&&r.bgpPeers.size()>=64)return "% Не более 64 соседей на этом устройстве.\n";
            r.bgpSetPeer(*addr,off?0:asn);return {};
        }
        if(peer==r.bgpPeers.end())return "% Укажите номер AS этого соседа командой neighbor "+addr->str()+" remote-as <AS>.\n";
        auto& p=peer->second;
        if(addr->native()&&cl.mode!=Mode::Bgp6&&(op=="next-hop-self"||op=="prefix-list"))
            return "% Сначала выберите address-family ipv6 unicast.\n";
        if(op=="dont-capability-negotiate"){
            if(!off&&(addr->native()||p.vpnv4||p.ipv6||r.bgpAs>65535||p.asn>65535))
                return "% Режим совместимости доступен для IPv4 unicast с двухбайтовыми номерами обеих AS.\n";
            r.bgpClassic(p,!off);
            return {};
        }
        if(op=="next-hop-self")(cl.mode==Mode::Bgp6?p.self6:p.nextHopSelf)=!off;
        else if(op=="ebgp-multihop"||op=="ttl-security"||op=="transport"||op=="disable-connected-check"){
            if(op!="transport"&&p.asn==r.bgpAs&&!off)return "% Эта настройка нужна для eBGP.\n";
            auto hops=p.multihop,secure=p.gtsm;
            bool skip=p.skipConnected,passive=p.passive;
            if(op=="transport")passive=!off;
            else if(op=="disable-connected-check")skip=!off;
            else if(op=="ttl-security"){
                int count=off?0:integer(a.back(),1,255);
                if(count<0)return invalid;
                secure=unsigned(count);
            }else{
                int count=off?0:int(a.size())==3?255:integer(a.back(),1,255);
                if(count<0)return invalid;
                hops=unsigned(count);
            }
            if(hops&&secure)return "% Сначала выключите второй режим. TTL Security и ebgp-multihop несовместимы.\n";
            r.bgpTransport(p,hops,secure,skip,passive,p.source);
        }
        else if(op=="advertisement-interval"){
            int n=off?0:integer(a.back(),0,600);
            if(n<0)return invalid;
            p.interval=unsigned(n);
        }else if(op=="update-source"){
            int j=off?-1:portIndex(r,a.back());
            if(!off&&(j<0||!r.ifaces.at(j).vrf.empty()))return "% Для BGP укажите свой интерфейс в общей таблице.\n";
            auto name=off?std::string{}:r.ports.at(j)->name;
            r.bgpTransport(p,p.multihop,p.gtsm,p.skipConnected,p.passive,name);
        }else if(op=="route-reflector-client"){
            if(!off&&p.asn!=r.bgpAs)return "% Клиент отражателя должен находиться в своей AS.\n";
            p.client=!off;
        }else if(op=="prefix-list"){
            auto& name=a[off+3];
            if(!bgp::prefixName(name))return invalid;
            auto& field=cl.mode==Mode::Bgp6?(a.back()=="in"?p.inbound6:p.outbound6):
                (a.back()=="in"?p.inbound:p.outbound);
            if(off&&field!=name)return invalid;
            field=off?"":name;
        }else if(op=="set-community"){
            if(off)p.tag.reset();
            else{
                if(int(a.size())!=off+4)return invalid;
                auto tag=bgp::readCommunity(a.back());if(!tag)return invalid;
                p.tag=tag;
            }
        }else if(op=="maximum-prefix"){
            int n=off?4096:integer(a.back(),1,4096);
            if(n<1)return invalid;
            if(unsigned(n)!=p.maxPrefixes)p.limitReached=false;
            p.maxPrefixes=unsigned(n);
        }else{
            int n=integer(a.back(),op=="med"?0:1,2147483647);if(n<0)return invalid;
            if(op=="med")peer->second.med=off?0:n;
            else peer->second.preference=off?0:n;
        }
        r.bgpChanged();return {};
    };
    c.add({"neighbor","<IP>"},"удалить соседа с помощью no neighbor",neighbor,true,only);
    c.add({"neighbor","<IP>","remote-as","<AS>"},"номер автономной системы соседа",neighbor,true,only);
    c.add({"neighbor","<IP>","dont-capability-negotiate"},"отправлять OPEN без расширений для старого соседа IPv4",neighbor,true,only);
    c.add({"neighbor","<IP>","ebgp-multihop"},"разрешить удалённого соседа с TTL 255, через no вернуть обычную проверку",neighbor,true,only);
    c.add({"neighbor","<IP>","ebgp-multihop","<TTL>"},"разрешить eBGP через несколько сетей, TTL 1–255",neighbor,true,only);
    c.add({"neighbor","<IP>","ttl-security","hops","<число>"},"GTSM, отправлять с TTL 255 и проверять удалённость",neighbor,true,only);
    c.add({"neighbor","<IP>","ttl-security","hops"},"снять проверку TTL через no",neighbor,true,only);
    c.add({"neighbor","<IP>","disable-connected-check"},"проверять доступность адреса через таблицу маршрутов",neighbor,true,only);
    c.add({"neighbor","<IP>","transport","connection-mode","passive"},"ожидать входящее соединение TCP",neighbor,true,only);
    c.add({"neighbor","<IP>","update-source","<порт>"},"отправлять сообщения BGP с адреса этого порта",neighbor,true,only);
    c.add({"neighbor","<IP>","update-source"},"вернуть исходящий порт через no",neighbor,true,only);
    c.add({"neighbor","<IP>","advertisement-interval","<секунды>"},"интервал обновлений одного префикса, 0–600 с",neighbor,true,only);
    c.add({"neighbor","<IP>","advertisement-interval"},"снять ограничение через no",neighbor,true,only);
    c.add({"neighbor","<IP>","next-hop-self"},"указать свой адрес в качестве NEXT_HOP",neighbor,true,only|only6);
    c.add({"neighbor","<IP>","route-reflector-client"},"отражать пути этого клиента внутри AS",neighbor,true,only);
    for(auto dir:{"in","out"})c.add({"neighbor","<IP>","prefix-list","<список>",dir},
        "фильтр сетей на приёме (in) или отправке (out)",neighbor,true,only|only6);
    for(auto key:{"maximum-prefix","set-community"}){
        std::string option=key;
        auto help=option=="maximum-prefix"?"предел полученных сетей, от 1 до 4096":"добавить метку входящим путям, AS:число, no-export или no-advertise";
        c.add({"neighbor","<IP>",option},help,neighbor,true,only);
        c.add({"neighbor","<IP>",option,option=="maximum-prefix"?"<лимит>":"<метка>"},help,neighbor,true,only);
    }
    c.add({"neighbor","<IP>","local-preference","<число>"},"приоритет полученных путей внутри AS",neighbor,true,only);
    c.add({"neighbor","<IP>","med","<число>"},"метрика входа в свою AS для eBGP",neighbor,true,only);
    c.add({"network","<сеть>","mask","<маска>"},"объявить сеть при наличии точного маршрута",[&r](Args& a,Cli&)->std::string{
        auto net=Ipv4::parse(a[a.size()-3]),mask=Ipv4::parse(a.back());
        if(!net||!mask||maskLength(*mask)<0||(net->v&~mask->v)||net->v>=0xe0000000)return invalid;
        bgp::Prefix key{net->v,mask->v};
        if(a.front()=="no")r.bgpNetworks.erase(key);
        else if(r.bgpNetworks.size()<512||r.bgpNetworks.count(key))r.bgpNetworks.insert(key);
        else return "% Не более 512 сетей на одном маршрутизаторе.\n";
        r.bgpChanged();return {};
    },true,only);
    #include "BgpListCommands.inc"
    c.add({"show","ip","bgp","summary"},"состояние соседей BGP и число принятых сетей",[&r](Args&,Cli&)->std::string{
        if(!r.bgpAs)return "BGP не настроен.\n";
        std::ostringstream out;
        out<<"BGP router ID "<<r.bgpRid().str()<<", AS "<<r.bgpAs<<"\n";
        out<<"Сосед             AS          Вход   Выход  Состояние    Сетей\n";
        for(auto& [addr,p]:r.bgpPeers)if(!addr.native()){
            auto& s=p.session;
            out<<std::left<<std::setw(18)<<addr.str()<<std::setw(12)<<p.asn<<std::setw(7)<<s.in<<std::setw(7)<<s.out
               <<std::setw(13)<<bgp::stageName(s.state)<<s.received.size()<<"\n";
            if(!s.reason.empty())out<<"  "<<s.reason<<"\n";
        }
        return out.str();
    });
    auto detail=[&r](Args& args,Cli&){
        const bool v6=args[1]=="bgp";
        std::ostringstream o;
        for(auto& [addr,p]:r.bgpPeers){
            if(v6?!p.ipv6&&!addr.native():addr.native())continue;
            auto& s=p.session;
            o<<addr.str()<<"  "<<(p.asn==r.bgpAs?"iBGP":"eBGP")<<" AS "<<p.asn<<"  "<<bgp::stageName(s.state)<<"\n"
             <<"  Router ID "<<s.remoteId.str()<<"  Hold "<<s.hold<<"  AS4 "<<(s.as4?"да":"нет")<<"\n";
            if(p.noCapabilities)o<<"  Режим совместимости, OPEN без расширений\n";
            o<<"  UPDATE "<<s.updateCount<<"  MRAI "<<p.interval<<" с  Отложено "<<s.deferred<<"\n";
            o<<"  TCP "<<(p.passive?"пассивный":s.connection?(s.initiated?"исходящий":"входящий"):"ожидание")
             <<(addr.native()?"  IPv6 · Hop Limit ":"  TTL ")<<int(p.ttl(p.asn==r.bgpAs))<<"  Встречных открытий "<<p.collisions<<"\n";
            if(p.vpnv4)o<<"  VPNv4 "<<(s.vpnv4?"согласовано":"ожидание")<<"  RX "<<s.vpnReceived.size()<<"  TX "<<s.vpnSent.size()<<"\n";
            if(p.gtsm)o<<(addr.native()?"  GTSM, минимум Hop Limit ":"  GTSM, минимальный TTL ")<<p.minTtl()<<"  Отброшено "<<p.ttlDrops<<"\n";
            if(!p.source.empty())o<<"  Исходящий интерфейс "<<p.source<<"\n";
            if(r.bgpRequirePolicy&&p.asn!=r.bgpAs){
                if((v6?p.inbound6:p.inbound).empty())o<<"  Импорт запрещён без входной политики eBGP\n";
                if((v6?p.outbound6:p.outbound).empty())o<<"  Экспорт запрещён без выходной политики eBGP\n";
            }
            if(p.client)o<<"  Клиент отражателя, кластер "<<r.bgpCluster().str()<<"\n";
            o<<"  Route Refresh "<<(s.refresh?"да":"нет")<<"  RX "<<s.refreshIn<<"  TX "<<s.refreshOut
             <<"  Лимит "<<p.maxPrefixes<<"  Отклонено "<<s.rejected<<"\n";
            if(!s.lastReject.empty())o<<"  "<<s.lastReject<<"\n";
            if(!s.reason.empty())o<<"  "<<s.reason<<"\n";
            if(v6){
                for(auto& [k,item]:s.received6)o<<"  ← "<<k.str()<<"  "<<item.global.str()<<"  "<<item.path.pathText()<<item.path.attributes()<<"\n";
                for(auto& [k,item]:s.sent6)o<<"  → "<<k.str()<<"  "<<item.global.str()<<"  "<<item.path.pathText()<<item.path.attributes()<<"\n";
                continue;
            }
            for(auto& [k,path]:s.received)o<<"  ← "<<bgp::label(k)<<"  "<<path.next.str()<<"  "<<path.pathText()<<path.attributes()<<"\n";
            for(auto& [k,path]:s.sent)o<<"  → "<<bgp::label(k)<<"  "<<path.next.str()<<"  "<<path.pathText()<<path.attributes()<<"\n";
        }
        return o.str();
    };
    c.add({"show","ip","bgp","neighbors"},"таймеры, принятые и отправленные объявления BGP",detail);
    c.add({"show","bgp","ipv6","unicast","neighbors"},"транспорт TCP и объявления IPv6",detail);
    c.add({"show","ip","bgp"},"таблица BGP, включая альтернативные пути",[&r](Args&,Cli&){
        std::ostringstream o;
        o<<"> выбранный путь, * доступный, x фильтр, ? нет пути до NEXT_HOP\n"
         <<"   Network             Next Hop         MED   LocPrf  AS_PATH\n";
        for(auto k:r.bgpNetworks)o<<(r.bgpOriginates(k)?"*> ":"?  ")<<bgp::label(k)<<"  локальная сеть\n";
        for(auto& [addr,p]:r.bgpPeers)for(auto& [k,path]:p.session.received){
            auto best=r.bgpTable.find(k);
            bool chosen=best!=r.bgpTable.end()&&best->second.from==addr;
            o<<(!r.bgpPermits(p,k,true)?"x  ":chosen?"*> ":r.bgpGateway(path.next,p.asn==r.bgpAs||p.routed()).v?"*  ":"?  ")<<std::left
             <<std::setw(20)<<bgp::label(k)<<std::setw(17)<<path.next.str()<<std::setw(6)<<path.med
             <<std::setw(8)<<(p.preference?p.preference:path.localPref)<<path.pathText()<<" "<<("ie?"[path.origin])<<path.attributes()<<"\n  "<<r.bgpWhy(k,addr)<<"\n";
        }
        return o.str();
    });
    auto soft=[&r](Args& a,Cli&)->std::string{
            const bool v6=a[1]=="bgp";
            auto& arg=a[a.size()-3];
            bool all=arg=="*";auto target=bgp::Endpoint::parse(arg);
            if(!all&&(!target||!r.bgpPeers.count(*target)))return invalid;
            int sent=0;
            for(auto& [addr,p]:r.bgpPeers)if((all||addr==*target)&&r.bgpRefresh(addr,a.back()=="in",v6))++sent;
            if(!sent)return "% Установите сеанс с поддержкой Route Refresh.\n";
            return "Обновление запрошено. Соседей: "+std::to_string(sent)+"\n";
    };
    for(auto direction:{"in","out"}){
        c.add({"clear","ip","bgp","<сосед или *>","soft",direction},"обновить маршруты без разрыва сеанса",soft,false,1<<int(Mode::PrivExec));
        c.add({"clear","bgp","ipv6","unicast","<сосед или *>","soft",direction},"обновить только IPv6",soft,false,1<<int(Mode::PrivExec));
    }
    c.add({"clear","ip","bgp","<сосед или *>"},"перезапустить сеанс BGP",[&r](Args& a,Cli&)->std::string{
        if(a.back()=="*"){r.bgpStop(true);r.refreshRoutingLinks();return {};}
        auto ip=bgp::Endpoint::parse(a.back());if(!ip||!r.bgpPeers.count(*ip))return invalid;
        auto& p=r.bgpPeers[*ip];p.limitReached=false;
        r.bgpReset(p,"Ручной перезапуск",4);return {};
    },false,1<<int(Mode::PrivExec));
}
