// Within Ospf6::spf. Inter-area-router-LSAs describe the ASBR, not
// the external prefix. The ID in the body is authoritative (RFC 5340).
if(border)for(auto& [destination,choice]:exits){
    for(auto target:areas){
        if(target==choice.area||(!target&&choice.inter)||isStub(target))continue;
        // RFC 5340 §4.4.3.5. Advertise the destination's capabilities.
        Bytes body;add32(body,choice.asbrOptions);add32(body,choice.path.cost);add32(body,destination);
        originate({target,-1,asbrType,destination,rid},body);
    }
}
// Never resolve an external forwarding address using the route being
// installed, another AS-external route, or a less-specific default.
auto forwarding=[&](Address address){
    Choice via;
    for(auto& [i,port]:ip.ports)if(port.online)
        for(auto& a:port.addresses)if(a.ip==address)return via;
    for(int bits=128;bits>0;--bits){
        auto it=best.find({address.network(bits),bits});if(it==best.end())continue;
        via=it->second;
        if(!via.inter){
            Hops paths;
            // RFC 5340 §4.8.2. A prefix attached to a directly connected
            // network vertex has an outgoing link but no gateway. Resolve
            // the forwarding address on that link, not the external host.
            for(const auto& [port,gw]:via.path.via)paths.emplace(port,gw.empty()?address:gw);
            // A stub prefix advertised by the SPF root has no parent hop.
            if(paths.empty())for(auto& [port,line]:lines)
                if(line.active&&line.cfg.area==via.area&&line.local.count(it->first)&&line.cost==via.path.cost)
                    paths.emplace(port,address);
            via.path.via=std::move(paths);
        }
        break;
    }
    return via;
};
using Rank=std::tuple<bool,unsigned,bool,unsigned>;
struct Selected {
    Rank rank;
    std::map<Hop,Route> routes;
};
std::map<Destination,Selected> selected;
for(auto& [key,lsa]:database)if(key.type==externalType&&key.adv!=rid){
    auto exit=exits.find(key.adv);
    if(exit==exits.end())continue;
    o6::External x;
    if(!external(lsa.wire.data(),lsa.wire.size(),x)||x.cost==infinity)continue;
    auto& p=x.prefix;
    Destination dest{p.net,p.bits};
    if((p.flags&1)||p.net.local()||p.net.loop()||p.net.multicast()||best.count(dest))continue;
    auto via=x.forward.empty()?exit->second:forwarding(x.forward);
    if(via.path.via.empty()||via.path.cost>=infinity)continue;
    unsigned cost=x.e2?x.cost:via.path.cost+x.cost;
    if(cost>=infinity)continue;
    // RFC 5340 4.8.5 and RFC 2328 16.4.1. Intra-area paths through
    // a non-backbone area are preferred before the internal cost.
    Rank rank{x.e2,x.e2?x.cost:0u,via.inter||via.area==0,x.e2?via.path.cost:cost};
    auto& out=selected[dest];
    if(!out.routes.empty()&&out.rank<rank)continue;
    if(!out.routes.empty()&&rank<out.rank)out.routes.clear();
    out.rank=rank;
    for(auto& hop:via.path.via)if(out.routes.size()<8)
        out.routes.emplace(hop,Route{p.net,hop.second,p.bits,hop.first,110,
            x.e2?'2':'1',cost,via.path.cost,x.tag,x.tagged});
}
for(auto& [_,result]:selected)for(auto& entry:result.routes)routes.push_back(entry.second);
