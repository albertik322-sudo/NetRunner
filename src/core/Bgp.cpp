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
Choice compare(const Best& a,const Best& b){
    if(!b.from.v||!a.from.v)return {bool(b.from.v),"Локальное объявление"};
    if(a.path.localPref!=b.path.localPref)return {a.path.localPref>b.path.localPref,"Выше LOCAL_PREF"};
    if(a.path.as.size()!=b.path.as.size())return {a.path.as.size()<b.path.as.size(),"Короче AS_PATH"};
    if(a.path.origin!=b.path.origin)return {a.path.origin<b.path.origin,"Предпочтительнее ORIGIN"};
    if(neighborAs(a.path)==neighborAs(b.path)&&a.path.med!=b.path.med)
        return {a.path.med<b.path.med,"Меньше MED у той же AS"};
    if(a.internal!=b.internal)return {!a.internal,"Внешний путь eBGP"};
    if(a.cost!=b.cost)return {a.cost<b.cost,"Ближе NEXT_HOP по внутреннему маршруту"};
    if(origin(a)!=origin(b))return {origin(a)<origin(b),"Меньше идентификатор источника"};
    if(a.path.clusters.size()!=b.path.clusters.size())return {a.path.clusters.size()<b.path.clusters.size(),"Короче CLUSTER_LIST"};
    return {a.from<b.from,"Меньше адрес соседа"};
}
Best imported(Router& r,const bgp::Peer& peer,Ipv4 address,const bgp::Path& path){
    Best b{path,address,peer.session.remoteId,{},peer.asn==r.bgpAs};
    b.next=r.bgpGateway(path.next,b.internal,&b.cost);
    if(peer.preference)b.path.localPref=peer.preference;
    if(peer.tag)b.path.communities.insert(*peer.tag);
    return b;
}
}
bool Router::bgpBetter(const BgpBest& a,const BgpBest& b){return compare(a,b).preferred;}

void Router::bgpChoose(){
    // Compare MED *only* within the same neighboring AS. A single pass over
    // all peers with a conditional MED comparison can depend on input order.
    std::map<Prefix,BgpBest> best;
    std::map<std::pair<Prefix,uint32_t>,BgpBest> group;
    for(auto key:bgpNetworks)if(bgpOriginates(key))best.emplace(key,BgpBest{});
    for(auto& [addr,p]:bgpPeers){
        auto& s=p.session;if(s.state!=bgp::Established)continue;
        if(s.received.size()>p.maxPrefixes){bgpLimit(p);continue;}
        for(const auto& [key,info]:s.received){
            if(!bgpPermits(p,key,true))continue;
            auto candidate=imported(*this,p,addr,info);
            if(!candidate.next.v)continue;
            auto k=std::make_pair(key,neighborAs(info));
            auto prev=group.find(k);
            if(prev==group.end()||bgpBetter(candidate,prev->second))group[k]=std::move(candidate);
        }
    }
    for(auto& [k,candidate]:group){
        auto prev=best.find(k.first);
        if(prev==best.end()||bgpBetter(candidate,prev->second))best[k.first]=std::move(candidate);
    }
    bgpTable=std::move(best);
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& r){return r.origin=='B';}),learned.end());
    for(auto& [key,b]:bgpTable)if(b.from.v)
        learned.push_back({Ipv4(key.first),Ipv4(key.second),b.next,direct(b.next),false,
                           b.internal?200:20,int(std::min<uint32_t>(2147483647,b.path.med)),'B'});
    for(auto& [addr,peer]:bgpPeers)if(peer.session.state==bgp::Established)bgpExport(addr,peer);
}

std::string Router::bgpWhy(Prefix key,Ipv4 address){
    auto peer=bgpPeers.find(address);
    if(peer==bgpPeers.end())return {};
    auto& p=peer->second;
    auto raw=p.session.received.find(key);
    if(raw==p.session.received.end())return {};
    if(!bgpPermits(p,key,true))return "Входной список "+p.inbound+" не пропускает эту сеть.";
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
    if(!choice.from.v)return "Выбрано локальное объявление этой сети.";
    // The global winner may have been compared to another member of this
    // route's MED group. In that case explain the *first* elimination.
    Best groupBest=b;
    for(const auto& [addr,candidate]:bgpPeers){
        if(addr==address||candidate.session.state!=bgp::Established)continue;
        auto found=candidate.session.received.find(key);
        if(found==candidate.session.received.end()||neighborAs(found->second)!=neighborAs(b.path)||!bgpPermits(candidate,key,true))continue;
        auto alt=imported(*this,candidate,addr,found->second);
        if(alt.next.v&&bgpBetter(alt,groupBest))groupBest=std::move(alt);
    }
    const auto& other=groupBest.from!=address?groupBest:choice;
    return std::string(compare(other,b).reason)+" у пути через "+other.from.str()+".";
}

void Router::bgpExport(Ipv4 address,bgp::Peer& peer,bool force){
    bool internal=bgpAs==peer.asn;
    auto& s=peer.session;
    std::map<Prefix,bgp::Path> desired;
    for(auto& [key,best]:bgpTable){
        if(best.from==address||!bgpPermits(peer,key,false))continue;
        auto& tags=best.path.communities;
        if(tags.count(bgp::noAdvertise))continue;
        if(!internal&&(tags.count(bgp::noExport)||tags.count(bgp::noExportSubconfed)))continue;
        bgp::Path path=best.path;
        if(internal&&best.internal){
            auto source=bgpPeers.find(best.from);
            if(!peer.client&&(source==bgpPeers.end()||!source->second.client))continue;
            // RFC 4456 sections 8-10. Preserve the exit next hop even when
            // next-hop-self is selected for ordinary eBGP -> iBGP export.
            if(!path.originator.v)path.originator=best.router;
            if(path.originator==s.remoteId||path.clusters.size()>=256)continue;
            path.clusters.insert(path.clusters.begin(),bgpCluster().v);
        }else{
            if(!internal){
                if(path.as.size()>=128||std::find(path.as.begin(),path.as.end(),peer.asn)!=path.as.end())continue;
                path.as.insert(path.as.begin(),bgpAs);
                path.med=peer.med;path.localPref=100;
                path.clusters.clear();path.originator={};
            }
            if(!internal||peer.nextHopSelf||!best.from.v)path.next=s.local;
        }
        desired.emplace(key,std::move(path));
    }
    for(auto& [k,old]:s.sent)if(!desired.count(k)&&!bgpSend(s,bgp::withdraw(k))){
        bgpClose(s,"Не удалось передать отзыв маршрута",6);return;
    }
    for(auto& [k,path]:desired){
        auto prev=s.sent.find(k);
        if(!force&&prev!=s.sent.end()&&prev->second==path)continue;
        if(!bgpSend(s,bgp::announce(k,path,internal,s.as4))){
            bgpClose(s,"Не удалось передать обновление",6);return;
        }
    }
    s.sent=std::move(desired);
}

bool Router::bgpRefresh(Ipv4 address,bool inbound){
    auto it=bgpPeers.find(address);
    if(it==bgpPeers.end()||it->second.session.state!=bgp::Established)return false;
    auto& s=it->second.session;
    if(!inbound){bgpExport(address,it->second,true);return s.state==bgp::Established;}
    if(!s.refresh||!bgpSend(s,bgp::routeRefresh()))return false;
    ++s.refreshOut;
    return true;
}

void Router::bgpLimit(bgp::Peer& peer){
    decision="Лимит "+std::to_string(peer.maxPrefixes)+" префиксов превышен. Проверьте объявления и перезапустите сеанс.";
    bgpClose(peer.session,decision,6,1);
    peer.session.state=bgp::Idle;
    peer.limitReached=true;
}
} // namespace net
