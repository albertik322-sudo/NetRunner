// Router methods for first-hop redundancy. The only source of information
// about a peer is a validated packet delivered on this port. No topology scan.
using StandbyKey=std::pair<int,int>; // logical interface and group number
std::map<StandbyKey,hsrp::Group> standby;
Ns standbyWake=0;
uint32_t standbyEpoch=0;
void standbyArm(){
    if(!eng||!powered)return;
    const auto now=eng->now();Ns due=0;
    auto consider=[&](Ns when){if(when>now&&(!due||when<due))due=when;};
    for(auto& [key,g]:standby){
        consider(g.mismatchUntil);consider(g.conflictUntil);
        consider(g.activeUntil);consider(g.standbyUntil);consider(g.preemptAt);
        if(g.state==hsrp::Speak||g.state==hsrp::Active||g.state==hsrp::Standby)consider(g.nextHello);
    }
    if(!due||(standbyWake&&standbyWake<=due&&standbyWake>now))return;
    standbyWake=due;auto ep=++standbyEpoch;
    eng->scheduleEpochFor(this,due-now,&standbyEpoch,ep,[this](){
        standbyWake=0;if(powered&&!standby.empty())standbyTick();
    });
}
// Independent, repeatable 0..5% jitter. Hello is early, hold never early.
Ns standbyJitter(StandbyKey key,hsrp::Group& g,Ns length){
    uint64_t seed=(uint64_t(g.source.v)<<32)^(uint64_t(key.second)<<24)^++g.serial;
    return phy::mix(seed)%(length/20+1);
}
int standbyPriority(const hsrp::Group& g)const{
    auto priority=g.priority;
    for(const auto& [port,decrement]:g.tracking)if(!online(port))priority-=decrement;
    return std::max(0,priority);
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
            return hsrp::virtualMac(it->first.second,ifaces[i].standbyVersion);
    }
    return {};
}
bool standbyMac(int i,Mac a)const{
    if(standby.empty())return false;
    auto version=ifaces[i].standbyVersion;
    int group=a.b[5]+(version==2?((a.b[4]&15)<<8):0);
    if(hsrp::virtualMac(group,version)!=a)return false;
    auto it=standby.find({i,group});
    return it!=standby.end()&&it->second.state==hsrp::Active&&standbyUsable(i,it->second);
}
void sendStandby(StandbyKey key,hsrp::Group& g,hsrp::Op op){
    int i=key.first;
    if(!eng||!standbyUsable(i,g))return;
    auto version=ifaces[i].standbyVersion;
    hsrp::Packet packet{op,g.state,g.periodMs(),g.lifetimeMs(),uint8_t(standbyPriority(g)),uint16_t(key.second),g.vip,version,ports[i]->mac};
    Ipv4 dest(hsrp::destination(version));
    auto data=packet.bytes();
    if(data.empty())return;
    auto datagram=udpPacket(ifaces[i].ip,dest,hsrp::port,hsrp::port,data);
    Mac source=(op==hsrp::Hello&&g.state==hsrp::Active)?hsrp::virtualMac(key.second,version):ports[i]->mac;
    sendLocalFrame(i,dest,PROTO_UDP,datagram,Mac{{1,0,94,0,0,uint8_t(dest.v)}},1,source,0xc0);
    if(op==hsrp::Hello){
        g.advertised=packet.priority;
        Ns period=g.periodNs();
        g.nextHello=eng->now()+period-standbyJitter(key,g,period);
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
    if(previous==hsrp::Active){g.active=Ipv4();g.activeId={};}
    if(previous==hsrp::Standby){g.backup=Ipv4();g.backupId={};}
    if(next==hsrp::Active){
        g.preemptAt=0;g.active=me;g.activeId=ports[key.first]->mac;g.activePriority=standbyPriority(g);g.activeUntil=0;
        if(g.backup==me){g.backup=Ipv4();g.backupId={};}
    }else if(next==hsrp::Standby){
        g.backup=me;g.backupId=ports[key.first]->mac;g.backupPriority=standbyPriority(g);g.standbyUntil=0;
    }
    if(next==hsrp::Speak||next==hsrp::Standby||next==hsrp::Active)sendStandby(key,g,hsrp::Hello);
    if(next==hsrp::Active){
        // Move the virtual MAC entry on learning bridges without changing
        // the cached IP-to-MAC association on any host.
        ArpPkt ad;
        ad.op=ArpPkt::REPLY;ad.sha=hsrp::virtualMac(key.second,ifaces[key.first].standbyVersion);
        ad.spa=ad.tpa=g.vip;ad.tha=Mac::broadcast();
        Bytes data(ArpPkt::LEN);ad.write(data.data());
        ethSend(key.first,Mac::broadcast(),ETH_ARP,data.data(),data.size(),ad.sha);
    }
}
void standbyPreempt(StandbyKey key,hsrp::Group& g){
    // A higher IP breaks an election tie but does not displace a healthy
    // active gateway of the same priority in the IOS profile.
    auto now=eng->now();
    if(!g.preempt||g.state==hsrp::Active||!g.active.v||g.activeUntil<=now||
       standbyPriority(g)<=g.activePriority){g.preemptAt=0;return;}
    if(!g.preemptAt)g.preemptAt=now+g.preemptDelay*SEC;
    if(now<g.preemptAt)return;
    sendStandby(key,g,hsrp::Coup);
    standbyState(key,g,hsrp::Active);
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
            g.standbyUntil=g.activeUntil=now+g.lifetimeNs();
            standbyState(key,g,hsrp::Listen);
        }
        if(now>=g.mismatchUntil)g.mismatch=Ipv4();
        if(now>=g.conflictUntil)g.disagreement=Ipv4();
        if(g.state!=hsrp::Active&&g.activeUntil&&now>=g.activeUntil){
            g.active=Ipv4();g.activeId={};g.activePriority=0;
            if(g.state==hsrp::Standby)standbyState(key,g,hsrp::Active);
            else if(g.state==hsrp::Listen){
                g.activeUntil=g.standbyUntil=now+g.lifetimeNs();
                standbyState(key,g,hsrp::Speak);
            }
        }
        if(g.standbyUntil&&now>=g.standbyUntil){
            g.backup=Ipv4();g.backupId={};g.backupPriority=0;g.standbyUntil=0;
            if(g.state==hsrp::Listen){
                g.standbyUntil=now+g.lifetimeNs();
                standbyState(key,g,hsrp::Speak);
            }else if(g.state==hsrp::Speak){
                standbyState(key,g,hsrp::Standby);
                if(!g.active.v&&now>=g.activeUntil)standbyState(key,g,hsrp::Active);
            }
        }
        standbyPreempt(key,g);
        if((g.state==hsrp::Standby||g.state==hsrp::Active||g.state==hsrp::Speak)&&
           (now>=g.nextHello||standbyPriority(g)!=g.advertised))
            sendStandby(key,g,hsrp::Hello);
    }
    standbyArm();
}
void receiveStandby(int i,Ipv4 src,Ipv4 dest,const uint8_t* p,size_t n){
    auto msg=hsrp::Packet::parse(p,n);
    if(!eng||!msg||dest.v!=hsrp::destination(msg->version)||!src.v||src==ifaces[i].ip||
       ((src.v^ifaces[i].ip.v)&ifaces[i].mask.v)||!(src.v&~ifaces[i].mask.v)||
       (src.v&~ifaces[i].mask.v)==~ifaces[i].mask.v)return;
    StandbyKey key{i,msg->group};
    auto it=standby.find(key);if(it==standby.end())return;
    auto& g=it->second;
    if(!standbyUsable(i,g)||g.state==hsrp::Initial)return;
    auto now=eng->now();
    const Ns lifetime=msg->op==hsrp::Hello?msg->holdMs*MS:g.lifetimeNs();
    if(msg->version!=ifaces[i].standbyVersion){
        // Visibility for diagnostics only. A different version never refreshes
        // a peer, election or preemption timer.
        if(msg->vip==g.vip&&msg->op==hsrp::Hello){
            g.mismatch=src;g.mismatchUntil=now+lifetime;standbyArm();
            decision="HSRP: у "+src.str()+" другая версия протокола.";
        }
        return;
    }
    Ns expires=now+lifetime+standbyJitter(key,g,lifetime);
    if(msg->vip!=g.vip){
        g.disagreement=msg->vip;g.conflictUntil=expires;standbyArm();
        decision="HSRP: у соседа другой виртуальный адрес для этой группы.";return;
    }
    int priority=standbyPriority(g);
    auto me=ifaces[i].ip;
    bool higher=msg->priority>priority||(msg->priority==priority&&me<src);
    decision="HSRP "+std::string(hsrp::opName(msg->op))+" от "+src.str()+", группа "+std::to_string(msg->group)+".";
    if(msg->op==hsrp::Resign){
        if(src!=g.active||g.state==hsrp::Active)return;
        g.active=Ipv4();g.activeId={};g.preemptAt=0;g.activeUntil=now+g.lifetimeNs();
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
        if(!higher&&g.state==hsrp::Active){
            sendStandby(key,g,hsrp::Coup);
            return;
        }
        if(g.state==hsrp::Active){
            sendStandby(key,g,hsrp::Resign);
            g.standbyUntil=expires;standbyState(key,g,hsrp::Speak);
        }
        if(g.active!=src)g.preemptAt=0;
        if(!g.explicitTimers){
            if(g.periodMs()!=msg->helloMs)g.nextHello=std::min(g.nextHello,now+msg->helloMs*MS);
            if(!g.backup.v&&g.standbyUntil>now&&g.lifetimeMs()!=msg->holdMs)
                g.standbyUntil=now+msg->holdMs*MS;
            g.learnedHello=msg->helloMs;g.learnedHold=msg->holdMs;
        }
        g.active=src;g.activeId=msg->identifier;g.activePriority=msg->priority;g.activeUntil=expires;
        if(g.backup==src){g.backup=Ipv4();g.backupId={};}
        standbyPreempt(key,g);
    }else if(msg->role==hsrp::Standby){
        if(higher||g.state==hsrp::Active){
            g.standbyUntil=expires;
            if(g.state==hsrp::Speak||g.state==hsrp::Standby)standbyState(key,g,hsrp::Listen);
            g.backup=src;g.backupId=msg->identifier;g.backupPriority=msg->priority;
        }else if(g.state==hsrp::Listen){
            g.standbyUntil=expires;
            standbyState(key,g,hsrp::Speak);
        }else if(g.state==hsrp::Speak)standbyState(key,g,hsrp::Standby);
    }else if(msg->role==hsrp::Speak&&higher&&(g.state==hsrp::Speak||g.state==hsrp::Standby)){
        g.standbyUntil=expires;standbyState(key,g,hsrp::Listen);
    }
    standbyArm();
}
bool standbyVersionAllowed(int i,int version,int replaced=-1)const{
    if(i<0||i>=int(ifaces.size())||ifaces[i].loopback||ifaces[i].gre||(version!=1&&version!=2))return false;
    if(version==1)for(const auto& [key,g]:standby)if(key.first==i&&key.second!=replaced&&
        (key.second>255||!hsrp::timers(1,g.helloMs,g.holdMs)))return false;
    return true;
}
bool setStandbyVersion(int i,int version,int replaced=-1){
    if(!standbyVersionAllowed(i,version,replaced))return false;
    if(ifaces[i].standbyVersion==version)return true;
    for(auto& [key,g]:standby)if(key.first==i){
        if(g.state==hsrp::Active)sendStandby(key,g,hsrp::Resign);
        g.restart();
    }
    ifaces[i].standbyVersion=uint8_t(version);
    if(replaced<0)refreshRoutingLinks(); // GUI applies the replacement in the same transaction.
    return true;
}
void configureStandby(int iface,int group,const hsrp::Group* candidate){
    StandbyKey key{iface,group};
    auto previous=standby.find(key);
    bool different=candidate==nullptr||previous==standby.end()||previous->second.vip!=candidate->vip;
    if(previous!=standby.end()&&different&&previous->second.state==hsrp::Active)sendStandby(key,previous->second,hsrp::Resign);
    if(candidate){
        auto next=*candidate;
        if(different)next.restart();
        else{
            if(eng&&next.lifetimeMs()!=previous->second.lifetimeMs()){
                if(!next.active.v)next.activeUntil=eng->now()+next.lifetimeNs();
                if(!next.backup.v)next.standbyUntil=eng->now()+next.lifetimeNs();
            }
            next.nextHello=0;
            if(previous->second.preempt!=next.preempt||previous->second.preemptDelay!=next.preemptDelay)
                next.preemptAt=0;
            if(previous->second.explicitTimers!=next.explicitTimers)next.learnedHello=next.learnedHold=0;
        }
        standby[key]=next;
    }else standby.erase(key);
    refreshRoutingLinks();
}
