// Switch ingress inspection. VLAN/trunk membership has already been checked.
// A dynamic binding is learned from a solicited, trusted DHCPACK on this VLAN.
struct LeaseBinding {
    Mac mac;
    Ipv4 ip;
    uint16_t vlan=0;
    Port* port=nullptr;
    Ns expires=0; // 0 = configured static entry
};
struct PendingLease { Port* port; uint32_t xid; Ns expires; };
struct GuardEvent {
    Ns when=0;
    std::string feature,port,detail;
    uint16_t vlan=0;
    uint64_t count=0;
};
struct GuardCount {uint64_t dhcp=0,dai=0,source=0,guard=0;};
bool snooping=false;
std::set<uint16_t> snoopVlans,inspectVlans;
std::map<uint64_t,LeaseBinding> bindings;
std::map<uint64_t,PendingLease> requests;
std::map<Port*,GuardCount> blocked;
std::deque<GuardEvent> guardLog;
bool snoops(uint16_t vlan)const{return snooping&&snoopVlans.count(vlan);}
void guardNote(std::string name,Port& p,uint16_t vlan,const std::string& detail){
    auto now=eng?eng->now():0;
    decision=name+" · "+p.name+". "+detail;
    if(!guardLog.empty()){
        auto& last=guardLog.back();
        if(last.port==p.name&&last.feature==name&&last.vlan==vlan&&last.detail==detail&&last.when+SEC>=now){
            last.when=now;++last.count;return;
        }
    }
    if(guardLog.size()>=64)guardLog.pop_front();
    guardLog.push_back({now,std::move(name),p.name,detail,vlan,1});
}
void expireBindings(bool restart=false,Port* reset=nullptr){
    auto now=eng?eng->now():0;
    if(restart){guardLog.clear();blocked.clear();}
    auto expired=[&](Port* p,Ns deadline,uint16_t vlan){
        return restart||deadline<=now||p==reset||!carrier(*p)||!snoops(vlan);
    };
    for(auto it=bindings.begin();it!=bindings.end();){
        auto& b=it->second;
        if(b.expires&&expired(b.port,b.expires,b.vlan))it=bindings.erase(it);else ++it;
    }
    for(auto it=requests.begin();it!=requests.end();){
        auto& req=it->second;
        if(expired(req.port,req.expires,uint16_t(it->first>>48)))it=requests.erase(it);else ++it;
    }
}
bool setBinding(Port* port,Mac mac,Ipv4 ip,uint16_t vlan,bool remove=false){
    if(!port||mac.isZero()||mac.isMulticast()||!ip.v||ip.v>=0xe0000000||!vlan||vlan>4094)return false;
    auto key=macKey(vlan,mac);
    if(remove){
        auto it=bindings.find(key);
        if(it==bindings.end()||it->second.expires||it->second.ip!=ip||it->second.port!=port)return false;
        bindings.erase(it);return true;
    }
    if(!bindings.count(key)&&bindings.size()>=4096)return false;
    for(auto& [other,b]:bindings)if(b.vlan==vlan&&b.ip==ip&&other!=key)return false;
    bindings[key]={mac,ip,vlan,port,0};return true;
}
bool bound(Port& p,uint16_t vlan,Mac mac,Ipv4 ip)const{
    auto it=bindings.find(macKey(vlan,mac));
    if(it==bindings.end())return false;
    auto& b=it->second;
    return b.port==&p&&b.ip==ip&&(!b.expires||(snoops(vlan)&&eng&&b.expires>eng->now()));
}
bool inspectDhcp(Port& p,uint16_t vlan,const EthHdr& eth,const DhcpPkt& dhcp,bool reply){
    auto& cfg=portCfg[&p];
    auto drop=[&](std::string reason){
        ++blocked[&p].dhcp;guardNote("DHCP Snooping",p,vlan,reason);return false;
    };
    if(reply&&!cfg.dhcpTrusted)return drop("Ответ DHCP с недоверенного порта отклонён.");
    if((reply&&dhcp.op!=2)||(!reply&&dhcp.op!=1)||dhcp.htype!=1||dhcp.hlen!=6||
       dhcp.chaddr.isMulticast()||dhcp.chaddr.isZero())return drop("Поля DHCP не соответствуют типу сообщения.");
    auto mac=dhcp.chaddr;
    auto key=macKey(vlan,mac);auto type=dhcp.msgType();
    Ns now=eng?eng->now():0;
    if(!reply){
        if(!cfg.dhcpTrusted&&(mac!=eth.src||dhcp.giaddr.v))return drop("Проверьте MAC клиента и адрес ретранслятора.");
        if(type==DHCP_RELEASE||type==DHCP_DECLINE){
            auto entry=bindings.find(key);
            if(entry!=bindings.end()&&entry->second.expires&&entry->second.port==&p)bindings.erase(entry);
            requests.erase(key);
        }else if(type==DHCP_REQUEST){
            if(requests.size()>=4096)expireBindings();
            if(requests.size()<4096||requests.count(key))requests[key]={&p,dhcp.xid,now+30*SEC};
        }
        return true;
    }
    if(type!=DHCP_ACK&&type!=DHCP_NAK)return true;
    auto req=requests.find(key);
    if(req==requests.end()||req->second.xid!=dhcp.xid||req->second.expires<=now||req->second.port==&p)
        return true; // trusted server, no local request to bind
    auto client=req->second.port;requests.erase(req);
    auto previous=bindings.find(key);
    if(previous!=bindings.end()&&!previous->second.expires)return true;
    if(type==DHCP_NAK){bindings.erase(key);return true;}
    auto lifetime=dhcp.opt(51);if(!lifetime||lifetime->size()!=4||!rd32(lifetime->data()))return true;
    auto addr=dhcp.yiaddr.v?dhcp.yiaddr:dhcp.ciaddr;
    if(!addr.v||addr.v>=0xe0000000||!carrier(*client))return true;
    if(bindings.size()>=4096)expireBindings();
    if(bindings.size()<4096||bindings.count(key))
        bindings[key]={mac,addr,vlan,client,now+Ns(rd32(lifetime->data()))*SEC};
    return true;
}
bool inspectIngress(Port& p,uint16_t vlan,const EthHdr& eth,uint16_t proto,const uint8_t* payload,size_t n){
    auto& cfg=portCfg[&p];
    if(proto==ETH_ARP){
        if(!inspectVlans.count(vlan)||cfg.arpTrusted)return true;
        auto arp=ArpPkt::parse(payload,n);
        if(arp&&arp->sha==eth.src&&(arp->op==1||arp->op==2)){
            if(!arp->spa.v&&arp->op==1&&arp->tpa.v&&eth.dst.isBroadcast())return true; // address probe
            if(bound(p,vlan,arp->sha,arp->spa))return true;
        }
        ++blocked[&p].dai;
        guardNote("DAI",p,vlan,arp?"Нет привязки "+arp->spa.str()+" к "+eth.src.str()+" на этом порту.":"Повреждён заголовок ARP.");
        return false;
    }
    if(proto!=ETH_IPV4||(!cfg.sourceGuard&&!snoops(vlan)))return true;
    auto ip=Ipv4Hdr::parse(payload,n);
    if(!ip||ip->totalLen>n||ip->totalLen<20)return false;
    if(ip->proto==PROTO_UDP&&ip->totalLen>=28){
        const auto udp=payload+20;uint16_t src=rd16(udp),dst=rd16(udp+2),size=rd16(udp+4);
        bool reply=src==67&&(dst==67||dst==68);
        if(reply||(src==68&&dst==67)){
            if(size<8||size>ip->totalLen-20||(ip->flagsFrag&0x3fff)||
               (rd16(udp+6)&&udpChecksum(ip->src,ip->dst,udp,size)))return false;
            auto msg=DhcpPkt::parse(udp+8,size-8);
            if(!msg)return false;
            if(snoops(vlan))return inspectDhcp(p,vlan,eth,*msg,reply);
            if(!reply&&msg->op==1)return true; // unbound client requests
        }
    }
    if(cfg.sourceGuard&&!bound(p,vlan,eth.src,ip->src)){
        ++blocked[&p].source;
        guardNote("IP Source Guard",p,vlan,"Адрес "+ip->src.str()+" не закреплён за "+eth.src.str()+" на этом порту.");
        return false;
    }
    return true;
}
