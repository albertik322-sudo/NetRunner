// IPv4 unicast. The Adj-RIB-In keeps valid paths before local policy so a
// changed prefix-list can be applied without tearing down the TCP session.
#include "Router.h"

namespace net {
namespace {
using Best=Router::BgpBest;
uint32_t neighborAs(const bgp::Path& path){return path.as.empty()?0:path.as.front();}
Ipv4 origin(const Best& b){return b.path.originator.v?b.path.originator:b.router;}

// Use the same comparison for the routing decision and the UI explanation.
struct Choice {bool preferred;const char* reason;};
Choice compare(const Best& a,const Best& b,const Best* selected=nullptr){
    if(!b.from.present()||!a.from.present())return {bool(b.from.present()),"Локальное объявление"};
    if(a.path.localPref!=b.path.localPref)return {a.path.localPref>b.path.localPref,"Выше LOCAL_PREF"};
    if(a.path.as.size()!=b.path.as.size())return {a.path.as.size()<b.path.as.size(),"Короче AS_PATH"};
    if(a.path.origin!=b.path.origin)return {a.path.origin<b.path.origin,"Предпочтительнее ORIGIN"};
    if(neighborAs(a.path)==neighborAs(b.path)&&a.path.med!=b.path.med)
        return {a.path.med<b.path.med,"Меньше MED у той же AS"};
    if(a.internal!=b.internal)return {!a.internal,"Внешний путь eBGP"};
    if(a.cost!=b.cost)return {a.cost<b.cost,"Ближе NEXT_HOP по внутреннему маршруту"};
    // FRR 10.3, bgp_route.c: prefer the installed external path at a tie.
    // The TCP session age is irrelevant: a peer may reannounce one prefix.
    if(selected&&!a.internal&&!selected->internal){
        const bool keepA=a.from==selected->from&&a.router==selected->router;
        const bool keepB=b.from==selected->from&&b.router==selected->router;
        if(keepA!=keepB)return {keepA,"При равных условиях eBGP приоритет остаётся"};
    }
    if(origin(a)!=origin(b))return {origin(a)<origin(b),"Меньше идентификатор источника"};
    if(a.path.clusters.size()!=b.path.clusters.size())return {a.path.clusters.size()<b.path.clusters.size(),"Короче CLUSTER_LIST"};
    return {a.from<b.from,"Меньше адрес соседа"};
}
Best imported(Router& r,const bgp::Peer& peer,bgp::Endpoint address,const bgp::Path& path){
    Best b{path,address,peer.session.remoteId,{},peer.asn==r.bgpAs};
    b.next=r.bgpGateway(path.next,b.internal||peer.routed(),&b.cost);
    if(peer.preference)b.path.localPref=peer.preference;
    if(peer.tag)b.path.communities.insert(*peer.tag);
    return b;
}

// FRR 10.3 bgp_route.c, maximum-path check. ECMP eligibility ends before
// the previous winner, router ID and peer address break ties. No AS-path
// relaxation: iBGP requires the same sequence, eBGP the same remote AS.
bool equalPath(const Router& r,const Best& best,const bgp::Peer& peer,const bgp::Path& raw,int cost){
    const auto& path=best.path;
    if((peer.asn==r.bgpAs)!=best.internal||best.cost!=cost||
       path.localPref!=(peer.preference?peer.preference:raw.localPref)||
       path.as.size()!=raw.as.size()||path.origin!=raw.origin||path.med!=raw.med)return false;
    if(best.internal)return path.as==raw.as;
    auto from=r.bgpPeers.find(best.from);
    return from!=r.bgpPeers.end()&&from->second.asn==peer.asn;
}

// Only retain references to permitted, resolved Adj-RIB-In paths during
// this decision pass. With the default one-path policy nothing is stored.
template<class Key,class Hop>
struct Multipath {
    struct Option {const bgp::Peer* peer;const bgp::Path* raw;int cost;Hop hop;};
    std::map<Key,std::vector<Option>> options;
    void remember(const Router& r,const Key& key,const bgp::Peer& peer,const bgp::Path& path,
                  const Best& candidate,Hop hop){
        if(r.bgpPathLimit(candidate.internal)>1)
            options[key].push_back({&peer,&path,candidate.cost,hop});
    }
    template<class Add>
    void install(const Router& r,const Key& key,const Best& best,Hop first,Add add)const{
        // Keep the advertised best first for control-plane lookups. Multiple
        // peers can resolve through one gateway, which must get only one share.
        add(first);
        const auto limit=r.bgpPathLimit(best.internal);
        if(limit<=1)return;
        auto found=options.find(key);if(found==options.end())return;
        std::set<Hop> extras;
        for(const auto& item:found->second)
            if(item.hop!=first&&equalPath(r,best,*item.peer,*item.raw,item.cost))extras.insert(item.hop);
        unsigned count=1;
        for(const auto& hop:extras){
            if(count>=limit)break;
            add(hop);++count;
        }
    }
};
}
bool Router::bgpBetter(const BgpBest& a,const BgpBest& b){return compare(a,b).preferred;}

void Router::bgpChoose(){
    // Compare MED *only* within the same neighboring AS. A single pass over
    // all peers with a conditional MED comparison can depend on input order.
    std::map<Prefix,BgpBest> best;
    std::map<std::pair<Prefix,uint32_t>,BgpBest> group;
    Multipath<Prefix,Ipv4> paths;
    auto preferred=[&](Prefix key,const Best& a,const Best& b){
        auto old=bgpTable.find(key);
        auto selected=bgpCompareRouterId||old==bgpTable.end()?nullptr:&old->second;
        return compare(a,b,selected).preferred;
    };
    for(auto key:bgpNetworks)if(bgpOriginates(key))best.emplace(key,BgpBest{});
    for(auto& [addr,p]:bgpPeers){
        auto& s=p.session;if(s.state!=bgp::Established)continue;
        if(s.accepted()>p.maxPrefixes){bgpLimit(p);continue;}
        for(const auto& [key,info]:s.received){
            if(!bgpPermits(p,key,true))continue;
            auto candidate=imported(*this,p,addr,info);
            if(!candidate.next.v)continue;
            paths.remember(*this,key,p,info,candidate,candidate.next);
            auto k=std::make_pair(key,neighborAs(info));
            auto prev=group.find(k);
            if(prev==group.end()||preferred(key,candidate,prev->second))group[k]=std::move(candidate);
        }
    }
    for(auto& [k,candidate]:group){
        auto prev=best.find(k.first);
        if(prev==best.end()||preferred(k.first,candidate,prev->second))best[k.first]=std::move(candidate);
    }
    bgpTable=std::move(best);
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& r){return r.origin=='B';}),learned.end());
    for(const auto& entry:bgpTable){
        const auto& key=entry.first;
        const auto& b=entry.second;
        if(!b.from.present())continue;
        paths.install(*this,key,b,b.next,[&](Ipv4 hop){
            learned.push_back({Ipv4(key.first),Ipv4(key.second),hop,direct(hop),false,
                               b.internal?200:20,int(std::min<uint32_t>(2147483647,b.path.med)),'B'});
        });
    }
    vpnChoose();
    bgp6Choose();
    if(changedRib6)changedRib6();
    for(auto& [addr,peer]:bgpPeers)if(peer.session.state==bgp::Established){
        peer.session.deferred=0;
        if(!addr.native())bgpExport(addr.ip,peer);
        if(!addr.native()&&peer.session.vpnv4)vpnExport(addr.ip,peer);
        if(peer.session.ipv6)bgp6Export(addr,peer);
    }
}

std::string Router::bgpWhy(Prefix key,bgp::Endpoint address){
    auto peer=bgpPeers.find(address);
    if(peer==bgpPeers.end())return {};
    auto& p=peer->second;
    auto raw=p.session.received.find(key);
    if(raw==p.session.received.end())return {};
    if(!bgpPermits(p,key,true))return p.inbound.empty()?"Требуется входная политика eBGP. Выберите список префиксов.":
        "Входной список "+p.inbound+" не пропускает эту сеть.";
    auto b=imported(*this,p,address,raw->second);
    if(!b.next.v)return "Нет маршрута до NEXT_HOP "+b.path.next.str()+".";
    auto winner=bgpTable.find(key);
    if(winner==bgpTable.end())return "Ожидает пересчёта.";
    const auto& choice=winner->second;
    if(choice.from==address){
        if(choice.path.communities.count(bgp::noAdvertise))return "NO_ADVERTISE. Путь остаётся на этом маршрутизаторе.";
        if(choice.path.communities.count(bgp::noExport)||choice.path.communities.count(bgp::noExportSubconfed))
            return "Путь не передаётся за пределы своей AS.";
        return choice.path.originator.v?"Путь получен через отражатель маршрутов.":"Путь выбран BGP.";
    }
    if(!choice.from.present())return "Выбрано локальное объявление этой сети.";
    if(bgpPathLimit(choice.internal)>1&&equalPath(*this,choice,p,raw->second,b.cost)){
        if(b.next==choice.next)return "Оба объявления ведут через "+b.next.str()+". Этот шлюз учитывается один раз.";
        for(const auto& route:learned)
            if(route.origin=='B'&&route.net.v==key.first&&route.mask.v==key.second&&route.nextHop==b.next)
                return "ECMP. Часть потоков идёт через "+b.next.str()+". Основной путь через "+choice.next.str()+".";
    }
    // The global winner may have been compared to another member of this
    // route's MED group. In that case explain the *first* elimination.
    const auto selected=bgpCompareRouterId?nullptr:&choice;
    Best groupBest=b;
    for(const auto& [addr,candidate]:bgpPeers){
        if(addr==address||candidate.session.state!=bgp::Established)continue;
        auto found=candidate.session.received.find(key);
        if(found==candidate.session.received.end()||neighborAs(found->second)!=neighborAs(b.path)||!bgpPermits(candidate,key,true))continue;
        auto alt=imported(*this,candidate,addr,found->second);
        if(alt.next.v&&compare(alt,groupBest,selected).preferred)groupBest=std::move(alt);
    }
    const auto& other=groupBest.from!=address?groupBest:choice;
    return std::string(compare(other,b,selected).reason)+" у пути через "+other.from.str()+".";
}

namespace {
// Family-independent dissemination rules. Return whether this is an iBGP
// reflection, which must preserve the original exit next hop.
bool advertisePath(const Router& router,const Router::BgpBest& best,const bgp::Peer& peer,bgp::Path& path,bool& reflected){
    bool internal=router.bgpAs==peer.asn;
    auto& tags=best.path.communities;
    if(tags.count(bgp::noAdvertise))return false;
    if(!internal&&(tags.count(bgp::noExport)||tags.count(bgp::noExportSubconfed)))return false;
    path=best.path;
    reflected=internal&&best.internal;
    if(reflected){
        auto source=router.bgpPeers.find(best.from);
        if(!peer.client&&(source==router.bgpPeers.end()||!source->second.client))return false;
        // RFC 4456 sections 8-10.
        if(!path.originator.v)path.originator=best.router;
        if(path.originator==peer.session.remoteId||path.clusters.size()>=256)return false;
        path.clusters.insert(path.clusters.begin(),router.bgpCluster().v);
    }else if(!internal){
        if(path.as.size()>=128||std::find(path.as.begin(),path.as.end(),peer.asn)!=path.as.end())return false;
        path.as.insert(path.as.begin(),router.bgpAs);
        path.med=peer.med;path.localPref=100;
        path.clusters.clear();path.originator={};
    }
    return true;
}
}

void Router::bgpExport(Ipv4 address,bgp::Peer& peer,bool force){
    bool internal=bgpAs==peer.asn;
    auto& s=peer.session;
    std::map<Prefix,bgp::Path> desired;
    for(auto& [key,best]:bgpTable){
        // A third-party next hop may itself be a BGP peer on this LAN.
        // Sending back its route, even with next-hop-self, creates a loop.
        if(best.from==address||best.path.next==address||!bgpPermits(peer,key,false))continue;
        bgp::Path path;
        bool reflected=false;
        if(!advertisePath(*this,best,peer,path,reflected))continue;
        if(!reflected){
            // An eBGP route learned on this multi-access link can retain a
            // third-party next hop. The neighbor can override this with self.
            bool shared=!internal&&!best.internal&&best.from.present()&&best.next==best.path.next&&best.next.v&&
                direct(address)>=0&&direct(address)==direct(best.next);
            if((!internal&&!shared)||peer.nextHopSelf||!best.from.present())path.next=s.local.ip;
        }
        desired.emplace(key,std::move(path));
    }
    // RFC 4271 sections 4.3 and 9.2.1.1. Keep Adj-RIB-Out at the last
    // transmitted state until the per-prefix advertisement timer expires.
    // Re-evaluate the *current* best path at expiry, including withdrawals.
    const auto now=eng->now();
    for(auto it=s.lastUpdate.begin();it!=s.lastUpdate.end();){
        if(!peer.interval||now-it->second>=peer.interval*SEC)it=s.lastUpdate.erase(it);else ++it;
    }
    auto ready=[&](Prefix key){
        auto it=s.lastUpdate.find(key);
        if(force||it==s.lastUpdate.end())return true;
        bgpDefer(s,it->second+peer.interval*SEC);return false;
    };
    using List=std::vector<Prefix>;
    List removed;
    for(auto& [k,old]:s.sent)if(!desired.count(k)&&ready(k))removed.push_back(k);
    std::map<Bytes,List> updates;
    for(auto& [k,path]:desired){
        auto prev=s.sent.find(k);
        if(!force&&prev!=s.sent.end()&&prev->second==path)continue;
        if(!ready(k))continue;
        // Base UPDATE up to and including path attributes, without NLRI.
        auto base=bgp::announce({0,0},path,internal,s.as4);
        if(base.empty()){bgpClose(s,"Слишком длинные атрибуты маршрута",6);return;}
        base.pop_back();updates[std::move(base)].push_back(k);
    }
    auto transmit=[&](const Bytes& base,const List& prefixes){
        for(size_t n=0;n<prefixes.size();){
            Bytes packet=base;
            const size_t start=n;
            const size_t room=base.empty()?4096-23:4096;
            while(n<prefixes.size()){
                auto k=prefixes[n];
                if(packet.size()+1+(bgp::length(k.second)+7)/8>room)break;
                bgp::putPrefix(packet,k);++n;
            }
            if(start==n)return false;
            if(base.empty()){
                Bytes body;bgp::u16(body,uint16_t(packet.size()));
                body.insert(body.end(),packet.begin(),packet.end());
                bgp::u16(body,0);packet=bgp::record(bgp::Update,body);
            }else wr16(packet.data()+16,uint16_t(packet.size()));
            if(!bgpSend(s,packet))return false;
            for(size_t i=start;i<n;i++){
                auto k=prefixes[i];
                if(peer.interval)s.lastUpdate[k]=now;
                if(base.empty())s.sent.erase(k);
                else s.sent[k]=std::move(desired.at(k));
            }
        }
        return true;
    };
    if(!transmit({},removed)){bgpClose(s,"Не удалось передать отзыв маршрута",6);return;}
    for(auto& [base,keys]:updates)if(!transmit(base,keys)){
        bgpClose(s,"Не удалось передать обновление",6);return;
    }
}

bool Router::bgpRefresh(bgp::Endpoint address,bool inbound,bool only6){
    auto it=bgpPeers.find(address);
    if(it==bgpPeers.end()||it->second.session.state!=bgp::Established)return false;
    auto& s=it->second.session;
    if(only6&&!s.ipv6)return false;
    only6=only6||address.native();
    if(!inbound){
        if(!only6)bgpExport(address.ip,it->second,true);
        if(!only6&&s.vpnv4)vpnExport(address.ip,it->second,true);
        if(s.ipv6)bgp6Export(address,it->second,true);
        return s.state==bgp::Established;
    }
    if(!s.refresh)return false;
    if(!only6){
        if(!bgpSend(s,bgp::routeRefresh()))return false;
        ++s.refreshOut;
    }
    if(s.ipv6){
        if(!bgpSend(s,bgp::routeRefresh6()))return false;
        ++s.refreshOut;
    }
    if(!only6&&s.vpnv4){
        if(!bgpSend(s,bgp::routeRefresh(true)))return false;
        ++s.refreshOut;
    }
    return true;
}

void Router::bgpLimit(bgp::Peer& peer){
    decision="Лимит "+std::to_string(peer.maxPrefixes)+" префиксов превышен. Проверьте объявления и перезапустите сеанс.";
    if(peer.alternate.connection)bgpClose(peer.alternate,decision,6,1);
    bgpClose(peer.session,decision,6,1);
    peer.session.state=bgp::Idle;
    peer.limitReached=true;
}
#include "VpnRoutes.inc"
#include "Bgp6Routes.inc"
} // namespace net
