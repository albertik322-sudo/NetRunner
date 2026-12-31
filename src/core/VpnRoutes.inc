// VPN-IPv4 for an iBGP provider AS. All NLRI cross the same TCP sessions
// as IPv4 unicast. No PE reads another node's RIB or label allocator.
bool Router::vpnActivate(bgp::Peer& peer,bool enable){
    if(enable&&(!bgpAs||peer.asn!=bgpAs))return false;
    if(enable!=peer.vpnv4){
        bgpReset(peer,"Изменилось семейство адресов VPNv4");
        peer.vpnv4=enable;refreshRoutingLinks();
    }
    return true;
}
bool Router::vpnConfigure(const std::string& table,const bgp::VpnPolicy* rule){
    if(!labels.instances.count(table))return false;
    if(!rule){
        if(!vpnPolicies.erase(table))return false;
    }else{
        if(!rule->rd.valid()||rule->imports.size()>64||rule->exports.size()>64)return false;
        for(const auto& tag:rule->imports)if(!tag.valid())return false;
        for(const auto& tag:rule->exports)if(!tag.valid())return false;
        for(auto& [name,v]:vpnPolicies)if(name!=table&&rule->rd==v.rd)return false;
        vpnPolicies[table]=*rule;
    }
    // A changed import policy takes effect immediately, even while paused.
    vpnChoose();bgpChanged();return true;
}
bool Router::vpnReceive(bgp::Peer& peer,const bgp::Delta& update,std::string reject){
    auto& s=peer.session;
    if(!s.vpnv4||peer.asn!=bgpAs){
        ++s.rejected;s.lastReject="Семейство VPNv4 не согласовано.";return true;
    }
    for(auto& k:update.vpnWithdraw)s.vpnReceived.erase(k);
    if(update.vpnInvalid)reject="Неверная метка, RD или адрес VPNv4.";
    if(isOwnAddress(update.vpnNext))reject="Следующий переход VPNv4 указывает на этот маршрутизатор.";
    for(auto& [k,service]:update.vpnAnnounce){
        if(!reject.empty()){
            ++s.rejected;s.lastReject=k.str()+" · "+reject;
            s.vpnReceived.erase(k);
            continue;
        }
        if(!s.vpnReceived.count(k)&&s.accepted()>=peer.maxPrefixes){bgpLimit(peer);return false;}
        auto& current=s.vpnReceived[k];
        current.path=update.path;current.path.next=update.vpnNext;current.service=service;
    }
    if(!update.vpnAnnounce.empty()){
        auto& [key,label]=update.vpnAnnounce.front();
        decision="MP-BGP · VPNv4 "+key.str()+" · "+(reject.empty()?
            "метка "+std::to_string(label)+", RT "+bgp::targetList(update.path.targets)+".":reject);
    }else if(!update.vpnWithdraw.empty())decision="MP-BGP · отозван VPNv4 "+update.vpnWithdraw.front().str()+".";
    return true;
}
void Router::vpnChoose(){
    vpnTable.clear();
    for(auto it=labels.vpnBindings.begin();it!=labels.vpnBindings.end();){
        auto cfg=vpnPolicies.find(it->second.vrf);
        if(!bgpAs||cfg==vpnPolicies.end()||cfg->second.exports.empty())it=labels.vpnBindings.erase(it);
        else ++it;
    }
    if(!bgpAs){labels.vpnRoutes.clear();return;}
    // One label per VRF, with a second lookup after popping at the egress.
    // Only locally sourced connected and usable static routes are exported.
    auto originate=[&](const std::string& table,Prefix k,uint8_t origin){
        auto config=vpnPolicies.find(table);
        if(config==vpnPolicies.end()||config->second.exports.empty())return;
        auto& rule=config->second;
        auto& row=vpnTable[{rule.rd,k}];
        if(!row.source.empty())return;
        row.source=table;row.best.path.origin=origin;
        row.best.path.targets=rule.exports;row.service=labels.allocateService(table);
    };
    for(int i=0;i<int(ifaces.size());++i){
        auto& port=ifaces[i];
        if(online(i)&&!port.vrf.empty()&&port.ip.v)originate(port.vrf,{port.ip.v&port.mask.v,port.mask.v},0);
    }
    for(auto& [key,v]:labels.routes)if(!v.vrf.empty()&&v.labels.empty()){
        int i=direct(v.next,v.vrf);
        if(i>=0&&ifaces[i].ip!=v.next)originate(v.vrf,{v.prefix.network.v,maskBits(v.prefix.length)},2);
    }
    // A reflector may have no local VRFs. Retain the selected VPN route
    // independently of whether it is ever installed in a forwarding table.
    std::map<std::pair<bgp::VpnKey,uint32_t>,VpnBest> groups;
    for(auto& [address,peer]:bgpPeers){
        auto& s=peer.session;
        if(!s.vpnv4||s.state!=bgp::Established||peer.asn!=bgpAs)continue;
        for(auto& [key,v]:s.vpnReceived){
            if(!bgpPermits(peer,key.prefix,true))continue;
            auto b=imported(*this,peer,address,v.path);
            if(!b.next.v)continue;
            auto& prev=groups[{key,neighborAs(v.path)}];
            if(!prev.service||bgpBetter(b,prev.best)){prev.best=std::move(b);prev.service=v.service;}
        }
    }
    for(auto& [key,v]:groups){
        auto& prev=vpnTable[key.first];
        if(!prev.service||bgpBetter(v.best,prev.best))prev=std::move(v);
    }
    using Key=std::pair<std::string,mpls::Prefix>;
    // Different RDs can collapse into the same IP prefix after RT import
    // (RFC 4364 §4.3). Reapply the per-neighbor-AS MED step here too:
    // comparing MED pairwise across an RD-ordered list is not transitive.
    struct Candidate {VpnBest* row=nullptr;mpls::Stack stack;};
    std::map<Key,std::map<uint32_t,Candidate>> imports;
    std::map<Key,mpls::Route> next;
    for(auto& [key,row]:vpnTable){
        auto& b=row.best;
        if(!b.from.present())continue;
        // RFC 4364 §5.1. A direct MPLS adjacency needs only the VPN label.
        // Over transit, match the exact IGP FEC AND its current downstream.
        net::Route transit;
        mpls::Stack stack;
        int port=direct(b.next);
        if(port>=0&&ifaces[port].mpls&&lookup(b.path.next,transit,false)){
            if(transit.connected&&b.next==b.path.next)row.transport=true;
            else if(ifaces[port].ldp&&transit.nextHop==b.next){
                mpls::Prefix fec{transit.net,transit.prefixLen()};
                auto action=labels.learned.find(fec);
                if(action!=labels.learned.end()&&action->second.next==b.next){
                    stack=action->second.labels;row.transport=!stack.empty();
                }else if(auto pop=labels.php.find(fec);pop!=labels.php.end()&&pop->second==b.next&&fec.length==32)
                    row.transport=true;
            }
        }
        mpls::Prefix prefix{Ipv4(key.prefix.first),bgp::length(key.prefix.second)};
        stack.push_back(row.service);
        for(auto& [name,policy]:vpnPolicies)if(policy.accepts(b.path.targets)){
            row.matched=true;
            if(!row.transport)continue;
            Key k{name,prefix};
            int out=direct(prefix.network,name);
            if(out>=0&&ifaces[out].prefixLen==prefix.length)continue;
            if(auto rule=labels.routes.find(k);rule!=labels.routes.end()){
                auto& local=rule->second;
                int i=direct(local.next,local.labels.empty()?name:"");
                if(i>=0&&ifaces[i].ip!=local.next&&(local.labels.empty()||ifaces[i].mpls))continue;
            }
            auto& prev=imports[k][neighborAs(b.path)];
            if(!prev.row||bgpBetter(b,prev.row->best))prev={&row,stack};
        }
    }
    for(auto& [k,byAS]:imports){
        auto& winner=std::min_element(byAS.begin(),byAS.end(),[](const auto& a,const auto& b){
            return bgpBetter(a.second.row->best,b.second.row->best);
        })->second;
        winner.row->active.insert(k.first);
        auto& entry=next[k];entry={k.first,k.second,winner.row->best.next,std::move(winner.stack)};
        auto old=labels.vpnRoutes.find(k);
        if(old!=labels.vpnRoutes.end()&&entry.labels==old->second.labels&&entry.next==old->second.next)
            entry.hits=old->second.hits;
    }
    labels.vpnRoutes=std::move(next);
}
void Router::vpnExport(Ipv4 address,bgp::Peer& peer,bool force){
    auto& s=peer.session;
    if(!s.vpnv4||s.state!=bgp::Established||peer.asn!=bgpAs)return;
    std::map<bgp::VpnKey,bgp::VpnPath> desired;
    for(auto& [key,v]:vpnTable){
        auto& best=v.best;
        if(best.from==address||best.path.next==address||!bgpPermits(peer,key.prefix,false))continue;
        bgp::Path path;bool reflected=false;
        if(!advertisePath(*this,best,peer,path,reflected))continue;
        if(!reflected)path.next=s.local.ip;
        desired[key]={std::move(path),v.service};
    }
    const auto now=eng->now();
    for(auto it=s.vpnLast.begin();it!=s.vpnLast.end();){
        if(!peer.interval||now-it->second>=peer.interval*SEC)it=s.vpnLast.erase(it);else ++it;
    }
    auto send=[&](const bgp::VpnKey& key,const bgp::VpnPath* route){
        auto it=s.vpnLast.find(key);
        if(!force&&it!=s.vpnLast.end()){
            bgpDefer(s,it->second+peer.interval*SEC);return 0;
        }
        auto msg=bgp::vpnUpdate(key,route,s.as4);
        if(!bgpSend(s,msg))return -1;
        if(peer.interval)s.vpnLast[key]=now;
        return 1;
    };
    for(auto it=s.vpnSent.begin();it!=s.vpnSent.end();){
        if(desired.count(it->first)){++it;continue;}
        auto status=send(it->first,nullptr);
        if(status<0){bgpClose(s,"Не удалось передать отзыв VPNv4",6);return;}
        if(status)it=s.vpnSent.erase(it);else ++it;
    }
    for(auto& [key,path]:desired){
        auto it=s.vpnSent.find(key);
        if(!force&&it!=s.vpnSent.end()&&it->second==path)continue;
        auto status=send(key,&path);
        if(status<0){bgpClose(s,"Не удалось передать обновление VPNv4",6);return;}
        if(status)s.vpnSent[key]=std::move(path);
    }
}
std::string Router::vpnReason(const VpnBest& row)const{
    if(!row.source.empty())return "Объявляет VRF "+row.source;
    if(!row.matched)return "Нет совпадения с RT импорта";
    if(!row.transport)return "До "+row.best.path.next.str()+" нет пути по меткам. Проверьте MPLS и LDP.";
    if(row.active.empty())return "В этой VRF уже есть предпочтительный маршрут";
    std::string result;
    for(auto& name:row.active)result+=(result.empty()?"VRF ":", ")+name;
    return result;
}
std::string Router::vpnShow()const{
    std::string s="VPNv4 · RD   IPv4   NEXT_HOP   Метка   RT\n";
    for(auto& [key,row]:vpnTable){
        auto& path=row.best.path;
        s+=key.str()+"   "+(path.next.v?path.next.str():"local")+"   "+std::to_string(row.service)+
            "   "+bgp::targetList(path.targets)+"   "+vpnReason(row)+"\n";
    }
    for(auto& [addr,p]:bgpPeers)if(p.vpnv4&&!p.session.vpnv4)
        s+=addr.str()+"   "+(p.session.state==bgp::Established?"VPNv4 не согласовано":"Нет сеанса BGP")+"\n";
    if(vpnTable.empty())s+="Маршрутов VPNv4 пока нет.\n";
    return s;
}
