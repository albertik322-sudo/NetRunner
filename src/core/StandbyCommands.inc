// Registered in setupRouterCli. Keep the commands in the same tree as the
// rest of IOS so contextual help, tab completion and import follow one parser.
{
    auto update=[&r](Args& a,Cli& cl)->std::string{
        const bool remove=a.front()=="no";
        int pos=remove?2:1,group=integer(a[pos],0,255),i=cl.configIfIndex;
        if(group<0||i<0||i>=int(r.ifaces.size()))return invalid;
        Router::StandbyKey key{i,group};
        if(int(a.size())==pos+1){
            if(!remove)return "% Укажите ip, priority, preempt, timers или track.\n";
            r.configureStandby(i,group,nullptr);return {};
        }
        auto it=r.standby.find(key);
        if(it==r.standby.end()&&remove)return {};
        if(it==r.standby.end()&&r.standby.size()>=256)return "% На устройстве уже 256 групп HSRP.\n";
        auto g=it==r.standby.end()?hsrp::Group{}:it->second;
        auto& op=a[pos+1];
        if(op=="ip"){
            if(remove){r.configureStandby(i,group,nullptr);return {};}
            auto vip=Ipv4::parse(a.back());auto& iface=r.ifaces[i];
            if(!vip||!vip->v||vip->v>=0xe0000000||*vip==iface.ip|| (iface.ip.v&&
               (((vip->v^iface.ip.v)&iface.mask.v)||!(vip->v&~iface.mask.v)||(vip->v&~iface.mask.v)==~iface.mask.v)))
                return "% Укажите свободный адрес узла в подсети этого интерфейса.\n";
            for(const auto& [other,g2]:r.standby)
                if(other!=key&&g2.vip==*vip)return "% Этот адрес уже назначен другой группе.\n";
            for(const auto& p:r.ifaces)if(p.ip==*vip)return invalid;
            g.vip=*vip;
        }else if(op=="priority"){
            g.priority=remove?100:integer(a.back(),0,255);if(g.priority<0)return invalid;
        }else if(op=="preempt")g.preempt=!remove;
        else if(op=="timers"){
            g.hello=remove?3:integer(a[pos+2],1,254);
            g.hold=remove?10:integer(a[pos+3],2,255);
            if(g.hello<1||g.hold<=g.hello)return "% Время ожидания должно быть больше интервала Hello.\n";
        }else if(op=="track"){
            g.track=remove?-1:portIndex(r,a[pos+2]);
            g.decrement=remove?10:integer(a[pos+3],1,255);
            if(!remove&&(g.track<0||g.track==i||g.decrement<1||r.ifaces[g.track].parent>=0))return invalid;
        }else return invalid;
        r.configureStandby(i,group,&g);return {};
    };
    c.add({"standby","<группа>"},"no standby N удаляет группу HSRP",update,true,onlyIf);
    c.add({"standby","<группа>","ip","<адрес>"},"общий адрес шлюза для двух маршрутизаторов",update,true,onlyIf);
    c.add({"standby","<группа>","priority","<0–255>"},"приоритет при выборах HSRP",update,true,onlyIf);
    c.add({"standby","<группа>","preempt"},"занять место активного при большем приоритете",update,true,onlyIf);
    c.add({"standby","<группа>","timers","<hello>","<hold>"},"интервал и время ожидания в секундах",update,true,onlyIf);
    c.add({"standby","<группа>","track","<интерфейс>","<снижение>"},"снижать приоритет при потере канала",update,true,onlyIf);
    auto show=[&r](Args& a,Cli&)->std::string{
        if(r.standby.empty())return "HSRP не настроен\n";
        std::ostringstream o;
        o<<"Interface  Grp  Pri  State    Active       Standby      Virtual IP\n";
        for(auto& [key,g]:r.standby){
            auto address=[&](Ipv4 v){return !v.v?std::string("unknown"):v==r.ifaces[key.first].ip?std::string("local"):v.str();};
            o<<r.ports.at(key.first)->name<<"  "<<key.second<<"  "<<r.standbyPriority(g)
                <<(g.preempt?" P  ":"    ")<<hsrp::roleName(g.state)<<"  "<<address(g.active)<<"  "<<address(g.backup)<<"  "<<g.vip.str()<<"\n";
            if(a.back()!="brief"){
                o<<"  Virtual MAC "<<hsrp::virtualMac(key.second).str()<<", hello "<<g.hello<<" s, hold "<<g.hold<<" s, transitions "<<g.transitions<<"\n";
                if(g.track>=0)o<<"  Track "<<r.ports[g.track]->name<<(r.online(g.track)?" Up":" Down")<<", decrement "<<g.decrement<<"\n";
                if(g.disagreement.v)o<<"  У соседа другой IP шлюза "<<g.disagreement.str()<<"\n";
            }
        }
        return o.str();
    };
    c.add({"show","standby"},"шлюзы HSRP и таймеры",show);
    c.add({"show","standby","brief"},"роли HSRP на интерфейсах",show);
}

