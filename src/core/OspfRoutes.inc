// RFC 2328 Appendix E. A prefix with the same network number as another
// announcement needs its own Link State ID. Keep the network number for
// the shorter prefix and use host bits for the other. Reserve /32s first.
namespace {
struct LinkIds {
    std::set<uint32_t> reserved,used;
    void reserve(Router::Prefix p){if(p.second==0xffffffffu)reserved.insert(p.first);}
    std::optional<uint32_t> take(Router::Prefix p){
        auto free=[&](uint32_t id){return (!reserved.count(id)||p.second==0xffffffffu)&&used.insert(id).second;};
        if(free(p.first))return p.first;
        for(uint32_t id=p.first|~p.second;id>p.first;--id)if(free(id))return id;
        return {};
    }
};
}
std::set<Router::Prefix> Router::ospfExternalRoutes()const{
    std::set<Prefix> external;
    if(ospfConnected)for(int i=0;i<int(ifaces.size());++i){
        auto& f=ifaces[i];
        if(!ospfPorts.count(i)&&online(i)&&f.vrf.empty()&&f.ip.v&&f.mask.v)
            external.insert({f.ip.v&f.mask.v,f.mask.v});
    }
    bool haveDefault=false;
    for(auto& r:staticRoutes)if(direct(r.nextHop)>=0){
        if(!r.mask.v)haveDefault=true;
        else if(ospfStatic)external.insert({r.net.v&r.mask.v,r.mask.v});
    }
    if(ospfDefault==1&&!haveDefault)for(auto& r:learned)
        if(!r.mask.v&&r.origin!='O'&&direct(r.nextHop)>=0)haveDefault=true;
    if(ospfDefault==2||(ospfDefault==1&&haveDefault))external.insert({0,0});
    return external;
}
// Make Router and Network LSAs from Full adjacencies. Stub links remain
// reachable without a neighbour. A broadcast network has one Type 2 LSA.
void Router::ospfRebuild(bool force){
    if(!eng||!ospfId||!powered)return;
    ++ospfStats.spf;ospfStats.lastSpf=eng->now();ospfOwned.clear();
    std::set<uint32_t> areas;
    for(auto& [i,link]:ospfPorts)areas.insert(link.area);
    bool abr=areas.size()>1&&areas.count(0);
    std::optional<uint32_t> transit;
    for(auto area:areas)if(!stubAreas.count(area)){transit=area;break;}
    for(auto it=database.begin();it!=database.end();){
        auto [a,type,adv,id]=it->first;
        if(!areas.count(a)||(type>=4&&stubAreas.count(a)))it=database.erase(it);else ++it;
    }
    // An AS-external LSA is one instance throughout the AS, including
    // newly attached regular areas. Stub areas get a summary default.
    if(abr)for(auto& [key,lsa]:database)
        if(std::get<1>(key)==5&&std::get<2>(key)!=rid())ospfShareExternal(key);
    ospfAdvertised=ospfExternalRoutes();
    if(transit){
        LinkIds ids;
        for(auto prefix:ospfAdvertised)ids.reserve(prefix);
        for(auto prefix:ospfAdvertised){
            auto id=ids.take(prefix);if(!id)continue;
            Bytes e(36);wr32(e.data()+20,prefix.second);
            wr32(e.data()+24,(ospfMetricType==2?0x80000000u:0u)|uint32_t(ospfMetric));
            ospfOriginate(*transit,5,*id,e,force);
            ospfShareExternal({*transit,5,rid(),*id});
        }
    }
    for(auto area:areas){
        Bytes b(24);b[20]=(abr?1:0)|(!ospfAdvertised.empty()&&!stubAreas.count(area)?2:0);
        auto link=[&](uint32_t id,uint32_t data,int type,int cost){
            if(b.size()+12>bodyLimit-4)return;
            auto pos=b.size();b.resize(pos+12);
            auto p=b.data()+pos;wr32(p,id);wr32(p+4,data);p[8]=uint8_t(type);wr16(p+10,uint16_t(cost));
        };
        for(auto& [i,line]:ospfPorts){
            if(line.area!=area)continue;
            auto& in=ifaces[i];bool transit=false;
            std::vector<uint32_t> members;
            for(auto& [key,nb]:neighbors){
                if(key.first!=i||!nb.full())continue;
                if(line.point)link(key.second,in.ip.v,1,in.cost);
                else if(line.dr.v){
                    if(line.dr==in.ip||line.dr==nb.address)transit=true;
                    members.push_back(key.second);
                }
            }
            if(!transit){link(in.ip.v&in.mask.v,in.mask.v,3,in.cost);continue;}
            link(line.dr.v,in.ip.v,2,in.cost);
            if(line.dr==in.ip){
                Bytes net(28);wr32(net.data()+20,in.mask.v);wr32(net.data()+24,rid());
                for(auto id:members)if(net.size()+4<=bodyLimit-4){
                    net.resize(net.size()+4);wr32(net.data()+net.size()-4,id);
                }
                ospfOriginate(area,2,line.dr.v,net,force);
            }
        }
        wr16(b.data()+22,uint16_t((b.size()-24)/12));
        ospfOriginate(area,1,rid(),b,force);
    }
    ospfRoutes(areas,force);ospfWithdraw();
}
void Router::ospfRoutes(const std::set<uint32_t>& areas,bool force){
    // Compare route class before cost. E2 uses the internal distance only
    // to break equal external costs. Retain distinct equal-cost next hops.
    using Hop=std::pair<int,uint32_t>;
    using Rank=std::tuple<int,int,int>;
    struct Winner {Rank rank{};std::set<Hop> hops;};
    std::map<Prefix,Winner> best;
    std::map<uint32_t,std::map<Prefix,int>> summaries;
    std::map<OspfRange,int> aggregates;
    ospfDiscard.clear();
    std::map<uint32_t,std::map<uint32_t,int>> asbrSummary;
    std::set<Prefix> local;
    for(int i=0;i<int(ifaces.size());++i){
        auto& f=ifaces[i];
        if(f.ip.v&&f.vrf.empty()&&online(i))local.emplace(f.ip.v&f.mask.v,f.mask.v);
    }
    auto install=[&](Prefix key,Hop hop,int kind,int metric,int tie=0){
        if(hop.first<0||!hop.second||local.count(key)||metric>=int(infinity))return;
        auto& w=best[key];Rank rank{kind,metric,tie};
        if(w.hops.empty()||rank<w.rank){w.rank=rank;w.hops.clear();}
        if(rank==w.rank&&int(w.hops.size())<ospfPaths)w.hops.insert(hop);
    };
    bool abr=areas.size()>1&&areas.count(0);
    for(auto area:areas){
        std::map<uint32_t,const Bytes*> routers,networks;
        std::multimap<uint32_t,const Bytes*> summary;
        std::vector<const Bytes*> externals;
        for(auto& [k,l]:database){
            auto [a,type,adv,id]=k;
            if(a!=area||ospfAge(l)>=maxAge||(adv==rid()&&!ospfOwned.count(k)))continue;
            if(type==1)routers[adv]=&l.raw;
            if(type==2)networks[id]=&l.raw;
            if(adv==rid())continue;
            if(type==3||type==4)summary.emplace(adv,&l.raw);
            if(type==5&&!stubAreas.count(area))externals.push_back(&l.raw);
        }
        auto putMin=[](auto& table,auto key,int metric){
            if(metric<int(infinity)&&(!table.count(key)||table.at(key)>metric))table[key]=metric;
        };
        auto announce=[&](Prefix key,Hop hop,int total,bool inter){
            install(key,hop,inter?1:0,total);
            if(!abr||(inter&&area!=0)||total>=int(infinity))return;
            if(!inter&&!ospfRanges.empty()){
                const OspfRange* range=nullptr;
                for(auto& [candidate,advertise]:ospfRanges){
                    auto& p=candidate.second;
                    if(candidate.first!=area||p.second>key.second||(key.first&p.second)!=p.first)continue;
                    if(!range||p.second>range->second.second)range=&candidate;
                }
                if(range){
                    // RFC 2328 §12.4.3: the summary covers the most expensive component.
                    auto& metric=aggregates[*range];metric=std::max(metric,total);
                    ospfDiscard.insert(range->second);return;
                }
            }
            for(auto other:areas)if(other!=area)putMin(summaries[other],key,total);
        };
        std::map<uint32_t,Winner> borders;
        auto border=[&](uint32_t id,Hop hop,int total,bool inter){
            if(hop.first<0||id==rid()||total>=int(infinity))return;
            auto& w=borders[id];Rank rank{inter?1:0,total,0};
            if(w.hops.empty()||rank<w.rank){w.rank=rank;w.hops.clear();}
            if(rank==w.rank&&int(w.hops.size())<ospfPaths)w.hops.insert(hop);
            if(abr&&(!inter||area==0))for(auto other:areas)
                if(other!=area&&!stubAreas.count(other))putMin(asbrSummary[other],id,total);
        };
        auto back=[&](uint32_t target,int type,uint32_t id){
            if(!routers.count(target))return false;
            auto& b=*routers.at(target);
            for(size_t j=24;j+12<=b.size();j+=12)
                if(b[j+8]==type&&rd32(b.data()+j)==id)return true;
            return false;
        };
        using Candidate=std::tuple<int,uint32_t,Hop>;
        std::priority_queue<Candidate,std::vector<Candidate>,std::greater<Candidate>> q;
        std::map<uint32_t,int> distance;std::map<uint32_t,std::set<Hop>> seen;
        q.push({0,rid(),Hop{-1,0}});
        while(!q.empty()){
            auto [cost,id,hop]=q.top();q.pop();
            if(!routers.count(id)||cost>=int(infinity)||(distance.count(id)&&cost>distance[id]))continue;
            if(int(seen[id].size())>=ospfPaths||!seen[id].insert(hop).second)continue;
            distance[id]=cost;auto& b=*routers.at(id);
            if(b[20]&2)border(id,hop,cost,false);
            for(size_t k=24;k+12<=b.size();k+=12){
                auto p=b.data()+k;auto dst=rd32(p),data=rd32(p+4);int total=cost+rd16(p+10);
                auto visit=[&](uint32_t target,bool full){
                    if(target==id||target==rid()||(distance.count(target)&&distance[target]<total))return;
                    if(hop.first>=0)q.push({total,target,hop});
                    else for(auto& [key,nb]:neighbors)
                        if(key.second==target&&(full?nb.full():nb.twoWay())&&ifaces[key.first].ip.v==data)
                            q.push({total,target,{key.first,nb.address.v}});
                };
                if(p[8]==3)announce({dst&data,data},hop,total,false);
                if(p[8]==1&&back(dst,1,id))visit(dst,true);
                if(p[8]!=2||!networks.count(dst))continue;
                auto& n=*networks.at(dst);bool member=false;
                for(size_t j=24;j+4<=n.size();j+=4)if(rd32(n.data()+j)==id){member=true;break;}
                if(!member)continue;
                auto mask=rd32(n.data()+20);announce({dst&mask,mask},hop,total,false);
                for(size_t j=24;j+4<=n.size();j+=4){
                    auto target=rd32(n.data()+j);
                    if(back(target,2,dst))visit(target,false);
                }
            }
            if(!(b[20]&1)||hop.first<0||(abr&&area!=0))continue;
            auto list=summary.equal_range(id);
            for(auto it=list.first;it!=list.second;++it){
                auto h=it->second->data();auto metric=rd32(h+24)&infinity;
                if(metric>=infinity)continue;
                auto target=rd32(h+4),mask=rd32(h+20);
                if(h[3]==3)announce({target&mask,mask},hop,cost+int(metric),true);
                else if(!stubAreas.count(area))border(target,hop,cost+int(metric),true);
            }
        }
        if(abr&&stubAreas.count(area))summaries[area][{0,0}]=1;
        for(auto data:externals){
            auto h=data->data();auto adv=rd32(h+8),mask=rd32(h+20),metric=rd32(h+24)&infinity;
            if(metric>=infinity||!borders.count(adv)||rd32(h+28))continue;
            auto& w=borders.at(adv);int internal=std::get<1>(w.rank);
            bool e2=h[24]&128;
            for(auto hop:w.hops)install({rd32(h+4)&mask,mask},hop,e2?3:2,int(metric)+(e2?0:internal),e2?internal:0);
        }
    }
    ospfKinds.clear();
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& rt){return rt.origin=='O';}),learned.end());
    for(auto& [prefix,w]:best){
        ospfKinds[prefix]="IA12"[std::get<0>(w.rank)];
        for(auto [i,via]:w.hops)learned.push_back({Ipv4(prefix.first),Ipv4(prefix.second),Ipv4(via),i,false,110,std::get<1>(w.rank),'O'});
    }
    for(auto& [range,cost]:aggregates)if(ospfRanges.at(range)){
        for(auto area:areas)if(area!=range.first){
            auto& target=summaries[area];auto p=range.second;
            if(!target.count(p)||cost<target[p])target[p]=cost;
        }
    }
    for(auto& [a,routes]:summaries){
        LinkIds ids;
        for(auto& [prefix,cost]:routes)ids.reserve(prefix);
        for(auto& [prefix,cost]:routes){
            auto id=ids.take(prefix);if(!id)continue;
            Bytes b(28);wr32(b.data()+20,prefix.second);wr32(b.data()+24,cost);
            ospfOriginate(a,3,*id,b,force);
        }
    }
    for(auto& [a,nodes]:asbrSummary)for(auto& [id,cost]:nodes){
        Bytes b(28);wr32(b.data()+24,cost);
        ospfOriginate(a,4,id,b,force);
    }
}
