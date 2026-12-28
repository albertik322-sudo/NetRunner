c.add({"router","eigrp","<AS>"},"классический EIGRP для IPv4",[&r](Args& a,Cli& cli)->std::string{
    auto asn=integer(a.back(),1,65535);if(asn<1)return invalid;
    if(r.eigrpAs&&r.eigrpAs!=asn)return "% В этой модели один процесс EIGRP. Сначала удалите текущий командой no router eigrp "+std::to_string(r.eigrpAs)+"\n";
    if(a.front()=="no"){
        r.eigrpDisable();cli.mode=Mode::Config;
    }else{
        r.eigrpAs=uint16_t(asn);cli.mode=Mode::Eigrp;
    }
    r.refreshRoutingLinks();return {};
},true,configs);
for(std::string name:{"hello-interval","hold-time"}){
    auto setTimer=[&r,name](Args& a,Cli& cli)->std::string{
        bool reset=a.front()=="no";
        if(!reset&&a.size()!=5)return invalid;
        auto asn=integer(a[reset?4:3],1,65535);
        auto seconds=reset?(name=="hold-time"?15:5):integer(a.back(),1,65535);
        if(asn<1||seconds<1)return invalid;
        auto key=std::make_pair(cli.configIfIndex,uint16_t(asn));
        if(!r.eigrpIntervals.count(key)&&r.eigrpIntervals.size()>=256)return invalid;
        auto& t=r.eigrpIntervals[key];
        (name=="hold-time"?t.hold:t.hello)=uint16_t(seconds);
        if(t.hold==15&&t.hello==5)r.eigrpIntervals.erase(key);
        if(r.eigrpAs==asn)r.refreshRoutingLinks();
        return {};
    };
    c.add({"ip",name,"eigrp","<AS>","<секунды>"},"таймер EIGRP на интерфейсе",setTimer,true,onlyIf);
    c.add({"ip",name,"eigrp","<AS>"},"no возвращает стандартный интервал",setTimer,true,onlyIf);
}
auto variance=[&r](Args& a,Cli&)->std::string{
    int n=a.front()=="no"?1:integer(a.back(),1,128);if(n<1)return invalid;
    r.eigrpVariance=unsigned(n);r.updateIgp('D');return {};
};
c.add({"variance","<1–128>"},"допустить дополнительные пути EIGRP",variance,true,onlyEigrp);
c.add({"variance"},"no оставляет равноценные пути",variance,true,onlyEigrp);
auto share=[&r](Args& a,Cli&)->std::string{
    if(a.size()<2&&a.front()!="no")return invalid;
    r.eigrpMinimum=a.front()!="no"&&a[1]=="min";
    return {};
};
c.add({"traffic-share","balanced"},"распределять потоки с учётом метрики",share,true,onlyEigrp);
c.add({"traffic-share","min","across-interfaces"},"использовать минимальную метрику",share,true,onlyEigrp);
c.add({"traffic-share","min"},"держать более дорогие пути в таблице в резерве",share,true,onlyEigrp);
c.add({"traffic-share"},"no возвращает balanced",share,true,onlyEigrp);
auto activeTimer=[&r](Args& a,Cli&)->std::string{
    int n=a.front()=="no"?3:a.back()=="disabled"?0:integer(a.back(),1,65535);
    if(n<0)return invalid;
    r.eigrpSetActive(unsigned(n));return {};
};
c.add({"timers","active-time","<минуты>"},"сколько ждать завершения поиска",activeTimer,true,onlyEigrp);
c.add({"timers","active-time","disabled"},"отключить проверку SIA",activeTimer,true,onlyEigrp);
c.add({"timers","active-time"},"no возвращает три минуты",activeTimer,true,onlyEigrp);
auto stubControl=[&r](Args& a,Cli&)->std::string{
    unsigned role=a.front()=="no"?0:a.back()=="receive-only"?eigrp::receiveOnly:
        a.back()=="connected"?eigrp::connected:eigrp::connected|eigrp::summary;
    if(role!=r.eigrpStub){
        r.eigrpGoodbye();r.eigrpStop();r.eigrpStub=uint16_t(role);r.updateIgp('D');
    }
    return {};
};
c.add({"eigrp","stub"},"конечный филиал без транзита",stubControl,true,onlyEigrp);
c.add({"eigrp","stub","connected"},"объявлять свои сети",stubControl,true,onlyEigrp);
c.add({"eigrp","stub","connected","summary"},"стандартная роль филиала",stubControl,true,onlyEigrp);
c.add({"eigrp","stub","receive-only"},"принимать маршруты без объявления своих сетей",stubControl,true,onlyEigrp);
for(std::string name:{"bandwidth","delay"}){
    auto setMetric=[&r,name](Args& a,Cli& cli)->std::string{
        bool reset=a.front()=="no",speed=name=="bandwidth";
        if(!reset&&a.size()!=2)return invalid;
        int n=reset?0:integer(a.back(),1,speed?1000000000:16777215);
        if(n<0)return invalid;
        auto& iface=r.ifaces.at(cli.configIfIndex);
        (speed?iface.bandwidth:iface.delay)=uint32_t(n);
        r.refreshRoutingLinks();return {};
    };
    c.add({name,name=="bandwidth"?"<кбит/с>":"<десятки-мкс>"},"параметр метрики EIGRP",setMetric,true,onlyIf);
    c.add({name},"без значения с no возвращает стандартную метрику",setMetric,true,onlyIf);
}
c.add({"show","ip","eigrp","neighbors"},"соседи и ожидание ACK",[&r](Args&,Cli&){
    std::ostringstream s;s<<"EIGRP AS "<<r.eigrpAs<<"\nСосед             Интерфейс   Hold    Очередь    SRTT/ RTO, мс    Состояние\n";
    for(auto& [key,peer]:r.eigrpPeers){
        auto left=r.eng?std::max(0,peer.hold-int((r.eng->now()-peer.seen)/SEC)):0;
        s<<std::left<<std::setw(18)<<key.second.str()<<std::setw(12)<<r.ports.at(key.first)->name
         <<std::setw(8)<<left<<std::setw(11)<<peer.pending.size()
         <<std::setw(17)<<(std::to_string((peer.srtt+MS-1)/MS)+"/"+std::to_string(peer.rto/MS))
         <<(peer.ready()?"Up":"Init")<<(peer.stub?(peer.stub&eigrp::receiveOnly?"  stub receive-only":"  stub"):"")<<"\n";
    }
    return s.str();
});
c.add({"show","ip","eigrp","topology"},"пути и условие допустимости",[&r](Args&,Cli&){
    std::ostringstream s;s<<"EIGRP AS "<<r.eigrpAs<<"   P / Passive   A / Active\n";
    auto format=[](uint32_t distance){return distance==eigrp::infinity?"infinity":std::to_string(distance);};
    for(auto& [dest,path]:r.eigrpTable){
        s<<(path.active?"A ":"P ")<<eigrp::destination(dest)<<", FD "<<format(path.fd)<<"\n";
        if(path.active)for(auto& [key,watch]:path.sia)
            s<<"    Ждём "<<key.second.str()<<"   SIA-QUERY "<<watch.probes<<(watch.pending?"   нет ответа":"")<<"\n";
        if(path.local>=0)s<<"    Connected, "<<r.ports.at(path.local)->name<<"\n";
        for(auto& [key,value]:path.reports){
            auto total=value.via(r.eigrpCost(key.first));
            s<<"    via "<<key.second.str()<<" ("<<format(total.value())<<"/"<<format(value.value())<<"), "
             <<r.ports[key.first]->name<<(key==path.successor?"  successor":path.uses(key)?"  installed":value.value()<path.fd?"  feasible successor":"")<<"\n";
        }
    }
    return s.str();
});
c.add({"show","ip","eigrp","traffic"},"счётчики запросов и повторов",[&r](Args&,Cli&){
    return "Queries "+std::to_string(r.eigrpQueries)+"   Replies "+std::to_string(r.eigrpReplies)+
           "   Retransmissions "+std::to_string(r.eigrpRetransmits)+"\nSIA-Queries "+std::to_string(r.eigrpSiaQueries)+
           "   SIA-Replies "+std::to_string(r.eigrpSiaReplies)+"   SIA resets "+std::to_string(r.eigrpSiaResets)+
           "   Retry resets "+std::to_string(r.eigrpRetryResets)+"\n";
});
