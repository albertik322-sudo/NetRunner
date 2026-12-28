// IPv4 DHCP client for a routed Ethernet interface. Keep the io, timers
// and route lifetime tied to the exact interface, including its VLAN.
#include "Router.h"

namespace net {
bool Router::wanPort(int i)const{
    return i>=0&&i<int(ifaces.size())&&!ifaces[i].loopback&&!ifaces[i].gre&&
        ifaces[i].vrf.empty()&&(wirePort(i)||(wirePort(ifaces[i].parent)&&ifaces[i].vlan>0));
}

void Router::sendClient(int i,const DhcpPkt& msg){
    if(!eng||!online(i))return;
    auto& lease=wan.at(i);
    const auto src=msg.ciaddr;
    const auto dst=src.v&&!(msg.flags&0x8000)?lease.client.serverId:Ipv4(0xffffffffu);
    Bytes data;
    msg.write(data);
    auto udp=udpPacket(src,dst,68,67,data);
    Bytes packet(20+udp.size());
    Ipv4Hdr h;h.src=src;h.dst=dst;h.ttl=64;h.proto=PROTO_UDP;
    h.totalLen=uint16_t(packet.size());h.id=ipIdCounterLocal++;h.flagsFrag=0;
    h.write(packet.data());std::copy(udp.begin(),udp.end(),packet.begin()+20);
    if(dst.isLimitedBroadcast()){
        ethSend(i,Mac::broadcast(),ETH_IPV4,packet.data(),packet.size());
        return;
    }
    // A renewal or release belongs to this WAN, including when a second
    // provider has a better default route in the global routing table.
    auto& in=ifaces[i];
    int length=(in.ip.v&in.mask.v)==(dst.v&in.mask.v)?in.prefixLen:-1;
    Ipv4 hop=dst;
    for(auto& row:lease.routes)if(row.prefixLen()>length&&(dst.v&row.mask.v)==row.net.v){
        length=row.prefixLen();hop=row.nextHop.v?row.nextHop:dst;
    }
    if(length>=0)ipOut(i,hop,packet);
}

void Router::installLease(int i,Ipv4 ip,int prefix,bool sync){
    auto& lease=wan.at(i);
    auto& client=lease.client;
    auto& port=ifaces[i];
    const bool changed=ip!=port.ip||prefix!=port.prefixLen;
    auto previous=std::move(lease.routes);
    lease.routes.clear();
    if(ip.v){
        auto add=[&](const DhcpRoute& row){
            lease.routes.push_back({row.network,Ipv4(maskBits(row.bits)),row.gateway,i,
                                    !row.gateway.v,port.leaseDistance,0,'H'});
        };
        if(!client.routes.empty()){
            for(const auto& row:client.routes)add(row);
        }else if(client.pendingGateway.v){
            DhcpRoute def{{},0,client.pendingGateway};
            if(def.reachable(ip,Ipv4(maskBits(prefix))))add(def);
        }
    }
    if(changed){
        // Never allow stale data awaiting ARP to cross onto a new access
        // network. A just-sent RELEASE can still be waiting for its MAC.
        decltype(port.arpPending) resolving;
        for(auto it=waiters.begin();it!=waiters.end();){
            if(it->ifIndex!=i){++it;continue;}
            if(!ip.v&&lease.released&&it->etherType==ETH_IPV4&&it->pkt.size()>=28&&
               it->pkt[9]==PROTO_UDP&&rd16(it->pkt.data()+20)==68&&rd16(it->pkt.data()+22)==67){
                auto d=DhcpPkt::parse(it->pkt.data()+28,it->pkt.size()-28);
                auto pending=port.arpPending.find(it->nextHop);
                if(d&&d->msgType()==DHCP_RELEASE&&pending!=port.arpPending.end()){
                    resolving.insert(*pending);++it;continue;
                }
            }
            it=waiters.erase(it);
        }
        port.arp.clear();
        assignIp(i,ip,prefix);
        port.arpPending=std::move(resolving);
    }
    auto same=[](const Route& l,const Route& r){
        return l.net==r.net&&l.mask==r.mask&&l.nextHop==r.nextHop&&l.distance==r.distance;
    };
    if(sync&&(changed||!std::equal(previous.begin(),previous.end(),lease.routes.begin(),lease.routes.end(),same)))
        refreshRoutingLinks();
}

bool Router::useDhcp(int i){
    if(!wanPort(i)||ifaces[i].helper.v)return false;
    auto [it,added]=wan.try_emplace(i);
    auto& w=it->second;
    if(!added){
        if(w.released)return leaseAction(i,true);
        if(w.client.usable())installLease(i,w.client.offered,w.client.prefixLen);
        syncWan();return true;
    }
    auto& c=w.client;
    c.now=[this]{return eng?eng->now():0;};
    c.send=[this,i](const DhcpPkt& msg){sendClient(i,msg);};
    c.acceptable=[this,i](Ipv4 ip,int bits){
        auto& w=wan.at(i);w.issue.clear();
        if(!ip.octet(0)||ip.octet(0)==127||ip.v>=0xe0000000U)return false;
        for(int j=0;j<int(ifaces.size());++j){
            auto& a=ifaces[j];
            if(j==i||!a.ip.v||!a.vrf.empty())continue;
            if(((a.ip.v^ip.v)&maskBits(std::min(bits,a.prefixLen)))==0){
                w.issue="DHCP · "+ip.str()+"/"+std::to_string(bits)+" пересекается с сетью "+ports[j]->name+
                        ". Измените подсеть или пул.";
                return false;
            }
        }
        return true;
    };
    c.applyConfig=[this,i](Ipv4 addr,Ipv4,int prefix,Ipv4,Ipv4){
        installLease(i,addr,prefix);
    };
    c.probe=[this,i](Ipv4 addr){arpSendRequest(i,addr);};
    c.announce=[this,i](Ipv4 addr,bool first){
        arpSendRequest(i,addr);
        if(!first||!eng)return;
        auto when=wan.at(i).client.requestedAt;
        eng->scheduleFor(this,2*SEC,[this,i,addr,when]{
            auto it=wan.find(i);if(it==wan.end())return;
            auto& c=it->second.client;
            if(c.usable()&&c.offered==addr&&c.requestedAt==when)arpSendRequest(i,addr);
        });
    };
    c.conflict=[this,i](Ipv4 addr){
        installLease(i,{},0);
        if(log)log("DHCP · "+addr.str()+" уже занят на "+ports[i]->name+". Отправлен DECLINE.\n");
    };
    c.reschedule=[this,i](Ns delay){
        if(!eng)return;
        // A map entry can be erased and the same interface reconfigured.
        // Look up by index and generation instead of retaining an iterator.
        auto token=wan.at(i).wake=++wanSerial;
        eng->scheduleFor(this,delay,[this,i,token]{
            auto it=wan.find(i);
            if(it==wan.end()||it->second.wake!=token||!it->second.active||it->second.released)return;
            if(!online(i)){syncWan();return;}
            it->second.client.tick();
        });
    };
    installLease(i,{},0,false);
    refreshRoutingLinks();
    return true;
}

void Router::syncWan(){
    for(auto& [i,lease]:wan){
        auto up=eng&&wanPort(i)&&online(i);
        auto link=up?ports[physical(i)]->link:nullptr;
        if(lease.active==up&&lease.link==link&&lease.vlan==ifaces[i].vlan)continue;
        lease.active=up;lease.link=link;lease.vlan=ifaces[i].vlan;lease.wake=0;
        lease.client.disconnect();lease.issue.clear();lease.released=false;
        installLease(i,{},0,false);
        if(up){
            lease.client.chaddr=ports[i]->mac;
            lease.client.start();
        }
    }
}

bool Router::leaseAction(int i,bool renew){
    auto it=wan.find(i);if(it==wan.end())return false;
    auto& lease=it->second;
    if(renew){
        if(!online(i))return false;
        lease.released=false;lease.issue.clear();
        if(!lease.active)syncWan();
        else if(lease.client.usable())lease.client.renew();
        else if(lease.client.state!=DhcpClient::State::Probing&&lease.client.state!=DhcpClient::State::Declined)
            lease.client.start();
    }else{
        lease.released=true;lease.issue.clear();lease.wake=0;
        lease.client.release();
        installLease(i,{},0);
    }
    return true;
}

bool Router::wanConflict(int i,const ArpPkt& arp){
    auto it=wan.find(i);
    if(it==wan.end()||ports[i]->mac==arp.sha)return false;
    auto& c=it->second.client;
    if(c.state==DhcpClient::State::Probing&&
       (arp.spa==c.offered||(!arp.spa.v&&arp.op==ArpPkt::REQUEST&&arp.tpa==c.offered))){
        decision="Конфликт DHCP · "+c.offered.str()+" занят. Отправляем DECLINE.";
        c.decline();return true;
    }
    if(c.usable()&&arp.spa==c.offered){
        decision="Другой MAC объявил наш адрес "+arp.spa.str()+".";
        c.defend();return true;
    }
    return false;
}

std::string Router::showLeases()const{
    const char* phases[]={"IDLE","SELECTING","REQUESTING","PROBING","BOUND","RENEWING","REBINDING","DECLINED","INIT-REBOOT"};
    if(wan.empty())return "На интерфейсах нет клиентов DHCP.\n";
    std::string out;
    for(const auto& [i,lease]:wan){
        auto& c=lease.client;
        auto remains=[&](Ns t){return std::to_string(t>c.time()?(t-c.time()+SEC-1)/SEC:0)+" с";};
        out+=ports[i]->name+"   "+(lease.active?phases[int(c.state)]:"DOWN")+"   AD "+std::to_string(ifaces[i].leaseDistance)+"\n";
        if(!lease.issue.empty())out+=lease.issue+"\n";
        if(c.state==DhcpClient::State::Probing)out+="  ARP "+c.offered.str()+"   "+std::to_string(c.probes)+"/3\n";
        if(!c.usable())continue;
        out+="  "+c.offered.str()+"/"+std::to_string(c.prefixLen)+"   сервер "+c.serverId.str()+
            (c.pendingDns.v?"   DNS "+c.pendingDns.str():"")+"\n";
        out+="  T1 "+remains(c.t1)+"   T2 "+remains(c.t2)+"   до окончания "+remains(c.leaseExpiry)+"\n";
        for(auto& row:lease.routes)out+="  "+row.net.str()+"/"+std::to_string(row.prefixLen())+
            (row.connected?" на линии":" через "+row.nextHop.str())+"\n";
    }
    return out;
}
} // namespace net
