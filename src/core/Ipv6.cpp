#include "Ipv6.h"
#include "Ospf6.h"
#include "Transport6.h"
#include "Router.h"
#include "LinkPhysics.h"
#include <limits>
#include <sstream>
#include <tuple>
namespace net::v6 {
static Ns seconds(uint32_t s){return Ns(s)*SEC;}
static Ns until(Ns now,uint32_t lifetime){return lifetime==0xffffffffu?0:now+seconds(lifetime);}
static int common(Address a,Address b){
    int i=0;
    for(int n=0;n<16;++n){
        int x=a.b[n]^b.b[n];
        if(!x){i+=8;continue;}
        while(!(x&128)){++i;x<<=1;}
        break;
    }
    return i;
}
Address PortState::link()const{
    for(auto& a:addresses)if(a.origin==Link&&a.ready())return a.ip;
    return {};
}
Unicast* PortState::find(Address ip){
    for(auto& a:addresses)if(a.ip==ip)return &a;
    return nullptr;
}
bool PortState::owns(Address ip)const{
    for(auto& a:addresses)if(a.ip==ip&&a.ready())return true;
    return false;
}
bool PortState::joined(Address ip,bool router)const{
    if(ip==all||(router&&ip==v6::routers)||((cfg.advertise>=Stateful||cfg.pdPool.valid()||(router&&!cfg.relay.empty()))&&ip==servers))return true;
    for(auto& a:addresses)if(a.state!=Duplicate&&a.ip.solicited()==ip)return true;
    return false;
}
Address PortState::source(Address dst)const{
    Address best;
    int score=-1;
    for(auto& a:addresses)if(a.ready()&&a.ip.local()==(dst.local()||dst.multicast())){
        int rank=(a.ip==dst?512:0)+common(a.ip,dst)+(a.state==Preferred?256:0)+(a.origin==Static?1:0);
        if(rank>score){best=a.ip;score=rank;}
    }
    return best;
}
Stack::Stack(Node& n,Engine& e):node(n),engine(e){
    forwarding=n.kind==Node::Kind::Router;
    if(auto r=dynamic_cast<Router*>(&node))r->bgp6Inventory=[this,r]{
        std::vector<Route> inventory;
        if(forwarding)eachRoute([&](const Route& route){
            if(route.port>=0&&route.port<int(r->ifaces.size())&&r->ifaces[route.port].vrf.empty())
                inventory.push_back(route);
        },false);
        return inventory;
    };
    if(auto r=dynamic_cast<Router*>(&node)){
        r->bgpOwn6=[this](Address ip){
            if(owns(ip))return true;
            for(const auto& [i,port]:ports)if(port.cfg.ip==ip)return true;
            return false;
        };
        r->bgpSource6=[this,r](Address dst,bool routed,const std::string& source)->Address{
            if(!forwarding||owns(dst)||!bgp::global6(dst))return {};
            // A session must not depend on a prefix that the session itself
            // supplies. Use the same non-BGP next hop as the TCP sender.
            auto via=lookup(dst,-1,false);
            if(!via||!via->bits||via->origin=='L'||!online(via->port))return {};
            if(!routed&&(!via->gateway.empty()||(via->origin!='A'&&via->origin!='C')))return {};
            int i=source.empty()?via->port:index(source);
            auto it=ports.find(i);
            if(it==ports.end()||!it->second.online||!online(i)||i>=int(r->ifaces.size())||
               !r->ifaces[i].vrf.empty()||via->port>=int(r->ifaces.size())||!r->ifaces[via->port].vrf.empty())return {};
            const auto local=it->second.source(dst);
            return bgp::global6(local)?local:Address{};
        };
        r->bgpConnect6=[this,r](Address src,Address dst)->uint32_t{
            auto& transport=sockets();
            const auto from=transport.endpoint(src),to=transport.endpoint(dst);
            if(!from.v||!to.v)return 0;
            r->nativeBgp=&transport.tcp;
            transport.tcp.listen(bgp::port);
            return transport.tcp.connect(from,to,bgp::port);
        };
    }
    if(auto r=dynamic_cast<Router*>(&node))r->changedRib6=[this]{if(ospf)ospf->ribChanged();};
    if(auto r=dynamic_cast<Router*>(&node))r->changedGre6=[this](int i){if(enabled(i))arm(1);};
    node.receive6=[this](int i,const uint8_t* p,size_t size,Mac src){receive(i,p,size,src);};
}
Stack::~Stack(){
    resetSockets();engine.cancel(this);node.receive6={};
    if(auto r=dynamic_cast<Router*>(&node)){
        r->bgpSource6={};r->bgpConnect6={};r->bgpOwn6={};
        r->changedGre6={};r->changedRib6={};r->bgp6Inventory={};r->bgp6Installed.clear();r->bgp6Table.clear();
    }
}
uint32_t Stack::localAs()const{
    const auto* router=dynamic_cast<const Router*>(&node);
    return router?router->bgpAs:0;
}
bool Stack::dynamicRouting()const{return ospf&&ospf->process;}
Ospf6& Stack::routing(){
    if(!ospf)ospf=std::make_unique<Ospf6>(*this);
    return *ospf;
}
Transport& Stack::sockets(){
    if(!endpoints)endpoints=std::make_unique<Transport>(*this);
    return *endpoints;
}
void Stack::resetSockets(){
    // Terminate pending mixed-family DNS walks when this transport goes away.
    if(endpoints)if(auto h=dynamic_cast<Host*>(&node))h->dnsServer.flush();
    if(endpoints)if(auto r=dynamic_cast<Router*>(&node);r&&r->nativeBgp==&endpoints->tcp){
        r->bgpDetach6();
        r->bgpChanged();
    }
    endpoints.reset();
}
int Stack::index(const std::string& name)const{
    for(int i=0;i<int(node.ports.size());++i)if(node.ports[i]->name==name)return i;
    return -1;
}
bool Stack::enabled(int i)const{return ports.count(i)&&ports.at(i).cfg.mode!=Off;}
bool Stack::loopback(int i)const{
    auto r=dynamic_cast<const Router*>(&node);
    return r&&i>=0&&i<int(r->ifaces.size())&&r->ifaces[i].loopback;
}
bool Stack::tunnel(int i)const{
    auto r=dynamic_cast<const Router*>(&node);
    return r&&i>=0&&i<int(r->ifaces.size())&&r->ifaces[i].gre;
}
Address Stack::derive(int i,Address prefix)const{
    if(!tunnel(i))return prefix.eui(node.ports[i]->mac);
    // RFC 4213 section 3.7. No synthetic Ethernet address on a GRE link.
    auto a=prefix.network(64);
    wr32(a.b.data()+12,static_cast<Router&>(node).ifaces[i].ip.v);
    return a;
}
unsigned Stack::linkMtu(int i)const{
    auto& p=ports.at(i);
    auto limit=p.raMtu?std::min(p.cfg.mtu,p.raMtu):p.cfg.mtu;
    return tunnel(i)?std::min(limit,static_cast<Router&>(node).gre6Mtu(i)):limit;
}
bool Stack::online(int i)const{
    if(i<0||i>=int(node.ports.size()))return false;
    auto r=dynamic_cast<const Router*>(&node);
    return node.powered&&(r?r->online(i):node.carrier(*node.ports[i]));
}
bool Stack::owns(Address ip)const{
    for(auto& [i,f]:ports)if(f.online&&f.owns(ip))return true;
    return false;
}
Address Stack::primaryAddress(int port,int* selected)const{
    for(int state:{Preferred,Deprecated})for(auto& [i,iface]:ports){
        if(!iface.online||(port>=0&&port!=i))continue;
        for(auto& a:iface.addresses)if(a.state==state&&!a.ip.local()&&a.ip.usable()){
            if(selected)*selected=i;
            return a.ip;
        }
    }
    return {};
}
Address Stack::peerAddress(const Stack& peer,int dest,int local)const{
    // Use this sender's routing table and address states only. A route
    // existing here is no guarantee of delivery or of a reverse route.
    Address best;
    std::tuple<int,int,int,int> score{-1,0,0,0};
    for(auto& [i,iface]:peer.ports){
        if(!iface.online||(dest>=0&&dest!=i))continue;
        for(auto& a:iface.addresses){
            if(!a.ready()||a.ip.local()||!a.ip.usable()||owns(a.ip))continue;
            auto path=lookup(a.ip,local);
            if(!path)continue;
            auto source=sourceFor(path->port,a.ip);
            if(source.empty())continue;
            bool preferred=false;
            for(auto& address:ports.at(path->port).addresses)
                if(address.ip==source&&address.state==Preferred)preferred=true;
            auto rank=std::make_tuple(int(preferred),int(a.state==Preferred),int(path->gateway.empty()),common(a.ip,source));
            if(rank>score){best=a.ip;score=rank;}
        }
    }
    // With no matching local route still allow a real diagnostic result.
    return best.empty()?peer.primaryAddress(dest):best;
}
void Stack::configure(int i,Config cfg){
    if(i<0||i>=int(node.ports.size()))return;
    if(cfg.mode==Off){
        if(ospf&&!ospf->disable(i))return;
        fragments.clear(i);ports.erase(i);
        if(ports.empty())resetSockets();else arm(MS);
        return;
    }
    if(loopback(i)&&(cfg.mode!=Manual||!cfg.ip.usable()||cfg.ip.local()||cfg.prefix!=128||
                    cfg.advertise||!cfg.gateway.empty()))return;
    if(!prefixError(i,cfg).empty())return;
    cfg.mtu=std::clamp(cfg.mtu,1280u,1500u);
    auto& p=ports[i];
    // Changing RA/DHCP parameters leaves the assigned addresses intact.
    // Re-running DAD here would black-hole traffic for a full second and
    // tear down routing adjacencies for an unrelated service change.
    if(cfg.mode==Manual&&p.cfg.mode==Manual&&cfg.ip==p.cfg.ip&&cfg.prefix==p.cfg.prefix&&
       cfg.mtu==p.cfg.mtu&&cfg.pdName==p.cfg.pdName&&p.online==online(i)&&p.owns(cfg.ip)){
        if(cfg.relay!=p.cfg.relay){p.prefixes.clear();p.pendingPd.clear();}
        p.cfg=cfg;
        if(cfg.relay.empty())trimLeases(p,cfg);
        if(!cfg.relay.empty()||cfg.advertise!=Stateful){p.pool.clear();p.declined.clear();}
        if(cfg.advertise&&forwarding)
            p.raDue=p.raLast?std::max(now(),p.raLast+3*SEC):now();
        else p.raDue=0;
    }else{
        bool reset=p.cfg.pdName!=cfg.pdName||p.cfg.pdFrom!=cfg.pdFrom||p.cfg.relay!=cfg.relay;
        p.cfg=cfg;restart(i,reset);
    }
    if(!endpoints)if(auto h=dynamic_cast<Host*>(&node);
        h&&h->dnsServerOn&&h->dnsServer.mode==DnsServer::Recursive)sockets();
    arm(MS);
    if(ospf)ospf->changed();
}
void Stack::add(int i,Address a,int prefix,int origin,Ns pref,Ns valid){
    auto& p=ports.at(i);
    auto old=p.find(a);
    if(old&&old->origin!=origin)return;
    if(old&&(origin!=Lease||old->state!=Duplicate)){
        old->preferred=pref;old->valid=valid;
        if(old->state==Deprecated&&(!pref||pref>now()))old->state=Preferred;
        return;
    }
    if(!old&&p.addresses.size()>=16){
        // A provider can replace a declined IAADDR with a different one.
        // Only a failed DHCP lease can give up its slot to the replacement.
        if(origin==Lease)for(auto& u:p.addresses)if(u.origin==Lease&&u.state==Duplicate){
            old=&u;break;
        }
        if(!old)return;
    }
    auto m=node.ports[i]->mac;
    uint32_t seed=tunnel(i)?static_cast<Router&>(node).ifaces[i].ip.v:rd32(m.b.data()+2);
    Ns delay=(1+(seed*37u+uint32_t(origin)*23u)%301)*MS;
    // Reissuing a declined lease needs fresh DAD, including its nonces and
    // probe budget. Reuse the failed slot even if the interface is full.
    Unicast candidate{a,prefix,origin,Tentative,now()+delay,pref,valid};
    if(old)*old=candidate;
    else p.addresses.push_back(candidate);
    arm(delay);
}
void Stack::restart(int i,bool reconfigure){
    fragments.clear(i);
    auto& p=ports.at(i);auto cfg=p.cfg;
    Bindings old=std::move(static_cast<Bindings&>(p));
    auto previous=std::move(p);
    p=PortState{};p.cfg=cfg;p.online=online(i);p.mtu=linkMtu(i);
    if(node.powered){
        if(cfg.relay.empty()&&(cfg.advertise==Stateful||cfg.pdPool.valid())){
            trimLeases(old,cfg);
            if(cfg.advertise!=Stateful){old.pool.clear();old.declined.clear();}
            static_cast<Bindings&>(p)=std::move(old);
        }else if(!cfg.relay.empty()&&!reconfigure)p.prefixes=std::move(old.prefixes);
        if(!reconfigure){
            p.guardDrops=previous.guardDrops;
            p.withdrawn=std::move(previous.withdrawn);p.lan=previous.lan;
            auto& c=previous.client;
            if(!cfg.pdName.empty()&&c.pd.live(now())&&!c.released){
                p.client.pd=c.pd;p.client.expires=c.pd.valid;p.client.server=std::move(c.server);
            }
        }
    }
    if(!p.online)return;
    if(loopback(i)){
        // No Ethernet segment exists on a /128 software interface.
        p.addresses.push_back({cfg.ip,128,Static,Preferred});return;
    }
    add(i,derive(i,Address::link({})),64,Link);
    if(cfg.mode==Manual&&!cfg.ip.empty())add(i,cfg.ip,cfg.prefix,Static);
}
void Stack::linksChanged(){
    for(auto& [i,p]:ports)if(p.online!=online(i))restart(i);
    if(!ports.empty())arm(MS);
    if(ospf)ospf->changed();
}
void Stack::arm(Ns delay){
    auto time=now()+std::max<Ns>(delay,1);
    if(earliest&&earliest<=time)return;
    if(earliest)engine.cancel(this);
    earliest=time;
    engine.scheduleFor(this,std::max<Ns>(delay,1),[this]{earliest=0;tick();});
}
void Stack::delayUntil(Ns time){if(time>now())arm(time-now());}
#include "Prefix6.inc"
void Stack::tick(){
    checkFragments();
    for(auto& [_,p]:remotePools)expireLeases(p);
    syncDelegated();
    for(auto& [i,p]:ports){
        if(p.online!=online(i))restart(i);
        if(p.online&&tunnel(i)){
            auto current=derive(i,Address::link({}));
            if(!p.find(current))restart(i);
            p.mtu=linkMtu(i);
        }
        if(p.online&&!loopback(i))update(i);
        else{expireLeases(p);delayUntil(p.client.pd.valid);}
    }
    if(ospf)ospf->changed();
    if(ping.waiting){
        if(now()>=ping.since+3*SEC)answer(ping.seq,{},"Время ожидания истекло",false,ping.trace);
        else delayUntil(ping.since+3*SEC);
    }
}
void Stack::update(int i){
    auto& p=ports.at(i);
    bool hadLink=!p.link().empty();
    auto& addresses=p.addresses;
    for(auto it=addresses.begin();it!=addresses.end();){
        auto& a=*it;
        if(a.valid&&a.valid<=now()){it=addresses.erase(it);continue;}
        if(a.state==Tentative&&a.check<=now()){
            if(!a.remaining&&a.reflected){
                a.remaining=3; // MAX_MULTICAST_SOLICIT, RFC 7527 §4.1
                a.reflected=false;
            }
            if(a.remaining){
                --a.remaining;
                solicit(i,a.ip,{},true);
                a.check=now()+Ns(p.retransmitMs)*MS;
            }else{
                a.state=Preferred;a.check=0;a.dadNonces.fill(0);
                if(a.origin==Delegated)p.raDue=p.raLast?std::max(now(),p.raLast+3*SEC):now();
                if(log)log("IPv6 · "+node.ports[i]->name+" · "+a.ip.str()+" готов к работе.");
            }
        }
        if(a.state==Preferred&&a.preferred&&a.preferred<=now())a.state=Deprecated;
        delayUntil(a.check);delayUntil(a.valid);delayUntil(a.preferred);++it;
    }
    auto expire=[&](auto& table){
        for(auto it=table.begin();it!=table.end();){
            if(it->second&&it->second<=now())it=table.erase(it);
            else{delayUntil(it->second);++it;}
        }
    };
    expire(p.routers);expire(p.onlink);
    for(auto it=p.preferences.begin();it!=p.preferences.end();){
        if(!p.routers.count(it->first))it=p.preferences.erase(it);else ++it;
    }
    for(auto it=p.paths.begin();it!=p.paths.end();){
        if(it->second.expires<=now())it=p.paths.erase(it);
        else{delayUntil(it->second.expires);++it;}
    }
    if(p.rdnExpires&&p.rdnExpires<=now())p.rdn={};
    delayUntil(p.rdnExpires);
    expireLeases(p);
    for(auto it=p.pendingPd.begin();it!=p.pendingPd.end();){
        if(it->second.until<=now())it=p.pendingPd.erase(it);else{delayUntil(it->second.until);++it;}
    }
    if(p.link().empty())return;
    if(!hadLink){
        if(p.cfg.advertise)p.raDue=now();
        if(p.cfg.mode==Automatic||p.cfg.mode==Managed)p.rsDue=now();
        if(!p.cfg.pdName.empty())start(i,p.client.pd.live(now())?6:1);
        else if(p.cfg.mode==Managed)start(i,1);
    }
    bool ready=p.owns(p.cfg.ip)||(!p.cfg.pdFrom.empty()&&(activeLan(p,now())||!p.withdrawn.empty()));
    if(p.cfg.advertise&&forwarding&&ready&&(!p.announcements||p.raDue<=now()))routerAdvertisement(i);
    else if(!p.announcements||!ready)p.raDue=0;
    if(p.rsDue&&p.rsDue<=now()){
        Bytes b{133,0,0,0,0,0,0,0};
        if(!tunnel(i)){
            b.insert(b.end(),{1,1});auto& mac=node.ports[i]->mac.b;b.insert(b.end(),mac.begin(),mac.end());
        }
        send(i,routers.groupMac(),Header{p.link(),routers,ICMP,255}.packet(b));
        ++p.solicitations;p.rsDue=p.solicitations>=3?0:now()+4*SEC;
    }
    delayUntil(p.raDue);delayUntil(p.rsDue);
    clientTick(i);
    for(auto it=p.cache.begin();it!=p.cache.end();){
        auto& c=it->second;
        if(c.deadline&&c.deadline<=now()){
            if(c.state==Reachable){c.state=Stale;c.deadline=now()+1200*SEC;}
            else if(c.state==Stale||c.tries>=3){
                if(c.state!=Stale){
                    discards+=c.held.size();
                    if(log)log("NDP · "+it->first.str()+" не отвечает.");
                    if(c.router){p.routers.erase(it->first);p.preferences.erase(it->first);}
                    // A router that cannot resolve a next hop reports the
                    // address failure to the original source.
                    auto waiting=std::move(c.held);
                    it=p.cache.erase(it);
                    for(auto& deferred:waiting){
                        const auto& packet=deferred.packet;
                        auto h=Header::parse(packet.data(),packet.size());
                        if(h&&forwarding&&!owns(h->src))error(i,*h,packet.data(),1,3);
                    }
                    continue;
                }
                it=p.cache.erase(it);continue;
            }else{
                if(c.state==Delay)c.state=Probe;
                resolve(i,it->first,c);
            }
        }
        delayUntil(c.deadline);++it;
    }
}
template<class Visit>
void Stack::eachRoute(Visit visit,bool includeBgp)const{
    for(auto& [i,p]:ports)if(p.online){
        for(auto& a:p.addresses)if(a.ready()){
            if(a.origin==Static||a.origin==Link||a.origin==Delegated)visit({a.ip.network(a.bits),{},a.bits,i,0,'C'});
            visit({a.ip,{},128,i,0,'L'});
        }
        if(forwarding)for(auto& [key,lease]:p.prefixes)
            if(!lease.offered&&lease.via.local()&&(!lease.expires||lease.expires>now()))
                visit({key.first,lease.via,key.second,i,1,'P'});
        for(auto& [net,end]:p.onlink)if(!end||end>now())visit({net.first,{},net.second,i,0,'A'});
        if(!p.cfg.gateway.empty())visit({{},p.cfg.gateway,0,i,1,'S'});
        else for(auto& [router,end]:p.routers)if(!end||end>now()){
            auto known=p.cache.find(router);
            auto pref=p.preferences.find(router);
            // RFC 4191. Prefer a reachable or probably reachable router
            // over an unresolved one, then compare the advertised preference.
            int distance=(known==p.cache.end()||known->second.state==Incomplete)?8:5;
            if(pref!=p.preferences.end())distance-=pref->second;
            visit({{},router,0,i,distance,'A'});
        }
    }
    for(auto& s:statics)if(enabled(s.port)&&ports.at(s.port).online)visit(s);
    if(includeBgp&&forwarding)if(auto router=dynamic_cast<const Router*>(&node))
        for(const auto& route:router->bgp6Installed)
            if(enabled(route.port)&&ports.at(route.port).online)visit(route);
    if(ospf&&forwarding)for(auto& r:ospf->routes)
        if(enabled(r.port)&&ports.at(r.port).online)visit(r);
}
std::vector<Route> Stack::routes()const{
    std::vector<Route> routes;
    eachRoute([&](const Route& r){routes.push_back(r);});
    return routes;
}
std::optional<Route> Stack::lookup(Address dst,int i,bool includeBgp)const{
    std::optional<Route> best;
    if(dst.local()&&i<0){
        int count=0;
        for(auto& [_,p]:ports)if(p.online&&!p.link().empty())++count;
        if(count>1)return {};
    }
    // Stable per-destination ECMP. Removing one next hop only changes
    // destinations that used that path, without reordering a TCP flow.
    auto score=[&](const Route& path){
        uint32_t value=2166136261u;
        for(auto byte:dst.b)value=(value^byte)*16777619u;
        for(auto byte:path.gateway.b)value=(value^byte)*16777619u;
        value=(value^uint32_t(path.port))*0x9e3779b1u;
        value^=value>>16;value*=0x85ebca6bu;
        return value^(value>>13);
    };
    eachRoute([&](const Route& r){
        if((i>=0&&r.port!=i)||(best&&r.bits<best->bits)||!r.network.contains(dst,r.bits))return;
        if(!best||r.bits>best->bits||std::tie(r.distance,r.metric)<std::tie(best->distance,best->metric)||
           (r.distance==best->distance&&r.metric==best->metric&&r.origin==best->origin&&
            (r.origin=='B'||(r.distance==110&&(r.origin=='O'||r.origin=='I'||r.origin=='1'||r.origin=='2')))&&
            score(r)>score(*best)))best=r;
    },includeBgp);
    // RFC 7084 WPD-5. Do not bounce an unassigned part of an
    // aggregate back up the default route, even while a LAN is down.
    if(best&&forwarding&&!dst.local())for(auto& [port,p]:ports){
        auto& block=p.client.pd;
        if(!block.live(now())||!block.network.contains(dst,block.bits))continue;
        if(best->port==port||best->bits<64)return {};
        bool allocated=false;
        for(auto& [_,q]:ports)if(q.online&&q.cfg.pdFrom==p.cfg.pdName&&q.lan.live(now())&&
            q.lan.network.contains(dst,64)){allocated=true;break;}
        if(!allocated)return {};
    }
    return best;
}
void Stack::send(int i,Mac mac,const Bytes& wire){
    if(!online(i)||loopback(i)||wire.size()>1500||wire.size()<40)return;
    if(auto r=dynamic_cast<Router*>(&node))r->ethSend(i,mac,ETH_IPV6,wire.data(),wire.size());
    else node.sendFrame(engine,*node.ports[i],makeFrame(mac,node.ports[i]->mac,ETH_IPV6,wire));
}
bool Stack::output(int i,Address next,const Bytes& wire){
    if(!enabled(i)||!online(i)||loopback(i)||wire.size()>ports.at(i).mtu)return false;
    if(next.multicast()){send(i,next.groupMac(),wire);return true;}
    auto& p=ports.at(i);
    if(p.link().empty()||next.empty())return false;
    if(tunnel(i)){send(i,{},wire);return true;}
    if(p.cache.size()>=1024&&!p.cache.count(next))return false;
    auto& c=p.cache[next];
    if(c.state==Incomplete){
        if(c.held.size()>=128){c.held.pop_front();++discards;}
        c.held.push_back({wire,node.receiving,now()});
        if(!c.tries)resolve(i,next,c);
    }else{
        if(c.state==Stale){c.state=Delay;c.deadline=now()+5*SEC;c.tries=0;arm(5*SEC);}
        send(i,c.mac,wire);
    }
    return true;
}
#include "Fragments6.inc"
#include "Discovery6.inc"
#include "Dhcp6.inc"
#include "Relay6.inc"
#include "Delivery6.inc"
}
