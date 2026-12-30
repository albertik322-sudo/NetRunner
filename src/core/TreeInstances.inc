// The switch owns the timers, never individual entries of extraTrees.
// A VLAN can disappear and be recreated while callbacks are queued.
uint32_t announceEpoch=0,stpEpoch=0,tcEpoch=0;
bool pendingHello=false;
Ns nextHello=0;
template<class F> void eachTree(F fn){
    fn(static_cast<TreeInstance&>(*this));
    for(auto& [_,s]:extraTrees)fn(s);
}
const TreeInstance* instance(uint16_t vlan)const{
    if(!perVlan||!vlan||vlan==1)return this;
    auto it=extraTrees.find(vlan);
    return it==extraTrees.end()?nullptr:&it->second;
}
bool treeMember(Port* p,uint16_t vlan)const{
    if(!vlan)return true;
    const auto& c=portCfg.at(p);
    if(c.mode==PortMode::Access)return c.accessVlan==vlan||c.voice==vlan;
    return c.trunkAllowed.empty()||c.trunkAllowed.count(vlan);
}
bool inconsistent(Port* p,uint16_t vlan)const{
    if(!vlan||inconsistencies.empty())return false;
    auto it=inconsistencies.find({p,vlan});
    return it!=inconsistencies.end()&&it->second>nowTree();
}
StpPortState portState(Port* p,uint16_t vlan)const{
    if(!stpEnabled)return StpPortState::Forwarding;
    auto s=instance(vlan);
    if(!s)return StpPortState::Disabled;
    auto it=s->stpState.find(p);
    return it==s->stpState.end()?StpPortState::Disabled:it->second;
}
// The overview shows the best usable state. A blocked VLAN must never hide
// an active path for another VLAN. Data forwarding always uses portState.
StpPortState overviewState(Port* p)const{
    if(!perVlan)return portState(p,1);
    auto state=portState(p,1);
    for(auto& [id,s]:extraTrees){
        if(state==StpPortState::Forwarding)break;
        auto it=s.stpState.find(p);
        if(it!=s.stpState.end())state=std::max(state,it->second);
    }
    return state;
}
void flushTree(uint16_t vlan){
    if(!vlan){macTable.clear();return;}
    auto i=macTable.lower_bound(uint64_t(vlan)<<48);
    while(i!=macTable.end()&&(i->first>>48)==vlan)i=macTable.erase(i);
}
void flushTreePort(const TreeInstance& s,Port* p){
    for(auto i=macTable.begin();i!=macTable.end();)
        if(i->second.port==p&&(!s.vid||s.vid==uint16_t(i->first>>48)))i=macTable.erase(i);else ++i;
}
void flushRapid(const TreeInstance& s,Port* source=nullptr){
    for(auto i=macTable.begin();i!=macTable.end();)
        if((!s.vid||s.vid==uint16_t(i->first>>48))&&i->second.port!=source&&!treeEdge(s,i->second.port))
            i=macTable.erase(i);
        else ++i;
}
Ns fdbAgeLimit(uint16_t vlan,Ns now)const{
    const auto* s=stpEnabled&&!rapid?instance(vlan):nullptr;
    return s&&s->changedUntil>now?std::min(agingTime,timer256(activeDelay(*s))):agingTime;
}
void forgetAll(Port* p){
    eachTree([&](TreeInstance& s){s.forget(p);});
    for(auto it=inconsistencies.begin();it!=inconsistencies.end();)
        if(it->first.first==p)it=inconsistencies.erase(it);else ++it;
}
void resetTrees(){
    ++announceEpoch;++stpEpoch;
    pendingHello=false;nextHello=0;
    extraTrees.clear();inconsistencies.clear();
    static_cast<TreeInstance&>(*this)=TreeInstance(perVlan?1:0);
    for(auto& pp:ports)stpState[pp.get()]=StpPortState::Disabled;
    macTable.clear();
}
void setTreeMode(bool fast,bool separate){
    if(rapid!=fast||perVlan!=separate){
        rapid=fast;perVlan=separate;
        resetTrees();
    }
    recompute();announceTree();
}
void updateTrees(){
    if(!perVlan)return;
    for(auto it=extraTrees.begin();it!=extraTrees.end();){
        if(!vlans.count(it->first)){
            flushTree(it->first);it=extraTrees.erase(it);
        }else ++it;
    }
    for(auto& [id,_]:vlans)if(id!=1)extraTrees.try_emplace(id,id);
}
void recompute(){
    if(!stpEnabled||!powered)return;
    updateTrees();
    eachTree([this](TreeInstance& s){recomputeTree(s);});
    if(clockActive)scheduleHello();
}
void requestTree(TreeInstance& s){
    if(!eng||!powered||!stpEnabled)return;
    s.notify=true;
    if(pendingHello)return;
    pendingHello=true;
    eng->scheduleEpochFor(this,1,&announceEpoch,announceEpoch,[this]{
        pendingHello=false;
        eachTree([this](TreeInstance& t){
            if(t.notify){t.notify=false;transmitTree(t,false);}
        });
    });
}
void announceTree(){eachTree([this](TreeInstance& s){requestTree(s);});}
void scheduleHello(){
    if(!eng||!powered||!stpEnabled)return;
    Ns due=0,now=eng->now();
    eachTree([&](TreeInstance& s){
        auto when=now+timer256(activeHello(s));
        if(s.tcnPending&&s.nextTcn>now)when=std::min(when,s.nextTcn);
        if(!s.helloDue||s.helloDue>when)s.helloDue=when;
        if(!due||s.helloDue<due)due=s.helloDue;
    });
    if(nextHello&&nextHello<=due)return;
    nextHello=due;
    auto ep=++stpEpoch;
    eng->scheduleEpochFor(this,std::max(now,due)-now,&stpEpoch,ep,[this]{
        nextHello=0;
        eachTree([this](TreeInstance& t){
            if(t.helloDue<=eng->now()){transmitTree(t,true);t.helloDue=0;}
        });
        scheduleHello();
    });
}
void stpTick(){
    if(!eng||!powered)return;
    controlTick();
    auto now=eng->now();
    for(auto i=macTable.begin();i!=macTable.end();){
        Ns age=fdbAgeLimit(uint16_t(i->first>>48),now);
        if(now-i->second.learnedAt>=age)i=macTable.erase(i);else ++i;
    }
    if(!requests.empty()||!bindings.empty())expireBindings();
    if(!stpEnabled)return;
    for(auto i=inconsistencies.begin();i!=inconsistencies.end();)
        if(now>=i->second)i=inconsistencies.erase(i);else ++i;
    updateTrees();
    eachTree([this](TreeInstance& s){tickTree(s);});
    scheduleHello();
}
void emitTree(const TreeInstance& s,Port* p,const l2::Bytes& bpdu){
    const auto& c=portCfg.at(p);
    bool trunk=c.mode==PortMode::Trunk;
    if(!perVlan||!trunk||s.vid==1){
        // An access link runs IEEE LLC for its data VLAN. The IEEE copy
        // on a trunk always represents VLAN 1, even on a different native.
        if(!perVlan||trunk||c.accessVlan==s.vid){
            l2::Bytes payload{0x42,0x42,3};
            payload.insert(payload.end(),bpdu.begin(),bpdu.end());
            sendFrame(*eng,*p,makeFrame(stpMulticast(),p->mac,uint16_t(payload.size()),payload));
        }
    }
    if(perVlan&&trunk)sendFrame(*eng,*p,l2::pvstFrame(p->mac,s.vid,c.nativeVlan,bpdu));
}
void conflictTree(Port* p,uint16_t local,uint16_t peer,bool type){
    // Leave unaffected VLANs up. Repeated conflicting BPDUs refresh the
    // hold; after fixing the configuration, normal STP reconverges.
    auto until=eng->now()+3*Ns(helloTimeS)*SEC;
    for(auto vid:{local,peer})if(vid){
        inconsistencies[{p,vid}]=until;
        flushTree(vid);
    }
    decision=std::string(type?"Type-inconsistent. ":"PVID-inconsistent. ")+p->name+
        " принял BPDU для VLAN "+std::to_string(peer)+" в VLAN "+std::to_string(local)+
        (type?". Сверьте режимы access и trunk.":". Сверьте native VLAN на обоих концах.");
    recompute();
}
bool treeInput(Port* physical,Port* p,const Frame& f,const EthHdr& eth){
    bool cisco=eth.dst==l2::pvst;
    if(!cisco&&eth.dst!=stpMulticast())return false;
    auto& c=portCfg.at(p);
    bool trunk=c.mode==PortMode::Trunk;
    uint16_t vlan=perVlan?(trunk?1:c.accessVlan):0;
    const uint8_t* body=f.data()+EthHdr::LEN;
    size_t n=f.size()-EthHdr::LEN;
    auto view=l2::PerVlan{};
    if(cisco){
        auto v=l2::parsePvst(eth,f);
        if(!v)return true;
        view=*v;
        body=view.bpdu;n=view.size;
        vlan=trunk?(view.tag?view.tag:c.nativeVlan):c.accessVlan;
    }else{
        if(eth.ethertype<7||eth.ethertype>1500||n<eth.ethertype||rd16(body)!=0x4242||body[2]!=3)return true;
        body+=3;n=eth.ethertype-3;
    }
    if(portCfg.at(physical).guard){
        ++blocked[physical].guard;
        guardNote("BPDU Guard",*physical,vlan,"На клиентском порту появился BPDU. Порт отключён.");
        disableGuard(physical,vlan,"bpduguard");return true;
    }
    // A common-tree bridge transports the Cisco multicast as VLAN data.
    if(cisco&&!perVlan)return false;
    if(!eng||!stpEnabled)return true;
    if(cisco){
        if(!trunk||vlan!=view.origin){
            conflictTree(p,vlan,view.origin,!trunk);return true;
        }
        // The extra VLAN 1 copy checks the PVID. Only the IEEE copy
        // participates in that instance's proposal and agreement.
        if(vlan==1)return true;
    }
    if(!treeMember(p,vlan)||inconsistent(p,vlan))return true;
    decision="BPDU обрабатывается локально для выбора дерева STP.";
    if(vlan<=1)receiveTree(*this,p,body,n);
    else if(auto it=extraTrees.find(vlan);it!=extraTrees.end())receiveTree(it->second,p,body,n);
    return true;
}
void receiveTree(Port* p,const uint8_t* body,size_t n){receiveTree(*this,p,body,n);}
