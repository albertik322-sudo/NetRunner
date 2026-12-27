// Included inside SwitchL2. An aggregate presents one logical port to STP,
// MAC learning and replication. Packets still travel over real member links.
struct Member {
    l2::Endpoint peer;
    Ns expires=0;
    bool matched=false;
    Port* primary=nullptr;
    unsigned remoteMode=0;
    Ns dtpUntil=0, nextDtp=0;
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
static bool ieee(const std::string& mode){return mode=="active"||mode=="passive";}
static bool initiate(const std::string& mode){return mode=="active"||mode=="desirable";}
static std::string protocol(const std::string& mode){
    return mode=="on"?"on":ieee(mode)?"LACP":"PAgP";
}
bool compatible(Port* a,Port* b,const PortCfg& x,const PortCfg& y) const{
    return a->speed==b->speed && x.dynamic==y.dynamic && x.mode==y.mode &&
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
    stpState[current]=stpState[old];stateSince[current]=stateSince[old];
    if(bestBpdu.count(old)){bestBpdu[current]=bestBpdu[old];bpduAge[current]=bpduAge[old];}
    if(rootPort==old)rootPort=current;
}
// Re-evaluate only on membership/carrier changes or when a partner ages out.
bool regroup() {
    bool changed=false;
    std::map<unsigned,Port*> leaders,previous;
    std::map<Port*,Port*> result;
    for(auto& pp:ports){
        Port* p=pp.get();auto& c=portCfg[p];auto& m=members[p];
        if(!c.group)continue;
        if(m.primary)previous[c.group]=m.primary;
        if(!carrier(*p)||!(c.channelMode=="on"||m.matched))continue;
        auto& root=leaders[c.group];
        if(root) {
            if(!compatible(p,root,c,portCfg[root]))continue;
            auto& peer=members[root].peer;
            if(c.channelMode!="on"&&(m.peer.system!=peer.system||m.peer.key!=peer.key))continue;
        }else root=p;
        result[p]=root;
    }
    for(auto& [group,p]:leaders)if(previous.count(group))copyTreeState(previous[group],p);
    for(auto& pp:ports){
        auto p=pp.get();auto& c=portCfg[p];auto& m=members[p];
        Port* root=result.count(p)?result.at(p):nullptr;
        if(root==m.primary)continue;
        changed=true;m.primary=root;
        if(!root || root!=p || !previous.count(c.group)){
            bestBpdu.erase(p);bpduAge.erase(p);stateSince.erase(p);
            stpState[p]=StpPortState::Disabled;
        }
    }
    if(changed)macTable.clear();
    return changed;
}
void reflectMembers(){
    if(!hasBundles)return;
    for(auto& [p,m]:members)if(m.primary&&p!=m.primary)stpState[p]=stpState[m.primary];
}
void setPortConfig(Port* p,const PortCfg& cfg){
    auto old=portCfg[p];
    if(cfg.group!=old.group||cfg.channelMode!=old.channelMode){
        members[p].matched=false;members[p].peer={};members[p].expires=0;
    }
    if(cfg.dynamic!=old.dynamic||cfg.mode!=old.mode||cfg.nonegotiate!=old.nonegotiate){
        members[p].nextDtp=members[p].dtpUntil=members[p].remoteMode=0;
        nextVtp=0;
    }
    portCfg[p]=cfg;
    if((!bindings.empty()||!requests.empty())&&(cfg.mode!=old.mode||cfg.accessVlan!=old.accessVlan||cfg.group!=old.group||
        cfg.trunkAllowed!=old.trunkAllowed||cfg.nativeVlan!=old.nativeVlan))expireBindings(false,p);
    if(eng&&!clockActive &&(cfg.group||cfg.mode==PortMode::Trunk||!cfg.dynamic.empty()))scheduleStateMachine();
    if(cfg.group||hasBundles){
        hasBundles=true;regroup();
        hasBundles=std::any_of(portCfg.begin(),portCfg.end(),[](auto& pc){return pc.second.group!=0;});
    }
    macTable.clear();recompute();
}
uint16_t portId(Port* p)const{
    for(size_t i=0;i<ports.size();++i)if(ports[i].get()==p)return uint16_t(i+1);
    return 0;
}
l2::Endpoint actorOn(Port* p){
    auto& c=portCfg[p];auto& m=members[p];
    uint8_t flags=ieee(c.channelMode)?uint8_t(6|(initiate(c.channelMode)?1:0)|(m.primary?0x38:0)):
        uint8_t((initiate(c.channelMode)?0:2)|(m.primary?4:0));
    return {ports[0]->mac,c.group,portId(p),flags};
}
void sendChannel(Port* p){
    l2::Exchange x{actorOn(p),members[p].peer};
    sendFrame(*eng,*p,x.encode(p->mac,ieee(portCfg[p].channelMode)));
}
void receiveChannel(Port* p,l2::View view){
    auto& c=portCfg[p];auto& m=members[p];
    decision="Для объединения портов настройте один протокол на обоих концах.";
    if(!eng||!c.group||c.channelMode=="on"||(view.pid==l2::lacp)!=ieee(c.channelMode))return;
    auto msg=l2::Exchange::decode(view);
    if(!msg||msg->actor.system==ports[0]->mac){decision="Некорректный партнёр EtherChannel.";return;}
    bool allowed=ieee(c.channelMode)?(msg->actor.flags&1):!(msg->actor.flags&2);
    if(!allowed&&!initiate(c.channelMode))return;
    bool match=msg->partner.same(actorOn(p))&&(!ieee(c.channelMode)||(msg->actor.flags&4));
    bool reply=!m.peer.same(msg->actor)||m.matched!=match||(!initiate(c.channelMode)&&!m.matched);
    m.peer=msg->actor;m.expires=eng->now()+3*SEC;m.matched=match;
    if(regroup())recompute();
    if(reply)sendChannel(p);
    decision=protocol(c.channelMode)+(m.primary?" согласовал канал Po"+std::to_string(c.group)+".":match?
        " отклонил несовместимого партнёра группы.":" ожидает подтверждения идентификатора порта.");
}
uint8_t dtpMode(const PortCfg& c)const{
    return c.dynamic=="desirable"?3:c.dynamic=="auto"?4:c.mode==PortMode::Trunk?1:2;
}
void sendDtp(Port* p){
    auto& c=portCfg[p];
    l2::Trunk state{dtpMode(c),c.mode==PortMode::Trunk,vtpDomain};
    sendFrame(*eng,*p,state.encode(p->mac));members[p].nextDtp=eng->now()+5*SEC;
}
void receiveDtp(Port* p,l2::View view){
    auto& c=portCfg[p];auto& m=members[p];
    decision="Согласование DTP отключено.";
    if(!eng||c.nonegotiate)return;
    auto msg=l2::Trunk::decode(view);if(!msg){decision="Неверный формат DTP.";return;}
    if(!msg->domain.empty()&&!vtpDomain.empty()&&msg->domain!=vtpDomain){decision="Домены VTP различаются. DTP не меняет режим.";return;}
    bool reply=m.remoteMode!=msg->mode;
    m.remoteMode=msg->mode;m.dtpUntil=eng->now()+15*SEC;
    if(!c.dynamic.empty()){
        bool trunk=msg->mode==1||msg->mode==3||(msg->mode==4&&c.dynamic=="desirable");
        if(trunk!=(c.mode==PortMode::Trunk)){
            c.mode=trunk?PortMode::Trunk:PortMode::Access;
            macTable.clear();nextVtp=0;reply=true;
            if(hasBundles&&regroup())recompute();
        }
    }
    if(reply)sendDtp(p);
    decision=std::string("DTP. Режим порта ")+(c.mode==PortMode::Trunk?"trunk.":"access.");
}

bool vtpPort(Port* p) const {
    return carrier(*p)&&logical(p)==p&&portCfg.at(p).mode==PortMode::Trunk&&
        (!stpEnabled||stpState.at(p)==StpPortState::Forwarding);
}
void vlanChanged(){
    macTable.clear();
    if(vtpMode=="server"){++vtpRevision;nextVtp=0;}
}
void vtpSend(const std::set<Port*>& out){
    if(!eng||out.empty()||vtpDomain.empty()||vtpMode=="transparent"||!vtpRevision)return;
    l2::Vtp message;message.domain=vtpDomain;message.revision=vtpRevision;
    for(auto& [id,v]:vlans)message.vlans[id]=v.name;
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
    if(message->revision<=vtpRevision){decision="Локальная версия VLAN не старее объявления.";return;}
    auto& buffer=pendingVtp[p];
    if(message->code==1){
        buffer={message->revision,message->sequence,0,eng->now()+10*SEC,{}};
        decision="VTP ожидает данные о VLAN для версии "+std::to_string(message->revision)+".";return;
    }
    if(message->revision!=buffer.revision||eng->now()>=buffer.expires||
        message->sequence!=buffer.received+1||message->sequence>buffer.expected){
        pendingVtp.erase(p);decision="VTP ждёт повторной передачи всей версии VLAN.";return;
    }
    for(auto& [id,name]:message->vlans){
        if(!buffer.vlans.emplace(id,name).second){
            pendingVtp.erase(p);decision="Дублируется идентификатор VLAN.";return;
        }
    }
    if(++buffer.received!=buffer.expected){decision="VTP принял часть списка VLAN.";return;}
    if(!buffer.vlans.count(1)){pendingVtp.erase(p);decision="В объявлении отсутствует VLAN 1.";return;}
    vlans.clear();for(auto& [id,name]:buffer.vlans)vlans[id]={id,name};
    vtpRevision=message->revision;pendingVtp.clear();macTable.clear();nextVtp=0;
    decision="VTP обновил базу VLAN. Версия "+std::to_string(vtpRevision)+".";
}
void controlLinksChanged(){
    for(auto& [p,m]:members)if(!carrier(*p)){
        auto& c=portCfg[p];if(!c.dynamic.empty())c.mode=PortMode::Access;
        m.matched=false;m.peer={};m.remoteMode=0;m.nextDtp=m.dtpUntil=m.expires=0;
        vtpPorts.erase(p);pendingVtp.erase(p);
    }
    if(hasBundles)regroup();
}
void controlTick(){
    if(!eng||!powered)return;
    Ns now=eng->now();std::set<Port*> active,announce;
    for(auto& pp:ports){
        Port* p=pp.get();auto& c=portCfg[p];auto& m=members[p];
        if(!carrier(*p)){
            if(!c.dynamic.empty())c.mode=PortMode::Access;
            m.matched=false;m.peer={};m.remoteMode=0;m.nextDtp=m.dtpUntil=m.expires=0;pendingVtp.erase(p);continue;
        }
        if(c.group && c.channelMode!="on"){
            if(m.expires<=now){m.matched=false;m.peer={};}
            if(initiate(c.channelMode)||m.peer.present())sendChannel(p);
        }
        if(m.remoteMode&&now>=m.dtpUntil){
            m.remoteMode=0;
            if(!c.dynamic.empty()){c.mode=PortMode::Access;macTable.clear();}
        }
        if(!c.nonegotiate&&(c.mode==PortMode::Trunk||!c.dynamic.empty())&&now>=m.nextDtp&&!edge(p))sendDtp(p);
        if(!vtpDomain.empty()&&vtpPort(p)){
            active.insert(p);
            if(!vtpPorts.count(p)||now>=nextVtp)announce.insert(p);
        }
    }
    if(hasBundles)regroup();
    vtpPorts=std::move(active);
    if(!announce.empty()){vtpSend(announce);nextVtp=now+30*SEC;}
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
std::string etherSummary(bool peers=false)const{
    std::string info=peers?"Порт      Система партнёра       Ключ  Порт\n":
        "Группа   Протокол    Порты   P в группе, I ожидание, D отключён\n";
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
        line+=p->name+(!carrier(*p)?"(D) ":m.primary?"(P) ":"(I) ");
    }
    for(auto& [_,line]:lines)info+=line+"\n";
    return info;
}

