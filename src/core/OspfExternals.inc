// Second phase of Router::ospfRoutes. The external destination cannot
// recursively resolve its own forwarding address through a default route.
if(abr)for(auto area:areas)if(nssaAreas.count(area))
    nssaElection(area,nssaReach[area],transitReach);
auto resolve=[&](uint32_t group,uint32_t address){
    Winner result;
    if(isOwnAddress(Ipv4(address)))return result;
    auto paths=interior.find(group);
    int link=direct(Ipv4(address));
    auto iface=ospfPorts.find(link);
    if(iface==ospfPorts.end()||(group?iface->second.area!=group:!type5Area(iface->second.area)))link=-1;
    for(int bits=32;bits>0;--bits){
        if(link>=0&&ifaces[link].prefixLen==bits){
            result.hops.insert({link,address});result.rank={0,ospfCost(link),0};
            return result;
        }
        if(paths==interior.end())continue;
        uint32_t mask=0xffffffffu<<(32-bits);
        auto it=paths->second.find({address&mask,mask});
        if(it!=paths->second.end())return it->second;
    }
    return result;
};
struct Chosen {
    uint32_t area,via,router;
    bool nssa,propagate;
    const Bytes* lsa;
    auto preference()const{return std::pair{propagate?2:nssa?0:1,router};}
};
std::map<Prefix,Chosen> selected;
for(auto& ext:pending){
    auto h=ext.bytes->data();
    const auto mask=rd32(h+20),metric=rd32(h+24)&infinity,via=rd32(h+28);
    Prefix prefix{rd32(h+4)&mask,mask};
    if(metric>=infinity||local.count(prefix)||ospfAdvertised.count(prefix))continue;
    bool nssa=h[3]==7,propagate=nssa&&(h[2]&8),e2=h[24]&128;
    if(propagate&&!via)continue;
    if(nssa&&abr&&!mask&&!propagate)continue;
    auto w=via?resolve(nssa?ext.area:0,via):ext.asbr;
    if(w.hops.empty())continue;
    const int internal=std::get<1>(w.rank),cost=int(metric)+(e2?0:internal);
    if(cost>=int(infinity))continue;
    Rank rank{e2?3:2,cost,e2?internal:0};
    auto& prior=best[prefix];
    if(!prior.hops.empty()&&prior.rank<rank)continue;
    Chosen candidate{ext.area,via,rd32(h+8),nssa,propagate,ext.bytes};
    bool replace=prior.hops.empty()||rank<prior.rank;
    if(!replace){
        const auto& old=selected.at(prefix);
        if(via&&old.via==via){
            // Functionally equivalent Type-7 and translated Type-5.
            if(candidate.preference()<=old.preference())continue;
            replace=true;
        }
    }
    if(replace){selected[prefix]=candidate;prior.hops.clear();prior.rank=rank;}
    for(auto hop:w.hops)if(int(prior.hops.size())<ospfPaths)prior.hops.insert(hop);
}
// Allocate AS-wide Link State IDs together. Local redistribution and
// translations may have the same network number and different masks.
auto regular=std::find_if(areas.begin(),areas.end(),[this](auto area){return type5Area(area);});
if(regular!=areas.end()){
    std::map<Prefix,const Bytes*> exports;
    for(auto prefix:ospfAdvertised)exports[prefix]=nullptr;
    for(auto& [prefix,choice]:selected){
        auto it=translators.find(choice.area);
        if(choice.propagate&&choice.via&&it!=translators.end()&&it->second.translating)
            exports.emplace(prefix,choice.lsa);
    }
    LinkIds ids;
    for(auto& [prefix,source]:exports)ids.reserve(prefix);
    for(auto& [prefix,source]:exports){
        auto id=ids.take(prefix);if(!id)continue;
        Bytes e(36);
        if(source)std::copy_n(source->data()+20,16,e.data()+20);
        else{
            wr32(e.data()+20,prefix.second);
            wr32(e.data()+24,(ospfMetricType==2?0x80000000u:0u)|uint32_t(ospfMetric));
        }
        ospfOriginate(*regular,5,*id,e,force);
        ospfShareExternal({*regular,5,rid(),*id});
    }
}
