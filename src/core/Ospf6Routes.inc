// The link-state graph contains routers and transit networks only. Prefix
// LSAs attach IPv6 networks to vertices after the shortest paths are known.
void Ospf6::intra(uint32_t area,uint32_t network,const std::map<Destination,o6::Prefix>& prefixes){
    size_t index=0;
    for(auto it=prefixes.begin();it!=prefixes.end();){
        Bytes body;add16(body,0);add16(body,network?networkType:routerType);
        add32(body,network);add32(body,rid);
        uint16_t count=0;
        while(it!=prefixes.end()&&body.size()+20<=1160){
            o6::append(body,it->second);++it;++count;
        }
        wr16(body.data(),count);
        // Keep the Link State IDs for different referenced LSAs disjoint.
        originate({area,-1,intraType,uint32_t(network+(index++<<16)),rid},body);
    }
}
void Ospf6::refresh(){
    owned.clear();areas.clear();
    for(auto& [i,l]:lines)if(l.active)areas.insert(l.cfg.area);
    border=areas.size()>1&&areas.count(0);
    const bool normal=std::any_of(areas.begin(),areas.end(),[&](uint32_t a){return !isStub(a);});
    for(auto area:areas){
        const auto opts=areaOptions(area);
        uint32_t routerOptions=opts|(border?0x01000000u:0)|(isStub(area)||localExternals.empty()?0:0x02000000u);
        Bytes links;add32(links,routerOptions);
        uint32_t part=0;
        auto edge=[&](uint8_t type,unsigned metric,uint32_t local,uint32_t other,uint32_t owner){
            if(links.size()+16>1160){
                originate({area,-1,routerType,part++,rid},links);
                links.clear();add32(links,routerOptions);
            }
            links.push_back(type);links.push_back(0);add16(links,uint16_t(metric));
            add32(links,local);add32(links,other);add32(links,owner);
        };
        std::map<Destination,o6::Prefix> stubs;
        for(auto& [i,line]:lines)if(line.active&&line.cfg.area==area){
            auto& cfg=line.cfg;
            auto id=interfaceId(i);bool transit=false;
            if(!cfg.passive){
                Bytes link;add32(link,(uint32_t(cfg.priority)<<24)|opts);
                link.insert(link.end(),line.address.b.begin(),line.address.b.end());
                add32(link,uint32_t(line.local.size()));
                for(auto& d:line.local)o6::append(link,{d.first,uint8_t(d.second)});
                originate({area,i,linkType,id,rid},link);
                if(cfg.point){
                    for(auto& [k,r]:neighbors)if(k.first==i&&r.state==Full)
                        edge(1,line.cost,id,r.interfaceId,k.second);
                }else if(line.dr==rid){
                    Bytes net;add32(net,opts);add32(net,rid);
                    std::map<Destination,o6::Prefix> common;
                    for(auto& d:line.local)common[d]={d.first,uint8_t(d.second)};
                    for(auto& [k,r]:neighbors)if(k.first==i&&r.state==Full){
                        add32(net,k.second);
                        auto it=database.find({area,i,linkType,r.interfaceId,k.second});
                        if(it==database.end())continue;
                        auto& b=it->second.wire;
                        prefixes(b.data()+44,b.size()-44,rd32(b.data()+40),[&](o6::Prefix p){
                            if((p.flags&3)||p.net.local()||p.net.multicast())return;
                            Destination key{p.net,p.bits};
                            p.metric=0;p.flags|=common[key].flags;common[key]=p;
                        });
                    }
                    if(net.size()>8){
                        transit=true;edge(2,line.cost,id,id,rid);
                        originate({area,-1,networkType,id,rid},net);
                        intra(area,id,common);
                    }
                }else if(line.dr){
                    auto it=neighbors.find({i,line.dr});
                    if(it!=neighbors.end()&&it->second.state==Full){
                        transit=true;edge(2,line.cost,id,it->second.interfaceId,line.dr);
                    }
                }
            }
            if(!transit)for(auto& d:line.local){
                bool lo=ip.loopback(i);
                o6::Prefix p{d.first,uint8_t(d.second),uint8_t(lo?2:0),uint16_t(lo?0:line.cost)};
                auto it=stubs.find(d);
                if(it==stubs.end()||p.metric<it->second.metric)stubs[d]=p;
            }
        }
        originate({area,-1,routerType,part,rid},links);
        intra(area,0,stubs);
    }
    if(normal)for(auto& [d,body]:localExternals){
        auto [it,created]=ids.try_emplace(d,0);
        if(created)it->second=++summaryId;
        originate({0,-1,externalType,it->second,rid},body);
    }
    auto summary=[](uint16_t t){return t==interType||t==asbrType;};
    std::vector<Key> expired;
    for(auto& [key,entry]:database){
        bool removed=key.type==externalType?!normal:!areas.count(key.area)||!allows(key.area,key.type);
        // Never prematurely age another router's advertisements when
        // leaving an area. Other areas can still have a live copy.
        if(removed||(key.adv==rid&&!summary(key.type)&&!owned.count(key)))expired.push_back(key);
    }
    for(auto k:expired){
        if(k.adv==rid)flush(k);else database.erase(k);
    }
    spf();ribChanged();
    expired.clear();
    for(auto& [key,entry]:database)if(key.adv==rid&&summary(key.type)&&!owned.count(key))expired.push_back(key);
    for(auto k:expired)flush(k);
}
void Ospf6::spf(){
    ++stats.spf;routes.clear();
    using Vertex=std::pair<uint32_t,uint32_t>; // RID, 0 (router) or DR interface ID
    using Hop=std::pair<int,Address>;
    using Hops=std::set<Hop>;
    struct Path {unsigned cost=infinity;Hops via;};
    struct Choice {bool inter=false;uint32_t area=0;Path path;uint32_t asbrOptions=0;};
    struct Edge {Vertex next;unsigned cost;uint32_t local,remote;};
    struct Description {uint8_t kind;unsigned cost;uint32_t local,remote,peer;};
    const Vertex root{rid,0};
    std::map<Destination,Choice> best;
    std::map<uint32_t,Choice> exits;
    auto merge=[](Hops& a,const Hops& b){
        for(auto& h:b)if(a.size()<8)a.insert(h);
    };
    for(auto area:areas){
        std::map<uint32_t,std::vector<Description>> routers;
        std::map<uint32_t,uint32_t> capabilities;
        std::map<Vertex,std::set<uint32_t>> networks;
        std::set<uint32_t> abr,asbr;
        for(auto& [key,lsa]:database)if(key.area==area){
            auto& w=lsa.wire;
            if(key.type==routerType){
                // RFC 5340 §4.8.1. Keys visit Router-LSAs in ascending
                // Link State ID. Only the first fragment supplies flags
                // and options. All fragments contribute their links.
                const auto [cap,first]=capabilities.try_emplace(key.adv,rd32(w.data()+20));
                if((cap->second&0x11)!=0x11)continue;
                if(first&&(w[20]&1))abr.insert(key.adv);
                if(first&&!isStub(area)&&(w[20]&2))asbr.insert(key.adv);
                auto& edges=routers[key.adv];
                for(size_t offset=24;offset<w.size();offset+=16){
                    auto p=w.data()+offset;
                    edges.push_back({p[0],rd16(p+2),rd32(p+4),rd32(p+8),rd32(p+12)});
                }
            }else if(key.type==networkType&&key.id){
                auto& members=networks[{key.adv,key.id}];
                for(size_t k=24;k<w.size();k+=4)members.insert(rd32(w.data()+k));
            }
        }
        // Only reciprocal links can carry SPF traffic. Check both interface
        // IDs so two parallel links to the same neighbor remain distinct.
        std::map<Vertex,std::vector<Edge>> graph;
        for(auto& [owner,links]:routers)for(auto& x:links){
            Vertex here{owner,0};
            if(x.kind==1){
                auto other=routers.find(x.peer);if(other==routers.end())continue;
                for(auto& y:other->second)if(y.kind==1&&y.peer==owner&&x.remote==y.local&&y.remote==x.local){
                    graph[here].push_back({{x.peer,0},x.cost,x.local,x.remote});break;
                }
            }else if(x.kind==2){
                Vertex net{x.peer,x.remote};
                auto remote=networks.find(net);
                if(remote==networks.end()||!remote->second.count(owner))continue;
                graph[here].push_back({net,x.cost,x.local,x.remote});
                graph[net].push_back({here,0,x.remote,x.local});
            }
        }
        auto nextHop=[&](int i,uint32_t neighbor,uint32_t id)->Address{
            auto it=database.find({area,i,linkType,id,neighbor});
            if(it!=database.end())return Address::read(it->second.wire.data()+24);
            auto nb=neighbors.find({i,neighbor});
            if(nb!=neighbors.end()&&nb->second.state>=TwoWay&&nb->second.interfaceId==id)return nb->second.source;
            return {};
        };
        std::map<Vertex,Path> dist;
        using Item=std::pair<unsigned,Vertex>;
        std::priority_queue<Item,std::vector<Item>,std::greater<Item>> queue;
        dist[root].cost=0;queue.emplace(0,root);
        while(!queue.empty()){
            auto [metric,v]=queue.top();queue.pop();
            auto& prev=dist[v];if(metric!=prev.cost)continue;
            for(auto& e:graph[v]){
                if(e.next==root)continue;
                unsigned cost=metric+e.cost;
                auto& path=dist[e.next];
                if(cost>path.cost||cost>=infinity)continue;
                Hops hops;
                if(v==root){
                    if(!e.local||e.local>ip.node.ports.size())continue;
                    int i=int(e.local)-1;
                    if(!lines.count(i)||!lines.at(i).active||lines.at(i).cfg.area!=area)continue;
                    if(e.next.second)hops.emplace(i,Address{});
                    else{
                        auto gw=nextHop(i,e.next.first,e.remote);
                        if(!gw.empty())hops.emplace(i,gw);
                    }
                }else for(auto& [port,gw]:prev.via){
                    if(gw.empty()&&v.second){
                        auto next=nextHop(port,e.next.first,e.remote);
                        if(!next.empty())hops.emplace(port,next);
                    }else hops.emplace(port,gw);
                }
                if(hops.empty())continue;
                bool shorter=cost<path.cost;
                if(shorter){path.cost=cost;path.via.clear();}
                auto size=path.via.size();merge(path.via,hops);
                if(shorter||size!=path.via.size())queue.emplace(cost,e.next);
            }
        }
        auto learnExit=[&](uint32_t id,uint32_t source,unsigned metric,bool inter,uint32_t flags){
            // RFC 2328 §16.2 (5-7) applies before selecting among areas
            // in §16.4. A cheaper Type 4 cannot replace a reachable
            // intra-area ASBR in this same area.
            if(inter){
                if(id==source)return; // A summary cannot point back to its own ABR.
                auto direct=dist.find({id,0});
                if(asbr.count(id)&&direct!=dist.end()&&direct->second.cost<infinity)return;
            }
            auto route=dist.find({source,0});
            if(id==rid||route==dist.end()||route->second.via.empty()||route->second.cost>=infinity)return;
            unsigned cost=route->second.cost+metric;
            if(cost>=infinity)return;
            auto& current=exits[id];
            auto rank=std::tuple{inter||!area,cost,~area};
            auto previous=std::tuple{current.inter||!current.area,current.path.cost,~current.area};
            if(rank<previous)current={inter,area,{cost,route->second.via},flags&0x00ffffffu};
            else if(rank==previous)merge(current.path.via,route->second.via);
        };
        for(auto id:asbr)learnExit(id,id,0,false,capabilities.at(id));
        if(!isStub(area)&&(!border||!area))for(auto& [k,l]:database)if(k.area==area&&k.type==asbrType&&k.adv!=rid&&abr.count(k.adv)){
            auto b=l.wire.data();
            if((b[23]&0x11)==0x11)learnExit(rd32(b+28),k.adv,rd32(b+24)&infinity,true,rd32(b+20));
        }
        for(auto& [k,l]:database)if(k.area==area&&(k.type==intraType||k.type==interType)){
            auto& w=l.wire;auto b=w.data();
            bool inter=k.type==interType;
            if(inter&&(k.adv==rid||(border&&area!=0)||!abr.count(k.adv)))continue;
            Vertex origin{k.adv,(!inter&&rd16(b+22)==networkType)?rd32(b+24):0};
            auto at=dist.find(origin);
            if(at==dist.end()||at->second.cost>=infinity)continue;
            size_t base=inter?24:32;
            prefixes(b+base,w.size()-base,inter?1:rd16(b+20),[&](o6::Prefix p){
                if((p.flags&1)||p.net.local()||p.net.multicast()||p.net.loop())return;
                unsigned metric=at->second.cost+(inter?(rd32(b+20)&infinity):p.metric);
                if(metric>=infinity)return;
                auto& choice=best[{p.net,p.bits}];
                if(choice.path.cost==infinity||std::tie(inter,metric)<std::tie(choice.inter,choice.path.cost)){
                    choice={inter,area,{metric,at->second.via}};
                }else if(inter==choice.inter&&metric==choice.path.cost){
                    merge(choice.path.via,at->second.via);
                }
            });
        }
    }
    // RFC 2328 §12.4.3.1, RFC 5340 §4.4.3.4. A per-area Type 3 default
    // replaces Type 5 in a stub. Regular summaries still cross the ABR.
    // LSID 0 is reserved here; other summary IDs start at 1.
    if(border)for(auto [area,cost]:stubAreas)if(areas.count(area)){
        Bytes body;add32(body,cost);o6::append(body,{});
        originate({area,-1,interType,0,rid},body);
    }
    for(auto& [dest,choice]:best){
        auto& [network,bits]=dest;
        bool direct=false;
        for(auto& [i,l]:lines)if(l.active&&l.local.count(dest)){direct=true;break;}
        if(!direct)for(auto& [i,via]:choice.path.via)
            routes.push_back({network,via,bits,i,110,choice.inter?'I':'O',choice.path.cost});
        if(!border)continue;
        // An ABR consumes summaries only from the backbone. A summary is
        // never sent into its source area or returned to the backbone.
        for(auto target:areas){
            if(target==choice.area||(!target&&choice.inter)||(!bits&&isStub(target)))continue;
            auto [it,created]=ids.try_emplace(dest,0);if(created)it->second=++summaryId;
            Bytes body;add32(body,choice.path.cost);
            o6::append(body,{network,uint8_t(bits)});
            originate({target,-1,interType,it->second,rid},body);
        }
    }
#include "Ospf6Externals.inc"
}
