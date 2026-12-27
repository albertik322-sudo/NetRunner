// Verify the branch can actually use a feasible successor, in both the
// forwarding table and the data plane. Never cut the learner's live link.
auto eigrpReserve=[&](Device* source,Device* dest){
    if(!source||!source->host()||!dest||!dest->host()||!source->host()->gateway.v)return false;
    Network cut;
    if(!cut.restore(trial.snapshot())||!cut.engine.runUntil(warmup*SEC,300000))return false;
    auto host=cut.get(source->id)->host(),target=cut.get(dest->id)->host();
    if(!host->powered||!target->powered||!host->ip.v||!target->ip.v||host->ip==target->ip)return false;
    auto ping=[&](){
        auto seq=host->nextIdent;host->ping(target->ip,1);
        return cut.engine.runUntil(cut.engine.now()+SEC,30000)&&host->pings.count(seq)&&host->pings.at(seq).received>0;
    };
    Router* first=nullptr;
    for(auto& [_,device]:cut.devices)if(auto r=device.router();r&&r->isOwnAddress(host->gateway)){
        if(first)return false;
        first=r;
    }
    Route route;
    if(!first||!first->lookup(target->ip,route)||route.origin!='D'||!ping())return false;
    auto top=first->eigrpTable.find({route.net.v,route.mask.v});
    if(top==first->eigrpTable.end()||top->second.active)return false;
    auto& t=top->second;
    std::set<Router::EigrpKey> backup;
    for(auto& [key,metric]:t.reports)
        if(first->physical(key.first)!=first->physical(route.ifIndex)&&metric.value()<t.fd)
            backup.insert(key);
    if(backup.empty())return false;
    auto* link=first->ports[first->physical(route.ifIndex)]->link;
    for(auto& [id,line]:cut.cables)if(line.link.get()==link){
        if(!cut.lineStatus(id,false)||!cut.engine.runUntil(cut.engine.now()+2*SEC,100000))return false;
        Route other;
        return first->lookup(target->ip,other)&&other.origin=='D'&&
               backup.count({other.ifIndex,other.nextHop})&&ping();
    }
    return false;
};