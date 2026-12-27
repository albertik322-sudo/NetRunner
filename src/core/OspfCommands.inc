// OSPFv2. Configuration is shared with the graphical editor and .ntt files.
    auto interfaceTimer=[&r](Args& a,Cli& cl)->std::string{
        auto& in=r.ifaces.at(cl.configIfIndex);
        bool clear=a.front()=="no";auto name=a[2+int(clear)];
        bool priority=name=="priority",cost=name=="cost";
        int n=clear?(name=="dead-interval"?40:name=="hello-interval"?10:name=="retransmit-interval"?5:1):
                    integer(a.back(),priority?0:1,priority?255:65535);
        if(n<0||(!clear&&a.size()!=4))return invalid;
        if(name=="hello-interval"&&n>=in.deadInterval)return "% Сначала увеличьте dead-interval. Он должен быть больше Hello.\n";
        if(name=="dead-interval"&&n<=in.helloInterval)return "% Сначала уменьшите hello-interval. Он должен быть меньше Dead.\n";
        if(cost)in.cost=n;
        else if(priority)in.priority=n;
        else if(name=="hello-interval")in.helloInterval=n;
        else if(name=="dead-interval")in.deadInterval=n;
        else in.retransmit=n;
        r.updateIgp('O');return {};
    };
    for(auto param:{"cost","priority","hello-interval","dead-interval","retransmit-interval"}){
        std::string option=param;
        c.add({"ip","ospf",param,"<значение>"},option=="cost"?"стоимость пути через порт":option=="priority"?
               "приоритет на выборах DR и BDR, 0 исключает порт":"интервал в секундах",interfaceTimer,true,onlyIf);
        c.add({"ip","ospf",param},"вернуть исходное значение через no",interfaceTimer,true,onlyIf);
    }
    auto media=[&r](Args& a,Cli& cl)->std::string{
        if(a.front()!="no"&&a.size()!=4)return invalid;
        r.ifaces.at(cl.configIfIndex).ospfMode=a.front()=="no"?0:a.back()=="broadcast"?1:a.back()=="point-to-point"?2:0;
        r.updateIgp('O');return {};
    };
    for(auto mode:{"auto","broadcast","point-to-point"})
        c.add({"ip","ospf","network",mode},"тип сети OSPF",media,true,onlyIf);
    c.add({"ip","ospf","network"},"no возвращает автоматический выбор",media,true,onlyIf);
    c.add({"area","<область>","stub"},"вместо внешних маршрутов получать путь по умолчанию",[&r](Args& a,Cli&)->std::string{
        bool clear=a[0]=="no";auto area=Router::parseArea(a[1+int(clear)]);
        if(!area||!*area)return "% Магистральная область 0 не может быть тупиковой. Укажите другую область.\n";
        if(clear)r.stubAreas.erase(*area);
        else if(r.stubAreas.count(*area)||r.stubAreas.size()<256)r.stubAreas.insert(*area);
        else return invalid;
        r.updateIgp('O');return {};
    },true,onlyOspf);
    auto areaRange=[&r](Args& a,Cli&)->std::string{
        int off=int(a.front()=="no");
        auto area=Router::parseArea(a[off+1]);auto net=Ipv4::parse(a[off+3]),mask=Ipv4::parse(a[off+4]);
        if(!area||!net||!mask||maskLength(*mask)<=0||(net->v&~mask->v))return invalid;
        Router::OspfRange key{*area,{net->v,mask->v}};
        if(off)r.ospfRanges.erase(key);
        else if(r.ospfRanges.count(key)||r.ospfRanges.size()<256)r.ospfRanges[key]=a.back()!="not-advertise";
        else return invalid;
        r.updateIgp('O');return {};
    };
    c.add({"area","<область>","range","<сеть>","<маска>"},"объединить сети области при передаче через ABR",areaRange,true,onlyOspf);
    c.add({"area","<область>","range","<сеть>","<маска>","not-advertise"},"не сообщать об этом диапазоне другим областям",areaRange,true,onlyOspf);
    auto redistribute=[&r](Args& a,Cli&)->std::string{
        bool clear=a[0]=="no";auto source=a[int(clear)+1];
        (source=="static"?r.ospfStatic:r.ospfConnected)=!clear;
        r.updateIgp('O');return {};
    };
    for(auto source:{"static","connected"}){
        c.add({"redistribute",source},"передавать внешние сети в OSPF",redistribute,true,onlyOspf);
        c.add({"redistribute",source,"subnets"},"включить подсети",redistribute,true,onlyOspf);
    }
    auto gateway=[&r](Args& a,Cli&)->std::string{
        r.ospfDefault=a.front()=="no"?0:a.back()=="always"?2:1;
        r.updateIgp('O');return {};
    };
    c.add({"default-information","originate"},"объявлять существующий путь по умолчанию",gateway,true,onlyOspf);
    c.add({"default-information","originate","always"},"объявлять 0.0.0.0/0 даже при отсутствии выхода",gateway,true,onlyOspf);
    auto paths=[&r](Args& a,Cli&)->std::string{
        int n=a.front()=="no"?4:integer(a.back(),1,16);if(n<1)return invalid;
        r.ospfPaths=n;r.updateIgp('O');return {};
    };
    c.add({"maximum-paths","<1–16>"},"предел равноценных путей",paths,true,onlyOspf);
    c.add({"maximum-paths"},"no возвращает 4 пути",paths,true,onlyOspf);
    auto metric=[&r](Args& a,Cli&)->std::string{
        bool clear=a.front()=="no";if(!clear&&a.size()<2)return invalid;
        int n=clear?20:integer(a[1],1,16777214),kind=clear||a.size()<4?2:integer(a.back(),1,2);
        if(n<1||kind<1)return invalid;
        r.ospfMetric=n;r.ospfMetricType=kind;r.updateIgp('O');return {};
    };
    c.add({"default-metric","<стоимость>"},"метрика внешних маршрутов E2",metric,true,onlyOspf);
    c.add({"default-metric","<стоимость>","metric-type","<1|2>"},"общая метрика E1 или E2",metric,true,onlyOspf);
    c.add({"default-metric"},"no возвращает E2 с метрикой 20",metric,true,onlyOspf);
    c.add({"show","ip","ospf"},"процесс, обмен и расчёт путей",[&r](Args&,Cli&)->std::string{
        if(!r.ospfId)return "OSPF выключен.\n";
        auto& st=r.ospfStats;
        std::ostringstream s;
        s<<"OSPF "<<r.ospfId<<"    Router ID "<<Ipv4(r.rid()).str()<<"\n"
         <<"Соседей "<<r.neighbors.size()<<"    LSA "<<r.database.size()<<"    SPF "<<st.spf<<"    ECMP до "<<r.ospfPaths<<"\n"
         <<"Передано    Hello "<<st.sent[1]<<"    DD "<<st.sent[2]<<"    LS Request "<<st.sent[3]<<"    LS Update "<<st.sent[4]<<"    LS Ack "<<st.sent[5]<<"\n"
         <<"Получено "<<st.received<<"    Повторов "<<st.retries<<"\n";
        return s.str();
    });
    c.add({"show","ip","ospf","neighbor"},"соседи, состояние и время до потери связи",[&r](Args&,Cli&){
        std::ostringstream s;s<<"Router ID    Pri    State      Dead    IPv4    Порт    Запросы / без ACK\n";
        for(auto& [key,nb]:r.neighbors){
            auto& in=r.ifaces.at(key.first);
            auto left=std::max(0,in.deadInterval-int(r.eng?(r.eng->now()-nb.seen)/SEC:0));
            s<<Ipv4(key.second).str()<<"    "<<nb.priority<<"    "<<Router::ospfStateName(nb.state)<<"/"<<r.ospfRole(key.first,nb.address)
             <<"    "<<left<<" с    "<<nb.address.str()<<"    "<<r.ports.at(key.first)->name<<"    "<<nb.requests.size()<<" / "<<nb.pending.size()<<"\n";
        }return s.str();
    });
    c.add({"show","ip","ospf","interface"},"области, тип сети, роли, таймеры и стоимость",[&r](Args&,Cli&){
        std::ostringstream s;
        if(!r.ospfId)return std::string("OSPF выключен.\n");
        for(int i=0;i<int(r.ifaces.size());++i){
            auto& in=r.ifaces[i];if(!in.ip.v||!in.vrf.empty())continue;
            auto n=r.bestSelector(in.ip,r.ospfNetworks);if(!n)continue;
            auto [dr,bdr]=r.election(i);
            s<<r.ports.at(i)->name<<"   "<<in.ip.str()<<"/"<<in.prefixLen<<"    Area "<<n->area<<(r.stubAreas.count(n->area)?" stub":"")
             <<"   "<<Router::ospfLinkMode(r.pointToPoint(i)?2:1)<<"   "<<(r.online(i)?r.ospfRole(i,in.ip):"Down")<<"\n"
             <<"  Cost "<<in.cost<<"    Priority "<<in.priority<<"    Hello "<<in.helloInterval<<"    Dead "<<in.deadInterval<<"    Retransmit "<<in.retransmit<<"\n";
            if(!r.pointToPoint(i)&&!r.passiveOspf.count(i))s<<"  DR "<<dr.str()<<"    BDR "<<bdr.str()<<"\n";
        }return s.str();
    });
    auto lsdb=[&r](Args& a,Cli&){
        std::ostringstream s;
        s<<"Area    Type    Link ID    Router ID    Возраст    Seq    Checksum\n";
        for(auto& [key,l]:r.database){
            auto [area,type,src,id]=key;
            static const char* labels[]={"","router","network","summary","asbr-summary","external"};
            if(a.size()==5&&a[4]!=labels[type])continue;
            auto data=l.raw.data();
            s<<area<<"    "<<type<<" "<<Router::ospfLsaName(type)<<"    "<<Ipv4(id).str()<<"    "<<Ipv4(src).str()<<"    "<<r.ospfAge(l)<<" с"
             <<"    0x"<<std::hex<<rd32(data+12)<<"    0x"<<rd16(data+16)<<std::dec;
            if(type==1)s<<"    Связей "<<rd16(data+22);
            if(type==2)s<<"    Узлов "<<(l.raw.size()-24)/4;
            if(type>=3){
                if(type!=4){auto mask=rd32(data+20);s<<"    "<<Ipv4(id&mask).str()<<"/"<<maskLength(Ipv4(mask));}
                if(type==5)s<<(data[24]&128?" E2":" E1");
                s<<"    Метрика "<<(rd32(data+24)&0xffffff);
            }
            s<<"\n";
        }return s.str();
    };
    c.add({"show","ip","ospf","database"},"база объявлений LSA",lsdb);
    for(auto type:{"router","network","summary","asbr-summary","external"})
        c.add({"show","ip","ospf","database",type},"отбор по типу LSA",lsdb);
    c.add({"show","ip","route","ospf"},"пути OSPF",[&r](Args&,Cli&){
        std::ostringstream s;
        for(auto& rt:r.learned)if(rt.origin=='O')s<<r.ospfRouteName(rt)<<"    "<<rt.net.str()<<"/"<<rt.prefixLen()
            <<" ["<<rt.distance<<"/"<<rt.metric<<"] через "<<rt.nextHop.str()<<"    "<<r.ports.at(rt.ifIndex)->name<<"\n";
        for(auto& d:r.ospfDiscard)s<<"O    "<<Ipv4(d.first).str()<<"/"<<maskLength(Ipv4(d.second))<<"    Null0 (суммарный маршрут)\n";
        return s.str();
    });
    c.add({"clear","ip","ospf","process"},"перезапустить соседства OSPF",[&r](Args&,Cli&)->std::string{
        if(!r.ospfId)return "% Сначала включите OSPF.\n";
        r.ospfReset(true);r.refreshRoutingLinks();return "OSPF перезапущен. Начато обнаружение соседей.\n";
    },false,1<<int(Mode::PrivExec));
