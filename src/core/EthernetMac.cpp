// Two 10/100BASE-T ends. A half-duplex transmitter can only sense an
// opposing transmission when its first bit actually arrives. A full-duplex
// peer ignores the carrier, as in a legacy duplex mismatch. See IEEE 802.3
// clauses 4.2.3.2 and 4.4.2, and docs/ENGINE.md for the model's scope.
#include "Node.h"
#include <limits>
namespace net::phy {
class EthernetMac {
    struct Job {
        Frame frame;
        int parent;
        uint64_t serial,seed;
        Ns queued,prop;
        double metres;
        unsigned collisions=0;
        bool deferred=false;
    };
    struct Signal {
        int dir;
        Ns start,end,prop;
        bool jam=false,late=false,badRx=false;
        // The payload is committed only on successful MAC transmission.
        std::optional<Job> sent;
    };
    using Pulse=std::shared_ptr<Signal>;
    struct End {
        std::deque<Job> fifo;
        Pulse tx,rx;
        Ns ready=0; // earliest attempt both after IFG and after backoff
        bool pending=false;
    } ends[2];
    Link& wire;
    Engine& clock;
    const uint64_t rate;
    const Ns gap,slot,preamble,jam;
    template<class F> void at(int d,Ns time,F callback){
        clock.scheduleEpochFor(&wire,time>clock.now()?time-clock.now():0,
                               &wire.epoch[d],wire.epoch[d],std::move(callback));
    }
    void kick(int d){
        auto& m=ends[d];
        if(m.pending||m.fifo.empty()||m.tx)return;
        m.pending=true;
        at(d,m.ready,[this,d]{ends[d].pending=false;attempt(d);});
    }
    void attempt(int d){
        auto& m=ends[d];auto& job=m.fifo.front();
        auto& port=*wire.end[d];auto now=clock.now();
        if(!port.owner->carrier(port)){auto keepAlive=wire.halfMac;wire.flush();return;}
        if(wire.profile.half(d)&&m.rx){
            if(!job.deferred){++port.deferrals;job.deferred=true;}
            return; // the trailing edge will wake this end
        }
        // Even when a user shortens the drawing, an already enqueued
        // signal cannot overtake the preceding one on the same pair.
        if(wire.receiveReady[d]>now+job.prop)m.ready=std::max(m.ready,wire.receiveReady[d]-job.prop);
        if(m.ready>now){kick(d);return;}
        auto pulse=std::make_shared<Signal>();
        pulse->dir=d;pulse->start=now;pulse->prop=job.prop;
        pulse->end=now+bitTime(8+job.frame.size()+4,rate);
        if(job.collisions)++port.retries;
        m.tx=pulse;wire.busyUntil[d]=pulse->end+gap;
        at(d,now+job.prop,[this,pulse]{carrier(pulse);});
        at(d,pulse->end,[this,pulse]{finish(pulse);});
    }
    void carrier(const Pulse& arriving){
        int peer=1-arriving->dir;
        auto& m=ends[peer];m.rx=arriving;
        if(!wire.profile.half(peer)||!m.tx||m.tx->end<=clock.now())return;
        arriving->badRx=true;
        auto tx=m.tx;
        if(tx->jam)return;
        auto& job=m.fifo.front();++job.collisions;
        auto& port=*wire.end[peer];++port.collisions;
        // UNH-IOL MAC v5.3, late collision test: the timer starts at
        // the first preamble bit. This MAC abandons late collisions.
        tx->late=clock.now()>=tx->start+slot;
        if(tx->late)++port.lateCollisions;
        tx->jam=true;
        tx->end=std::max(clock.now(),tx->start+preamble)+jam;
        wire.busyUntil[peer]=tx->end+gap;
        at(peer,tx->end,[this,tx]{finish(tx);});
    }
    void pop(int d){
        auto& m=ends[d];m.fifo.pop_front();
        auto& buffer=wire.egress[d];
        if(!buffer.starts.empty()){
            buffer.starts.pop_front();
            if(buffer.starts.empty())buffer.emptySince=clock.now();
        }
    }
    void finish(const Pulse& pulse){
        auto d=pulse->dir;auto& m=ends[d];
        if(m.tx!=pulse||pulse->end!=clock.now())return;
        auto& job=m.fifo.front();
        m.tx.reset();m.ready=clock.now()+gap;
        wire.receiveReady[d]=m.ready+pulse->prop;
        if(!pulse->jam){
            pulse->sent=std::move(job);pop(d);
        }else if(pulse->late||job.collisions>=16){
            auto& p=*wire.end[d];++p.txDrops;++p.retryDrops;
            if(!pulse->late)++p.excessiveCollisions;
            pop(d);
        }else{
            unsigned window=1u<<std::min(job.collisions,10u);
            auto k=mix(job.seed^(uint64_t(job.collisions)<<32)^uint64_t(d))&(window-1);
            wire.end[d]->backoffSlots+=k;
            m.ready=std::max<Ns>(m.ready,clock.now()+k*slot);
        }
        wire.busyUntil[d]=m.ready;
        at(d,pulse->end+pulse->prop,[this,pulse]{receiveEnd(pulse);});
        kick(d);
    }
    void receiveEnd(const Pulse& pulse){
        auto d=pulse->dir,peer=1-d;
        auto& m=ends[peer];
        if(m.rx==pulse)m.rx.reset();
        if(wire.profile.half(peer)){
            m.ready=std::max(m.ready,clock.now()+gap);
            kick(peer);
        }
        if(pulse->jam){
            // A truncated transmission is a physical error at a full
            // duplex peer. Do not invent a decodable frame in its capture.
            if(!wire.profile.half(peer))++wire.end[peer]->rxErrors;
            return;
        }
        auto& job=*pulse->sent;
        AirResult r;
        r.start=pulse->start;r.duration=pulse->end-pulse->start;
        r.attempt=job.collisions+1;r.collisions=job.collisions+(pulse->badRx?1u:0u);
        r.lost=pulse->badRx||(wire.profile.berExponent&&sample(job.seed)<frameError(wire.profile.ber(),job.frame.size()+4));
        // At this point the outcome is known. Capture keeps the timestamp
        // of the first bit of the final attempt, as on a hidden radio link.
        wire.reserve(clock,d,std::move(job.frame),false,job.parent,job.serial,job.queued,
                     pulse->start,job.metres,job.prop,r);
    }
public:
    EthernetMac(Link& line,Engine& e,uint64_t bps):wire(line),clock(e),rate(bps),
        gap(bitTime(12,bps)),slot(bitTime(64,bps)),preamble(bitTime(8,bps)),jam(bitTime(4,bps)){}
    void enqueue(int d,Frame frame,int parent,uint64_t serial,uint64_t seed){
        auto& port=*wire.end[d];auto& m=ends[d];auto& buffer=wire.egress[d];
        auto limit=wire.profile.queueLimit;
        auto count=buffer.starts.size();
        auto policy=wire.profile.queuePolicy==TailDrop?RedEstimator::Pass:
            buffer.red.consider(count,clock.now(),buffer.emptySince,rate,limit,seed);
        if(!m.fifo.empty()){
            if(count>=limit){++port.txDrops;return;}
            if(policy!=RedEstimator::Pass){
                auto mark=wire.profile.queuePolicy==RedEcn&&policy==RedEstimator::Early
                          ?markCongestion(frame):Mark::Unavailable;
                if(mark==Mark::Unavailable){++port.txDrops;++port.earlyDrops;return;}
                if(mark==Mark::Changed)++port.ceMarks;
            }
            // Only the head belongs to the MAC. Times in this waiting FIFO
            // are not knowable in advance because of carrier and backoff.
            buffer.starts.push_back(std::numeric_limits<Ns>::max());
            port.queuePeak=std::max<uint64_t>(port.queuePeak,count+1);
        }
        if(frame.size()>=EthHdr::LEN&&frame.size()<60)frame.bytes.resize(60,0);
        m.fifo.push_back({std::move(frame),parent,serial,seed,clock.now(),wire.propDelay(),wire.lengthM});
        kick(d);
    }
};
}
namespace net {
void Link::contend(Engine& clock,int dir,Frame frame,int parent,uint64_t serial,uint64_t bps,uint64_t seed){
    if(!halfMac)halfMac=std::make_shared<phy::EthernetMac>(*this,clock,bps);
    halfMac->enqueue(dir,std::move(frame),parent,serial,seed);
}
}
