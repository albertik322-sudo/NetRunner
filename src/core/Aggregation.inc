// Included inside SwitchL2. An aggregate presents one logical port to STP,
// MAC learning and replication. Packets still travel over real member links.
struct Member {
    l2::Endpoint peer;
    Ns expires=0;
    bool matched=false,expired=false,pending=false;
    bool synced=false,collecting=false,distributing=false,standby=false;
    Ns alarm=0,waitUntil=0,nextChannel=0,txWindow=0,lastChannel=0;
    unsigned sent=0;
    uint64_t tx=0,rx=0,timeouts=0;
    void detach(){
        matched=expired=pending=synced=collecting=distributing=standby=false;
        expires=alarm=waitUntil=nextChannel=txWindow=lastChannel=0;sent=0;peer={};
    }
    Port* primary=nullptr;
    unsigned remoteMode=0;
    Ns dtpUntil=0, nextDtp=0;
    Ns vtpRetry=0;
    unsigned vtpAttempts=0;
    Ns rateSince=0;
    uint64_t broadcasts=0,drops=0;
};
std::map<Port*, Member> members;

struct Advertisement {
    uint32_t revision=0;
    uint8_t expected=0,received=0;
    Ns expires=0;
    l2::VlanSet vlans;
};
std::map<Port*, Advertisement> pendingVtp;
std::set<Port*> vtpPorts;
std::string vtpDomain,vtpMode="transparent";
uint32_t vtpRevision=0;
Ns nextVtp=0;
bool hasBundles=false;
uint16_t systemPriority=32768;
std::map<uint16_t,unsigned> minimumLinks,maximumLinks;
unsigned maximum(uint16_t group)const{
    auto entry=maximumLinks.find(group);return entry==maximumLinks.end()?8:entry->second;
}
unsigned minimum(uint16_t group)const{
    auto entry=minimumLinks.find(group);return entry==minimumLinks.end()?1:entry->second;
}
uint64_t aggregateRate(Port* p)const{
    if(!hasBundles||!portCfg.at(p).group||!members.at(p).primary)return p->negotiated();
    uint64_t sum=0;
    for(auto& [other,m]:members)if(m.primary==members.at(p).primary&&carrier(*other))sum+=other->negotiated();
    return sum?sum:p->negotiated();
}
static bool ieee(const std::string& mode){return mode=="active"||mode=="passive";}
static bool initiate(const std::string& mode){return mode=="active"||mode=="desirable";}
static std::string protocol(const std::string& mode){
    return mode=="on"?"on":ieee(mode)?"LACP":"PAgP";
}
bool compatible(Port* a,Port* b,const PortCfg& x,const PortCfg& y) const{
    return a->negotiated()==b->negotiated() && a->halfDuplex()==b->halfDuplex() && x.dynamic==y.dynamic && x.mode==y.mode &&
        x.accessVlan==y.accessVlan && x.nativeVlan==y.nativeVlan &&
        x.trunkAllowed==y.trunkAllowed && x.voice==y.voice &&
        protocol(x.channelMode)==protocol(y.channelMode);
}
bool validMember(Port* p,const PortCfg& nc)const{
    if(!nc.group)return true;
    if(nc.secure || p->radio || nc.group>64 ||
       !(nc.channelMode=="on"||ieee(nc.channelMode)||nc.channelMode=="desirable"||nc.channelMode=="auto"))return false;
    int count=1;
    for(auto& [b,c]:portCfg)if(b!=p && c.group==nc.group) {
        if(++count>8||!compatible(p,b,nc,c))return false;
    }
    return true;
}
bool selected(Port* p) const {
    return !hasBundles||!portCfg.at(p).group||members.at(p).primary;
}
Port* logical(Port* p) const {
    return hasBundles&&portCfg.at(p).group?members.at(p).primary:p;
}
Port* outputMember(Port* p,const Frame& f) const {
    if(!hasBundles||!portCfg.at(p).group)return p;
    std::array<Port*,8> choices{};
    size_t n=0;
    for(auto& pp:ports)if(members.at(pp.get()).primary==p && carrier(*pp) && n<choices.size())choices[n++]=pp.get();
    // MAC-pair hash is invariant within a conversation. Each frame is sent once.
    uint32_t hash=0;
    for(size_t i=0;i<12 && i<f.size();++i)hash=(hash*33u)^f.data()[i];
    return n?choices[hash%n]:nullptr;
}
void copyTreeState(Port* old, Port* current){
    if(old==current||!old||!current)return;
    eachTree([&](TreeInstance& s){
        s.stpState[current]=s.stpState[old];s.stateSince[current]=s.stateSince[old];
        if(s.bestBpdu.count(old)){s.bestBpdu[current]=s.bestBpdu[old];s.bpduAge[current]=s.bpduAge[old];}
        if(s.tree.count(old)){s.tree[current]=s.tree.at(old);s.tree.erase(old);}
        if(s.rootPort==old)s.rootPort=current;
    });
}
// Entries are learned on the logical port. A change of bundle leader does
// not relearn the address or extend its age. A null destination means the
// path is gone. Keeping the same port rechecks its VLAN membership.
void moveLearned(Port* previous,Port* current){
    if(!previous)return;
    for(auto it=macTable.begin();it!=macTable.end();){
        if(it->second.port!=previous){++it;continue;}
        if(!current||!treeMember(current,uint16_t(it->first>>48)))it=macTable.erase(it);
        else{it->second.port=current;++it;}
    }
}
// Selection is independent of collecting and distributing. A member must see
// its own identity in the partner TLV before it can synchronize. Never merge
// different system/key pairs or two copies of the same partner port.
bool regroup() {
    bool changed=false;
    std::map<unsigned,Port*> leaders,previous,ready;
    std::map<unsigned,std::set<uint16_t>> remotePorts;
    std::map<unsigned,unsigned> usable;
    std::map<uint16_t,std::vector<Port*>> candidates;
    for(auto& pp:ports){
        Port* p=pp.get();auto& c=portCfg[p];auto& m=members[p];
        if(!c.group)continue;
        if(m.primary)previous[c.group]=m.primary;
        bool fixed=c.channelMode=="on";
        bool accept=carrier(*p)&&(!ieee(c.channelMode)||!p->halfDuplex())&&(fixed||(!m.expired&&m.matched));
        if(accept){
            auto& first=leaders[c.group];
            if(first){
                const auto& peer=members[first].peer;
                accept=compatible(p,first,c,portCfg[first])&&(fixed||
                    (m.peer.system==peer.system&&m.peer.key==peer.key&&m.peer.systemPriority==peer.systemPriority));
            }else first=p;
            if(accept&&!fixed)accept=remotePorts[c.group].insert(m.peer.port).second;
        }
        if(accept)candidates[c.group].push_back(p);
    }
    std::set<Port*> chosen,reserve;
    for(auto& [group,pool]:candidates){
        unsigned limit=maximum(group);
        if(pool.size()>limit&&ieee(portCfg.at(pool.front()).channelMode)){
            auto local=actorOn(pool.front()),peer=members.at(pool.front()).peer;
            bool control=std::tie(local.systemPriority,local.system)<std::tie(peer.systemPriority,peer.system);
            auto key=[&](Port* p){
                auto end=control?actorOn(p):members.at(p).peer;
                return std::make_pair(end.portPriority,end.port);
            };
            std::stable_sort(pool.begin(),pool.end(),[&](Port* a,Port* b){return key(a)<key(b);});
        }
        for(unsigned i=0;i<pool.size();++i)(i<limit?chosen:reserve).insert(pool[i]);
    }
    for(auto& pp:ports){
        auto p=pp.get();auto& c=portCfg[p];auto& m=members[p];
        bool lacp=ieee(c.channelMode),fixed=c.channelMode=="on";
        m.standby=reserve.count(p);
        bool synced=chosen.count(p)&&(!lacp||nowTree()>=m.waitUntil);
        bool collect=synced&&(!lacp||(m.peer.flags&8));
        bool distribute=collect&&(!lacp||(m.peer.flags&16));
        if(m.synced!=synced||m.collecting!=collect||m.distributing!=distribute){
            m.synced=synced;m.collecting=collect;m.distributing=distribute;
            if(!fixed){m.pending=true;armChannel(p);}
        }
        if(distribute){
            if(!ready.count(c.group))ready[c.group]=p;
            ++usable[c.group];
        }
    }
    for(auto& [g,p]:ready){
        if(usable[g]<minimum(uint16_t(g)))p=nullptr;
        if(previous.count(g))copyTreeState(previous[g],p);
    }
    for(auto& pp:ports){
        auto p=pp.get();auto& c=portCfg[p];auto& m=members[p];
        Port* root=c.group&&m.distributing&&ready.count(c.group)?ready.at(c.group):nullptr;
        if(root==m.primary)continue;
        changed=true;m.primary=root;
        if(!root || root!=p || !previous.count(c.group)){
            forgetAll(p);
        }
    }
    if(changed&&!macTable.empty())for(auto& [group,old]:previous){
        auto it=ready.find(group);
        Port* current=it==ready.end()?nullptr:it->second;
        if(old!=current)moveLearned(old,current);
    }
    return changed;
}
void setLimits(uint16_t group,unsigned low,unsigned high){
    if(low<=1)minimumLinks.erase(group);else minimumLinks[group]=low;
    if(high>=8)maximumLinks.erase(group);else maximumLinks[group]=high;
    if(regroup())recompute();
}
void setSystemPriority(uint16_t priority){
    if(priority==systemPriority)return;
    systemPriority=priority;
    for(auto& [p,c]:portCfg)if(c.group&&ieee(c.channelMode))members[p].detach();
    if(regroup())recompute();
}
void reflectMembers(TreeInstance& s){
    if(!hasBundles)return;
    for(auto& [p,m]:members)if(m.primary&&p!=m.primary)s.stpState[p]=s.stpState[m.primary];
}
void setPortConfig(Port* p,const PortCfg& cfg){
    auto old=portCfg[p];
    auto path=logical(p);
    if(cfg.group!=old.group){
        // Other members can still represent the old channel in regroup().
        if(!old.group||std::none_of(members.begin(),members.end(),[&](const auto& member){
            return member.first!=p&&member.second.primary==path&&portCfg.at(member.first).group==old.group;
        }))moveLearned(path,nullptr);
        members[p].primary=nullptr;
    }
    if(cfg.group!=old.group||cfg.channelMode!=old.channelMode){
        members[p].detach();
    }else if(cfg.group&&ieee(cfg.channelMode)&&(cfg.lacpFast!=old.lacpFast||cfg.lacpPriority!=old.lacpPriority)){
        auto& m=members[p];
        if(cfg.lacpPriority!=old.lacpPriority)m.detach();
        else if(m.peer.present()&&!m.expired)m.expires=nowTree()+(cfg.lacpFast?3:90)*SEC;
        m.pending=true;m.alarm=0;
    }
    if(cfg.dynamic!=old.dynamic||cfg.mode!=old.mode||cfg.nonegotiate!=old.nonegotiate){
        members[p].nextDtp=members[p].dtpUntil=members[p].remoteMode=0;
        nextVtp=0;
    }
    portCfg[p]=cfg;
    if(cfg.secure!=old.secure||(cfg.secure&&cfg.learned!=old.learned))moveLearned(path,nullptr);
    else if(cfg.mode!=old.mode||cfg.accessVlan!=old.accessVlan||cfg.voice!=old.voice||
            cfg.nativeVlan!=old.nativeVlan||cfg.trunkAllowed!=old.trunkAllowed)
        moveLearned(logical(p),logical(p));
    if(old.group&&(old.group!=cfg.group||!ieee(cfg.channelMode))&&
       std::none_of(portCfg.begin(),portCfg.end(),[&](auto& it){return it.second.group==old.group&&ieee(it.second.channelMode);})){
        minimumLinks.erase(old.group);maximumLinks.erase(old.group);
    }
    if((!bindings.empty()||!requests.empty())&&(cfg.mode!=old.mode||cfg.accessVlan!=old.accessVlan||cfg.group!=old.group||
        cfg.trunkAllowed!=old.trunkAllowed||cfg.nativeVlan!=old.nativeVlan))expireBindings(false,p);
    if(eng&&!clockActive &&(cfg.group||cfg.mode==PortMode::Trunk||!cfg.dynamic.empty()))scheduleStateMachine();
    if(cfg.group||hasBundles){
        hasBundles=true;regroup();
        hasBundles=std::any_of(portCfg.begin(),portCfg.end(),[](auto& pc){return pc.second.group!=0;});
    }
    recompute();
}
uint16_t portId(Port* p)const{
    for(size_t i=0;i<ports.size();++i)if(ports[i].get()==p)return uint16_t(i+1);
    return 0;
}
l2::Endpoint actorOn(Port* p)const{
    const auto& c=portCfg.at(p);const auto& m=members.at(p);
    bool active=initiate(c.channelMode);
    if(!ieee(c.channelMode))return {ports[0]->mac,c.group,portId(p),uint8_t((active?0:2)|(m.synced?5:0))};
    uint8_t flags=4|(active?1:0)|(c.lacpFast?2:0)|(m.synced?8:0)|(m.collecting?16:0)|(m.distributing?32:0)
                   |(!m.peer.present()?64:0)|(m.expired?128:0);
    return {ports[0]->mac,c.group,portId(p),flags,systemPriority,c.lacpPriority};
}
bool canInitiate(const PortCfg& c,const Member& m) const{
    return initiate(c.channelMode)||(m.peer.present()&&(ieee(c.channelMode)?(m.peer.flags&1):!(m.peer.flags&2)));
}
Ns channelInterval(const PortCfg& c,const Member& m)const{
    if(!m.peer.present()||m.expired)return SEC;
    // The local timeout bit asks the *other end* to send faster.
    if(ieee(c.channelMode))return (m.peer.flags&2)?SEC:30*SEC;
    return m.synced&&(m.peer.flags&1)?30*SEC:SEC;
}
void armChannel(Port* p){
    auto& c=portCfg[p];auto& m=members[p];
    if(!eng||!powered||!carrier(*p)||!c.group||c.channelMode=="on"||(ieee(c.channelMode)&&p->halfDuplex()))return;
    Ns now=eng->now(),when=m.expires;
    auto first=[&](Ns t){if(t&&(!when||t<when))when=t;};
    if(m.waitUntil>now)first(m.waitUntil);
    if(canInitiate(c,m)){
        Ns due=m.pending||!m.nextChannel?now+1:m.nextChannel;
        if(ieee(c.channelMode)&&m.sent>=3)due=std::max(due,m.txWindow+SEC);
        first(due);
    }
    if(!when)return;
    when=std::max(now+1,when);
    if(m.alarm&&m.alarm<=when)return;
    m.alarm=when;
    eng->scheduleFor(this,when-now,[this,p,when]{
        auto i=members.find(p);if(i==members.end()||i->second.alarm!=when)return;
        i->second.alarm=0;channelTick(p);
    });
}
void channelTick(Port* p){
    auto& c=portCfg[p];auto& m=members[p];
    if(!eng||!powered||!carrier(*p)||!c.group||c.channelMode=="on"||(ieee(c.channelMode)&&p->halfDuplex()))return;
    const auto now=eng->now();const bool lacp=ieee(c.channelMode);
    if(m.expires&&now>=m.expires){
        if(lacp&&!m.expired){
            // Expired clears partner synchronization immediately and requests
            // fast PDUs. Only a second timeout defaults the partner identity.
            m.expired=true;m.matched=false;m.peer.flags=(m.peer.flags&~0x38)|2;
            m.waitUntil=0;m.expires=now+3*SEC;m.pending=true;++m.timeouts;
        }else{
            if(!lacp)++m.timeouts;
            m.detach();
        }
        if(regroup())recompute();
    }
    if(m.waitUntil&&now>=m.waitUntil){m.waitUntil=0;if(regroup())recompute();}
    if(now>=m.txWindow+SEC){m.txWindow=now;m.sent=0;}
    if(canInitiate(c,m)&&(m.pending||now>=m.nextChannel)&&(!lacp||m.sent<3)){
        l2::Exchange x{actorOn(p),m.peer};
        sendFrame(*eng,*p,x.encode(p->mac,lacp));++m.sent;++m.tx;
        m.nextChannel=now+channelInterval(c,m);m.pending=false;
    }
    armChannel(p);
}
void receiveChannel(Port* p,l2::View view){
    auto& c=portCfg[p];auto& m=members[p];
    decision="Для объединения портов настройте один протокол на обоих концах.";
    const bool lacp=ieee(c.channelMode);
    if(!eng||!c.group||c.channelMode=="on"||(view.pid==l2::lacp)!=lacp)return;
    if(lacp&&p->halfDuplex()){decision="Для LACP включите полный дуплекс на обоих концах линии.";return;}
    auto msg=l2::Exchange::decode(view);
    if(!msg||!msg->actor.present()||msg->actor.system==ports[0]->mac){decision="Некорректный партнёр EtherChannel.";return;}
    auto& remote=msg->actor;auto identity=actorOn(p);
    if(!initiate(c.channelMode)&&!(lacp?(remote.flags&1):!(remote.flags&2)))return;
    auto now=eng->now();
    bool match=msg->partner.same(identity)&&(!lacp||(remote.flags&4));
    bool newPeer=!m.peer.same(remote)||m.expired;
    if(newPeer&&lacp)m.waitUntil=now+2*SEC;
    bool reply=newPeer||m.matched!=match||m.peer.flags!=remote.flags||
               (lacp&&((msg->partner.flags^identity.flags)&0x3f));
    ++m.rx;m.peer=remote;m.lastChannel=now;m.matched=match;m.expired=false;
    m.expires=now+(lacp?(c.lacpFast?3:90)*SEC:((remote.flags&1)?105*SEC:3500*MS));
    if(reply)m.pending=true;
    if(regroup())recompute();
    armChannel(p);
    decision=protocol(c.channelMode)+(m.primary?" согласовал канал Po"+std::to_string(c.group)+".":!match?
        " ожидает подтверждения идентификатора порта.":m.waitUntil>now?" ждёт выбора участников группы.":
        m.standby?" оставил линию в горячем резерве.":
        m.distributing?" ждёт минимального числа линий.":" проверяет синхронизацию с соседом.");
}
uint8_t dtpMode(const PortCfg& c)const{
    return c.dynamic=="desirable"?3:c.dynamic=="auto"?4:c.mode==PortMode::Trunk?1:2;
}
void sendDtp(Port* p){
    auto& c=portCfg[p];
    l2::Trunk state{dtpMode(c),c.mode==PortMode::Trunk,vtpDomain};
    sendFrame(*eng,*p,state.encode(p->mac));
    auto& m=members[p];m.nextDtp=eng->now()+(m.remoteMode?30:1)*SEC;
}
void receiveDtp(Port* p,l2::View view){
    auto& c=portCfg[p];auto& m=members[p];
    decision="Согласование DTP отключено.";
    if(!eng||c.nonegotiate)return;
    auto msg=l2::Trunk::decode(view);if(!msg){decision="Неверный формат DTP.";return;}
    if(!msg->domain.empty()&&!vtpDomain.empty()&&msg->domain!=vtpDomain){decision="Домены VTP различаются. DTP не меняет режим.";return;}
    bool reply=m.remoteMode!=msg->mode;
    m.remoteMode=msg->mode;m.dtpUntil=eng->now()+300*SEC;
    if(!c.dynamic.empty()){
        bool trunk=msg->mode==1||msg->mode==3||(msg->mode==4&&c.dynamic=="desirable");
        if(trunk!=(c.mode==PortMode::Trunk)){
            c.mode=trunk?PortMode::Trunk:PortMode::Access;
            moveLearned(logical(p),logical(p));nextVtp=0;reply=true;
            if((hasBundles&&regroup())||perVlan)recompute();
        }
    }
    if(reply)sendDtp(p);
    decision=std::string("DTP. Режим порта ")+(c.mode==PortMode::Trunk?"trunk.":"access.");
}

bool vtpPort(Port* p) const {
    return carrier(*p)&&logical(p)==p&&portCfg.at(p).mode==PortMode::Trunk&&
        (!stpEnabled||portState(p,1)==StpPortState::Forwarding);
}
void vlanChanged(uint16_t removed=0){
    if(removed)flushTree(removed);
    if(perVlan&&clockActive)recompute();
    if(vtpMode=="server"){++vtpRevision;nextVtp=0;}
}
void vtpQuery(Port* p,bool retry=false){
    if(!eng||!vtpPort(p)||vtpMode=="transparent"||vtpDomain.empty())return;
    auto& m=members.at(p);auto now=eng->now();
    if(retry&&m.vtpAttempts>=3){m.vtpRetry=0;return;}
    if(!retry&&m.vtpRetry>now)return;
    if(!retry)m.vtpAttempts=0;
    l2::Vtp message;message.domain=vtpDomain;
    // Request a full database on recovery, never merge revisions.
    sendFrame(*eng,*p,l2::snap(p->mac,l2::vtp,message.request()));
    ++m.vtpAttempts;m.vtpRetry=now+5*SEC;
}
void vtpSend(const std::set<Port*>& out,bool whole=true){
    if(!eng||out.empty()||vtpDomain.empty()||vtpMode=="transparent"||!vtpRevision)return;
    l2::Vtp message;message.domain=vtpDomain;message.revision=vtpRevision;
    if(whole)for(auto& [id,v]:vlans)message.vlans[id]=v.name;
    auto parts=message.encode();
    for(auto p:out)for(auto& part:parts)sendFrame(*eng,*p,l2::snap(p->mac,l2::vtp,part));
}
void receiveVtp(Port* p,l2::View view){
    decision="Для VTP требуется активный транк.";
    if(!eng||!vtpPort(p))return;
    auto message=l2::Vtp::decode(view);if(!message){decision="Некорректное объявление VTP.";return;}
    if(vtpMode=="transparent"){
        l2::Bytes payload(view.data,view.data+view.size);
        for(auto& pp:ports)if(pp.get()!=p&&vtpPort(pp.get()))
            sendFrame(*eng,*pp,l2::snap(pp->mac,l2::vtp,payload));
        decision="VTP transparent пересылает объявления, локальные VLAN сохранены.";return;
    }
    if(message->domain!=vtpDomain){decision="VTP отклонил объявление из другого домена.";return;}
    if(message->code==3){
        if(vtpRevision)vtpSend({p});
        decision="VTP. Сосед запросил базу VLAN в этом домене.";return;
    }
    if(message->revision<=vtpRevision){decision="Локальная версия VLAN не старее объявления.";return;}
    auto& buffer=pendingVtp[p];
    if(message->code==1){
        if(buffer.revision>message->revision&&buffer.expires>eng->now())return;
        if(!message->sequence){
            pendingVtp.erase(p);vtpQuery(p);
            decision="VTP. Получена сводка новой версии, запрошен список VLAN.";return;
        }
        members[p].vtpRetry=0;
        buffer={message->revision,message->sequence,0,eng->now()+5*SEC,{}};
        decision="VTP ожидает данные о VLAN для версии "+std::to_string(message->revision)+".";return;
    }
    if(message->revision!=buffer.revision||eng->now()>=buffer.expires||
        message->sequence!=buffer.received+1||message->sequence>buffer.expected){
        pendingVtp.erase(p);vtpQuery(p);decision="VTP. Нарушен порядок частей, запрошена новая копия.";return;
    }
    for(auto& [id,name]:message->vlans){
        if(!buffer.vlans.emplace(id,name).second){
            pendingVtp.erase(p);decision="Дублируется идентификатор VLAN.";return;
        }
    }
    if(++buffer.received!=buffer.expected){decision="VTP принял часть списка VLAN.";return;}
    if(!buffer.vlans.count(1)){pendingVtp.erase(p);decision="В объявлении отсутствует VLAN 1.";return;}
    for(const auto& [id,_]:vlans)if(!buffer.vlans.count(id))flushTree(id);
    vlans.clear();for(auto& [id,name]:buffer.vlans)vlans[id]={id,name};
    vtpRevision=message->revision;pendingVtp.clear();nextVtp=0;
    if(perVlan)recompute();
    for(auto& [_,m]:members)m.vtpRetry=m.vtpAttempts=0;
    decision="VTP обновил базу VLAN. Версия "+std::to_string(vtpRevision)+".";
}
void controlLinksChanged(){
    for(auto& [p,m]:members)if(!carrier(*p)){
        auto& c=portCfg[p];if(!c.dynamic.empty())c.mode=PortMode::Access;
        m.rateSince=m.broadcasts=0;
        m.detach();m.remoteMode=0;m.nextDtp=m.dtpUntil=0;
        vtpPorts.erase(p);pendingVtp.erase(p);m.vtpRetry=m.vtpAttempts=0;
    }
    if(hasBundles)regroup();
}
void controlTick(){
    if(!eng||!powered)return;
    Ns now=eng->now();std::set<Port*> active,announce,summary;
    for(auto& pp:ports){
        Port* p=pp.get();auto& c=portCfg[p];auto& m=members[p];
        if(!carrier(*p)){
            if(!c.dynamic.empty())c.mode=PortMode::Access;
            m.detach();m.remoteMode=0;m.nextDtp=m.dtpUntil=m.vtpRetry=0;pendingVtp.erase(p);continue;
        }
        if(c.group&&c.channelMode!="on"&&!m.alarm)channelTick(p);
        if(m.remoteMode&&now>=m.dtpUntil){
            m.remoteMode=0;
            if(!c.dynamic.empty()){c.mode=PortMode::Access;moveLearned(logical(p),logical(p));}
        }
        if(!c.nonegotiate&&(c.mode==PortMode::Trunk||!c.dynamic.empty())&&now>=m.nextDtp&&!edge(p))sendDtp(p);
        if(!vtpDomain.empty()&&vtpPort(p)){
            active.insert(p);
            const bool newTrunk=!vtpPorts.count(p);
            if(newTrunk||!nextVtp)announce.insert(p);
            else if(now>=nextVtp)summary.insert(p);
            if((newTrunk||!nextVtp)&&vtpMode=="client"&&!vtpRevision)vtpQuery(p);
            else if(m.vtpRetry&&now>=m.vtpRetry)vtpQuery(p,true);
        }else m.vtpRetry=m.vtpAttempts=0;
    }
    if(hasBundles)regroup();
    for(auto p:vtpPorts)if(!active.count(p))pendingVtp.erase(p);
    for(auto it=pendingVtp.begin();it!=pendingVtp.end();){
        if(now>=it->second.expires){
            auto p=it->first;it=pendingVtp.erase(it);vtpQuery(p);
        }else ++it;
    }
    vtpPorts=std::move(active);
    if(!announce.empty())vtpSend(announce);
    if(!summary.empty())vtpSend(summary,false);
    if(!vtpPorts.empty()&&now>=nextVtp)nextVtp=now+300*SEC;
}
bool rateLimited(Port* p,const EthHdr& eth){
    const auto& cfg=portCfg.at(p);
    if(!cfg.stormPps||!eth.dst.isBroadcast()||!eng)return false;
    auto& m=members[p];
    if(eng->now()-m.rateSince>=SEC){m.broadcasts=0;m.rateSince=eng->now();}
    if(++m.broadcasts<=cfg.stormPps)return false;
    ++m.drops;guardNote("Storm Control",*p,0,"Превышен лимит широковещательных кадров.");return true;
}
bool receiveControl(Port* p,const Frame& f,const EthHdr& h){
    if(h.dst!=l2::slow&&h.dst!=l2::shared)return false;
    auto view=l2::parse(h,f);
    switch(view.pid){
    case l2::lacp:case l2::pagp:receiveChannel(p,view);break;
    case l2::dtp:receiveDtp(p,view);break;
    case l2::vtp:
        if(auto root=logical(p))receiveVtp(root,view);
        else decision="EtherChannel ещё не согласован.";
        break;
    default:decision="Неизвестный управляющий кадр канального уровня.";
    }
    return true;
}
std::string memberStatus(Port* p)const{
    const auto& m=members.at(p);
    if(!carrier(*p))return "Down";
    if(p->halfDuplex()&&ieee(portCfg.at(p).channelMode))return "Half-duplex";
    if(m.primary)return "Bundled";
    if(m.standby)return "Standby";
    if(m.distributing)return "MinLinks";
    if(m.expired)return "Expired";
    if(!m.peer.present())return "Defaulted";
    return m.synced?"Attached":m.waitUntil>nowTree()?"Waiting":"Individual";
}
std::string channelDetail(bool lacp,bool counts=false)const{
    std::ostringstream result;
    if(lacp)result<<"LACP   System ID "<<systemPriority<<" / "<<ports.front()->mac.str()<<"\n";
    result<<(counts?"Порт      Tx      Rx    Тайм-ауты\n":"Порт     Группа     Состояние     Сосед  /  Таймер\n");
    for(auto& pp:ports){
        auto p=pp.get();auto& c=portCfg.at(p);auto& m=members.at(p);
        if(!c.group||c.channelMode=="on"||ieee(c.channelMode)!=lacp)continue;
        if(counts){result<<p->name<<"    "<<m.tx<<"    "<<m.rx<<"    "<<m.timeouts<<"\n";continue;}
        result<<p->name<<"   Po"<<c.group<<"   "<<memberStatus(p);
        if(lacp)result<<"   "<<c.lacpPriority<<"   "<<(c.lacpFast?"fast":"normal");
        if(m.peer.present())result<<"   "<<m.peer.system.str()<<" · "<<m.peer.port
            <<"   "<<(m.expires>nowTree()?(m.expires-nowTree()+SEC-1)/SEC:0)<<" с";
        result<<"\n";
    }
    return result.str();
}
std::string etherSummary(bool peers=false)const{
    std::string info=peers?"Порт      Система партнёра       Ключ  Порт\n":
        "Группа   Протокол    Порты   P в группе, H резерв, I ожидание, D отключён\n";
    std::map<unsigned,std::string> lines;
    for(auto& pp:ports){
        auto p=pp.get();auto& c=portCfg.at(p);auto& m=members.at(p);
        if(!c.group)continue;
        if(peers){
            if(m.peer.present()&&ieee(c.channelMode))info+=p->name+"    "+m.peer.system.str()+"    "+
                std::to_string(m.peer.key)+"    "+std::to_string(m.peer.port)+"\n";
            continue;
        }
        auto& line=lines[c.group];
        if(line.empty())line="Po"+std::to_string(c.group)+"      "+protocol(c.channelMode)+"       ";
        line+=p->name+(!carrier(*p)?"(D) ":m.primary?"(P) ":m.standby?"(H) ":"(I) ");
    }
    for(auto& [group,line]:lines){
        auto g=uint16_t(group);
        info+=line;
        if(minimum(g)>1||maximum(g)<8)info+="   min "+std::to_string(minimum(g))+"   max "+std::to_string(maximum(g));
        info+="\n";
    }
    return info;
}

