// Router methods for first-hop redundancy. The only source of information
// about a peer is a validated packet delivered on this port. No topology scan.
using StandbyKey=std::pair<int,int>; // logical interface and group number
std::map<StandbyKey,hsrp::Group> standby;
int standbyPriority(const hsrp::Group& g)const{
    return std::max(0,g.priority-(g.track>=0&&!online(g.track)?g.decrement:0));
}
bool standbyUsable(int i,const hsrp::Group& g)const{
    if(!online(i)||!ifaces[i].vrf.empty()||!g.vip.v)return false;
    auto& in=ifaces[i];
    return in.ip.v&&in.ip!=g.vip&&in.prefixLen<=30&&((in.ip.v^g.vip.v)&in.mask.v)==0&&
        (g.vip.v&~in.mask.v)!=0&&(g.vip.v&~in.mask.v)!=~in.mask.v;
}
Mac standbyAddress(int i,Ipv4 address)const{
    if(standby.empty()||!address.v)return {};
    for(auto it=standby.lower_bound({i,0});it!=standby.end()&&it->first.first==i;++it){
        if(it->second.vip==address&&it->second.state==hsrp::Active&&standbyUsable(i,it->second))
            return hsrp::virtualMac(it->first.second);
    }
    return {};
}
bool standbyMac(int i,Mac a)const{
    if(standby.empty()||hsrp::virtualMac(a.b[5])!=a)return false;
    auto it=standby.find({i,a.b[5]});
    return it!=standby.end()&&it->second.state==hsrp::Active&&standbyUsable(i,it->second);
}
void sendStandby(StandbyKey key,hsrp::Group& g,hsrp::Op op){
    int i=key.first;
    if(!eng||!standbyUsable(i,g))return;
    hsrp::Packet packet{op,g.state,uint8_t(g.hello),uint8_t(g.hold),uint8_t(standbyPriority(g)),uint8_t(key.second),g.vip};
    Ipv4 dest(hsrp::allRouters);
    auto datagram=udpPacket(ifaces[i].ip,dest,hsrp::port,hsrp::port,packet.bytes());
    Mac source=(op==hsrp::Hello&&g.state==hsrp::Active)?hsrp::virtualMac(key.second):ports[i]->mac;
    sendLocalFrame(i,dest,PROTO_UDP,datagram,Mac{{1,0,94,0,0,2}},1,source);
    if(op==hsrp::Hello){
        g.advertised=packet.priority;
        g.nextHello=eng->now()+g.hello*SEC;
    }
}
void standbyState(StandbyKey key,hsrp::Group& g,hsrp::Role next){
    if(g.state==next)return;
    const auto now=eng->now();
    if((next==hsrp::Active||next==hsrp::Standby||g.state==hsrp::Active)&&log)
        log("HSRP "+ports[key.first]->name+" / "+std::to_string(key.second)+"   "+hsrp::roleName(g.state)+" -> "+hsrp::roleName(next));
    auto previous=g.state;
    g.state=next;g.lastChange=now;g.transitions++;
    auto me=ifaces[key.first].ip;
    if(previous==hsrp::Active)g.active=Ipv4();
    if(previous==hsrp::Standby)g.backup=Ipv4();
    if(next==hsrp::Active){
        g.active=me;g.activePriority=standbyPriority(g);g.activeUntil=0;
        if(g.backup==me)g.backup=Ipv4();
    }else if(next==hsrp::Standby){
        g.backup=me;g.backupPriority=standbyPriority(g);g.standbyUntil=0;
    }
    if(next==hsrp::Speak||next==hsrp::Standby||next==hsrp::Active)sendStandby(key,g,hsrp::Hello);
    if(next==hsrp::Active){
        // Move the virtual MAC entry on learning bridges without changing
        // the cached IP-to-MAC association on any host.
        ArpPkt ad;
        ad.op=ArpPkt::REPLY;ad.sha=hsrp::virtualMac(key.second);
        ad.spa=ad.tpa=g.vip;ad.tha=Mac::broadcast();
        Bytes data(ArpPkt::LEN);ad.write(data.data());
        ethSend(key.first,Mac::broadcast(),ETH_ARP,data.data(),data.size(),ad.sha);
    }
}
void standbyTick(){
    if(!eng)return;
    const auto now=eng->now();
    for(auto& [key,g]:standby){
        auto i=key.first;
        if(!powered||!standbyUsable(i,g)){g.restart();continue;}
        if(g.state!=hsrp::Initial&&g.source!=ifaces[i].ip)g.restart();
        if(g.state==hsrp::Initial){
            g.source=ifaces[i].ip;
            g.standbyUntil=g.activeUntil=now+g.hold*SEC;
            standbyState(key,g,hsrp::Listen);
        }
        if(now>=g.conflictUntil)g.disagreement=Ipv4();
        if(g.state!=hsrp::Active&&g.activeUntil&&now>=g.activeUntil){
            g.active=Ipv4();g.activePriority=0;
            if(g.state==hsrp::Standby)standbyState(key,g,hsrp::Active);
            else if(g.state==hsrp::Listen){
                g.activeUntil=g.standbyUntil=now+g.hold*SEC;
                standbyState(key,g,hsrp::Speak);
            }
        }
        if(g.standbyUntil&&now>=g.standbyUntil){
            g.backup=Ipv4();g.backupPriority=0;g.standbyUntil=0;
            if(g.state==hsrp::Listen){
                g.standbyUntil=now+g.hold*SEC;
                standbyState(key,g,hsrp::Speak);
            }else if(g.state==hsrp::Speak){
                standbyState(key,g,hsrp::Standby);
                if(!g.active.v&&now>=g.activeUntil)standbyState(key,g,hsrp::Active);
            }
        }
        if((g.state==hsrp::Standby||g.state==hsrp::Active||g.state==hsrp::Speak)&&
           (now>=g.nextHello||standbyPriority(g)!=g.advertised))
            sendStandby(key,g,hsrp::Hello);
    }
}
void receiveStandby(int i,Ipv4 src,const uint8_t* p,size_t n){
    auto msg=hsrp::Packet::parse(p,n);
    if(!eng||!msg||!src.v||src==ifaces[i].ip||((src.v^ifaces[i].ip.v)&ifaces[i].mask.v))return;
    StandbyKey key{i,msg->group};
    auto it=standby.find(key);if(it==standby.end())return;
    auto& g=it->second;
    if(!standbyUsable(i,g)||g.state==hsrp::Initial)return;
    auto now=eng->now();
    Ns expires=now+msg->hold*SEC;
    if(msg->vip!=g.vip){
        g.disagreement=msg->vip;g.conflictUntil=expires;
        decision="HSRP: у соседа другой виртуальный адрес для этой группы.";return;
    }
    int priority=standbyPriority(g);
    auto me=ifaces[i].ip;
    bool higher=msg->priority>priority||(msg->priority==priority&&me<src);
    decision="HSRP "+std::string(hsrp::opName(msg->op))+" от "+src.str()+", группа "+std::to_string(msg->group)+".";
    if(msg->op==hsrp::Resign){
        if(src!=g.active||g.state==hsrp::Active)return;
        g.active=Ipv4();g.activeUntil=now+g.hold*SEC;
        if(g.state==hsrp::Standby)standbyState(key,g,hsrp::Active);
        else if(g.state==hsrp::Listen){
            g.standbyUntil=g.activeUntil;standbyState(key,g,hsrp::Speak);
        }
    }else if(msg->op==hsrp::Coup){
        if(g.state==hsrp::Active&&higher){
            sendStandby(key,g,hsrp::Resign);
            g.standbyUntil=g.activeUntil=expires;
            standbyState(key,g,hsrp::Speak);
        }
    }else if(msg->role==hsrp::Active){
        if(!higher&&(g.state==hsrp::Active||g.preempt)){
            sendStandby(key,g,hsrp::Coup);
            if(g.state!=hsrp::Active)standbyState(key,g,hsrp::Active);
            return;
        }
        if(g.state==hsrp::Active){
            g.standbyUntil=expires;standbyState(key,g,hsrp::Speak);
        }
        g.active=src;g.activePriority=msg->priority;g.activeUntil=expires;
        if(g.backup==src)g.backup=Ipv4();
    }else if(msg->role==hsrp::Standby){
        if(higher||g.state==hsrp::Active){
            g.standbyUntil=expires;
            if(g.state==hsrp::Speak||g.state==hsrp::Standby)standbyState(key,g,hsrp::Listen);
            g.backup=src;g.backupPriority=msg->priority;
        }else if(g.state==hsrp::Listen){
            g.standbyUntil=expires;
            standbyState(key,g,hsrp::Speak);
        }else if(g.state==hsrp::Speak)standbyState(key,g,hsrp::Standby);
    }else if(msg->role==hsrp::Speak&&higher&&(g.state==hsrp::Speak||g.state==hsrp::Standby)){
        g.standbyUntil=expires;standbyState(key,g,hsrp::Listen);
    }
}
void configureStandby(int iface,int group,const hsrp::Group* candidate){
    StandbyKey key{iface,group};
    auto previous=standby.find(key);
    bool different=candidate==nullptr||previous==standby.end()||previous->second.vip!=candidate->vip;
    if(previous!=standby.end()&&different&&previous->second.state==hsrp::Active)sendStandby(key,previous->second,hsrp::Resign);
    if(candidate){
        auto next=*candidate;
        if(different)next.restart();
        else next.nextHello=0;
        standby[key]=next;
    }else standby.erase(key);
    refreshRoutingLinks();
}
