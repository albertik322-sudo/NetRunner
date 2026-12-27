// Node.h -- узлы, порты и кабели.
// Кабель моделируется честно: задержка сериализации (биты/битрейт) — кадр нельзя
// принять раньше, чем он целиком уйдёт в линию, и очередь: следующий кадр ждёт,
// пока предыдущий досериализуется. Плюс задержка распространения (~5 нс/м меди).
#pragma once
#include "Types.h"
#include "Frame.h"
#include "Engine.h"
#include <vector>
#include <memory>
#include <string>
#include <functional>

namespace net {

class Node;
class Link;
struct Port;

// наблюдатель за прохождением кадра — для визуализации и захвата пакетов
struct FrameSight {
    const Link* link;
    int dir;           // 0: end0 -> end1, 1: end1 -> end0
    const Frame* frame;
    Ns time;
    uint64_t serial = 0;
    int parent=0;
    Ns serialization=0,propagation=0,queued=0;
    double metres=0;
};
inline std::function<void(const FrameSight&)> g_onFrame; // глобальный коллбэк (UI, pcap)

// ---------------- Порт устройства ----------------
struct Port {
    std::string name;       // "Fa0/1", "eth0"
    Mac mac;
    uint64_t speed = 100'000'000; // бит/с, FastEthernet по умолчанию
    bool up = true;         // линк есть/нет (административно + физически)
    Node* owner = nullptr;
    Link* link = nullptr;   // подключённый кабель или nullptr
    bool radio=false;
    int linkEnd = -1;       // какой конец кабеля — наш (0/1)

    // статистика, как у настоящего интерфейса (show interfaces)
    uint64_t rxFrames = 0, txFrames = 0, rxBytes = 0, txBytes = 0;
    uint64_t rxUnicast = 0, txUnicast = 0;
};

// ---------------- Кабель (точка-точка) ----------------
class Link {
public:
    std::function<void(const FrameSight&)> observe;
    std::function<int(uint64_t)> lookup;
    std::function<void(uint64_t,const std::string&)> delivered;
    // A wireless association first allows EAPOL only. Other EtherTypes stay
    // blocked until the simulated station and access point agree on the key.
    bool authorized=true;
    // A disconnected line keeps the chosen ports and their administrative state.
    bool signal=true;
    void flush(){
        ++epoch[0];++epoch[1];
        busyUntil[0]=busyUntil[1]=0;
        receiveReady[0]=receiveReady[1]=0;
    }
    // Half-duplex airtime is shared by all stations on one simulated radio.
    // The association owns no device pointers outside the lifetime of the link.
    struct Medium {
        Ns busy=0;
        std::vector<std::weak_ptr<Medium>> nearby;
        Ns available(Ns earliest) const {
            earliest=std::max(earliest,busy);
            for(const auto& peer:nearby)if(auto p=peer.lock())earliest=std::max(earliest,p->busy);
            return earliest;
        }
    };
    std::shared_ptr<Medium> air;
    std::function<void(int,const Frame&)> control;
    uint64_t sequence = 0;
    Port* end[2] = {nullptr, nullptr};
    uint32_t epoch[2] = {0, 0};   // поколения направлений — отмена при отключении
    Ns busyUntil[2] = {0, 0};     // когда освободится передатчик направления
    Ns receiveReady[2]={0,0};   // начало следующего кадра на дальнем конце
    double lengthM = 1.0;         // длина в метрах — влияет на задержку распространения

    static constexpr double copperNsPerMetre=5.;
    Ns propDelay() const {
        // скорость распространения в меди ~ 2/3 c => ~5 нс/м
        return Ns((air?3.33564:copperNsPerMetre) * lengthM + 0.5);
    }

    // порт port передаёт кадр в кабель (реализация ниже — нужен полный тип Node)
    void transmit(Engine& eng, Port* port, Frame frame,bool association=false);

    // отключение конца: все летящие к нему кадры умирают
    void detach(int whichEnd) { epoch[1 - whichEnd]++; end[whichEnd] = nullptr; }
};

// ---------------- Узел (устройство) ----------------
class Node {
public:
    enum class Kind { Pc, Server, Switch, Router };
    Kind kind;
    std::string hostname;
    std::vector<std::unique_ptr<Port>> ports;
    bool powered = true;
    std::string decision;
    int receiving=0;
    // Optional stacks use their own timers and leave IPv4-only scenarios silent.
    std::function<void(int,const uint8_t*,size_t,Mac)> receive6;
    std::function<void(int,const uint8_t*,size_t,Mac)> receiveMpls;
    bool carrier(const Port& p) const {
        if (!powered || !p.up || !p.link || p.linkEnd < 0) return false;
        Port* remote = p.link->end[1-p.linkEnd];
        return p.link->signal && p.link->authorized && remote && remote->up && remote->owner->powered;
    }
    // координаты на холсте — часть модели, чтобы топология сохранялась целиком
    double x = 0, y = 0;

    explicit Node(Kind k) : kind(k) {}
    virtual ~Node() = default;

    // кадр пришёл на порт — поведение зависит от типа устройства
    virtual void onFrame(Port& port, const Frame& frame) = 0;

    // тик питания/инициализации
    virtual void boot(Engine&) {}

    Port* addPort(const std::string& name, uint64_t speed = 100'000'000) {
        auto p = std::make_unique<Port>();
        p->name = name;
        p->speed = speed;
        p->owner = this;
        ports.push_back(std::move(p));
        return ports.back().get();
    }

    Port* port(const std::string& name) {
        for (auto& p : ports) if (p->name == name) return p.get();
        return nullptr;
    }

    // передача кадра через порт в кабель
    void sendFrame(Engine& eng, Port& port, Frame frame) {
        if (!powered || !port.up || !port.link) return;
        port.link->transmit(eng, &port, std::move(frame));
    }
};

// реализация: Node здесь уже полный тип
inline void Link::transmit(Engine& eng, Port* port, Frame frame,bool association) {
    int dir = (port == end[0]) ? 0 : 1;
    if(!signal||(!association&&!port->owner->carrier(*port)))return;
    if(association&&(!control||!end[0]||!end[1]||!end[0]->owner->powered||!end[1]->owner->powered))return;
    Port* dst = end[1 - dir];
    const uint64_t bps = std::min(port->speed,dst->speed);
    if(!bps)return;
    const auto serialize = [bps](uint64_t octets) {
        const auto numerator=octets*8'000'000'000ull;
        return Ns(numerator/bps+(numerator%bps!=0));
    };
    // Freeze the path for the entire reservation, including queueing. A later
    // edit may change the next packet, never the bytes already on this lane.
    const Ns propagation=propDelay();
    Ns txTime,slot;
    Ns start = eng.now() > busyUntil[dir] ? eng.now() : busyUntil[dir];
    if(air){
        start=air->available(start);
        // Preamble, inter-frame spacing, MAC acknowledgement and mean backoff.
        slot=txTime=serialize(frame.size())+112*US;
        air->busy=start+txTime;
    }else{
        // Full-duplex Ethernet. Pad the MAC frame without changing the IP
        // datagram. The observer sees padding, but no preamble, SFD or FCS.
        // RFC 894 and RFC 2544 Appendix B. The gap delays the next sender
        // on this lane, never the delivery of the frame just serialized.
        constexpr size_t minimum=60,preamble=8,fcs=4,gap=12;
        if(frame.size()>=EthHdr::LEN&&frame.size()<minimum)frame.bytes.resize(minimum,0);
        const auto wire=preamble+frame.size()+fcs;
        txTime=serialize(wire);
        slot=serialize(wire+gap);
        // A shorter cable must not let the next frame overtake a previous one.
        if(receiveReady[dir]>start+propagation)start=receiveReady[dir]-propagation;
        receiveReady[dir]=start+slot+propagation;
    }
    Ns arrive = start + txTime + propagation;
    busyUntil[dir] = start + slot;

    port->txFrames++; port->txBytes += frame.size();
    if(frame.size()>=14&&!(frame.data()[0]&1))++port->txUnicast;

    auto serial = ++sequence;
    auto watch = observe ? observe : g_onFrame;
    if (watch) {
        eng.scheduleEpochFor(this,start-eng.now(),&epoch[dir],epoch[dir],
            [this,dir,start,serial,watch,copy=frame,parent=port->owner->receiving,
             txTime,propagation,queued=start-eng.now(),metres=lengthM]() {
                watch(FrameSight{this,dir,&copy,start,serial,parent,txTime,propagation,queued,metres});
            });
    }
    // epoch НЕ трогаем при передаче: он инвалидирует летящие кадры только
    // при физическом отключении кабеля (detach)
    uint32_t ep = epoch[dir];
    uint32_t* epRef = &epoch[dir];
    eng.scheduleEpochFor(this,arrive - eng.now(), epRef, ep, [this,serial,dst,association,dir,frame=std::move(frame)]() mutable {
        if (!dst || (!association&&!dst->owner->carrier(*dst))) {
            if (delivered) delivered(serial,"Линия отключена во время передачи.");
            return;
        }
        dst->owner->decision.clear();
        dst->rxFrames++; dst->rxBytes += frame.size();
        if(frame.size()>=14&&!(frame.data()[0]&1))++dst->rxUnicast;
        dst->owner->receiving=lookup?lookup(serial):0;
        if(association){if(control)control(dir,frame);}
        else dst->owner->onFrame(*dst,frame);
        dst->owner->receiving=0;
        if (delivered) delivered(serial,dst->owner->decision);
    });
}

// соединить два порта кабелем; если был другой — отсоединить
inline std::unique_ptr<Link> connect(Port* a, Port* b) {
    auto link = std::make_unique<Link>();
    link->end[0] = a; link->end[1] = b;
    if (a) { a->link = link.get(); a->linkEnd = 0; }
    if (b) { b->link = link.get(); b->linkEnd = 1; }
    return link;
}

} // namespace net
