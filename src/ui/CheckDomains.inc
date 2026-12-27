// Scoped to a single diagnostics pass. A gateway must be reachable by
// Ethernet in the actual VLAN. An IP on an isolated island is not evidence.
planning::Domains connected(*this,false);
using Segment=planning::Segment;
using Endpoint=planning::End;
std::map<Endpoint,const Segment*> lan;
std::map<const Segment*,std::set<Ipv4>> localRouters;
std::map<const Segment*,std::set<Ipv4>> preferred;
std::map<std::pair<const Segment*,Ipv4>,int> seen;
std::set<const Segment*> relayed;
std::map<const Segment*,std::vector<std::pair<int,DhcpServer*>>> dhcpAnswers;
std::map<const Segment*,std::set<Ipv4>> resolvers;
std::set<QString> reported;
for(auto& [key,seg]:connected.segments){
    auto clients=seg.extraAdapters;
    for(int id:seg.hosts)clients.emplace_back(id,0);
    for(auto [id,i]:clients){
        auto h=get(id)->host();
        auto& a=h->adapter(i);
        lan[{id,i}]=&seg;
        if(h->dnsServerOn&&a.ip.v)resolvers[&seg].insert(a.ip);
        if(h->dhcpServerOn&&h->dhcpPort==i)dhcpAnswers[&seg].emplace_back(id,&h->dhcpServer);
    }
    for(auto [id,i]:seg.gateways){
        auto r=get(id)->router();
        auto& a=r->ifaces[i];
        lan[{id,-1-i}]=&seg;
        if(!a.ip.v)continue;
        if(r->ipRouting)localRouters[&seg].insert(a.ip);
        for(auto& [key,g]:r->standby)if(key.first==i&&g.vip.v&&g.state==hsrp::Active){
            preferred[&seg].insert(g.vip);
            localRouters[&seg].insert(g.vip);
        }
        if(!a.vrf.empty())continue;
        if(a.helper.v)relayed.insert(&seg);
        for(auto& [_,pool]:r->pools)if(!((pool.poolStart.v^a.ip.v)&pool.mask.v))
            dhcpAnswers[&seg].emplace_back(id,&pool);
    }
}
auto onlyGateway=[&](const Segment* seg,const HostAdapter& a){
    auto& local=preferred[seg].empty()?localRouters[seg]:preferred[seg];
    Ipv4 winner;
    for(auto ip:local)if(a.subnet(ip)&&a.ip!=ip){
        if(winner.v)return Ipv4{};
        winner=ip;
    }
    return winner;
};
