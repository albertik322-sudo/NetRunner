// Typed editor operations. Never execute free-form values from widgets as CLI.
namespace {
Map switchingSnapshot(SwitchL2& sw){
    List vlans;
    for(const auto& [id,vlan]:sw.vlans){
        QStringList ports;
        for(auto& p:sw.ports){
            auto& cfg=sw.portCfg.at(p.get());
            if(cfg.mode==SwitchL2::PortMode::Access&&cfg.accessVlan==id)ports<<qs(p->name);
        }
        vlans<<Map{{"vlan",id},{"name",qs(vlan.name)},{"ports",ports.join(", ")}};
    }
    auto bridgeName=[](uint64_t id){
        Mac m;
        for(int i=5;i>=0;--i){m.b[i]=uint8_t(id);id>>=8;}
        return QString::number(id)+" · "+qs(m.str());
    };
    return {{"vlans",vlans},{"domain",qs(sw.vtpDomain)},{"mode",qs(sw.vtpMode)},
        {"revision",sw.vtpRevision},{"perVlan",sw.perVlan},{"rapid",sw.rapid},{"priority",sw.bridgePriority},
        {"root",bridgeName(sw.rootId)},{"local",bridgeName(sw.bridgeId())},
        {"isRoot",sw.rootId==sw.bridgeId()},{"cost",sw.rootPathCost},
        {"path",sw.rootPort?qs(sw.rootPort->name):QString()}};
}

QString switchSettings(SwitchL2& sw,const Map& v){
    QString op=str(v,"part");
    if(op=="stp"){
        int n=num(v,"priority",-1);
        if(n<0||n>61440||n%4096)return "Выберите приоритет от 0 до 61440 с шагом 4096.";
        auto separate=v.contains("perVlan")?flag(v,"perVlan"):sw.perVlan;
        int vlan=v.contains("vlan")?num(v,"vlan",-1):0;
        if(vlan<0||vlan>4094||(vlan&&(!separate||!sw.vlans.count(vlan))))
            return "Для отдельной настройки включите PVST+ и выберите существующую VLAN.";
        if(!vlan)sw.bridgePriority=uint16_t(n);
        else if(flag(v,"inherit"))sw.priorities.erase(vlan);
        else sw.priorities[vlan]=uint16_t(n);
        sw.setTreeMode(flag(v,"rapid"),separate);
        return {};
    }
    if(op=="vlan"){
        int id=num(v,"vlan",-1);
        if(id<1||id>4094)return "Номер VLAN должен быть от 1 до 4094.";
        if(sw.vtpMode=="client")return "Этот коммутатор принимает VLAN от сервера VTP. Измените VLAN на сервере.";
        if(flag(v,"remove")){
            if(id==1)return "VLAN 1 используется по умолчанию.";
            if(!sw.vlans.count(id))return "Такой VLAN нет на коммутаторе.";
            for(auto& p:sw.ports){
                auto& c=sw.portCfg.at(p.get());
                if(c.accessVlan==id||c.voice==id||c.nativeVlan==id)
                    return "Сначала измените VLAN на порту "+qs(p->name)+".";
            }
            sw.vlans.erase(id);sw.vlanChanged(uint16_t(id));
        }else{
            QString name=str(v,"name");
            if(name.toUtf8().size()>32||(!name.isEmpty()&&!QRegularExpression(R"(^[\p{L}\d._-]+$)").match(name).hasMatch()))
                return "Имя VLAN может содержать буквы, цифры, дефис, точку и подчёркивание. Допустимо до 32 байт.";
            sw.vlanCreate(uint16_t(id), name.toStdString());
        }
        return {};
    }
    if(op=="vtp"){
        auto role=str(v,"mode"),domain=str(v,"domain");
        if(role!="client"&&role!="server"&&role!="transparent")return "Выберите режим VTP.";
        if((domain.isEmpty()&&role!="transparent")||domain.toUtf8().size()>32||
           (!domain.isEmpty()&&!QRegularExpression(R"(^[\p{L}\d_.-]+$)").match(domain).hasMatch()))
            return "Проверьте домен VTP. Введите до 32 байт без пробелов.";
        if(sw.vtpDomain!=domain.toStdString()||sw.vtpMode!=role.toStdString()){
            sw.vtpMode=role.toStdString();sw.vtpDomain=domain.toStdString();
            sw.pendingVtp.clear();sw.vtpRevision=role=="server"?1:0;sw.nextVtp=0;
            for(auto& [_,m]:sw.members)m.nextDtp=0;
            if(sw.eng&&!sw.clockActive)sw.scheduleStateMachine();
        }
        return {};
    }
    if(op=="lacp"){
        auto group=num(v,"group",-1);
        auto mode=str(v,"mode");
        auto names=v.value("ports").toStringList();
        if(group<=0||group>64)return "Номер группы от 1 до 64.";
        if(!QStringList{"active","passive","auto","desirable","on"}.contains(mode))return "Выберите режим объединения.";
        if(!flag(v,"remove")&&(names.size()<2||names.size()>8))return "Выберите от двух до восьми совместимых портов.";
        bool lacp=SwitchL2::ieee(mode.toStdString())&&!flag(v,"remove");
        int low=v.contains("minLinks")?num(v,"minLinks",-1):int(sw.minimum(uint16_t(group)));
        int high=v.contains("maxBundle")?num(v,"maxBundle",-1):int(sw.maximum(uint16_t(group)));
        if(lacp&&(low<1||high>8||low>high||low>names.size()))
            return "Проверьте границы группы. Минимум должен укладываться в число выбранных линий, максимум от минимума до 8.";
        if(lacp&&v.contains("fast")&&v.value("fast").typeId()!=QMetaType::Bool)return "Выберите режим таймера LACP.";
        std::map<Port*,SwitchL2::PortCfg> proposal;
        for(auto& pp:sw.ports){
            auto p=pp.get();
            auto cfg=sw.portCfg[p];
            if(!flag(v,"remove")&&names.removeOne(qs(p->name))){
                if(cfg.group&&cfg.group!=group)return "Порт "+qs(p->name)+" уже входит в группу "+QString::number(cfg.group)+".";
                cfg.group=uint16_t(group);cfg.channelMode=mode.toStdString();
                if(lacp&&v.contains("fast"))cfg.lacpFast=flag(v,"fast");
            }else if(cfg.group==group){cfg.group=0;cfg.channelMode.clear();}
            else continue;
            if(!cfg.group||!lacp){cfg.lacpPriority=32768;cfg.lacpFast=false;}
            proposal[p]=cfg;
        }
        if(!names.empty()&&!flag(v,"remove"))return "Проверьте имена выбранных портов.";
        if(proposal.empty())return "Группа не найдена.";
        // Validate the entire candidate group before changing timers or port state.
        for(auto& [p,c]:proposal)std::swap(sw.portCfg[p],c);
        bool valid=true;
        for(auto& [p,_]:proposal)valid&=sw.validMember(p,sw.portCfg.at(p));
        for(auto& [p,c]:proposal)std::swap(sw.portCfg[p],c);
        if(!valid)return "Сверьте скорость, режим и VLAN всех портов. Защита по MAC несовместима с объединением.";
        for(auto& [p,c]:proposal)sw.setPortConfig(p,c);
        if(lacp)sw.setLimits(uint16_t(group),unsigned(low),unsigned(high));
        return {};
    }
    return "Выберите раздел коммутации.";
}

QString taggedInterface(Router& r,const Map& v){
    int parent=portIndex(r,str(v,"port").toStdString());
    if(!r.wirePort(parent))return "Выберите физический порт к коммутатору.";
    int tag=num(v,"vlan",-1),suffix=num(v,"suffix",-1),prefix=num(v,"prefix",-1);
    if(tag<1||tag>4094||suffix<1||suffix>4094)return "Тег и номер подынтерфейса должны быть от 1 до 4094.";
    if(prefix<1||prefix>32)return "Префикс должен быть от 1 до 32.";
    auto ip=str(v,"ip");
    auto error=ipv4FieldError(ip,prefix);
    if(!error.isEmpty())return error;
    auto name=r.ports[parent]->name+"."+std::to_string(suffix);
    int index=portIndex(r,name);
    if(index>=0&&r.ifaces[index].parent!=parent)return "Имя занято другим портом.";
    if(index<0&&r.ports.size()>=128)return "На роутере уже 128 интерфейсов.";
    for(int i=0;i<int(r.ifaces.size());++i){
        if(i==index)continue;
        auto& in=r.ifaces[i];
        if(in.parent==parent&&in.vlan==tag)
            return "Этот тег уже использует "+qs(r.ports[i]->name)+". Выберите его для изменения.";
        if(in.ip.v&&in.vrf==(index>=0?r.ifaces[index].vrf:"")&&!((in.ip.v^address(ip).v)&maskBits(std::min(prefix,in.prefixLen))))
            return "Сеть пересекается с сетью порта "+qs(r.ports[i]->name)+".";
    }
    if(index<0)index=r.addSub(parent,name);
    r.ifaces[index].vlan=uint16_t(tag);
    r.setIp(index,address(ip),prefix);
    r.ports[index]->up=flag(v,"up");
    if(flag(v,"bringUp"))r.ports[parent]->up=true;
    r.restartRouting();
    return {};
}
}
