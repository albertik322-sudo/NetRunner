// SwitchL2.h -- коммутатор уровня 2 полного профиля:
// VLAN по IEEE 802.1Q (access/trunk, тегирование/растегирование на выходе,
// PVID, native VLAN на транках), MAC-learning отдельно per-VLAN,
// STP по IEEE 802.1D: выборы корня, root/designated порты, состояния
// blocking/listening/learning/forwarding, BPDU с настоящим форматом,
// таймеры hello 2с / max age 20с / forward delay 15с.
// Семантика проверена по jfnetworker stp.rs/stp98.rs (MIT).
#pragma once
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

class SwitchL2 : public Node {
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
        std::set<Mac> learned;
        unsigned violations=0;
        uint16_t voice=0,group=0;
        uint32_t stormPps=0;
        bool dhcpTrusted=false,arpTrusted=false,sourceGuard=false;
        bool nonegotiate=false;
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
    bool rapid = false;
    bool edge(Port* p) const {
        return carrier(*p) && p->link->end[1-p->linkEnd]->owner->kind!=Kind::Switch;
    }
    void linksChanged() {
        controlLinksChanged();
        if(!bindings.empty()||!requests.empty())expireBindings();
        for(auto& pp:ports){
            auto p=pp.get();
            if(!carrier(*p)) {
                bestBpdu.erase(p); stpState[p]=StpPortState::Disabled;
            }
        }
        macTable.clear();
        recompute();
    }
    uint16_t bridgePriority = 32768;
    std::map<Port*, uint32_t> portCost;         // по умолчанию из скорости
    // состояние автомата
    uint64_t rootId = 0;                        // текущий известный корень
    uint32_t rootPathCost = 0;
    Port* rootPort = nullptr;
    std::map<Port*, StpPortState> stpState;
    std::map<Port*, StpBpdu> bestBpdu;          // лучший BPDU на порту
    std::map<Port*, Ns> bpduAge;                // когда получен
    std::map<Port*, Ns> stateSince;             // для listening->learning->forwarding
    uint32_t stpEpoch = 0;
    uint32_t tcEpoch = 0;
    Ns changedUntil=0;
    void topologyChanged(){
        macTable.clear();
        if(eng)changedUntil=eng->now()+Ns(2*helloTimeS)*SEC;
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
        // стоимость порта по 802.1D: 19 для 100Мбит, 4 для 1Гбит, 2 для 10Гбит
        if (speed >= 10'000'000'000ull) portCost[p] = 2;
        else if (speed >= 1'000'000'000ull) portCost[p] = 4;
        else if (speed >= 100'000'000ull) portCost[p] = 19;
        else portCost[p] = 100;
        return p;
    }

    uint64_t bridgeId() const {
        // priority + системный MAC (младший MAC коммутатора)
        uint64_t mac48 = 0;
        if (!ports.empty())
            for (int i = 0; i < 6; i++) mac48 = (mac48 << 8) | ports[0]->mac.b[i];
        return (uint64_t(bridgePriority) << 48) | mac48;
    }

    static uint64_t macKey(uint16_t vlan, Mac mac) {
        uint64_t v = 0;
        for (int i = 0; i < 6; i++) v = (v << 8) | mac.b[i];
        return (uint64_t(vlan) << 48) | v;
    }

#include "Inspection.inc"
#include "Aggregation.inc"
    bool clockActive=false;
    void boot(Engine& e) override {
        eng = &e;
        clockActive=false;
        expireBindings(true);
        members.clear();pendingVtp.clear();vtpPorts.clear();nextVtp=0;
        for(auto& pp:ports){members[pp.get()]={};stpState[pp.get()]=StpPortState::Disabled;}
        if(hasBundles)regroup();
        if (!stpEnabled){
            if(hasBundles||!vtpDomain.empty())scheduleStateMachine();
            return;
        }
        rootId = bridgeId(); // изначально считаем себя корнем — как в жизни
        for (auto& pp : ports) {
            if (carrier(*pp) && logical(pp.get())==pp.get()) {
                stpState[pp.get()] = (edge(pp.get())||portCfg[pp.get()].portfast) ? StpPortState::Forwarding : StpPortState::Listening;
                stateSince[pp.get()] = e.now();
            }
        }
        recompute();
        scheduleHello();
        scheduleStateMachine();
    }

    // ---------- периодические процессы STP ----------
    void scheduleHello() {
        if (!eng) return;
        uint32_t ep = ++stpEpoch;
        eng->scheduleEpochFor(this, helloTimeS * SEC, &stpEpoch, ep, [this]() {
            if (stpEnabled && rootId == bridgeId()) {
                // корень шлёт hello из всех designated портов — мы корень, шлём везде
                for (auto& pp : ports)
                    if (pp->up && pp->link) sendBpdu(pp.get());
            } else if (stpEnabled) {
                // не корень: ретранслируем hello в designated порты
                for (auto& pp : ports)
                    if (pp->up && pp->link && isDesignated(pp.get())) sendBpdu(pp.get());
            }
            scheduleHello();
        });
    }

    void scheduleStateMachine() {
        if (!eng) return;
        clockActive=true;
        uint32_t ep = ++tcEpoch;
        eng->scheduleEpochFor(this, 1 * SEC, &tcEpoch, ep, [this]() {
            stpTick();
            scheduleStateMachine();
        });
    }

    void stpTick() {
        if (!eng || !powered) return;
        controlTick();
        Ns now = eng->now();
        for(auto i=macTable.begin();i!=macTable.end();)
            if(now-i->second.learnedAt>=agingTime) i=macTable.erase(i); else ++i;
        recompute();
        for (auto& pp : ports) {
            Port* p = pp.get();
            if(logical(p)!=p)continue;
            // старение BPDU: max age истёк — пересмотр роли порта
            auto it = bestBpdu.find(p);
            if (it != bestBpdu.end() && now - bpduAge[p] > maxAgeS * SEC) {
                bestBpdu.erase(it);
                recompute();
            }
            // продвижение listening -> learning -> forwarding
            auto st = stpState[p];
            Ns since = stateSince[p];
            if (st == StpPortState::Listening && now - since >= (rapid?1:forwardDelayS) * SEC) {
                stpState[p] = StpPortState::Learning;
                stateSince[p] = now;
            } else if (st == StpPortState::Learning && now - since >= (rapid?1:forwardDelayS) * SEC) {
                stpState[p] = StpPortState::Forwarding;
                if(!edge(p)&&!portCfg[p].portfast)topologyChanged();
                stateSince[p] = now;
                if (log) log(p->name + ": переходит в forwarding");
            }
        }
        reflectMembers();
    }

    bool isDesignated(Port* p) const {
        // порт designated если наш мост даёт лучший путь к корню для этого сегмента
        auto it = bestBpdu.find(p);
        if (it == bestBpdu.end()) return true;
        if(rootId!=it->second.rootId) return rootId<it->second.rootId;
        uint64_t theirBridge = it->second.bridgeId;
        uint32_t theirCost = it->second.rootPathCost;
        if (rootPathCost < theirCost) return true;
        if (rootPathCost == theirCost && bridgeId() < theirBridge) return true;
        return false;
    }

    void recompute() {
        // выбор корня: лучший из себя и полученных BPDU
        uint64_t bestRoot = bridgeId();
        uint32_t bestCost = 0;
        Port* bestPort = nullptr;
        for (auto& [p, bp] : bestBpdu) {
            if (!carrier(*p)||logical(p)!=p) continue;
            uint32_t costVia = bp.rootPathCost + portCost[p];
            if (bp.rootId < bestRoot ||
                (bp.rootId == bestRoot && bestPort && (costVia < bestCost || (costVia==bestCost && bpduBetter(bp,bestBpdu.at(bestPort))))) ||
                (bp.rootId == bestRoot && !bestPort && bp.rootId != bridgeId())) {
                if (bp.rootId != bridgeId() || bp.rootId < bestRoot) {
                    bestRoot = bp.rootId;
                    bestCost = costVia;
                    bestPort = p;
                }
            }
        }
        if(rootId!=bestRoot||rootPort!=bestPort)topologyChanged();
        rootId = bestRoot;
        if (bestPort) {
            rootPathCost = bestCost;
            rootPort = bestPort;
        } else {
            rootPathCost = 0;
            rootPort = nullptr;
        }
        // состояния портов
        for (auto& pp : ports) {
            Port* p = pp.get();
            if (!carrier(*p)||logical(p)!=p) { stpState[p] = StpPortState::Disabled; continue; }
            if(stpState[p]==StpPortState::Disabled) {
                stpState[p]=(edge(p)||portCfg[p].portfast)?StpPortState::Forwarding:StpPortState::Listening;
                stateSince[p]=eng?eng->now():0;
            }
            if (p == rootPort) {
                if (stpState[p] == StpPortState::Blocking) {
                    stpState[p] = StpPortState::Listening;
                    stateSince[p] = eng ? eng->now() : 0;
                }
            } else if (!isDesignated(p)) {
                if(stpState[p]==StpPortState::Forwarding)topologyChanged();
                stpState[p] = StpPortState::Blocking;
                stateSince[p] = eng ? eng->now() : 0;
            } else {
                if (stpState[p] == StpPortState::Blocking) {
                    stpState[p] = StpPortState::Listening;
                    stateSince[p] = eng ? eng->now() : 0;
                }
            }
        }
        reflectMembers();
    }

    // сравнение векторов приоритета BPDU (RFC 802.1D 9.2.5 упрощённо)
    bool bpduBetter(const StpBpdu& a, const StpBpdu& b) {
        if (a.rootId != b.rootId) return a.rootId < b.rootId;
        if (a.rootPathCost != b.rootPathCost) return a.rootPathCost < b.rootPathCost;
        if (a.bridgeId != b.bridgeId) return a.bridgeId < b.bridgeId;
        return a.portId < b.portId;
    }

    void sendBpdu(Port* p) {
        if(logical(p)!=p||!carrier(*p))return;
        StpBpdu b;
        b.tc = eng&&eng->now()<changedUntil;
        b.rootId = rootId;
        b.rootPathCost = rootPathCost;
        b.bridgeId = bridgeId();
        for(size_t i=0;i<ports.size();++i) if(ports[i].get()==p) b.portId=uint16_t(0x8001+i);
        if(rapid){b.version=2;b.type=2;}
        if(rootPort && bestBpdu.count(rootPort)){
            auto age=bestBpdu.at(rootPort).messageAge+256u;
            if(age>=maxAgeS*256u)return;
            b.messageAge=uint16_t(age);
        }
        b.maxAge = maxAgeS * 256;
        b.helloTime = helloTimeS * 256;
        b.forwardDelay = forwardDelayS * 256;
        std::vector<uint8_t> pl;
        // LLC SNAP заголовок для STP: dsap 0x42 ssap 0x42 control 0x03
        b.write(pl);
        pl.insert(pl.begin(), {0x42, 0x42, 0x03});
        if(rapid) pl.push_back(0);
        Frame f = makeFrame(stpMulticast(), p->mac, uint16_t(pl.size()), pl); // len-поле вместо ethertype (802.3)
        if (eng) sendFrame(*eng, *p, std::move(f));
    }

    // ---------- главная логика пересылки ----------

    void onFrame(Port& physical, const Frame& frame) override {
        if (!powered) return;
        auto eth = EthHdr::parse(frame);
        if (!eth) return;

        if(receiveControl(&physical,frame,*eth))return;
        auto member=logical(&physical);
        if(!member){decision="EtherChannel. Порт ожидает согласования с соседом.";return;}
        if(rateLimited(&physical,*eth))return;
        Port& port=*member;
        // BPDU — всегда принимаем, даже в blocking (802.1D)
        if (eth->dst == stpMulticast()) {
            decision="BPDU обрабатывается локально для выбора дерева STP.";
            if(portCfg[&physical].guard){
                ++blocked[&physical].guard;
                guardNote("BPDU Guard",physical,0,"На клиентском порту появился BPDU. Порт отключён.");
                physical.up=false;linksChanged();return;
            }
            const uint8_t* pl = frame.data() + EthHdr::LEN;
            if (frame.size() >= EthHdr::LEN + 3 + 35 && rd16(pl)==0x4242 && pl[2]==3) {
                auto bp = StpBpdu::parse(pl + 3, frame.size() - EthHdr::LEN - 3);
                if (bp && stpEnabled && !bp->protocolId && bp->messageAge<bp->maxAge && (bp->type==0||bp->type==2)) {
                    if(bp->tc){
                        for(auto pos=macTable.begin();pos!=macTable.end();)
                            if(pos->second.port!=&port&&!edge(pos->second.port))pos=macTable.erase(pos);else ++pos;
                    }
                    bool isNew = !bestBpdu.count(&port) || bpduBetter(*bp, bestBpdu[&port]) ||
                                 bestBpdu[&port].rootId != bp->rootId || bestBpdu[&port].rootPathCost != bp->rootPathCost;
                    if (isNew) {
                        bestBpdu[&port] = *bp;
                        bpduAge[&port] = eng ? eng->now() : 0;
                        recompute();
                    } else {
                        bpduAge[&port] = eng ? eng->now() : 0;
                    }
                }
            }
            return; // BPDU никогда не пересылаются
        }

        // STP: порт в blocking/listening не пересылает и не учит;
        // learning — учит, но не пересылает (802.1D)
        auto st = stpEnabled ? stpState[&port] : StpPortState::Forwarding;
        if (st == StpPortState::Blocking || st == StpPortState::Listening ||
            st == StpPortState::Disabled) {decision="STP не разрешает пересылку через этот порт.";return;}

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
        if(cfg.secure && !eth->src.isMulticast()) {
            if(!cfg.learned.count(eth->src) && (int)cfg.learned.size()>=cfg.maximum) {
                guardNote("Port Security",port,vlan,"Превышен лимит MAC-адресов.");
                if(cfg.violation!="protect") ++cfg.violations;
                if(cfg.violation=="shutdown") {port.up=false;linksChanged();}
                return;
            }
            cfg.learned.insert(eth->src);
        }
        // ingress-правила 802.1Q
        if (cfg.mode == PortMode::Access) {
            if (vlan != 0 && vlan != cfg.accessVlan && vlan != cfg.voice) return;
            if(!vlan) // тегированный кадр на access — отброс
            vlan = cfg.accessVlan;
        } else {
            // trunk: нетегированный — native vlan
            if (vlan == 0) vlan = cfg.nativeVlan;
            if (!cfg.trunkAllowed.empty() && !cfg.trunkAllowed.count(vlan)) return;
        }
        if (!vlans.count(vlan)) return; // несуществующий vlan — в никуда

        Ns now = eng ? eng->now() : 0;

        if((snooping||cfg.sourceGuard||!inspectVlans.empty())&&st==StpPortState::Forwarding&&
           !inspectIngress(port,vlan,*eth,ethertype,frame.data()+hdrLen,frame.size()-hdrLen))return;
        // обучение per-VLAN — только в learning/forwarding
        if (!eth->src.isMulticast() && !eth->src.isZero()) {
            macTable[macKey(vlan, eth->src)] = {&port, now};
        }

        decision="VLAN "+std::to_string(vlan)+". MAC отправителя изучен.";
        if (st == StpPortState::Learning) return;

        if(managementInput&&managementInput(vlan,*eth,ethertype,frame,hdrLen)){
            decision+=" Получатель — интерфейс управления.";return;
        }

        // --- пересылка ---
        bool isFlood = eth->dst.isBroadcast() || eth->dst.isMulticast() ||
                       !macTable.count(macKey(vlan, eth->dst));
        if (!isFlood) {
            auto& e = macTable[macKey(vlan, eth->dst)];
            if(!carrier(*e.port)||(stpEnabled&&stpState[e.port]!=StpPortState::Forwarding)){
                macTable.erase(macKey(vlan,eth->dst));
                floodFrame(port,frame,vlan,ethertype,hdrLen);return;
            }
            if (now - e.learnedAt > agingTime) {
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
            auto st = stpState[out];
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
            wr16(f.data() + EthHdr::LEN, vlan);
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
        if (!vlans.count(vlan)) vlanCreate(vlan); // как в IOS: VLAN создаётся автоматически
    }
    void setTrunk(Port* p) {
        portCfg[p].dynamic.clear();portCfg[p].mode = PortMode::Trunk;
    }

    std::string macTableStr() const {
        std::string out = "Таблица MAC-адресов\nVlan  Mac              Порт\n";
        for (auto& [key, e] : macTable) {
            uint16_t vlan = uint16_t(key >> 48);
            Mac m;
            for (int i = 0; i < 6; i++) m.b[i] = uint8_t(key >> (40 - 8 * i));
            out += std::to_string(vlan) + "     " + m.str() + "   " + e.port->name + "\n";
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

    std::string stpStr() {
        std::string out = "Spanning tree (IEEE 802.1D)\n";
        char buf[128];
        snprintf(buf, sizeof buf, "  Корень: приоритет %llu, MAC %02x:%02x:%02x:%02x:%02x:%02x%s\n",
                 (unsigned long long)(rootId >> 48),
                 uint8_t(rootId >> 40), uint8_t(rootId >> 32), uint8_t(rootId >> 24),
                 uint8_t(rootId >> 16), uint8_t(rootId >> 8), uint8_t(rootId),
                 rootId == bridgeId() ? " (этот мост — корень)" : "");
        out += buf;
        out += "  Стоимость до корня: " + std::to_string(rootPathCost) + "\n";
        for (auto& p : ports) {
            out += "  " + p->name + ": " + stpStateName(stpState.count(p.get()) ? stpState.at(p.get()) : StpPortState::Disabled);
            if(auto group=portCfg[p.get()].group)out+=" (Po"+std::to_string(group)+")";
            if (p.get() == rootPort) out += " (root)";
            else if (isDesignated(p.get())) out += " (designated)";
            out += "\n";
        }
        return out;
    }
};

} // namespace net
