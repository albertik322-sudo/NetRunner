// OSPFv3 redistribution is a projection of active local routes. It never
// reads a peer's tables or exports an OSPF route back into the domain.
bool Ospf6::redistribute(Policies settings){
    return setAreaPolicy(stubAreas,std::move(settings));
}
void Ospf6::ribChanged(){
    if(process&&ip.node.powered&&ip.forwarding&&(!policy.empty()||!localExternals.empty()))checkExports();
}
void Ospf6::checkExports(){
    std::map<Destination,Bytes> next;
    std::map<Destination,Route> selected;
    const bool normal=std::any_of(lines.begin(),lines.end(),[&](const auto& entry){
        return entry.second.active&&!isStub(entry.second.cfg.area);
    });
    if(normal&&!policy.empty())for(auto& r:ip.routes()){
        if(r.network.local()||r.network.loop()||r.network.multicast()||r.origin=='L')continue;
        Destination key{r.network,r.bits};
        auto [it,created]=selected.emplace(key,r);
        auto& current=it->second;
        if(!created&&std::tie(r.distance,r.metric)<std::tie(current.distance,current.metric))current=r;
    }
    auto publish=[&](Destination d,const Policy& p,Address fa={}){
        o6::External ext;
        ext.prefix={d.first,uint8_t(d.second)};ext.e2=p.type==2;ext.cost=p.metric;
        ext.tagged=p.tagged;ext.tag=p.tag;ext.forward=fa;
        next[d]=externalBody(ext);
    };
    for(auto& [d,r]:selected){
        if(!r.bits)continue;
        auto found=policy.find(r.origin);
        if(found==policy.end())continue;
        auto& entry=found->second;
        // Only eBGP-learned prefixes of the configured local AS. Importing
        // iBGP can advertise an unreachable exit back into the underlay.
        if(r.origin=='B'&&(r.distance!=20||ip.localAs()!=entry.asn))continue;
        if(r.origin=='C'){
            bool internal=false;
            for(auto& [i,l]:lines)if(l.active&&l.local.count(d)){internal=true;break;}
            if(internal)continue;
        }
        Address fa;
        // A shared broadcast segment lets the receiver bypass the ASBR.
        // Never put a link-local address in an AS-scoped advertisement.
        if(auto it=lines.find(r.port);it!=lines.end()&&it->second.active&&
           !it->second.cfg.point&&!it->second.cfg.passive&&!isStub(it->second.cfg.area)&&r.gateway.usable()&&!r.gateway.local())
            for(auto& prefix:it->second.local)if(prefix.first.contains(r.gateway,prefix.second))fa=r.gateway;
        publish(d,entry,fa);
    }
    auto def=policy.find('D');
    if(normal&&def!=policy.end()){
        auto it=selected.find({{},0});
        if(def->second.always||(it!=selected.end()&&
           (it->second.origin=='S'||(it->second.origin=='B'&&it->second.distance==20))))
            publish({{},0},def->second);
    }
    if(localExternals!=next){localExternals=std::move(next);schedule();}
}
