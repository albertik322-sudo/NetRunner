c.add({"router","eigrp","<AS>"},"классический EIGRP для IPv4",[&r](Args& a,Cli& cli)->std::string{
    auto asn=integer(a.back(),1,65535);if(asn<1)return invalid;
    if(r.eigrpAs&&r.eigrpAs!=asn)return "% В этой модели один процесс EIGRP. Сначала удалите текущий командой no router eigrp "+std::to_string(r.eigrpAs)+"\n";
    if(a.front()=="no"){
        r.eigrpAs=0;r.eigrpNetworks.clear();r.passiveEigrp.clear();r.eigrpStop();cli.mode=Mode::Config;
    }else{
        r.eigrpAs=uint16_t(asn);cli.mode=Mode::Eigrp;
    }
    r.refreshRoutingLinks();return {};
},true,configs);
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
    std::ostringstream s;s<<"EIGRP AS "<<r.eigrpAs<<"\nСосед             Интерфейс   Hold    Очередь    Состояние\n";
    for(auto& [key,peer]:r.eigrpPeers){
        auto left=r.eng?std::max(0,peer.hold-int((r.eng->now()-peer.seen)/SEC)):0;
        s<<std::left<<std::setw(18)<<key.second.str()<<std::setw(12)<<r.ports.at(key.first)->name
         <<std::setw(8)<<left<<std::setw(11)<<peer.pending.size()<<(peer.ready()?"Up":"Init")<<"\n";
    }
    return s.str();
});
c.add({"show","ip","eigrp","topology"},"пути и условие допустимости",[&r](Args&,Cli&){
    std::ostringstream s;s<<"EIGRP AS "<<r.eigrpAs<<"   P / Passive   A / Active\n";
    auto format=[](uint32_t distance){return distance==eigrp::infinity?"infinity":std::to_string(distance);};
    for(auto& [dest,path]:r.eigrpTable){
        s<<(path.active?"A ":"P ")<<eigrp::destination(dest)<<", FD "<<format(path.fd)<<"\n";
        if(path.local>=0)s<<"    Connected, "<<r.ports.at(path.local)->name<<"\n";
        for(auto& [key,value]:path.reports){
            auto total=value.via(r.eigrpCost(key.first));
            s<<"    via "<<key.second.str()<<" ("<<format(total.value())<<"/"<<format(value.value())<<"), "
             <<r.ports[key.first]->name<<(key==path.successor?"  successor":value.value()<path.fd?"  feasible successor":"")<<"\n";
        }
    }
    return s.str();
});
c.add({"show","ip","eigrp","traffic"},"счётчики запросов и повторов",[&r](Args&,Cli&){
    return "Queries "+std::to_string(r.eigrpQueries)+"   Replies "+std::to_string(r.eigrpReplies)+
           "   Retransmissions "+std::to_string(r.eigrpRetransmits)+"\n";
});
