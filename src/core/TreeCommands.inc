// Common STP/RSTP and independent PVST+ instances share one state machine.
cli.add({"show","spanning-tree","vlan","<номер>"},"корень, роли и стоимость для одной VLAN",[&sw](Args& a,Cli&)->std::string{
    int vlan=integer(a.back(),1,4094);
    if(vlan<0)return invalid;
    return sw.stpStr(uint16_t(vlan));
});
cli.add({"show","spanning-tree","inconsistentports"},"порты с несовпадающей native VLAN или режимом",[&sw](Args&,Cli&){
    std::string result;
    for(auto& port:sw.ports)for(auto& [key,until]:sw.inconsistencies)if(key.first==port.get()&&until>sw.nowTree())
        result+=port->name+"   VLAN "+std::to_string(key.second)+"   PVID-inconsistent   "+std::to_string((until-sw.nowTree()+SEC-1)/SEC)+" с\n";
    return result.empty()?std::string("Нет несовпадений BPDU.\n"):result+"Сверьте native VLAN и режимы access или trunk с соседом.\n";
});
cli.add({"show","spanning-tree","root"},"корень и активная линия каждого дерева",[&sw](Args&,Cli&){
    std::ostringstream result;
    result<<"Дерево      Корень             Цена     Порт\n";
    sw.eachTree([&](TreeInstance& s){
        result<<(s.vid?"VLAN "+std::to_string(s.vid):"Общее")<<"   "
              <<std::hex<<s.rootId<<std::dec<<"   "<<s.rootPathCost<<"     "<<(s.rootPort?s.rootPort->name:"этот мост")<<"\n";
    });
    return result.str();
});
cli.add({"spanning-tree","mode","<stp|rstp|pvst|rapid-pvst>"},"общее дерево либо отдельное для каждой VLAN",[&sw](Args& a,Cli&)->std::string{
    auto m=lower(a.back());
    if(m!="stp"&&m!="rstp"&&m!="pvst"&&m!="rapid-pvst")return invalid;
    sw.setTreeMode(m=="rapid-pvst"||m=="rstp",m=="pvst"||m=="rapid-pvst");return {};
},false,configs);
auto treePriority=[&sw](Args& a,Cli&)->std::string{
    bool clear=a[0]=="no";
    std::set<uint16_t> vlans;
    if(!parseVlans(a[clear?3:2],vlans)||vlans.empty())return invalid;
    if(!clear&&a.size()!=5)return invalid;
    auto values=sw.priorities;
    for(auto id:vlans){
        if(clear){values.erase(id);continue;}
        int n=integer(a[4],0,61440);
        if(a[3]=="root"){
            if(!sw.perVlan||!sw.vlans.count(id))return "% Сначала создайте VLAN и включите spanning-tree mode rapid-pvst или pvst.\n";
            if(a[4]=="secondary")n=28672;
            else{
                n=24576;
                auto s=sw.instance(id);
                if(s&&s->rootPort){
                    auto current=int((s->rootId>>48)&0xf000);
                    if(!current)return "% У текущего корня уже нулевой приоритет. Сравните MAC-адреса.\n";
                    if(current<=n)n=current-4096;
                }
            }
        }
        if(n<0||n%4096)return invalid;
        values[id]=uint16_t(n);
    }
    sw.priorities=std::move(values);sw.recompute();sw.announceTree();
    return {};
};
cli.add({"spanning-tree","vlan","<список>","priority","<0-61440>"},"приоритет для одной или нескольких VLAN",treePriority,false,configs);
cli.add({"spanning-tree","vlan","<список>","priority"},"через no вернуть общий приоритет",treePriority,true,configs);
for(auto role:{"primary","secondary"})
    cli.add({"spanning-tree","vlan","<список>","root",role},"подобрать приоритет основного или резервного корня",treePriority,false,configs);
auto treeCost=[&sw](Args& a,Cli& c)->std::string{
    bool clear=a[0]=="no";
    std::set<uint16_t> vlans;
    bool separate=a[clear?2:1]=="vlan";
    if(separate){
        if(!parseVlans(a[clear?3:2],vlans)||vlans.empty())return invalid;
    }else vlans.insert(0);
    int cost=clear?0:integer(a.back(),1,200000000);
    if(cost<0)return invalid;
    auto targets=c.range;
    if(targets.empty())targets.push_back(c.configIfIndex);
    for(auto i:targets)if(i<0||size_t(i)>=sw.ports.size())return invalid;
    for(auto i:targets){
        auto p=sw.ports.at(i).get();
        auto& table=sw.treeCosts[p];
        for(auto id:vlans)if(clear)table.erase(id);else table[id]=uint32_t(cost);
        if(table.empty())sw.treeCosts.erase(p);
    }
    sw.recompute();sw.announceTree();
    return {};
};
cli.add({"spanning-tree","cost","<1-200000000>"},"стоимость порта по умолчанию",treeCost,false,onlyIf);
cli.add({"spanning-tree","cost"},"через no вернуть расчёт по скорости порта",treeCost,true,onlyIf);
cli.add({"spanning-tree","vlan","<список>","cost","<1-200000000>"},"стоимость пути для VLAN",treeCost,false,onlyIf);
cli.add({"spanning-tree","vlan","<список>","cost"},"через no вернуть стоимость порта",treeCost,true,onlyIf);
