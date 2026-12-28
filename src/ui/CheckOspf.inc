// Compare only interfaces on the same live Ethernet segment and VLAN.
// A listener that has opted out of adjacency formation is not a broken peer.
for(auto& [key,seg]:connected.segments){
    std::map<planning::Prefix,std::vector<Endpoint>> groups;
    for(auto [id,i]:seg.gateways){
        auto r=get(id)->router();
        if(!r->powered||!r->ospfId||r->passiveOspf.count(i)||!r->areaFor(i,r->ospfNetworks))continue;
        auto& f=r->ifaces[i];groups[planning::network(f.ip,f.prefixLen)].emplace_back(id,i);
    }
    for(auto& [prefix,peers]:groups){
        if(peers.size()<2||list.size()>=150)continue;
        std::sort(peers.begin(),peers.end());
        auto [first,i]=peers.front();auto a=get(first)->router();auto& local=a->ifaces[i];
        auto area=*a->areaFor(i,a->ospfNetworks);
        auto issue=[&](QString label,QString fix){
            add(first,"OSPF · "+label,fix,"protocols",qs(a->ports[i]->name),2,"ports","","ospf");
        };
        bool candidate=local.priority>0;
        std::map<uint32_t,Endpoint> ids{{a->rid(),{first,i}}};
        for(size_t p=1;p<peers.size()&&list.size()<150;++p){
            auto [id,j]=peers[p];auto b=get(id)->router();auto& remote=b->ifaces[j];
            auto other=*b->areaFor(j,b->ospfNetworks);candidate|=remote.priority>0;
            auto where=get(id)->name()+" "+qs(b->ports[j]->name);
            if(area!=other)
                issue("разные области","Укажите одну область на общей линии. Здесь выбрана "+QString::number(area)+", на "+where+" выбрана "+QString::number(other)+".");
            else if(ids.count(b->rid()))
                add(ids.at(b->rid()).first,"OSPF · повторяется Router ID","Адрес "+ipText(Ipv4(b->rid()))+" встречается и на "+where+". В дополнительных параметрах порта задайте уникальный Router ID.",
                    "protocols",qs(get(ids.at(b->rid()).first)->router()->ports[ids.at(b->rid()).second]->name),2,"ports","","ospf");
            else if(a->ospfOptions(area)!=b->ospfOptions(other))
                issue("разные типы области","На вкладке «Порты» выберите одинаковый тип области. На "+where+" сейчас "+
                      (b->nssaAreas.count(other)?"NSSA.":b->stubAreas.count(other)?"тупиковая область.":"обычная область."));
            else if(local.helloInterval!=remote.helloInterval||local.deadInterval!=remote.deadInterval)
                issue("разные таймеры","На "+where+" заданы Hello "+QString::number(remote.helloInterval)+" с и Dead "+QString::number(remote.deadInterval)+" с. В дополнительных параметрах укажите те же интервалы.");
            else if(a->ipMtu(i)!=b->ipMtu(j))
                issue("разный MTU","Соседи видят Hello, но обмен базами останавливается. Здесь MTU "+QString::number(a->ipMtu(i))+" байт, на "+where+" — "+QString::number(b->ipMtu(j))+". Установите одинаковый MTU в дополнительных параметрах обоих портов.");
            else if(a->pointToPoint(i)!=b->pointToPoint(j))
                issue("разный тип сети","Сверьте «Тип сети» на обоих портах. На "+where+" выбран режим «"+(b->pointToPoint(j)?"Точка — точка":"Общая сеть")+"».");
            ids.emplace(b->rid(),Endpoint{id,j});
        }
        if(!candidate&&!a->pointToPoint(i))
            issue("некому стать DR","У всех участников общей сети приоритет 0. Хотя бы на одном порту задайте приоритет от 1 до 255, например 1.");
        if(peers.size()>2&&a->pointToPoint(i))
            issue("на линии больше двух участников","В дополнительных параметрах укажите «Общая сеть» на всех портах этого сегмента.");
    }
}
