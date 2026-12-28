// Registered in setupRouterCli. Keep the commands in the same tree as the
// rest of IOS so contextual help, tab completion and import follow one parser.
{
    auto version=[&r](Args& a,Cli& cl)->std::string{
        bool reset=a.front()=="no";
        if(!reset&&a.size()!=3)return "% Укажите standby version 1 или standby version 2.\n";
        int v=reset?1:integer(a.back(),1,2);
        if(v<1)return invalid;
        if(!r.setStandbyVersion(cl.configIfIndex,v))
            return "% Для первой версии нужны группы до 255 и таймеры в целых секундах. Версия задаётся для всего порта.\n";
        return {};
    };
    c.add({"standby","version","<1–2>"},"версия HSRP для всех групп порта",version,true,onlyIf);
    c.add({"standby","version"},"no возвращает HSRP первой версии",version,true,onlyIf);
    auto update=[&r](Args& a,Cli& cl)->std::string{
        const bool remove=a.front()=="no";
        int pos=remove?2:1,group=integer(a[pos],0,4095),i=cl.configIfIndex;
        if(group<0||i<0||i>=int(r.ifaces.size())||r.ifaces[i].loopback||r.ifaces[i].gre)return invalid;
        const int version=r.ifaces[i].standbyVersion;
        if(group>hsrp::limit(version))return "% Для групп 256–4095 включите standby version 2 на обоих шлюзах.\n";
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
        }else if(op=="preempt"){
            g.preempt=!remove;
            g.preemptDelay=remove||int(a.size())==pos+2?0:integer(a.back(),0,3600);
            if(g.preemptDelay<0)return invalid;
        }else if(op=="timers"){
            g.explicitTimers=!remove;g.helloMs=3000;g.holdMs=10000;
            if(!remove){
                size_t at=pos+2;
                auto read=[&](bool hello){
                    bool ms=at<a.size()&&a[at]=="msec";
                    if(ms)++at;
                    if(at>=a.size())return -1;
                    if(ms)return integer(a[at++],hello?15:50,hello?999:3000);
                    return 1000*integer(a[at++],1,hello?254:255);
                };
                g.helloMs=read(true);
                bool holdInMs=at<a.size()&&a[at]=="msec";
                g.holdMs=read(false);
                if(at!=a.size()||!hsrp::timers(version,g.helloMs,g.holdMs)||
                   (holdInMs&&(version!=2||g.holdMs<3*g.helloMs)))
                    return "% Hold должен превышать Hello. Для быстрых таймеров включите standby version 2 и попробуйте timers msec 250 msec 900.\n";
            }
        }else if(op=="track"){
            if(int(a.size())==pos+2){
                if(!remove)return invalid;
                g.tracking.clear();
            }else{
                int port=portIndex(r,a[pos+2]);
                if(port<0||port==i||!r.wirePort(port))return invalid;
                if(remove)g.tracking.erase(port);
                else{
                    int decrement=int(a.size())==pos+3?10:integer(a.back(),1,255);
                    if(decrement<1)return invalid;
                    g.tracking[port]=decrement;
                }
            }
        }else return invalid;
        r.configureStandby(i,group,&g);return {};
    };
    c.add({"standby","<группа>"},"no standby N удаляет группу HSRP",update,true,onlyIf);
    c.add({"standby","<группа>","ip","<адрес>"},"общий адрес шлюза для двух маршрутизаторов",update,true,onlyIf);
    c.add({"standby","<группа>","priority","<0–255>"},"приоритет при выборах HSRP",update,true,onlyIf);
    c.add({"standby","<группа>","preempt"},"занять место активного при большем приоритете",update,true,onlyIf);
    c.add({"standby","<группа>","preempt","delay","minimum","<секунды>"},"подождать перед возвратом роли от 0 до 3600 секунд",update,true,onlyIf);
    c.add({"standby","<группа>","timers","<hello>","<hold>"},"интервал и время ожидания в секундах",update,true,onlyIf);
    c.add({"standby","<группа>","timers"},"no возвращает изучение таймеров у активного шлюза",update,true,onlyIf);
    c.add({"standby","<группа>","timers","msec","<15–999>","msec","<50–3000>"},"быстрые таймеры HSRPv2, Hold не меньше трёх Hello",update,true,onlyIf);
    c.add({"standby","<группа>","timers","msec","<15–999>","<hold>"},"Hello в мс и Hold в секундах",update,true,onlyIf);
    c.add({"standby","<группа>","timers","<hello>","msec","<50–3000>"},"Hello в секундах и Hold в мс",update,true,onlyIf);
    c.add({"standby","<группа>","track"},"no снимает контроль линий",update,true,onlyIf);
    c.add({"standby","<группа>","track","<интерфейс>"},"снижать приоритет на 10 при потере канала",update,true,onlyIf);
    c.add({"standby","<группа>","track","<интерфейс>","decrement","<снижение>"},"суммировать снижение приоритета для отключённых линий",update,true,onlyIf);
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
                int v=r.ifaces[key.first].standbyVersion;
                o<<"  HSRPv"<<v<<", Virtual MAC "<<hsrp::virtualMac(key.second,v).str()
                 <<", hello "<<hsrp::interval(g.periodMs())<<", hold "<<hsrp::interval(g.lifetimeMs())
                 <<(g.learnedHello&&!g.explicitTimers?" (learned)":"")<<", transitions "<<g.transitions<<"\n";
                if(v==2&&!g.activeId.isZero())o<<"  Active ID "<<g.activeId.str()<<"\n";
                if(v==2&&!g.backupId.isZero())o<<"  Standby ID "<<g.backupId.str()<<"\n";
                if(g.mismatch.v)o<<"  Другая версия HSRP у "<<g.mismatch.str()<<"\n";
                if(r.eng&&g.active.v&&g.activeUntil>r.eng->now()&&g.state!=hsrp::Active)
                    o<<"  Active expires in "<<(g.activeUntil-r.eng->now()+MS-1)/MS<<" ms\n";
                if(g.preemptDelay)o<<"  Preempt delay "<<g.preemptDelay<<" s"<<(g.preemptAt?" (ожидание)":"")<<"\n";
                for(auto& [port,decrement]:g.tracking)o<<"  Track "<<r.ports[port]->name<<(r.online(port)?" Up":" Down")<<", decrement "<<decrement<<"\n";
                if(g.disagreement.v)o<<"  У соседа другой IP шлюза "<<g.disagreement.str()<<"\n";
            }
        }
        return o.str();
    };
    c.add({"show","standby"},"шлюзы HSRP и таймеры",show);
    c.add({"show","standby","brief"},"роли HSRP на интерфейсах",show);
}

