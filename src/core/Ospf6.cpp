// OSPFv3 (RFC 5340) on the same IPv6 stack and event clock as user traffic.
#include "Ospf6.h"
#include <queue>
#include <limits>

namespace net::v6 {
using namespace o6;
using ospf_wire::compare;
using ospf_wire::maxAge;
using ospf_wire::refreshAt;
namespace {
Bytes oneUpdate(const Bytes& b){
    Bytes body{0,0,0,1};body.insert(body.end(),b.begin(),b.end());return body;
}
uint32_t interfaceId(int i){return static_cast<uint32_t>(i)+1;}
}

Ospf6::~Ospf6(){ip.engine.cancel(this);}
const char* Ospf6::phase(Phase s){
    constexpr const char* phases[]={"Down","Init","2-Way","ExStart","Exchange","Loading","Full"};
    return phases[int(s)];
}
std::string Ospf6::role(int i)const{
    auto it=lines.find(i);if(it==lines.end()||!it->second.active)return "Down";
    auto& l=it->second;
    if(ip.loopback(i))return "Loopback";
    if(l.cfg.passive)return "Passive";
    if(l.cfg.point)return "P2P";
    if(l.wait)return "Waiting";
    return rid==l.dr?"DR":rid==l.bdr?"BDR":"DROTHER";
}
size_t Ospf6::full()const{
    return std::count_if(neighbors.begin(),neighbors.end(),[](auto& pair){return pair.second.state==Full;});
}
void Ospf6::note(int i,const std::string& msg){
    lines.at(i).note=msg;
    ip.node.decision="OSPFv3 · "+msg;
}
void Ospf6::reset(){
    ++generation;ip.engine.cancel(this);
    due=calculate=0;
    for(auto& [i,l]:lines){auto cfg=l.cfg;l=Circuit{};l.cfg=cfg;}
    neighbors.clear();database.clear();owned.clear();routes.clear();areas.clear();localExternals.clear();border=false;
}
bool Ospf6::start(int number,uint32_t routerId){
    if(ip.node.kind!=Node::Kind::Router||number<1||number>65535||!routerId)return false;
    if(number==process&&routerId==rid)return true;
    if(process){
        for(auto& key:owned)flush(key);
        reset();
    }
    process=number;rid=routerId;changed();return true;
}
void Ospf6::stop(){
    for(auto& key:owned)flush(key);
    reset();process=0;rid=0;lines.clear();policy.clear();stubAreas.clear();
}
bool Ospf6::setStubs(StubAreas settings){
    return setAreaPolicy(std::move(settings),policy);
}
bool Ospf6::allowsRedistribution(const StubAreas& zones,int replace,const Config* replacement)const{
    // RFC 2328 §3.6. An ABR may still redistribute into normal areas.
    // It is also valid to configure a process before adding its first port.
    if(replacement&&!zones.count(replacement->area))return true;
    bool any=replacement!=nullptr;
    for(const auto& [i,l]:lines)if(i!=replace){
        if(!zones.count(l.cfg.area))return true;
        any=true;
    }
    return !any;
}
bool Ospf6::setAreaPolicy(StubAreas settings,Policies sources){
    if(!process||settings.size()>limit)return false;
    for(auto [area,cost]:settings)if(!area||!cost||cost>=infinity)return false;
    for(const auto& [key,entry]:sources)if(!entry.valid(key))return false;
    if(!sources.empty()&&!allowsRedistribution(settings))return false;
    if(settings==stubAreas){policy=std::move(sources);ribChanged();return true;}
    // A type change invalidates DD, retransmission and area-local LSDB
    // state, but must not flap unrelated areas or cost-only edits.
    std::set<uint32_t> restart;
    for(auto [a,c]:settings)if(!isStub(a))restart.insert(a);
    for(auto [a,c]:stubAreas)if(!settings.count(a))restart.insert(a);
    for(auto& [i,line]:lines)if(restart.count(line.cfg.area))down(i);
    if(!restart.empty())for(auto it=database.begin();it!=database.end();){
        if(restart.count(it->first.area))it=database.erase(it);
        else ++it;
    }
    stubAreas=std::move(settings);policy=std::move(sources);
    changed();schedule();return true;
}
bool Ospf6::configure(int i,Config cfg){
    if(!process||!cfg.valid()||!ip.enabled(i))return false;
    if(!policy.empty()&&!allowsRedistribution(stubAreas,i,&cfg))return false;
    if(ip.loopback(i)){cfg.passive=true;cfg.point=false;}
    if(ip.tunnel(i))cfg.point=!cfg.passive;
    auto& line=lines[i];auto& old=line.cfg;
    if(line.active&&(old.area!=cfg.area||old.instance!=cfg.instance||old.passive!=cfg.passive||
       old.hello!=cfg.hello||old.dead!=cfg.dead||old.point!=cfg.point))down(i);
    bool vote=old.priority!=cfg.priority;
    line.cfg=cfg;
    if(line.active&&vote&&!cfg.point&&!cfg.passive){
        if(!cfg.priority)line.wait=0;
        election(i);hello(i);
    }
    changed();schedule();return true;
}
void Ospf6::down(int i){
    auto& line=lines.at(i);
    auto cfg=line.cfg;
    line=Circuit{};line.cfg=cfg;
    for(auto it=neighbors.begin();it!=neighbors.end();)
        if(it->first.first==i)it=neighbors.erase(it);else ++it;
    for(auto it=database.begin();it!=database.end();)
        if(it->first.port==i)it=database.erase(it);else ++it;
    routes.erase(std::remove_if(routes.begin(),routes.end(),[i](auto& r){return r.port==i;}),routes.end());
    schedule();
}
bool Ospf6::disable(int i){
    if(!lines.count(i))return true;
    // Validate before removing an explicit OSPF or IPv6 configuration.
    // A vanished interface must still release its state. A lost carrier
    // only calls down() and leaves the configured role intact.
    const bool present=i>=0&&i<int(ip.node.ports.size())&&ip.node.ports[i]&&ip.enabled(i);
    if(present&&!policy.empty()&&!allowsRedistribution(stubAreas,i))return false;
    down(i);lines.erase(i);return true;
}
void Ospf6::changed(){
    if(!process)return;
    if(!ip.forwarding||!ip.node.powered){
        if(!database.empty()||due||!neighbors.empty())reset();
        return;
    }
    for(auto& [i,line]:lines){
        auto& cfg=line.cfg;
        bool up=ip.enabled(i)&&ip.online(i)&&ip.ports.at(i).online;
        auto link=up?ip.ports.at(i).link():Address{};
        if(!ip.loopback(i)&&link.empty())up=false;
        if(line.active&&(!up||line.address!=link||line.mtu!=ip.ports.at(i).mtu))down(i);
        if(!up)continue;
        auto& f=ip.ports.at(i);
        if(!line.active){
            line.address=link;line.mtu=f.mtu;line.active=true;
            if(!cfg.passive){
                if(!cfg.point&&cfg.priority)line.wait=ip.now()+cfg.dead*SEC;
                line.hello=ip.now()+MS;wake(line.hello);
            }
            schedule();
        }
        // 100 Mbit/s reference bandwidth. Explicit cost overrides it.
        auto rate=std::max<uint64_t>(1,ip.node.ports[i]->negotiated());
        unsigned cost=cfg.cost?unsigned(cfg.cost):unsigned(std::clamp<uint64_t>(100000000/rate,1,65535));
        std::set<Destination> local;
        for(auto& a:f.addresses)if(a.ready()&&a.ip.usable()&&!a.ip.local())
            local.emplace(a.ip.network(a.bits),a.bits);
        if(line.cost!=cost||line.local!=local){
            line.cost=cost;line.local=std::move(local);schedule();
        }
    }
    ribChanged();
}
#include "Ospf6Origin.inc"
void Ospf6::wake(Ns when){
    if(!when||!process||(due&&due<=when))return;
    due=std::max(ip.now()+1,when);
    ++generation;
    ip.engine.scheduleEpochFor(this,due-ip.now(),&generation,generation,[this]{due=0;tick();});
}
void Ospf6::schedule(){
    // An ordinary SPF request can preempt an LSA pacing deadline.
    if(!calculate||calculate>ip.now()+5*MS)calculate=ip.now()+5*MS;
    wake(calculate);
}
void Ospf6::tick(){
    changed();
    if(!ip.node.powered||!ip.forwarding||!process)return;
    const auto now=ip.now();
    std::set<int> vote;
    for(auto it=neighbors.begin();it!=neighbors.end();){
        auto key=it->first;auto& peer=it->second;
        auto i=key.first;
        if(peer.expiry<=now){
            note(i,"Истёк интервал Dead для "+Ipv4(key.second).str()+". Проверьте Hello и линию.");
            it=neighbors.erase(it);++stats.expired;vote.insert(i);schedule();continue;
        }
        ++it;wake(peer.expiry);
        auto retry=lines.at(i).cfg.retry*SEC;
        if(peer.dd&&peer.dd<=now){
            ++stats.retries;send(i,2,peer.lastOut,peer.source);peer.dd=now+retry;
        }
        if(peer.req&&peer.req<=now){++stats.retries;requests(key);}
        wake(peer.dd);wake(peer.req);
        for(auto& [k,r]:peer.pending){
            if(r.due<=now){
                auto newer=database.find(k);
                if(newer!=database.end()&&compare(newer->second.wire.data(),r.wire.data())>=0)
                    r.wire=instance(newer->second);
                ++stats.retries;send(i,4,oneUpdate(r.wire),peer.source);r.due=now+retry;
            }
            wake(r.due);
        }
    }
    for(auto& [i,l]:lines)if(l.active&&!l.cfg.passive){
        if(l.wait&&l.wait<=now){l.wait=0;vote.insert(i);}
        if(vote.count(i))election(i);
        if(l.hello<=now)hello(i);
        wake(l.hello);wake(l.wait);
    }
    bool rebuild=calculate&&calculate<=now;
    std::vector<Key> expired;
    for(auto& [k,l]:database){
        const auto limitAge=k.adv==rid?refreshAt:maxAge;
        auto ageNow=age(l);
        if(ageNow>=limitAge){
            if(k.adv!=rid)expired.push_back(k);
            rebuild=true;
        }else wake(l.install+Ns(limitAge-rd16(l.wire.data()))*SEC);
    }
    for(auto& k:expired)flush(k);
    if(rebuild){calculate=0;refresh();}
    wake(calculate);
}
#include "Ospf6Neighbors.inc"
#include "Ospf6Exchange.inc"
#include "Ospf6Flood.inc"
#include "Ospf6Routes.inc"
} // namespace net::v6
