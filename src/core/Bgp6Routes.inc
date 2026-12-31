// IPv6 unicast over IPv4 or IPv6 TCP. Only this router's
// local addresses, independent RIB and validated UPDATEs are visible.
namespace {
using Inventory6=std::vector<v6::Route>;
using Hop6=std::pair<v6::Address,int>;
std::set<Hop6> ownLinks6(const Inventory6& rib){
    std::set<Hop6> links;
    for(const auto& route:rib)if(route.origin=='L'&&route.network.local())
        links.emplace(route.network,route.port);
    return links;
}
const v6::Route* resolve6(const Inventory6& rib,v6::Address hop){
    const v6::Route* best=nullptr;
    for(const auto& route:rib){
        if(!route.bits||!route.network.contains(hop,route.bits))continue;
        if(route.origin=='L')return nullptr; // one's own address cannot be the gateway
        if(!best||route.bits>best->bits||(route.bits==best->bits&&
            std::tie(route.distance,route.metric)<std::tie(best->distance,best->metric)))best=&route;
    }
    return best;
}
int directPeer(const Router& r,const Inventory6& rib,const bgp::Endpoint& peer){
    if(!peer.native())return r.direct(peer.ip);
    auto via=resolve6(rib,peer.ip6);
    return via&&via->gateway.empty()&&(via->origin=='C'||via->origin=='A')?via->port:-1;
}
Router::Bgp6Best imported6(const Router& r,const bgp::Peer& peer,bgp::Endpoint address,int peerPort,const bgp::Path6& path,
                           const v6::Route* resolution,const std::set<Hop6>& own,bool* selfLink=nullptr){
    Router::Bgp6Best item;
    if(!resolution)return item;
    const auto& via=*resolution;
    const bool internal=peer.asn==r.bgpAs;
    const bool shared=(via.origin=='C'||via.origin=='A')&&via.gateway.empty()&&peerPort==via.port;
    if(!internal&&!peer.routed()&&!shared)return item;
    // RFC 4271 §5.1.3, RFC 2545 §3. Apply the self-next-hop check to the
    // effective scoped gateway too, but never to an off-link optional address.
    if(shared&&!path.local.empty()&&own.count({path.local,peerPort})){
        if(selfLink)*selfLink=true;
        return item;
    }
    item.best={path.path,address,peer.session.remoteId,{},internal,int(std::min(via.metric,2147483647u))};
    item.port=via.port;item.global=path.global;
    // RFC 2545: a link-local address is meaningful only on the common
    // subnet. A recursive IGP route supplies its own interface and gateway.
    if(shared)item.local=path.local;
    item.gateway=!item.local.empty()?item.local:via.gateway.empty()?path.global:via.gateway;
    if(peer.preference)item.best.path.localPref=peer.preference;
    if(peer.tag)item.best.path.communities.insert(*peer.tag);
    return item;
}
bgp::Path6 source6(const Router& r,const Inventory6& rib,int peerPort,bgp::Endpoint local){
    bgp::Path6 path;
    int port=-1;
    if(local.native()){
        for(const auto& route:rib)if(route.origin=='L'&&route.network==local.ip6){
            port=route.port;path.global=local.ip6;break;
        }
    }else if(local.present())for(int i=0;i<int(r.ifaces.size());++i)
        if(r.ifaces[i].ip==local.ip&&r.ifaces[i].vrf.empty()){port=i;break;}
    if(port<0)return path;
    for(const auto& route:rib)if(route.origin=='L'&&route.port==port){
        if(route.network.local()&&peerPort==port)path.local=route.network;
        else if(bgp::global6(route.network)&&path.global.empty())path.global=route.network;
    }
    return path;
}
}
bool Router::bgp6Receive(bgp::Endpoint address,bgp::Peer& peer,const bgp::Delta& update,std::string reject){
    auto& s=peer.session;
    if(!s.ipv6){
        ++s.rejected;s.lastReject="Семейство IPv6 unicast не согласовано.";return true;
    }
    for(auto& k:update.withdraw6)s.received6.erase(k);
    if(update.invalid6)reject="Некорректные атрибуты IPv6. Путь отозван.";
    auto common=update.path;common.next={};
    for(auto& k:update.announce6){
        if(!reject.empty()||!k.valid()){
            ++s.rejected;s.lastReject=k.str()+" · "+(reject.empty()?"Недопустимый IPv6-префикс.":reject);
            s.received6.erase(k);continue;
        }
        if(!s.received6.count(k)&&s.accepted()>=peer.maxPrefixes){bgpLimit(peer);return false;}
        s.received6[k]={common,update.global6,update.local6};
    }
    if(!update.announce6.empty()){
        auto& k=update.announce6.front();
        decision="MP-BGP · "+k.str()+". ";
        if(!s.received6.count(k))decision+=s.lastReject;
        else if(!bgp6Permits(peer,k,true))decision+="Отклонено входной политикой IPv6.";
        else decision+="Путь от "+address.str()+". Следующий переход "+update.global6.str()+".";
    }else if(!update.withdraw6.empty())decision="MP-BGP · "+address.str()+" отозвал "+update.withdraw6.front().str()+".";
    return true;
}

void Router::bgp6Choose(){
    auto previous=std::move(bgp6Table);
    bgp6Installed.clear();bgp6Table.clear();
    if(!bgp6Inventory||(bgp6Networks.empty()&&std::none_of(bgpPeers.begin(),bgpPeers.end(),
       [](const auto& p){return !p.second.session.received6.empty();})))return;
    const auto rib=bgp6Inventory();
    if(rib.empty())return;
    for(const auto& route:rib){
        bgp::Prefix6 key{route.network,route.bits};
        if(bgp6Networks.count(key)&&key.valid())bgp6Table.emplace(key,Bgp6Best{});
    }
    std::map<std::pair<bgp::Prefix6,uint32_t>,Bgp6Best> groups;
    // A link-local gateway is only unique in combination with its interface.
    const auto own=ownLinks6(rib);
    Multipath<bgp::Prefix6,Hop6> paths;
    auto preferred=[&](const bgp::Prefix6& key,const Best& a,const Best& b){
        auto old=previous.find(key);
        auto selected=bgpCompareRouterId||old==previous.end()?nullptr:&old->second.best;
        return compare(a,b,selected).preferred;
    };
    std::map<v6::Address,const v6::Route*> resolved;
    for(auto& [address,peer]:bgpPeers){
        auto& s=peer.session;
        if(s.state!=bgp::Established||!s.ipv6)continue;
        const auto peerPort=directPeer(*this,rib,address);
        for(auto& [k,raw]:s.received6){
            if(!bgp6Permits(peer,k,true))continue;
            auto [entry,first]=resolved.emplace(raw.global,nullptr);
            if(first)entry->second=resolve6(rib,raw.global);
            auto candidate=imported6(*this,peer,address,peerPort,raw,entry->second,own);
            if(candidate.port<0)continue;
            paths.remember(*this,k,peer,raw.path,candidate.best,{candidate.gateway,candidate.port});
            auto key=std::make_pair(k,neighborAs(raw.path));
            auto prev=groups.find(key);
            if(prev==groups.end()||preferred(k,candidate.best,prev->second.best))groups[key]=std::move(candidate);
        }
    }
    for(auto& [key,choice]:groups){
        auto prev=bgp6Table.find(key.first);
        if(prev==bgp6Table.end()||preferred(key.first,choice.best,prev->second.best))bgp6Table[key.first]=std::move(choice);
    }
    for(const auto& entry:bgp6Table){
        const auto& k=entry.first;
        const auto& item=entry.second;
        if(!item.best.from.present())continue;
        paths.install(*this,k,item.best,{item.gateway,item.port},[&](const Hop6& via){
            bgp6Installed.push_back({k.network,via.first,k.bits,via.second,item.best.internal?200:20,'B',item.best.path.med});
        });
    }
}

void Router::bgp6Export(bgp::Endpoint address,bgp::Peer& peer,bool force){
    auto& s=peer.session;
    if(!s.ipv6)return;
    const bool internal=bgpAs==peer.asn;
    const auto rib=bgp6Inventory&&!bgp6Table.empty()?bgp6Inventory():Inventory6{};
    const auto peerPort=directPeer(*this,rib,address);
    const auto source=source6(*this,rib,peerPort,s.local);
    std::map<bgp::Endpoint,int> upstream;
    auto ingress=[&](const bgp::Endpoint& from){
        auto [it,first]=upstream.emplace(from,-1);
        if(first)it->second=directPeer(*this,rib,from);
        return it->second;
    };
    std::map<bgp::Prefix6,bgp::Path6> desired;
    for(const auto& [key,item]:bgp6Table){
        auto& best=item.best;
        if(best.from==address||(address.native()&&item.global==address.ip6)||!bgp6Permits(peer,key,false))continue;
        bgp::Path6 path;bool reflected=false;
        if(!advertisePath(*this,best,peer,path.path,reflected))continue;
        const bool shared=best.from.present()&&item.port>=0&&item.port==peerPort&&
                          item.port==ingress(best.from)&&(item.gateway==item.global||!item.local.empty());
        const bool third=!internal&&!best.internal&&shared;
        if(!reflected&&(!best.from.present()||peer.self6||(!internal&&!third))){
            if(source.global.empty())continue;
            path.global=source.global;path.local=source.local;
        }else{
            path.global=item.global;
            if(shared)path.local=item.local;
        }
        desired.emplace(key,std::move(path));
    }
    const auto now=eng->now();
    for(auto it=s.last6.begin();it!=s.last6.end();){
        if(!peer.interval||now-it->second>=peer.interval*SEC)it=s.last6.erase(it);else ++it;
    }
    auto ready=[&](bgp::Prefix6 k){
        auto it=s.last6.find(k);
        if(force||it==s.last6.end())return true;
        bgpDefer(s,it->second+peer.interval*SEC);return false;
    };
    using List=std::vector<bgp::Prefix6>;
    List removed;
    for(auto& [k,old]:s.sent6)if(!desired.count(k)&&ready(k))removed.push_back(k);
    std::map<Bytes,List> updates;
    for(auto& [k,path]:desired){
        auto prev=s.sent6.find(k);
        if(!force&&prev!=s.sent6.end()&&prev->second==path)continue;
        if(!ready(k))continue;
        auto base=bgp::base6(&path,internal,s.as4);
        if(base.empty()){bgpClose(s,"Некорректные атрибуты IPv6",6);return;}
        updates[std::move(base)].push_back(k);
    }
    auto transmit=[&](const Bytes& base,const List& prefixes){
        for(size_t n=0;n<prefixes.size();){
            const auto start=n;
            auto packet=bgp::pack6(base,prefixes,n);
            if(packet.empty()||!bgpSend(s,packet))return false;
            for(size_t i=start;i<n;++i){
                auto k=prefixes[i];
                if(peer.interval)s.last6[k]=now;
                if(base.size()==3)s.sent6.erase(k);else s.sent6[k]=std::move(desired.at(k));
            }
        }
        return true;
    };
    if(!transmit(bgp::base6(nullptr,internal),removed)){bgpClose(s,"Не удалось передать отзыв IPv6",6);return;}
    for(auto& [base,keys]:updates)if(!transmit(base,keys)){
        bgpClose(s,"Не удалось передать обновление IPv6",6);return;
    }
}

std::string Router::bgp6Why(bgp::Prefix6 key,bgp::Endpoint address,bool* resolved){
    if(resolved)*resolved=false;
    auto peer=bgpPeers.find(address);
    if(peer==bgpPeers.end())return {};
    auto& p=peer->second;
    auto raw=p.session.received6.find(key);
    if(raw==p.session.received6.end())return {};
    if(!bgp6Permits(p,key,true))return p.inbound6.empty()?"Требуется входная политика eBGP для IPv6.":
        "Входной список IPv6 "+p.inbound6+" не пропускает эту сеть.";
    auto choice=bgp6Table.find(key);
    if(choice!=bgp6Table.end()&&choice->second.best.from==address){
        auto& item=choice->second;
        if(resolved)*resolved=true;
        return "Выбран BGP. Передача через "+item.gateway.str()+" на "+ports[item.port]->name+".";
    }
    const auto rib=bgp6Inventory?bgp6Inventory():Inventory6{};
    const auto& path=raw->second;
    const auto own=ownLinks6(rib);
    bool selfLink=false;
    auto b=imported6(*this,p,address,directPeer(*this,rib,address),path,resolve6(rib,path.global),own,&selfLink);
    if(b.port<0){
        if(selfLink)return "В NEXT_HOP указан собственный link-local адрес этого порта.";
        if(!bgp6Inventory||rib.empty())return "Включите IPv6 и пересылку, затем задайте адрес порта.";
        if(p.asn!=bgpAs&&!p.routed())return "NEXT_HOP "+path.global.str()+" должен быть в общей сети IPv6 с соседом.";
        return "Нет независимого пути до NEXT_HOP "+path.global.str()+". Проверьте OSPFv3 или next-hop-self.";
    }
    if(resolved)*resolved=true;
    if(choice==bgp6Table.end())return "Ожидает пересчёта.";
    const auto& best=choice->second.best;
    if(!best.from.present())return "Выбрано локальное объявление этой сети.";
    if(bgpPathLimit(best.internal)>1&&equalPath(*this,best,p,path.path,b.best.cost)){
        if(b.gateway==choice->second.gateway&&b.port==choice->second.port)
            return "Для этого пути уже используется тот же шлюз и порт.";
        for(const auto& route:bgp6Installed)
            if(route.network==key.network&&route.bits==key.bits&&route.gateway==b.gateway&&route.port==b.port)
                return "ECMP. Для части адресов выбран шлюз "+b.gateway.str()+" на "+ports[b.port]->name+".";
    }
    const auto selected=bgpCompareRouterId?nullptr:&best;
    Best groupBest=b.best;
    for(const auto& [addr,other]:bgpPeers){
        if(addr==address||other.session.state!=bgp::Established||!other.session.ipv6)continue;
        auto it=other.session.received6.find(key);
        if(it==other.session.received6.end()||neighborAs(it->second.path)!=neighborAs(b.best.path)||!bgp6Permits(other,key,true))continue;
        auto alt=imported6(*this,other,addr,directPeer(*this,rib,addr),it->second,resolve6(rib,it->second.global),own);
        if(alt.port>=0&&compare(alt.best,groupBest,selected).preferred)groupBest=std::move(alt.best);
    }
    const auto& other=groupBest.from!=address?groupBest:best;
    return std::string(compare(other,b.best,selected).reason)+" у пути через "+other.from.str()+".";
}

std::string Router::bgp6Show(bool summary){
    std::string res="BGP IPv6 unicast · AS "+std::to_string(bgpAs)+" · Router ID "+bgpRid().str()+"\n";
    if(summary){
        res+="Neighbor          AS      State       Rx/Tx IPv6\n";
        for(auto& [addr,peer]:bgpPeers)if(peer.ipv6||addr.native()){
            auto& s=peer.session;
            res+=addr.str()+"   "+std::to_string(peer.asn)+"   "+bgp::stageName(s.state)+"   ";
            res+=s.ipv6?std::to_string(s.received6.size())+"/"+std::to_string(s.sent6.size()):
                 s.state==bgp::Established?"IPv6 не согласован":"–";
            res+="\n";
            if(!s.reason.empty())res+="  "+s.reason+"\n";
        }
    }else{
        res+="*> Network    Next Hop    MED    LocPrf    Path\n";
        for(auto& [k,item]:bgp6Table)if(!item.best.from.present())res+="*> "+k.str()+"   ::   0   100   i\n";
        for(auto& [addr,peer]:bgpPeers)if(peer.ipv6)for(auto& [k,path]:peer.session.received6){
            auto found=bgp6Table.find(k);
            const bool winner=found!=bgp6Table.end()&&found->second.best.from==addr;
            res+=(winner?"*> ":"   ")+k.str()+"   "+path.global.str();
            if(!path.local.empty())res+=" ("+path.local.str()+")";
            res+="   "+std::to_string(path.path.med)+"   "+std::to_string(peer.preference?peer.preference:path.path.localPref)+
                 "   "+path.path.pathText()+" "+std::string(1,"ie?"[std::min<int>(2,path.path.origin)])+path.path.attributes()+
                 "\n   "+bgp6Why(k,addr)+"\n";
        }
    }
    return res;
}
