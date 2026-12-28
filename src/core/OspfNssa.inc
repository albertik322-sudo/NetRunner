// RFC 3101 §§2.4, 2.7 and 3.1. Type-7 advertisements never cross an
// area boundary. Their translations have a new originator and sequence.
bool Router::nssaDefaultReady(uint32_t area,bool abr)const{
    const auto& cfg=nssaAreas.at(area);
    if(abr)return cfg.defaultRoute&&!cfg.noSummary;
    if(ospfAdvertised.count({0,0}))return true;
    if(!cfg.defaultRoute)return false;
    for(const auto& r:staticRoutes)if(!r.mask.v&&direct(r.nextHop)>=0)return true;
    for(const auto& r:learned)if(!r.mask.v&&r.origin!='O'&&direct(r.nextHop)>=0)return true;
    return false;
}
void Router::nssaAnnounce(uint32_t area,bool abr,bool force){
    auto prefixes=ospfAdvertised;
    prefixes.erase({0,0});
    const bool announceDefault=nssaDefaultReady(area,abr);
    if(announceDefault)prefixes.insert({0,0});
    if(prefixes.empty())return;
    // Prefer a stable loopback, then an internal stub network, then a
    // transit port. An external gateway on the NSSA takes precedence.
    std::pair<int,uint32_t> fallback{};
    for(auto& [i,link]:ospfPorts)if(link.area==area){
        auto& f=ifaces[i];
        if(!f.ip.v||!online(i))continue;
        bool stub=link.passive||std::none_of(neighbors.begin(),neighbors.end(),[i](auto& n){
            return n.first.first==i&&n.second.full();
        });
        fallback=std::max(fallback,std::pair{f.loopback?3:stub?2:1,f.ip.v});
    }
    const bool propagate=std::none_of(ospfPorts.begin(),ospfPorts.end(),
        [this](auto& line){return type5Area(line.second.area);});
    LinkIds ids;
    for(auto p:prefixes)ids.reserve(p);
    for(auto p:prefixes){
        uint32_t forwarding=propagate?fallback.second:0;
        for(auto& r:staticRoutes){
            if(r.mask.v!=p.second||(r.net.v&p.second)!=p.first)continue;
            auto i=direct(r.nextHop);
            if(ospfPorts.count(i)&&ospfPorts.at(i).area==area&&!ospfSilent(i)){
                forwarding=r.nextHop.v;break;
            }
        }
        if(propagate&&!forwarding)continue;
        auto id=ids.take(p);if(!id)continue;
        Bytes lsa(36);
        if(propagate)lsa[2]=8;
        wr32(lsa.data()+20,p.second);
        const bool def=!p.second&&nssaAreas.at(area).defaultRoute;
        const auto metric=def?0x80000001u:(ospfMetricType==2?0x80000000u:0u)|uint32_t(ospfMetric);
        wr32(lsa.data()+24,metric);wr32(lsa.data()+28,forwarding);
        ospfOriginate(area,7,*id,lsa,force);
    }
}
void Router::nssaElection(uint32_t area,const std::map<uint32_t,uint8_t>& reachable,const std::set<uint32_t>& transit){
    // Competitors must be ABRs visible through the NSSA and ASBRs
    // reachable over the rest of the domain. Nt means "always".
    auto& t=translators[area];
    const bool always=nssaAreas.at(area).always;
    auto winner=std::pair{always,rid()};
    for(auto [id,flags]:reachable)
        if((flags&1)&&transit.count(id))winner=std::max(winner,std::pair{bool(flags&16),id});
    t.winner=winner.second;
    if(always||t.winner==rid()){
        t.translating=true;t.holdUntil=0;
    }else if(t.translating){
        if(!t.holdUntil)t.holdUntil=eng->now()+40*SEC;
        else if(eng->now()>=t.holdUntil){t.translating=false;t.holdUntil=0;}
    }
}
