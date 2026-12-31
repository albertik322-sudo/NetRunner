// Node.h -- узлы, порты и кабели.
// Кабель моделируется честно: задержка сериализации (биты/битрейт) — кадр нельзя
// принять раньше, чем он целиком уйдёт в линию, и очередь: следующий кадр ждёт,
// пока предыдущий досериализуется. Плюс задержка распространения (~5 нс/м меди).
#pragma once
#include "Types.h"
#include "Frame.h"
#include "Engine.h"
#include "AirMac.h"
#include "Ecn.h"
#include <vector>
#include <memory>
#include <string>
#include <functional>

namespace net {

namespace phy {class EthernetMac;class TrafficQueue;}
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
    Ns ack=0;
    unsigned attempts=0,collisions=0;
    bool group=false,lost=false;
    phy::Access access=phy::Access::Dcf;
    Ns protection=0;
    unsigned requests=0,hidden=0;
    bool captured=false;
    phy::ForeignSignal foreign={};
    int band=-1;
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
    uint64_t rxUnicast=0,txUnicast=0,rxMulticast=0,txMulticast=0,rxBroadcast=0,txBroadcast=0;
    uint64_t ceMarks=0,earlyDrops=0;
    uint64_t deferrals=0,lateCollisions=0,excessiveCollisions=0,backoffSlots=0;
    Ns countersAt=0;
    void clearCounters(Ns now){
        ceMarks=earlyDrops=deferrals=lateCollisions=excessiveCollisions=backoffSlots=0;
        countersAt=now;rxFrames=txFrames=rxBytes=txBytes=rxUnicast=txUnicast=0;
        rxMulticast=txMulticast=rxBroadcast=txBroadcast=txDrops=rxErrors=retries=collisions=retryDrops=queuePeak=0;
    }
    uint64_t txDrops=0,rxErrors=0,retries=0,collisions=0,retryDrops=0,queuePeak=0;
    uint64_t negotiated() const;
    bool halfDuplex() const;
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
        for(auto& q:egress)q.reset();
        radioLifetime.reset();halfMac.reset();
        for(auto& q:shaped)q.reset();
    }
    // Half-duplex airtime is shared by all stations on one simulated radio.
    // The association owns no device pointers outside the lifetime of the link.
    using Medium=phy::AirMedium;
    phy::Egress egress[2];
    phy::WireProfile profile;
    std::shared_ptr<phy::EthernetMac> halfMac;
    std::shared_ptr<phy::TrafficQueue> shaped[2];
    void scheduleTraffic(Engine&,int,Frame,int,uint64_t,uint64_t,uint64_t);
    phy::ServiceStats trafficStats(int dir)const;
    void updateService(int dir,const phy::ServiceProfile& policy);
    void contend(Engine&,int,Frame,int,uint64_t,uint64_t,uint64_t);
    phy::AirFormat wifi;
    double wifiBasicMargin=100,wifiBasicUpMargin=100;
    uint64_t stationId=0;
    std::shared_ptr<unsigned> radioLifetime;
    bool reach()const{return air||profile.supports(lengthM);}
    void reserve(Engine&,int,Frame,bool,int,uint64_t,Ns,Ns,double,Ns,phy::AirResult,int band=-1);
    std::shared_ptr<Medium> air;
    std::function<void(int,const Frame&)> control;
    uint64_t sequence = 0;
    Port* end[2] = {nullptr, nullptr};
    uint32_t epoch[2] = {0, 0};   // поколения направлений — отмена при отключении
    Ns busyUntil[2] = {0, 0};     // когда освободится передатчик направления
    Ns receiveReady[2]={0,0};   // начало следующего кадра на дальнем конце
    double lengthM = 1.0;         // длина в метрах — влияет на задержку распространения

    static constexpr double copperNsPerMetre=5.;
    static Ns copperDelay(double metres){return Ns(copperNsPerMetre*metres+.5);}
    Ns propDelay(int dir=0)const{
        return air?Ns(3.33564*lengthM+.5):copperDelay(lengthM)+profile.transit.delay(dir);
    }

    // порт port передаёт кадр в кабель (реализация ниже — нужен полный тип Node)
    void transmit(Engine& eng, Port* port, Frame frame,bool association=false);

    // отключение конца: все летящие к нему кадры умирают
    void detach(int whichEnd) { if(air||halfMac||shaped[0]||shaped[1])flush();else epoch[1 - whichEnd]++; end[whichEnd] = nullptr; }
};

inline bool Port::halfDuplex() const {
    return link&&!link->air&&linkEnd>=0&&linkEnd<=1&&link->profile.half(linkEnd);
}
inline uint64_t Port::negotiated() const {
    if(!link||linkEnd<0||linkEnd>1||!link->end[1-linkEnd])return speed;
    return link->profile.rate(speed,link->end[1-linkEnd]->speed);
}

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
    Frame::Resolution resolving{};
    // An ARP reply or NA releases one or more datagrams. They have
    // different arrival times and parents. Preserve both the original
    // predecessor and the frame which completed neighbour resolution.
    struct Release {
        Node& node;
        int previous;
        Frame::Resolution saved;
        Release(Node& owner,int parent,Ns elapsed,bool ndp=false)
            :node(owner),previous(owner.receiving),saved(owner.resolving){
            node.receiving=parent;
            node.resolving={elapsed,previous,ndp};
        }
        ~Release(){node.receiving=previous;node.resolving=saved;}
        Release(const Release&)=delete;
        Release& operator=(const Release&)=delete;
    };
    uint64_t floodStamp=0; // same AP multicast as seen on all virtual station ports
    // Optional stacks use their own timers and leave IPv4-only scenarios silent.
    std::function<void(int,const uint8_t*,size_t,Mac)> receive6;
    std::function<void(int,const uint8_t*,size_t,Mac)> receiveMpls;
    bool carrier(const Port& p) const {
        if (!powered || !p.up || !p.link || p.linkEnd < 0) return false;
        Port* remote = p.link->end[1-p.linkEnd];
        return p.link->signal && p.link->reach() && p.link->authorized && remote && remote->up && remote->owner->powered;
    }
    // координаты на холсте — часть модели, чтобы топология сохранялась целиком
    double x = 0, y = 0;

    explicit Node(Kind k) : kind(k) {}
    virtual ~Node() = default;

    // кадр пришёл на порт — поведение зависит от типа устройства
    virtual void onFrame(Port& port, const Frame& frame) = 0;

    // тик питания/инициализации
    virtual void boot(Engine&) {}
    // Immediate loss or restoration of carrier on a directly attached port.
    virtual void carrierChange() {}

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
        frame.resolution=resolving;
        port.link->transmit(eng, &port, std::move(frame));
    }
};

// Both the Ethernet serializer and the radio scheduler finish here. A rejected
// frame never reaches the network stack. A full transmit FIFO generates no PCAP.
inline void Link::reserve(Engine& eng,int dir,Frame frame,bool association,int parent,
                          uint64_t serial,Ns enqueued,Ns start,double metres,Ns propagation,
                          phy::AirResult result,int band){
    auto src=end[dir],dst=end[1-dir];
    const Ns arrive=start+result.duration+propagation;
    busyUntil[dir]=std::max(busyUntil[dir],start+result.duration+result.ack);
    auto watch=observe?observe:g_onFrame;
    // Counters refer to frames actually put on the wire, not reservations
    // invalidated by a shutdown while still waiting for a turn.
    bool broadcast=frame.size()>=14&&frame.data()[0]==255&&
        std::all_of(frame.data()+1,frame.data()+6,[](auto x){return x==255;});
    auto count=[src,wireless=bool(air),n=frame.size(),single=frame.size()>=14&&!(frame.data()[0]&1),broadcast,result]{
        ++src->txFrames;src->txBytes+=n;
        if(single)++src->txUnicast;
        else if(broadcast)++src->txBroadcast;
        else if(n>=14)++src->txMulticast;
        if(wireless&&result.attempt){
            src->retries+=result.attempt-1;
            src->collisions+=result.collisions;
            if(result.lost&&!result.group)++src->retryDrops;
        }
    };
    bool delayed=start>eng.now();
    if(!delayed)count();
    if(watch){
        // A hidden radio can start at any point in this PPDU. The MAC
        // notifies us at completion but the capture keeps the original
        // transmit timestamp. Only full duplex can commit immediately.
        eng.scheduleEpochFor(this,delayed?start-eng.now():0,&epoch[dir],epoch[dir],
            [this,dir,start,serial,watch,copy=frame,parent,result,propagation,
             queued=start-enqueued-result.rts,metres,count,delayed,band]{
                if(delayed)count();
                watch(FrameSight{this,dir,&copy,start,serial,parent,result.duration,propagation,queued,
                                 metres,result.ack,result.attempt,result.collisions,result.group,result.lost,result.access,
                                 result.rts,result.requests,result.hidden,result.captured,result.foreign,band});
            });
    }else if(delayed)eng.scheduleEpochFor(this,start-eng.now(),&epoch[dir],epoch[dir],count);
    // Only the local observation has sender-side timing. A bridge
    // forwarding these bytes must start with a clean observation.
    frame.resolution={};
    eng.scheduleEpochFor(this,arrive-eng.now(),&epoch[dir],epoch[dir],
        [this,serial,dst,association,dir,result,broadcast,frame=std::move(frame)]() mutable {
        if(!dst||(!association&&!dst->owner->carrier(*dst))){
            if(delivered)delivered(serial,"Линия отключена во время передачи.");
            return;
        }
        if(result.lost){
            ++dst->rxErrors;
            if(delivered)delivered(serial,!air&&result.attempt&&result.collisions&&profile.mismatch()?
                "Несовпадение дуплекса. Приём прерван встречной передачей.":!air?"Ошибка FCS. Приёмник отбросил повреждённый кадр Ethernet.":
                result.group?"Групповой кадр Wi-Fi потерян. Подтверждение не предусмотрено.":
                "Wi-Fi исчерпал попытки передачи без подтверждения.");
            return;
        }
        dst->owner->decision.clear();
        dst->rxFrames++; dst->rxBytes+=frame.size();
        if(frame.size()>=14&&!(frame.data()[0]&1))++dst->rxUnicast;
        else if(broadcast)++dst->rxBroadcast;
        else if(frame.size()>=14)++dst->rxMulticast;
        dst->owner->receiving=lookup?lookup(serial):0;
        if(association){if(control)control(dir,frame);}
        else dst->owner->onFrame(*dst,frame);
        dst->owner->receiving=0;
        if(delivered)delivered(serial,dst->owner->decision);
    });
}

namespace phy {
// Signal congestion only in an ECN-capable IP header. VLAN tags are not
// part of that header. Do not repair a damaged packet by marking it.
enum class Mark { Unavailable,Already,Changed };
inline Mark markCongestion(Frame& f){
    if(f.size()<14)return Mark::Unavailable;
    auto type=rd16(f.data()+12);
    size_t off=14;
    for(int tag=0;tag<2&&(type==ETH_VLAN||type==0x88a8);++tag){
        if(f.size()<off+4)return Mark::Unavailable;
        type=rd16(f.data()+off+2);off+=4;
    }
    auto p=f.data()+off;
    if(type==ETH_IPV4&&f.size()>=off+20){
        auto ip=Ipv4Hdr::parse(p,f.size()-off);
        if(!ip||ip->totalLen<20||ip->totalLen>f.size()-off||!ecn::get(p[1]))return Mark::Unavailable;
        if(ecn::get(p[1])==ecn::Ce)return Mark::Already;
        p[1]=ecn::set(p[1],ecn::Ce);wr16(p+10,0);wr16(p+10,ipChecksum(p,20));
        return Mark::Changed;
    }
    if(type==ETH_IPV6&&f.size()>=off+40&&p[0]>>4==6&&off+40+rd16(p+4)<=f.size()){
        if(!ecn::get6(p))return Mark::Unavailable;
        if(ecn::get6(p)==ecn::Ce)return Mark::Already;
        ecn::set6(p,ecn::Ce);return Mark::Changed;
    }
    return Mark::Unavailable;
}
}
inline void Link::transmit(Engine& eng,Port* port,Frame frame,bool association) {
    if(!port||(port!=end[0]&&port!=end[1]))return;
    const int dir=port==end[0]?0:1;
    if(!signal||(!association&&!port->owner->carrier(*port)))return;
    if(association&&(!control||!end[0]||!end[1]||!end[0]->owner->powered||!end[1]->owner->powered))return;
    auto dst=end[1-dir];
    const uint64_t bps=profile.rate(port->speed,dst->speed);
    if(!bps)return;
    const auto now=eng.now(),propagation=propDelay(dir),serial=++sequence;
    const auto parent=port->owner->receiving;
    const uint64_t seed=phy::mix(phy::macIndex(port->mac))^phy::macIndex(dst->mac)^phy::mix(serial);
    if(air){
        if(!radioLifetime)radioLifetime=std::make_shared<unsigned>();
        const bool group=dir==0&&!association&&frame.size()>=14&&(frame.data()[0]&1);
        Medium::Job job;
        job.access=association?phy::Access::Management:phy::category(frame.data(),frame.size(),wifi.trustDscp);
        job.difs=wifi.aifs(job.access);job.duration=wifi.duration(frame.size(),bps,group,association);
        job.ack=wifi.response(group,association,propagation);
        job.cfEnd=wifi.cfEndDuration();
        job.group=group;
        job.propagation=propagation;job.sifs=wifi.sifs();job.bytes=wifi.psduBytes(frame.size(),association,group);
        job.ackLoss=phy::AirFormat::per(14,dir?wifiBasicMargin:wifiBasicUpMargin);
        if(!group&&!association&&wifi.mpduBytes(frame.size(),false)>wifi.rtsThreshold[dir]){
            const double rts=phy::AirFormat::per(20,dir?wifiBasicUpMargin:wifiBasicMargin);
            const double cts=phy::AirFormat::per(14,dir?wifiBasicMargin:wifiBasicUpMargin);
            job.protect(wifi,propagation,rts);job.ctsLoss=cts;
        }
        job.groupId=group?port->owner->floodStamp:0;
        if(!stationId)stationId=++air->stationIds;
        job.seed=seed^phy::mix(2*stationId+dir);job.share=wifi.share;
        const double probability=phy::AirFormat::per(job.bytes,
            association||group?(dir?wifiBasicUpMargin:wifiBasicMargin):wifi.margin[dir]);
        job.recipients.push_back({radioLifetime,seed,probability,
            [this,&eng,dir,frame=std::move(frame),association,parent,serial,now,metres=lengthM,propagation]
            (const phy::AirResult& r) mutable{
                if(r.noData){
                    auto& src=*end[dir];++src.txDrops;++src.retryDrops;
                    src.collisions+=r.collisions;src.retries+=r.attempt-1;
                    return; // No DATA was transmitted. There is no Ethernet record.
                }
                reserve(eng,dir,std::move(frame),association,parent,serial,now,r.start,metres,propagation,r);
            }});
        job.recipients.back().station=dir?0:stationId;
        job.recipients.back().flight=propagation;
        const uint64_t sender=dir?stationId:0;
        if(!air->submit(eng,sender,std::move(job),profile.queueLimit))++port->txDrops;
        return;
    }
    if(profile.duplex!=phy::Full){
        contend(eng,dir,std::move(frame),parent,serial,bps,seed);return;
    }
    if(profile.service[dir].active()||shaped[dir]){
        scheduleTraffic(eng,dir,std::move(frame),parent,serial,bps,seed);return;
    }
    Ns start=std::max(now,busyUntil[dir]);
    // Freeze the propagation time at enqueue. Stretching or shortening the
    // drawing cannot reorder frames already on the same copper link.
    if(receiveReady[dir]>start+propagation)start=receiveReady[dir]-propagation;
    auto& buffer=egress[dir];buffer.retire(now);
    auto policy=phy::RedEstimator::Pass;
    if(profile.queuePolicy!=phy::TailDrop){
        policy=buffer.red.consider(buffer.starts.size(),now,buffer.emptySince,bps,profile.queueLimit,seed);
    }
    if(start>now){
        if(buffer.starts.size()>=profile.queueLimit){++port->txDrops;return;}
        if(policy!=phy::RedEstimator::Pass){
            // Even ECN-capable packets are dropped above the upper threshold
            // and at the physical limit. A CE mark never creates extra space.
            auto mark=profile.queuePolicy==phy::RedEcn&&policy==phy::RedEstimator::Early
                    ?phy::markCongestion(frame):phy::Mark::Unavailable;
            if(mark==phy::Mark::Unavailable){++port->txDrops;++port->earlyDrops;return;}
            if(mark==phy::Mark::Changed)++port->ceMarks;
        }
        buffer.starts.push_back(start);
        port->queuePeak=std::max<uint64_t>(port->queuePeak,buffer.starts.size());
    }
    // RFC 894 + RFC 2544 Appendix B. PCAP includes padding but no preamble or FCS.
    if(frame.size()>=EthHdr::LEN&&frame.size()<60)frame.bytes.resize(60,0);
    const auto wire=8+frame.size()+4;
    const auto slot=phy::bitTime(wire+12,bps);
    receiveReady[dir]=start+slot+propagation;
    busyUntil[dir]=start+slot;
    phy::AirResult result;
    result.duration=phy::bitTime(wire,bps);
    result.lost=profile.berExponent&&phy::sample(seed)<phy::frameError(profile.ber(),frame.size()+4);
    reserve(eng,dir,std::move(frame),false,parent,serial,now,start,lengthM,propagation,result);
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
