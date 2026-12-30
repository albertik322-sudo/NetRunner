// IEEE STP or RSTP for one independently elected tree. Both the common
// tree and each PVST+ instance use this code, including TCN and migration.
Ns nowTree()const{return eng?eng->now():0;}
static Ns timer256(uint16_t value){return Ns(value)*SEC/256;}
const StpBpdu* rootInfo(const TreeInstance& s)const{
    const auto it=s.bestBpdu.find(s.rootPort);
    return it==s.bestBpdu.end()?nullptr:&it->second;
}
uint16_t activeHello(const TreeInstance& s)const{return rootInfo(s)?rootInfo(s)->helloTime:uint16_t(helloTimeS*256);}
uint16_t activeDelay(const TreeInstance& s)const{return rootInfo(s)?rootInfo(s)->forwardDelay:uint16_t(forwardDelayS*256);}
uint16_t activeMaxAge(const TreeInstance& s)const{return rootInfo(s)?rootInfo(s)->maxAge:uint16_t(maxAgeS*256);}
bool rapidOn(const TreeInstance& s,Port* p)const{
    auto t=s.tree.find(p);
    return rapid&&(t==s.tree.end()||!t->second.legacy);
}
// On a shared segment we still speak RSTP, but cannot infer that a
// single neighbour's agreement makes the entire segment loop-free.
bool pointToPoint(const TreeInstance& s,Port* p)const{
    return rapidOn(s,p)&&!p->halfDuplex();
}
bool treeEdge(const TreeInstance& s,Port* p)const{
    const auto it=s.tree.find(p);
    return edge(p)||(portCfg.at(p).portfast&&(it==s.tree.end()||!it->second.received));
}
bool isDesignated(const TreeInstance& s,Port* p)const{
    auto it=s.bestBpdu.find(p);
    if(it==s.bestBpdu.end())return true;
    const auto& b=it->second;
    if(s.rootId!=b.rootId)return s.rootId<b.rootId;
    if(s.rootPathCost!=b.rootPathCost)return s.rootPathCost<b.rootPathCost;
    if(bridgeId(s.vid)!=b.bridgeId)return bridgeId(s.vid)<b.bridgeId;
    return uint16_t(0x8000|portId(p))<b.portId;
}
void transmitTree(TreeInstance& s,bool periodic){
    if(!eng||!powered||!stpEnabled)return;
    for(auto& pp:ports){
        auto p=pp.get();
        if(!carrier(*p)||logical(p)!=p||!treeMember(p,s.vid))continue;
        if(p==s.rootPort){
            if(s.tcnPending&&!rapidOn(s,p))sendTcn(s,p);
            else if(rapidOn(s,p)&&s.changedUntil>eng->now())sendBpdu(s,p);
        }else if(isDesignated(s,p)&&(periodic||!edge(p)||s.tree[p].ackPending)){
            if(!periodic||!s.rootPort||rapidOn(s,p))sendBpdu(s,p);
        }
    }
}
void topologyChanged(TreeInstance& s){
    if(!eng||!powered||!stpEnabled)return;
    // Classic STP ages entries at Forward Delay while the root signals TC.
    // Rapid STP invalidates paths immediately, preserving edge ports.
    if(rapid)flushRapid(s);
    ++s.topologyCount;s.lastTopology=eng->now();
    if(s.rootPort&&!rapidOn(s,s.rootPort)){
        if(!s.tcnPending)s.nextTcn=0;
        s.tcnPending=true;
    }
    else s.changedUntil=s.lastTopology+(rapid?timer256(activeHello(s))+SEC:timer256(activeMaxAge(s))+timer256(activeDelay(s)));
    requestTree(s);
}
void scheduleStateMachine(){
    if(!eng)return;
    clockActive=true;
    auto ep=++tcEpoch;
    eng->scheduleEpochFor(this,SEC,&tcEpoch,ep,[this]{stpTick();scheduleStateMachine();});
}
void expireTree(TreeInstance& s){
    const Ns now=nowTree();
    for(auto it=s.bestBpdu.begin();it!=s.bestBpdu.end();){
        auto p=it->first;
        auto& b=it->second;
        Ns ttl=timer256(b.maxAge-b.messageAge);
        if(rapidOn(s,p)&&b.version==2)ttl=std::min(ttl,3*timer256(b.helloTime));
        const bool disabled=!carrier(*p)||logical(p)!=p||!treeMember(p,s.vid);
        if(disabled||inconsistent(p,s.vid)||s.retired.count(b.rootId)||now-s.bpduAge[p]>=ttl){
            // Disabled ports still need the old role in forget() below.
            if(!disabled)s.tree.erase(p);
            s.bpduAge.erase(p);it=s.bestBpdu.erase(it);
        }else ++it;
    }
}
void forwardNow(TreeInstance& s,Port* p){
    if(s.stpState[p]==StpPortState::Forwarding)return;
    s.stpState[p]=StpPortState::Forwarding;s.stateSince[p]=nowTree();
    if(!treeEdge(s,p))topologyChanged(s);
    if(log)log(p->name+(s.vid?" VLAN "+std::to_string(s.vid):std::string())+" переходит в forwarding");
}
void tickTree(TreeInstance& s){
    Ns now=eng->now();
    recomputeTree(s);
    for(auto& pp:ports){
        auto p=pp.get();
        if(logical(p)!=p||!treeMember(p,s.vid)||inconsistent(p,s.vid))continue;
        // A failed proposal does not justify a forwarding shortcut. Fall back
        // to the root's listening and learning delays on a legacy segment.
        if(now-s.stateSince[p]<timer256(activeDelay(s)))continue;
        if(s.stpState[p]==StpPortState::Listening){
            s.stpState[p]=StpPortState::Learning;s.stateSince[p]=now;
        }else if(s.stpState[p]==StpPortState::Learning)forwardNow(s,p);
    }
    reflectMembers(s);
}
bool betterVia(const TreeInstance& s,Port* p,Port* other)const{
    const auto& a=s.bestBpdu.at(p);const auto& b=s.bestBpdu.at(other);
    if(a.rootId!=b.rootId)return a.rootId<b.rootId;
    auto pa=uint64_t(a.rootPathCost)+portCost(p,s.vid),pb=uint64_t(b.rootPathCost)+portCost(other,s.vid);
    if(pa!=pb)return pa<pb;
    if(a.bridgeId!=b.bridgeId)return a.bridgeId<b.bridgeId;
    if(a.portId!=b.portId)return a.portId<b.portId;
    return portId(p)<portId(other);
}
void recomputeTree(TreeInstance& s){
    if(!stpEnabled||!powered)return;
    for(auto i=s.retired.begin();i!=s.retired.end();)
        if(i->second<=nowTree())i=s.retired.erase(i);else ++i;
    auto local=bridgeId(s.vid);
    // In a ring an advertisement for our *previous* priority may come
    // back via the other side. Its MAC is ours, and that ID is no longer
    // valid. Only retire identities we actually used, for one Max Age.
    if(s.localId!=local){
        if(s.localId)s.retired[s.localId]=nowTree()+timer256(activeMaxAge(s));
        s.localId=local;s.retired.erase(local);
    }
    auto previous=s.rootPort;
    const auto oldId=s.rootId;
    const auto oldCost=s.rootPathCost;
    expireTree(s);
    Port* winner=nullptr;
    for(auto& [p,b]:s.bestBpdu)
        if(b.rootId<bridgeId(s.vid)&&b.bridgeId!=bridgeId(s.vid)&&(!winner||betterVia(s,p,winner)))winner=p;
    s.rootPort=winner;
    s.rootId=winner?s.bestBpdu.at(winner).rootId:bridgeId(s.vid);
    s.rootPathCost=winner?uint32_t(std::min<uint64_t>(UINT32_MAX,uint64_t(s.bestBpdu.at(winner).rootPathCost)+portCost(winner,s.vid))):0;
    const bool changed=oldId!=s.rootId||oldCost!=s.rootPathCost||previous!=winner;
    const bool promote=winner&&previous&&winner!=previous&&oldId==s.rootId&&
        s.stpState[winner]==StpPortState::Blocking&&pointToPoint(s,winner)&&s.bestBpdu.at(winner).version==2&&
        (!carrier(*previous)||!s.bestBpdu.count(previous)||
         (pointToPoint(s,previous)&&s.bestBpdu.at(previous).version==2));
    if(changed){
        s.tcnPending=false;
        if(rapid||!winner)requestTree(s);
    }
    for(auto& pp:ports){
        auto p=pp.get();
        auto& st=s.stpState[p];
        if(!carrier(*p)||logical(p)!=p||!treeMember(p,s.vid)){
            // A periodic tick can discover link loss without linksChanged().
            if(st!=StpPortState::Disabled&&!carrier(*p))flushTreePort(s,p);
            s.forget(p);continue;
        }
        if(inconsistent(p,s.vid)){
            st=StpPortState::Blocking;s.tree.erase(p);continue;
        }
        s.tree[p].classicTransit=!rapidOn(s,p)&&!treeEdge(s,p);
        if(changed){s.tree[p].proposed=false;s.tree[p].agreed=false;}
        if(p!=s.rootPort&&!isDesignated(s,p)){
            if(st==StpPortState::Forwarding||st==StpPortState::Learning){
                // A classic blocked uplink still has carrier. Keep its known
                // destinations until the accelerated ageing interval expires.
                if(rapid)flushTreePort(s,p);
                if(!rapidOn(s,p)&&!treeEdge(s,p))topologyChanged(s);
            }
            st=StpPortState::Blocking;s.stateSince[p]=nowTree();
            s.tree[p].proposed=false;continue;
        }
        // A designated port now owns the priority vector for its segment.
        // Never reuse a downstream neighbour's superseded advertisement
        // as a route to ourselves if the upstream link flaps again.
        if(p!=s.rootPort&&rapidOn(s,p)&&s.bestBpdu.count(p)){
            s.bestBpdu.erase(p);s.bpduAge.erase(p);
        }
        if(st==StpPortState::Disabled||st==StpPortState::Blocking){
            st=treeEdge(s,p)?StpPortState::Forwarding:StpPortState::Listening;
            s.stateSince[p]=nowTree();
            if(rapidOn(s,p)&&!treeEdge(s,p))requestTree(s);
        }
    }
    // A branch can disappear without any alternate entering Forwarding.
    // Send upstream on the elected path, or signal TC if we became root.
    if(s.lostForwarding){s.lostForwarding=false;topologyChanged(s);}
    // After a local restart the peer may already be forwarding. A
    // designated neighbour in that state no longer sends proposals.
    // Complete re-rooting only after synchronising our other ports.
    bool reroot=winner&&winner!=previous&&pointToPoint(s,winner)&&
        s.bestBpdu.at(winner).version==2&&s.bestBpdu.at(winner).forward&&
        s.stpState.at(winner)!=StpPortState::Forwarding;
    if(reroot&&!promote)syncTree(s,winner);
    if(promote){
        // A live previous uplink may now advertise an inferior vector
        // after losing *its* root port. Break any old forwarding path
        // before asking the downstream designated ports to agree again.
        if(carrier(*previous))syncTree(s,winner);
        else forwardNow(s,winner);
    }
    reflectMembers(s);
}
bool canSendTree(TreeInstance& s,Port* p){
    if(!eng||!powered||!carrier(*p)||logical(p)!=p||!treeMember(p,s.vid))return false;
    auto& t=s.tree[p];
    if(eng->now()-t.holdStart>=SEC){t.sent=0;t.holdStart=eng->now();}
    if(t.sent>=6)return false; // per-port TxHoldCount
    ++t.sent;return true;
}
void sendTcn(TreeInstance& s,Port* p){
    // A regular root BPDU can cross our TCN on a full-duplex link.
    // Retry an unacknowledged TCN only after a complete Hello interval.
    if(nowTree()<s.nextTcn||!canSendTree(s,p))return;
    s.nextTcn=eng->now()+timer256(activeHello(s));
    emitTree(s,p,{0,0,0,0x80});
}
void sendBpdu(TreeInstance& s,Port* p,bool agreement=false){
    if(!canSendTree(s,p))return;
    StpBpdu b;
    b.tc=eng->now()<s.changedUntil;b.tcAck=s.tree[p].ackPending;
    b.rootId=s.rootId;b.rootPathCost=s.rootPathCost;b.bridgeId=bridgeId(s.vid);
    b.portId=uint16_t(0x8000|portId(p));
    if(rapidOn(s,p)){
        auto& t=s.tree[p];b.version=2;b.type=2;
        b.role=p==s.rootPort?2:isDesignated(s,p)?3:1;
        b.forward=s.stpState[p]==StpPortState::Forwarding;
        b.learn=b.forward||s.stpState[p]==StpPortState::Learning;
        b.agreement=agreement;
        b.proposal=!p->halfDuplex()&&b.role==3&&!agreement&&!b.forward&&!treeEdge(s,p)&&!inconsistent(p,s.vid);
        if(b.proposal){t.proposed=true;t.proposalRoot=s.rootId;t.proposalCost=s.rootPathCost;}
    }
    b.maxAge=activeMaxAge(s);b.helloTime=activeHello(s);b.forwardDelay=activeDelay(s);
    if(auto r=rootInfo(s)){
        uint64_t age=uint64_t(r->messageAge)+256;
        if(!rapidOn(s,p))age+=(eng->now()-s.bpduAge[s.rootPort])*256/SEC;
        if(age>=b.maxAge)return;
        b.messageAge=uint16_t(age);
    }
    std::vector<uint8_t> body;
    b.write(body);
    if(b.version==2)body.push_back(0);
    s.tree[p].ackPending=false;
    emitTree(s,p,body);
}
void syncTree(TreeInstance& s,Port* incoming){
    // Before granting a new proposed path, discard the other designated
    // non-edge segments. Their own agreement reopens them downstream.
    for(auto& pp:ports){
        auto p=pp.get();
        if(p==incoming||!carrier(*p)||logical(p)!=p||!treeMember(p,s.vid)||treeEdge(s,p)||!isDesignated(s,p))continue;
        if(s.stpState[p]!=StpPortState::Forwarding&&s.stpState[p]!=StpPortState::Learning)continue;
        s.tree[p].proposed=s.tree[p].agreed=false;
        flushTreePort(s,p);
        s.stpState[p]=StpPortState::Listening;s.stateSince[p]=nowTree();
    }
    forwardNow(s,incoming);reflectMembers(s);requestTree(s);
}
void receiveTree(TreeInstance& s,Port* p,const uint8_t* body,size_t n){
    if(!stpEnabled||!eng||n<4||rd16(body))return;
    // A legacy neighbour receives only 802.1D on this segment.
    if(!body[2]&&body[3]==0x80){
        if(p!=s.rootPort&&isDesignated(s,p)){
            s.tree[p].legacy=true;s.tree[p].ackPending=true;topologyChanged(s);
            decision="STP. Получено извещение об изменении топологии, отправлено подтверждение.";
        }
        return;
    }
    auto data=StpBpdu::parse(body,n);
    if(!data)return;
    const auto& b=*data;
    if(!((b.version==0&&b.type==0)||(b.version==2&&b.type==2&&n>=36&&body[35]==0))||
       !b.helloTime||!b.forwardDelay||b.messageAge>=b.maxAge||!b.maxAge)return;
    s.tree[p].received=true;
    if(b.version==0)s.tree[p].legacy=true;
    const bool fast=rapidOn(s,p)&&b.version==2;
    if(b.tc&&fast){
        flushRapid(s,p);
        if(eng->now()>=s.changedUntil){s.changedUntil=eng->now()+timer256(activeHello(s))+SEC;requestTree(s);}
    }
    if(b.tcAck&&p==s.rootPort)s.tcnPending=false;
    if(fast&&b.role!=3){
        auto& t=s.tree[p];
        if(!p->halfDuplex()&&b.agreement&&t.proposed&&(b.role==1||b.role==2)&&b.rootId==s.rootId&&s.rootId==t.proposalRoot&&
            t.proposalCost==s.rootPathCost&&b.bridgeId!=bridgeId(s.vid)&&p!=s.rootPort&&isDesignated(s,p)){
            t.agreed=true;t.proposed=false;forwardNow(s,p);reflectMembers(s);
            decision="RSTP. Получено согласие, назначенный порт начал пересылку.";
        }
        return;
    }
    if(!s.retired.empty()){
        auto old=s.retired.find(b.rootId);
        if(old!=s.retired.end()&&old->second>nowTree()){
            if(p!=s.rootPort&&isDesignated(s,p))sendBpdu(s,p);
            decision="STP. У соседа ещё хранится прежний приоритет этого моста.";
            return;
        }
    }
    // A root or alternate port never advertises a path for its neighbour.
    if(b.version==2&&b.role!=3)return;
    const bool newVector=!s.bestBpdu.count(p)||s.bestBpdu.at(p).rootId!=b.rootId||
        s.bestBpdu.at(p).rootPathCost!=b.rootPathCost||s.bestBpdu.at(p).bridgeId!=b.bridgeId||
        s.bestBpdu.at(p).portId!=b.portId;
    s.bestBpdu[p]=b;s.bpduAge[p]=eng->now();recomputeTree(s);
    // Only the root runs the TC interval. A downstream 802.1D bridge
    // follows the TC bit on each accepted root-port configuration BPDU.
    if(!rapid&&p==s.rootPort)
        s.changedUntil=b.tc?eng->now()+timer256(b.maxAge)+timer256(b.forwardDelay):0;
    if(fast&&!p->halfDuplex()&&b.proposal&&s.rootId==b.rootId){
        if(p==s.rootPort){
            if(s.stpState[p]!=StpPortState::Forwarding||newVector)syncTree(s,p);
            sendBpdu(s,p,true);
            decision="RSTP. Корневой порт синхронизирован, отправлено согласие.";
        }else if(s.stpState[p]==StpPortState::Blocking)sendBpdu(s,p,true);
    }else if(p==s.rootPort&&!fast){
        // A classic designated bridge relays fresh root information.
        transmitTree(s,true /* rapid periodic ports */);
        for(auto& pp:ports)if(pp.get()!=s.rootPort&&!rapidOn(s,pp.get())&&isDesignated(s,pp.get()))sendBpdu(s,pp.get());
    }else if(newVector&&p!=s.rootPort&&isDesignated(s,p))sendBpdu(s,p);
}
