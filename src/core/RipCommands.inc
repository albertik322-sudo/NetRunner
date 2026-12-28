// RIPv2. Keep the RFC clock profile separate from optional IOS-style hold-down.
c.add({"auto-summary"},"объединять подсети на границе классовой сети",[&r](Args& a,Cli& cli)->std::string{
    if(cli.mode==Mode::Eigrp)return a[0]=="no"?"":"% Автосуммаризация EIGRP не поддерживается\n";
    auto next=r.ripPolicy;next.summary=a.front()!="no";r.setRipPolicy(next);return {};
},true,onlyRip|onlyEigrp);
auto ripTimers=[&r](Args& a,Cli&)->std::string{
    auto next=r.ripPolicy;
    if(a.front()=="no"){
        Router::RipPolicy defaults;
        next.update=defaults.update;next.invalid=defaults.invalid;
        next.hold=defaults.hold;next.flush=defaults.flush;
    }else{
        if(a.size()!=6)return invalid;
        next.update=integer(a[2],1,65535);next.invalid=integer(a[3],1,65535);
        next.hold=integer(a[4],0,65535);next.flush=integer(a[5],1,65535);
    }
    if(!r.setRipPolicy(next))
        return "% Нужны четыре времени в секундах до 65535. Update < Invalid < Flush. Например, timers basic 30 180 0 300.\n";
    return {};
};
c.add({"timers","basic","<update>","<invalid>","<hold>","<flush>"},"таймеры RIPv2 в секундах",ripTimers,true,onlyRip);
c.add({"timers","basic"},"no возвращает 30 180 0 300",ripTimers,true,onlyRip);
auto ripSplit=[&r](Args& a,Cli& cli)->std::string{
    auto i=cli.configIfIndex;
    if(i<0||i>=int(r.ifaces.size())||r.ifaces[i].loopback)return invalid;
    r.setHorizon(i,a.back()=="poisoned-reverse"?
        (a.front()=="no"?Router::Split:Router::Poison):a.front()=="no"?Router::Advertise:Router::Split);
    r.updateIgp('R');return {};
};
c.add({"ip","rip","split-horizon"},"не сообщать путь на порт, откуда его получили",ripSplit,true,onlyIf);
c.add({"ip","rip","split-horizon","poisoned-reverse"},"объявлять обратный путь с метрикой 16",ripSplit,true,onlyIf);
c.add({"ip","split-horizon"},"расщеплённый горизонт RIP",ripSplit,true,onlyIf);
auto ripOverview=[&r]()->std::string{
    const auto& p=r.ripPolicy;
    std::ostringstream s;
    s<<"RIPv2, дистанция 120\n  Maximum paths: "<<p.paths<<"\n  Timers: "<<p.update<<" "<<p.invalid<<" "<<p.hold<<" "<<p.flush<<" s\n"
     <<"  Auto-summary: "<<(p.summary?"on":"off")<<", originate default: "<<(p.originate?"on":"off")<<"\n"
     <<"  Updates: "<<r.ripFull<<" full, "<<r.ripTriggered<<" triggered\n";
    for(auto& [key,peer]:r.ripSources)s<<"  "<<key.second.str()<<"  "<<r.ports.at(key.first)->name
        <<"  "<<peer.replies<<" Responses, "<<(r.eng?(r.eng->now()-peer.last)/SEC:0)<<" s ago\n";
    return s.str();
};
c.add({"show","ip","rip","database"},"источники, метрики, метки и возраст маршрутов RIP",[&r,ripOverview](Args&,Cli&)->std::string{
    if(!r.rip)return "RIPv2 выключен.\n";
    std::ostringstream s;
    auto now=r.eng?r.eng->now():0;
    auto prefix=[](Router::Prefix k){return Ipv4(k.first).str()+"/"+std::to_string(eigrp::prefixLength(k.second));};
    s<<ripOverview();
    for(auto& [net,i]:r.ripConnected)s<<prefix(net)<<"  "<<(i<0?"default-information originate":"connected "+r.ports[i]->name)<<"\n";
    for(auto& [net,entry]:r.ripRib)for(auto& path:entry.paths){
        const auto& rt=path.route;
        s<<prefix(net)<<" ["<<rt.metric<<"] via "<<rt.nextHop.str()<<", "<<r.ports.at(rt.ifIndex)->name;
        s<<"  from "<<path.sender.str()<<"  tag "<<path.tag;
        auto lifetime=entry.metric()==16?r.ripPolicy.garbage():r.ripPolicy.invalid*SEC;
        auto age=now-path.refreshed;
        s<<"  "<<age/SEC<<" s, "<<(entry.metric()==16?"flush":"invalid")<<" in "<<(age>=lifetime?0:(lifetime-age+SEC-1)/SEC)<<" s\n";
    }
    for(auto& [net,until]:r.ripWithdrawn)s<<prefix(net)<<" [16] withdrawn, flush in "<<(until>now?(until-now+SEC-1)/SEC:0)<<" s\n";
    return s.str();
});
