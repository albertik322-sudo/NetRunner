#pragma once
#include "Network.h"

namespace planning {
using End=std::pair<int,int>;     // device, VLAN (switch), -index-1 (router) or 0 (host)
using Prefix=std::pair<uint32_t,int>;
using Ints=std::vector<int>;
using Set=std::set<int>;

inline Prefix network(Ipv4 ip,int bits){return {ip.v&maskBits(bits),bits};}
inline bool belongs(Prefix p,Ipv4 ip){return ip.v&&(ip.v&maskBits(p.second))==p.first;}
inline bool overlaps(Prefix a,Prefix b){
    return ((a.first^b.first)&maskBits(std::min(a.second,b.second)))==0;
}
inline QString label(Prefix p){return ipText(Ipv4(p.first))+"/"+QString::number(p.second);}
inline bool guarded(Router* r){
    return !r->aclBind.empty()||!r->natInside.empty()||!r->natOutside.empty()||
           r->rip||r->ospfId||r->eigrpAs||r->bgpAs||!r->standby.empty()||!r->tunnels.empty()||!r->ipRouting;
}
inline bool freshPort(Router* r,int i){
    auto& port=r->ifaces[i];
    if(port.ip.v||r->wan.count(i)||port.leaseDistance!=254||port.parent>=0||port.helper.v||guarded(r)||!r->pools.empty())return false;
    for(auto& child:r->ifaces)if(child.parent==i)return false;
    return true;
}
struct Segment {
    Ints hosts;
    std::vector<End> extraAdapters;
    std::vector<End> gateways;
    Set switches;
    Set vlans;
    bool touched(const Set& scope)const{
        if(scope.empty())return true;
        for(int s:switches)if(scope.count(s))return true;
        for(int id:hosts)if(scope.count(id))return true;
        for(auto g:gateways)if(scope.count(g.first))return true;
        return false;
    }
};
class Domains {
    std::map<End,End> parent;
    End root(End key){
        auto it=parent.emplace(key,key).first;
        auto r=it->second;
        while(r!=parent.at(r))r=parent.at(r);
        it->second=r;
        return r;
    }
    std::map<int,End> tags(Device& d,Port* p,bool allowMissing){
        std::map<int,End> result;
        if(!d.node->powered)return result;
        if(auto r=d.router()){
            int i=r->ifIndexOf(*p);
            if(!p->up&&!(allowMissing&&freshPort(r,i)))return result;
            if(r->ifaces[i].ip.v||(allowMissing&&freshPort(r,i)))result[0]={d.id,-1-i};
            for(int j=0;j<int(r->ifaces.size());++j){
                auto& in=r->ifaces[j];
                if(in.parent==i&&r->ports[j]->up&&in.vlan&&in.ip.v)result[in.vlan]={d.id,-1-j};
            }
        }else if(!p->up)return result;
        else if(auto sw=d.sw()){
            if(!sw->selected(p))return result;
            auto allowed=[&](uint16_t vlan){
                return !sw->carrier(*p)||sw->portState(sw->logical(p),vlan)==StpPortState::Forwarding;
            };
            auto& cfg=sw->portCfg[p];
            if(cfg.mode==SwitchL2::PortMode::Access){
                if(sw->vlans.count(cfg.accessVlan)&&allowed(cfg.accessVlan))result[0]={d.id,cfg.accessVlan};
            }else{
                for(auto& [vid,_]:sw->vlans){
                    if(!allowed(vid)||(!cfg.trunkAllowed.empty()&&!cfg.trunkAllowed.count(vid)))continue;
                    result[vid==cfg.nativeVlan?0:vid]={d.id,vid};
                }
            }
        }else result[0]={d.id,d.host()->adapterIndex(p->name)*10000};
        return result;
    }
public:
    std::map<End,Segment> segments;
    Domains(Network& net,bool allowMissing){
        for(auto& [_,line]:net.cables){
            if(!line.link->signal||!line.link->reach()||!line.link->authorized)continue;
            auto left=tags(*net.get(line.a),line.link->end[0],allowMissing);
            auto right=tags(*net.get(line.b),line.link->end[1],allowMissing);
            for(auto& [tag,e]:left)if(right.count(tag)){
                auto f=right[tag];auto a=root(e),b=root(f);
                if(a!=b)parent[std::max(a,b)]=std::min(a,b);
            }
        }
        for(auto& [key,_]:parent){
            auto& seg=segments[root(key)];auto [id,index]=key;
            if(!index)seg.hosts.push_back(id);
            else if(index>=10000)seg.extraAdapters.emplace_back(id,index/10000);
            else if(index<0)seg.gateways.emplace_back(id,-1-index);
            else {seg.switches.insert(id);seg.vlans.insert(index);}
        }
    }
};

} // namespace planning
