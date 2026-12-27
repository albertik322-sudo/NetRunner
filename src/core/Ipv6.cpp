#include "Ipv6.h"
#include "Router.h"
#include <limits>
#include <sstream>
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
    if(ip==all||(router&&ip==v6::routers)||(cfg.advertise>=Stateful&&ip==servers))return true;
    for(auto& a:addresses)if(a.state!=Duplicate&&a.ip.solicited()==ip)return true;
    return false;
}
Address PortState::source(Address dst)const{
    Address best;
    int score=-1;
    for(auto& a:addresses)if(a.ready()&&a.ip.local()==(dst.local()||dst.multicast())){
        int rank=common(a.ip,dst)+(a.state==Preferred?256:0)+(a.origin==Static?1:0);
        if(rank>score){best=a.ip;score=rank;}
    }
    return best;
}
Stack::Stack(Node& n,Engine& e):node(n),engine(e){
    forwarding=n.kind==Node::Kind::Router;
    node.receive6=[this](int i,const uint8_t* p,size_t size,Mac src){receive(i,p,size,src);};
}
Stack::~Stack(){engine.cancel(this);node.receive6={};}
int Stack::index(const std::string& name)const{
    for(int i=0;i<int(node.ports.size());++i)if(node.ports[i]->name==name)return i;
    return -1;
}
bool Stack::enabled(int i)const{return ports.count(i)&&ports.at(i).cfg.mode!=Off;}
bool Stack::online(int i)const{
    if(i<0||i>=int(node.ports.size()))return false;
    auto r=dynamic_cast<const Router*>(&node);
    return node.powered&&(r?r->online(i):node.carrier(*node.ports[i]));
}
bool Stack::owns(Address ip)const{
    for(auto& [i,f]:ports)if(f.online&&f.owns(ip))return true;
    return false;
}
void Stack::configure(int i,Config cfg){
    if(i<0||i>=int(node.ports.size()))return;
    if(cfg.mode==Off){ports.erase(i);return;}
    ports[i].cfg=cfg;restart(i);arm(MS);
}
void Stack::add(int i,Address a,int prefix,int origin,Ns pref,Ns valid){
    auto& p=ports.at(i);
    if(auto old=p.find(a)){
        if(old->origin==origin){
            old->preferred=pref;old->valid=valid;
            if(old->state==Deprecated&&(!pref||pref>now()))old->state=Preferred;
        }
        return;
    }
    if(p.addresses.size()>=16)return;
    auto m=node.ports[i]->mac;
    Ns delay=(1+(rd32(m.b.data()+2)*37u+uint32_t(origin)*23u)%301)*MS;
    p.addresses.push_back({a,prefix,origin,Tentative,now()+delay,pref,valid});
    arm(delay);
}
void Stack::restart(int i){
    auto& p=ports.at(i);auto cfg=p.cfg;
    auto pool=std::move(p.pool);
    p=PortState{};p.cfg=cfg;p.online=online(i);
    if(node.powered)for(auto& [id,lease]:pool)
        if(lease.expires>now()&&lease.ip.network(64)==cfg.ip.network(64)&&cfg.advertise==Stateful)p.pool[id]=lease;
    if(!p.online)return;
    add(i,Address::link(node.ports[i]->mac),64,Link);
    if(cfg.mode==Manual&&!cfg.ip.empty())add(i,cfg.ip,cfg.prefix,Static);
}
void Stack::linksChanged(){
    for(auto& [i,p]:ports)if(p.online!=online(i))restart(i);
    if(!ports.empty())arm(MS);
}
void Stack::arm(Ns delay){
    auto time=now()+std::max<Ns>(delay,1);
    if(earliest&&earliest<=time)return;
    if(earliest)engine.cancel(this);
    earliest=time;
    engine.scheduleFor(this,std::max<Ns>(delay,1),[this]{earliest=0;tick();});
}
void Stack::delayUntil(Ns time){if(time>now())arm(time-now());}
void Stack::tick(){
    for(auto& [i,p]:ports){
        if(p.online!=online(i))restart(i);
        if(p.online)update(i);
    }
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
            if(!a.sent){
                solicit(i,a.ip,{},true);a.sent=1;a.check=now()+SEC;
            }else{
                a.state=Preferred;a.check=0;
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
    expire(p.routers);expire(p.onlink);expire(p.declined);
    if(p.rdnExpires&&p.rdnExpires<=now())p.rdn={};
    delayUntil(p.rdnExpires);
    for(auto it=p.pool.begin();it!=p.pool.end();){
        if(it->second.expires<=now())it=p.pool.erase(it);
        else{delayUntil(it->second.expires);++it;}
    }
    if(p.link().empty())return;
    if(!hadLink){
        if(p.cfg.advertise)p.raDue=now();
        if(p.cfg.mode==Automatic||p.cfg.mode==Managed)p.rsDue=now();
        if(p.cfg.mode==Managed)start(i,1);
    }
    if(p.raDue&&p.raDue<=now()&&p.cfg.advertise)routerAdvertisement(i);
    if(p.rsDue&&p.rsDue<=now()){
        Bytes b{133,0,0,0,0,0,0,0,1,1};
        auto& mac=node.ports[i]->mac.b;b.insert(b.end(),mac.begin(),mac.end());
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
                    if(c.router)p.routers.erase(it->first);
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
std::vector<Route> Stack::routes()const{
    std::vector<Route> routes;
    for(auto& [i,p]:ports)if(p.online){
        for(auto& a:p.addresses)if(a.ready()){
            if(a.origin==Static||a.origin==Link)routes.push_back({a.ip.network(a.bits),{},a.bits,i,0,'C'});
            routes.push_back({a.ip,{},128,i,0,'L'});
        }
        for(auto& [net,end]:p.onlink)if(!end||end>now())routes.push_back({net.first,{},net.second,i,0,'A'});
        if(!p.cfg.gateway.empty())routes.push_back({{},p.cfg.gateway,0,i,1,'S'});
        else for(auto& [router,end]:p.routers)if(!end||end>now())routes.push_back({{},router,0,i,5,'A'});
    }
    for(auto& s:statics)if(enabled(s.port)&&ports.at(s.port).online)routes.push_back(s);
    return routes;
}
std::optional<Route> Stack::lookup(Address dst,int i)const{
    std::optional<Route> best;
    if(dst.local()&&i<0){
        int count=0;
        for(auto& [_,p]:ports)if(p.online&&!p.link().empty())++count;
        if(count>1)return {};
    }
    for(auto& r:routes())if((i<0||r.port==i)&&r.network.contains(dst,r.bits)&&
        (!best||r.bits>best->bits||(r.bits==best->bits&&r.distance<best->distance)))best=r;
    return best;
}
void Stack::send(int i,Mac mac,const Bytes& wire){
    if(!online(i)||wire.size()>1500||wire.size()<40)return;
    if(auto r=dynamic_cast<Router*>(&node))r->ethSend(i,mac,ETH_IPV6,wire.data(),wire.size());
    else node.sendFrame(engine,*node.ports[i],makeFrame(mac,node.ports[i]->mac,ETH_IPV6,wire));
}
bool Stack::output(int i,Address next,const Bytes& wire){
    if(!enabled(i)||!online(i)||wire.size()>1500)return false;
    if(next.multicast()){send(i,next.groupMac(),wire);return true;}
    auto& p=ports.at(i);
    if(p.link().empty()||next.empty())return false;
    if(p.cache.size()>=1024&&!p.cache.count(next))return false;
    auto& c=p.cache[next];
    if(c.state==Incomplete){
        if(c.held.size()>=32){c.held.pop_front();++discards;}
        c.held.push_back(wire);
        if(!c.tries)resolve(i,next,c);
    }else{
        if(c.state==Stale){c.state=Delay;c.deadline=now()+5*SEC;c.tries=0;arm(5*SEC);}
        send(i,c.mac,wire);
    }
    return true;
}
#include "Discovery6.inc"
#include "Dhcp6.inc"
#include "Delivery6.inc"
}
