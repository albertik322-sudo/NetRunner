// SwitchL2.h -- коммутатор уровня 2 полного профиля:
// VLAN по IEEE 802.1Q (access/trunk, тегирование/растегирование на выходе,
// PVID, native VLAN на транках), MAC-learning отдельно per-VLAN,
// STP по IEEE 802.1D: выборы корня, root/designated порты, состояния
// blocking/listening/learning/forwarding, BPDU с настоящим форматом,
// таймеры hello 2с / max age 20с / forward delay 15с.
// Семантика проверена по jfnetworker stp.rs/stp98.rs (MIT).
#pragma once
#include <sstream>
#include <tuple>
#include "Node.h"
#include "L2Control.h"
#include "Dhcp.h"
#include <deque>
#include "Engine.h"
#include <map>
#include <set>

namespace net {

// состояния порта STP (802.1D)
enum class StpPortState { Disabled, Blocking, Listening, Learning, Forwarding };
inline const char* stpStateName(StpPortState s) {
    switch (s) {
    case StpPortState::Disabled: return "disabled";
    case StpPortState::Blocking: return "blocking";
    case StpPortState::Listening: return "listening";
    case StpPortState::Learning: return "learning";
    case StpPortState::Forwarding: return "forwarding";
    }
    return "?";
}

// конфигурационный BPDU (802.1D 9.3.1) — 35 байт полезной части + LLC/SNAP
struct StpBpdu {
    uint16_t protocolId = 0;     // 0x0000
    uint8_t version = 0;         // 0 для STP
    uint8_t type = 0;            // 0x00 config, 0x80 TCN
    bool tcAck = false;
    bool tc = false;
    bool proposal=false,agreement=false,learn=false,forward=false;
    uint8_t role=0; // 802.1w alternate/backup 1, root 2, designated 3
    uint64_t rootId = 0;         // priority(16) + mac(48)
    uint32_t rootPathCost = 0;
    uint64_t bridgeId = 0;
    uint16_t portId = 0;
    uint16_t messageAge = 0;     // в 1/256 с
    uint16_t maxAge = 20 * 256;
    uint16_t helloTime = 2 * 256;
    uint16_t forwardDelay = 15 * 256;

    void write(std::vector<uint8_t>& out) const {
        out.resize(35, 0);
        wr16(&out[0], protocolId);
        out[2] = version;
        out[3] = type;
        out[4] = (tcAck ? 0x80 : 0) | (tc ? 0x01 : 0);
        if(version==2)out[4]|=(proposal?2:0)|((role&3)<<2)|(learn?16:0)|(forward?32:0)|(agreement?64:0);
        // rootId и bridgeId: priority big-endian + mac
        for (int i = 0; i < 8; i++) out[5 + i] = uint8_t(rootId >> (56 - 8 * i));
        wr32(&out[13], rootPathCost);
        for (int i = 0; i < 8; i++) out[17 + i] = uint8_t(bridgeId >> (56 - 8 * i));
        wr16(&out[25], portId);
        wr16(&out[27], messageAge);
        wr16(&out[29], maxAge);
        wr16(&out[31], helloTime);
        wr16(&out[33], forwardDelay);
    }
    static std::optional<StpBpdu> parse(const uint8_t* p, size_t len) {
        if (len < 35) return std::nullopt;
        StpBpdu b;
        b.protocolId = rd16(p);
        b.version = p[2];
        b.type = p[3];
        b.tcAck = p[4] & 0x80;
        b.tc = p[4] & 0x01;
        if(b.version==2){
            b.proposal=p[4]&2;b.role=(p[4]>>2)&3;
            b.learn=p[4]&16;b.forward=p[4]&32;b.agreement=p[4]&64;
        }
        for (int i = 0; i < 8; i++) b.rootId = (b.rootId << 8) | p[5 + i];
        b.rootPathCost = rd32(p + 13);
        for (int i = 0; i < 8; i++) b.bridgeId = (b.bridgeId << 8) | p[17 + i];
        b.portId = rd16(p + 25);
        b.messageAge = rd16(p + 27);
        b.maxAge = rd16(p + 29);
        b.helloTime = rd16(p + 31);
        b.forwardDelay = rd16(p + 33);
        return b;
    }
};

// MAC multicast-адрес spanning tree: 01:80:c2:00:00:00
inline Mac stpMulticast() { return Mac{{0x01, 0x80, 0xc2, 0x00, 0x00, 0x00}}; }

struct VlanInfo {
    uint16_t id;
    std::string name;
};

// Instance zero denotes a common tree. In PVST+ the primary instance
// covers VLAN 1 and the other VLANs own independent state and timers.
struct TreeInstance {
    struct TreePort {
        bool legacy=false,proposed=false,agreed=false,received=false,ackPending=false;
        bool classicTransit=false;
        uint64_t proposalRoot=0;
        uint32_t proposalCost=0;
        Ns holdStart=0;
        unsigned sent=0;
    };
    uint16_t vid=0;
    uint64_t rootId=0,topologyCount=0,localId=0;
    std::map<uint64_t,Ns> retired;
    uint32_t rootPathCost=0;
    Port* rootPort=nullptr;
    Ns lastTopology=0,changedUntil=0,helloDue=0,nextTcn=0;
    bool notify=false,tcnPending=false,lostForwarding=false;
    std::map<Port*,TreePort> tree;
    std::map<Port*,StpPortState> stpState;
    std::map<Port*,StpBpdu> bestBpdu;
    std::map<Port*,Ns> bpduAge,stateSince;
    explicit TreeInstance(uint16_t vlan=0):vid(vlan){}
    void forget(Port* p){
        // The cable can already be detached. Preserve the previous logical
        // port role until root selection decides where to send the TCN.
        auto it=tree.find(p);
        if(it!=tree.end()&&it->second.classicTransit&&stpState[p]==StpPortState::Forwarding)
            lostForwarding=true;
        bestBpdu.erase(p);bpduAge.erase(p);tree.erase(p);stateSince.erase(p);
        stpState[p]=StpPortState::Disabled;
    }
};

class SwitchL2 : public Node, public TreeInstance {
public:
    Engine* eng = nullptr;

    // Optional CPU port, reached only after VLAN admission, inspection and STP.
    std::function<bool(uint16_t,const EthHdr&,uint16_t,const Frame&,size_t)> managementInput;
    // ---------- VLAN ----------
    std::map<uint16_t, VlanInfo> vlans;         // vlan 1 всегда есть
    enum class PortMode { Access, Trunk };
    struct PortCfg {
        PortMode mode = PortMode::Access;
        uint16_t accessVlan = 1;
        uint16_t nativeVlan = 1;
        bool portfast=false, guard=false, secure=false, sticky=false;
        int maximum=1;
        std::string violation="shutdown";
        // All secure slots. Explicit bindings are a subset, never converted
        // to sticky addresses when automatic learning is toggled.
        std::set<Mac> learned,configuredMac;
        unsigned violations=0;
        uint16_t voice=0,group=0;
        uint32_t stormPps=0,dhcpPps=0;
        int daiPps=-1; // interface default, 0 means no limit
        bool dhcpTrusted=false,arpTrusted=false,sourceGuard=false;
        bool nonegotiate=false,lacpFast=false;
        uint16_t lacpPriority=32768;
        std::string dynamic,channelMode;
        std::set<uint16_t> trunkAllowed;        // пусто = все
    };
    std::map<Port*, PortCfg> portCfg;

    // ---------- MAC-таблица per VLAN ----------
    struct MacEntry { Port* port; Ns learnedAt; };
    std::map<uint64_t, MacEntry> macTable;      // ключ: vlan<<48 | mac
    Ns agingTime = 300 * SEC;

    // ---------- STP ----------
    bool stpEnabled = true;
    bool rapid=false,perVlan=false;
    std::map<uint16_t,uint16_t> priorities;
    std::map<Port*,std::map<uint16_t,uint32_t>> treeCosts;
    std::map<uint16_t,TreeInstance> extraTrees;
    std::map<std::pair<Port*,uint16_t>,Ns> inconsistencies;
    bool edge(Port* p) const {
        return carrier(*p) && p->link->end[1-p->linkEnd]->owner->kind!=Kind::Switch;
    }
    void carrierChange() override {linksChanged();}
    void linksChanged() {
        controlLinksChanged();
        if(!bindings.empty()||!requests.empty())expireBindings();
        for(auto& pp:ports){
            auto p=pp.get();
            if(!carrier(*p)) {
                forgetAll(p);
            }
        }
        // A carrier event invalidates only destinations behind lost ports.
        // Spanning-tree events handle the remaining paths in their own VLAN.
        for(auto it=macTable.begin();it!=macTable.end();)
            if(!carrier(*it->second.port))it=macTable.erase(it);else ++it;
        recompute();
    }
    uint16_t bridgePriority = 32768;
    // IEEE short path costs use operational speed, including negotiation.
    uint32_t portCost(Port* p,uint16_t vlan=0)const {
        auto cfg=treeCosts.find(p);
        if(cfg!=treeCosts.end()){
            auto cost=cfg->second.find(vlan);
            if(cost==cfg->second.end())cost=cfg->second.find(0);
            if(cost!=cfg->second.end())return cost->second;
        }
        auto speed=aggregateRate(p)/1'000'000;
        return speed>=20000?1:speed>=10000?2:speed>=2000?3:speed>=1000?4:speed>=700?5:
            speed>=600?6:speed>=500?7:speed>=400?8:speed>=300?9:speed>=200?12:speed>=100?19:100;
    }
    uint16_t helloTimeS = 2, maxAgeS = 20, forwardDelayS = 15;

    std::function<void(const std::string&)> log;

    SwitchL2() : Node(Kind::Switch) {
        hostname = "Switch";
        vlans[1] = {1, "default"};
    }

    Port* addSwitchPort(const std::string& name, uint64_t speed = 100'000'000) {
        Port* p = addPort(name, speed);
        portCfg[p] = {};
        members[p] = {};
        stpState[p] = StpPortState::Disabled;
        return p;
    }

    uint16_t priorityFor(uint16_t vlan)const{
        auto it=priorities.find(vlan);
        return it==priorities.end()?bridgePriority:it->second;
    }
    uint64_t bridgeId()const{return bridgeId(vid);}
    uint64_t bridgeId(uint16_t vlan) const {
        // priority + системный MAC (младший MAC коммутатора)
        uint64_t mac48 = 0;
        if (!ports.empty())
            for (int i = 0; i < 6; i++) mac48 = (mac48 << 8) | ports[0]->mac.b[i];
        return (uint64_t(priorityFor(vlan)|vlan) << 48) | mac48;
    }

    static uint64_t macKey(uint16_t vlan, Mac mac) {
        uint64_t v = 0;
        for (int i = 0; i < 6; i++) v = (v << 8) | mac.b[i];
        return (uint64_t(vlan) << 48) | v;
    }

#include "Inspection.inc"
#include "Aggregation.inc"
#include "TreeInstances.inc"
#include "TreeControl.inc"
    bool clockActive=false;
    void boot(Engine& e) override {
        eng = &e;
        clockActive=false;
        resetTrees();++tcEpoch;
        for(auto& [p,_]:faults)p->up=true;
        faults.clear();dhcpMeter.clear();arpMeter.clear();
        expireBindings(true);
        members.clear();pendingVtp.clear();vtpPorts.clear();nextVtp=0;
        for(auto& pp:ports){members[pp.get()]={};stpState[pp.get()]=StpPortState::Disabled;}
        if(hasBundles)regroup();
        if (!stpEnabled){
            if(hasBundles||!vtpDomain.empty())scheduleStateMachine();
            return;
        }
        rootId=bridgeId();
        recompute();
        scheduleHello();
        scheduleStateMachine();
    }

    // ---------- главная логика пересылки ----------

    void onFrame(Port& physical, const Frame& frame) override {
        if (!powered) return;
        auto eth = EthHdr::parse(frame);
        if (!eth) return;

        if(receiveControl(&physical,frame,*eth))return;
        auto member=logical(&physical);
        if(!member){decision="EtherChannel. Порт ожидает согласования с соседом.";return;}
        Port& port=*member;
        if(treeInput(&physical,member,frame,*eth))return;
        // IEEE 802.1Q reserved bridge group addresses are confined to this segment.
        const auto& d=eth->dst.b;
        if(d[0]==1&&d[1]==0x80&&d[2]==0xc2&&!d[3]&&!d[4]&&d[5]<16){
            decision="Служебный адрес ближайшего моста. Пересылка запрещена.";return;
        }
        if(eth->src.isMulticast()||eth->src.isZero()){
            decision="Недопустимый индивидуальный MAC отправителя.";return;
        }
        if(rateLimited(&physical,*eth))return;

        // --- разбор VLAN-тега (802.1Q) ---
        uint16_t vlan = 0;
        size_t hdrLen = EthHdr::LEN;
        uint16_t ethertype = eth->ethertype;
        if (ethertype == ETH_VLAN) {
            if (frame.size() < EthHdr::LEN + 4) return;
            const uint8_t* tag = frame.data() + EthHdr::LEN;
            vlan = rd16(tag) & 0x0fff;
            ethertype = rd16(tag + 2);
            hdrLen += 4;
        }
        PortCfg& cfg = portCfg[&port];

        decision="Кадр отклонён настройками VLAN.";
        // ingress-правила 802.1Q
        if (cfg.mode == PortMode::Access) {
            if (vlan != 0 && vlan != cfg.accessVlan && vlan != cfg.voice) return;
            if(!vlan)vlan=cfg.accessVlan; // untagged and priority-only frames
        } else {
            // trunk: нетегированный — native vlan
            if (vlan == 0) vlan = cfg.nativeVlan;
            if (!cfg.trunkAllowed.empty() && !cfg.trunkAllowed.count(vlan)) return;
        }
        if (!vlans.count(vlan)) return;
        // The same trunk can be alternate in one VLAN and root in another.
        auto st=portState(&port,vlan);
        if(st!=StpPortState::Forwarding&&st!=StpPortState::Learning){
            decision=inconsistent(&port,vlan)?
                "PVID-inconsistent. Сверьте native VLAN и режимы портов.":
                "STP не разрешает пересылку через этот порт в VLAN "+std::to_string(vlan)+".";
            return;
        }

        Ns now = eng ? eng->now() : 0;

        RelayAction relay;
        if((snooping||cfg.sourceGuard||!inspectVlans.empty())&&st==StpPortState::Forwarding&&
           !inspectIngress(port,vlan,*eth,ethertype,frame,hdrLen,relay))return;
        // Neither a disallowed VLAN nor failed inspection may occupy a secure slot.
        if(cfg.secure){
            bool moved=false;
            for(auto& [other,entry]:portCfg)if(other!=&port&&entry.secure&&entry.learned.count(eth->src)&&
                (entry.mode==PortMode::Trunk||entry.accessVlan==vlan||entry.voice==vlan)){moved=true;break;}
            if(moved||(!cfg.learned.count(eth->src)&&int(cfg.learned.size())>=cfg.maximum)){
                if(cfg.violation!="protect"){
                    ++cfg.violations;
                    guardNote("Port Security",port,vlan,moved?"Этот MAC уже закреплён за другим портом.":"Превышен лимит MAC-адресов.");
                }else decision="Port Security. Кадр отброшен в режиме protect.";
                if(cfg.violation=="shutdown")disableGuard(&port,vlan,"psecure-violation");
                return;
            }
            cfg.learned.insert(eth->src);
        }
        // обучение per-VLAN — только в learning/forwarding
        if (!eth->src.isMulticast() && !eth->src.isZero()) {
            macTable[macKey(vlan, eth->src)] = {&port, now};
        }

        decision="VLAN "+std::to_string(vlan)+". MAC отправителя изучен.";
        if (st == StpPortState::Learning) return;

        // Send a locally stamped request only toward trusted ports. Its
        // reply goes back to the circuit recorded before forwarding it.
        if(relay.upstream){
            decision+=" DHCP Snooping. В опции 82 указаны VLAN, номер порта и MAC коммутатора.";
            ++floodStamp;
            for(auto& out:ports)if(out.get()!=&port&&portCfg.at(out.get()).dhcpTrusted)
                forwardOut(out.get(),port,relay.edited,vlan,ethertype,hdrLen);
            return;
        }
        if(relay.target){
            decision+=" DHCP Snooping. Опция 82 проверена и снята. Ответ уходит на "+relay.target->name+".";
            forwardOut(relay.target,port,relay.edited,vlan,ethertype,hdrLen);return;
        }

        if(managementInput&&managementInput(vlan,*eth,ethertype,frame,hdrLen)){
            decision+=" Получатель — интерфейс управления.";return;
        }

        // --- пересылка ---
        bool isFlood = eth->dst.isBroadcast() || eth->dst.isMulticast() ||
                       !macTable.count(macKey(vlan, eth->dst));
        if (!isFlood) {
            auto& e = macTable[macKey(vlan, eth->dst)];
            const auto state=portState(e.port,vlan);
            const bool fresh=carrier(*e.port)&&now-e.learnedAt<fdbAgeLimit(vlan,now);
            if(fresh&&(state==StpPortState::Learning||
                       (!rapid&&(state==StpPortState::Blocking||state==StpPortState::Listening)))){
                decision+=" Получатель известен, но STP пока не разрешает пересылку через "+e.port->name+".";
                return;
            }
            if (!fresh||state!=StpPortState::Forwarding) {
                macTable.erase(macKey(vlan, eth->dst));
                floodFrame(port, frame, vlan, ethertype, hdrLen);
                return;
            }
            decision+=" Получатель найден на "+e.port->name+".";
            if (e.port != &port) forwardOut(e.port, port, frame, vlan, ethertype, hdrLen);
            return;
        }
        decision+=" Рассылка в пределах VLAN.";
        floodFrame(port, frame, vlan, ethertype, hdrLen);
    }

    // пересылка с правильным тегированием на выходе (802.1Q egress)
    void forwardOut(Port* out, Port&, const Frame& frame, uint16_t vlan,
                    uint16_t ethertype, size_t inHdrLen) {
        if (!eng || !out->up || !out->link||logical(out)!=out) return;
        if (stpEnabled) {
            auto st = portState(out,vlan);
            if (st != StpPortState::Forwarding) return;
        }
        PortCfg& oc = portCfg[out];
        if(oc.mode==PortMode::Access && oc.accessVlan!=vlan && oc.voice!=vlan) return;
        if(oc.mode==PortMode::Trunk && !oc.trunkAllowed.empty() && !oc.trunkAllowed.count(vlan)) return;
        Frame f;
        if ((oc.mode == PortMode::Trunk && vlan != oc.nativeVlan) || (oc.mode==PortMode::Access && oc.voice==vlan)) {
            // тегируем: eth + [tag] + payload
            auto eth = EthHdr::parse(frame);
            size_t payloadOff = inHdrLen;
            f.bytes.resize(EthHdr::LEN + 4 + frame.size() - payloadOff);
            EthHdr hdr{eth->dst, eth->src, ETH_VLAN};
            hdr.write(f.data());
            // Preserve PCP and DEI while mapping a priority tag (VID 0) to the PVID.
            const uint16_t priority=inHdrLen==18?rd16(frame.data()+EthHdr::LEN)&0xf000:0;
            wr16(f.data()+EthHdr::LEN,uint16_t(priority|vlan));
            wr16(f.data() + EthHdr::LEN + 2, ethertype);
            std::copy(frame.data() + payloadOff, frame.data() + frame.size(),
                      f.data() + EthHdr::LEN + 4);
        } else {
            // растегируем если входной был с тегом
            if (inHdrLen > EthHdr::LEN) {
                auto eth = EthHdr::parse(frame);
                f.bytes.resize(EthHdr::LEN + frame.size() - inHdrLen);
                EthHdr hdr{eth->dst, eth->src, ethertype};
                hdr.write(f.data());
                std::copy(frame.data() + inHdrLen, frame.data() + frame.size(),
                          f.data() + EthHdr::LEN);
            } else {
                f = frame;
            }
        }
        if(auto wire=outputMember(out,f))sendFrame(*eng, *wire, std::move(f));
    }

    void floodFrame(Port& ingress, const Frame& frame, uint16_t vlan,
                    uint16_t ethertype, size_t hdrLen) {
        ++floodStamp;
        for (auto& p : ports) {
            if (p.get() == &ingress||logical(p.get())!=p.get()) continue;
            // лавина только в порты того же VLAN
            PortCfg& c = portCfg[p.get()];
            if (c.mode == PortMode::Access && c.accessVlan != vlan && c.voice!=vlan) continue;
            if (c.mode == PortMode::Trunk && !c.trunkAllowed.empty() &&
                !c.trunkAllowed.count(vlan)) continue;
            forwardOut(p.get(), ingress, frame, vlan, ethertype, hdrLen);
        }
    }

    // ---------- команды управления ----------
    void vlanCreate(uint16_t id, const std::string& name = "") {
        if(!id||id>4094||vtpMode=="client")return;
        auto value=name.empty()?"VLAN"+std::to_string(id):name;
        if(vlans.count(id)&&vlans[id].name==value)return;
        vlans[id] = {id,value};vlanChanged();
    }
    void setAccess(Port* p, uint16_t vlan) {
        portCfg[p].dynamic.clear();portCfg[p].mode = PortMode::Access;
        portCfg[p].accessVlan = vlan;
        if (!vlans.count(vlan)) vlanCreate(vlan);
        moveLearned(logical(p),logical(p));
        if(perVlan&&clockActive)recompute();
    }
    void setTrunk(Port* p) {
        portCfg[p].dynamic.clear();portCfg[p].mode = PortMode::Trunk;
        moveLearned(logical(p),logical(p));
        if(perVlan&&clockActive)recompute();
    }

    std::string macTableStr() const {
        std::string out = "Таблица MAC-адресов\nVlan  Mac              Порт\n";
        for (auto& [key, e] : macTable) {
            uint16_t vlan = uint16_t(key >> 48);
            Mac m;
            for (int i = 0; i < 6; i++) m.b[i] = uint8_t(key >> (40 - 8 * i));
            auto group=portCfg.at(e.port).group;
            auto name=group?"Po"+std::to_string(group):e.port->name;
            out += std::to_string(vlan) + "     " + m.str() + "   " + name + "\n";
        }
        return out;
    }

    std::string vlanStr() const {
        std::string out = "VLAN  Имя          Порты\n";
        for (auto& [id, v] : vlans) {
            out += std::to_string(id) + "     " + v.name;
            for (int k = (int)v.name.size(); k < 13; k++) out += " ";
            bool first = true;
            for (auto& pp : ports) {
                auto ci = portCfg.find(pp.get());
                if (ci != portCfg.end() && ci->second.mode == PortMode::Access && ci->second.accessVlan == id) {
                    if (!first) out += ", ";
                    out += pp->name;
                    first = false;
                }
            }
            out += "\n";
        }
        return out;
    }

    std::string stpStr(uint16_t vlan=0)const{
        if(vlan&&!vlans.count(vlan))return "% VLAN не создана. Проверьте show vlan.\n";
        if(!perVlan||vlan){
            const auto* s=instance(vlan);
            return s?treeText(*s):"% Дерево пока не запущено.\n";
        }
        auto out=treeText(*this);
        for(auto& [_,s]:extraTrees)out+=treeText(s);
        return out;
    }
    std::string treeText(const TreeInstance& s)const{
        std::string out=perVlan?"VLAN "+std::to_string(s.vid)+(rapid?" · Rapid PVST+":" · PVST+"):
            rapid?"Rapid spanning tree (IEEE 802.1w)":"Spanning tree (IEEE 802.1D)";
        const auto id=s.rootId;
        char buf[192];
        snprintf(buf,sizeof buf,"\n  Корень: приоритет %u, MAC %02x:%02x:%02x:%02x:%02x:%02x%s\n",
            unsigned(id>>48),uint8_t(id>>40),uint8_t(id>>32),uint8_t(id>>24),uint8_t(id>>16),uint8_t(id>>8),uint8_t(id),
            id==bridgeId(s.vid)?" (этот мост — корень)":"");
        out+=buf;
        if(perVlan)out+="  Приоритет моста "+std::to_string(priorityFor(s.vid))+"   sys-id-ext "+std::to_string(s.vid)+"\n";
        out+="  Стоимость до корня: "+std::to_string(s.rootPathCost)+"\n";
        for(auto& pp:ports){
            auto p=pp.get();
            if(!treeMember(p,s.vid))continue;
            out+="  "+p->name+": "+stpStateName(portState(p,s.vid));
            if(auto group=portCfg.at(p).group)out+=" (Po"+std::to_string(group)+")";
            auto main=logical(p);
            if(main&&carrier(*main)){
                if(inconsistent(main,s.vid))out+=" (PVID-inconsistent)";
                else if(main==s.rootPort)out+=" (root)";
                else if(isDesignated(s,main))out+=" (designated)";
                else out+=" (alternate)";
                if(rapid&&!rapidOn(s,main))out+=" STP";
                out+="   cost "+std::to_string(portCost(main,s.vid));
            }
            out+="\n";
        }
        return out;
    }
};

} // namespace net
