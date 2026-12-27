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
    c.add({"bgp","router-id","<IPv4>"},"уникальный идентификатор маршрутизатора",[&r](Args& a,Cli&)->std::string{
        auto id=Ipv4::parse(a.back());if(!id||!bgp::unicast(*id))return invalid;
        r.bgpRouterId=a.front()=="no"?Ipv4{}:*id;r.bgpStop(true);r.refreshRoutingLinks();return {};
    },true,only);
    c.add({"bgp","cluster-id","<IPv4>"},"идентификатор кластера отражателей iBGP",[&r](Args& a,Cli&)->std::string{
        auto id=Ipv4::parse(a.back());if(!id||!id->v)return invalid;
        r.bgpClusterId=a.front()=="no"?Ipv4{}:*id;r.bgpStop(true);r.refreshRoutingLinks();return {};
    },true,only);
    c.add({"timers","bgp","<Keepalive>","<Hold>"},"интервалы KEEPALIVE и Hold Time в секундах",[&r](Args& a,Cli&)->std::string{
        int keep=integer(a[a.size()-2],1,65535),hold=integer(a.back(),3,65535);
        if(keep<1||hold<=keep)return invalid;
        r.bgpKeep=a.front()=="no"?30:keep;r.bgpHold=a.front()=="no"?90:hold;
        r.bgpStop(true);r.refreshRoutingLinks();return {};
    },true,only);
    auto neighbor=[&r,parseAs](Args& a,Cli&)->std::string{
        int off=a.front()=="no";
        auto addr=Ipv4::parse(a[off+1]);if(!addr||!bgp::unicast(*addr))return invalid;
        if(!off)for(auto& i:r.ifaces)if(i.ip==*addr)return "% Это собственный адрес маршрутизатора. Укажите адрес соседа.\n";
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
        if(op=="next-hop-self")p.nextHopSelf=!off;
        else if(op=="route-reflector-client"){
            if(!off&&p.asn!=r.bgpAs)return "% Клиент отражателя должен находиться в своей AS.\n";
            p.client=!off;
        }else if(op=="prefix-list"){
            auto& name=a[off+3];
            if(!bgp::prefixName(name))return invalid;
            auto& field=a.back()=="in"?p.inbound:p.outbound;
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
    c.add({"neighbor","<IPv4>"},"удалить соседа с помощью no neighbor",neighbor,true,only);
    c.add({"neighbor","<IPv4>","remote-as","<AS>"},"номер автономной системы соседа",neighbor,true,only);
    c.add({"neighbor","<IPv4>","next-hop-self"},"указать свой адрес в качестве NEXT_HOP для iBGP",neighbor,true,only);
    c.add({"neighbor","<IPv4>","route-reflector-client"},"отражать пути этого клиента внутри AS",neighbor,true,only);
    for(auto dir:{"in","out"})c.add({"neighbor","<IPv4>","prefix-list","<список>",dir},
        "фильтр сетей на приёме (in) или отправке (out)",neighbor,true,only);
    for(auto key:{"maximum-prefix","set-community"}){
        std::string option=key;
        auto help=option=="maximum-prefix"?"предел полученных сетей, от 1 до 4096":"добавить метку входящим путям, AS:число, no-export или no-advertise";
        c.add({"neighbor","<IPv4>",option},help,neighbor,true,only);
        c.add({"neighbor","<IPv4>",option,option=="maximum-prefix"?"<лимит>":"<метка>"},help,neighbor,true,only);
    }
    c.add({"neighbor","<IPv4>","local-preference","<число>"},"приоритет полученных путей внутри AS",neighbor,true,only);
    c.add({"neighbor","<IPv4>","med","<число>"},"метрика входа в свою AS для eBGP",neighbor,true,only);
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
        for(auto& [addr,p]:r.bgpPeers){
            auto& s=p.session;
            out<<std::left<<std::setw(18)<<addr.str()<<std::setw(12)<<p.asn<<std::setw(7)<<s.in<<std::setw(7)<<s.out
               <<std::setw(13)<<bgp::stageName(s.state)<<s.received.size()<<"\n";
            if(!s.reason.empty())out<<"  "<<s.reason<<"\n";
        }
        return out.str();
    });
    c.add({"show","ip","bgp","neighbors"},"таймеры, принятые и отправленные объявления BGP",[&r](Args&,Cli&){
        std::ostringstream o;
        for(auto& [addr,p]:r.bgpPeers){
            auto& s=p.session;
            o<<addr.str()<<"  "<<(p.asn==r.bgpAs?"iBGP":"eBGP")<<" AS "<<p.asn<<"  "<<bgp::stageName(s.state)<<"\n"
             <<"  Router ID "<<s.remoteId.str()<<"  Hold "<<s.hold<<"  AS4 "<<(s.as4?"да":"нет")<<"\n";
            if(p.client)o<<"  Клиент отражателя, кластер "<<r.bgpCluster().str()<<"\n";
            o<<"  Route Refresh "<<(s.refresh?"да":"нет")<<"  RX "<<s.refreshIn<<"  TX "<<s.refreshOut
             <<"  Лимит "<<p.maxPrefixes<<"  Отклонено "<<s.rejected<<"\n";
            if(!s.lastReject.empty())o<<"  "<<s.lastReject<<"\n";
            if(!s.reason.empty())o<<"  "<<s.reason<<"\n";
            for(auto& [k,path]:s.received)o<<"  ← "<<bgp::label(k)<<"  "<<path.next.str()<<"  "<<path.pathText()<<path.attributes()<<"\n";
            for(auto& [k,path]:s.sent)o<<"  → "<<bgp::label(k)<<"  "<<path.next.str()<<"  "<<path.pathText()<<path.attributes()<<"\n";
        }
        return o.str();
    });
    c.add({"show","ip","bgp"},"таблица BGP, включая альтернативные пути",[&r](Args&,Cli&){
        std::ostringstream o;
        o<<"> выбранный путь, * доступный, x фильтр, ? нет пути до NEXT_HOP\n"
         <<"   Network             Next Hop         MED   LocPrf  AS_PATH\n";
        for(auto k:r.bgpNetworks)o<<(r.bgpOriginates(k)?"*> ":"?  ")<<bgp::label(k)<<"  локальная сеть\n";
        for(auto& [addr,p]:r.bgpPeers)for(auto& [k,path]:p.session.received){
            auto best=r.bgpTable.find(k);
            bool chosen=best!=r.bgpTable.end()&&best->second.from==addr;
            o<<(!r.bgpPermits(p,k,true)?"x  ":chosen?"*> ":r.bgpGateway(path.next,p.asn==r.bgpAs).v?"*  ":"?  ")<<std::left
             <<std::setw(20)<<bgp::label(k)<<std::setw(17)<<path.next.str()<<std::setw(6)<<path.med
             <<std::setw(8)<<(p.preference?p.preference:path.localPref)<<path.pathText()<<" "<<("ie?"[path.origin])<<path.attributes()<<"\n  "<<r.bgpWhy(k,addr)<<"\n";
        }
        return o.str();
    });
    for(auto direction:{"in","out"})c.add({"clear","ip","bgp","<сосед или *>","soft",direction},
        "обновить маршруты без разрыва сеанса",[&r](Args& a,Cli&)->std::string{
            bool all=a[3]=="*";auto target=Ipv4::parse(a[3]);
            if(!all&&(!target||!r.bgpPeers.count(*target)))return invalid;
            int sent=0;
            for(auto& [addr,p]:r.bgpPeers)if((all||addr==*target)&&r.bgpRefresh(addr,a.back()=="in"))++sent;
            if(!sent)return "% Установите сеанс с поддержкой Route Refresh.\n";
            return "Обновление запрошено. Соседей: "+std::to_string(sent)+"\n";
        },false,1<<int(Mode::PrivExec));
    c.add({"clear","ip","bgp","<сосед или *>"},"перезапустить сеанс BGP",[&r](Args& a,Cli&)->std::string{
        if(a.back()=="*"){r.bgpStop(true);r.refreshRoutingLinks();return {};}
        auto ip=Ipv4::parse(a.back());if(!ip||!r.bgpPeers.count(*ip))return invalid;
        auto& p=r.bgpPeers[*ip];p.limitReached=false;
        r.bgpClose(p.session,"Ручной перезапуск",6,4);return {};
    },false,1<<int(Mode::PrivExec));
}
