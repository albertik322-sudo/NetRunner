#include "Node.h"
#include <limits>
#include <tuple>

namespace net::phy {
namespace {
// Integer bit-nanoseconds avoid rounding drift between wake-ups. Saturate
// before multiplying by elapsed time, including after a long simulated idle.
struct Bucket {
    uint64_t rate=0,capacity=0,tokens=0;
    Ns updated=0;
    static constexpr uint64_t unit=8'000'000'000ull;
    void reset(Ns now,uint64_t bps,uint64_t burst){
        rate=bps;tokens=capacity=unit*burst;updated=now;
    }
    Ns wait(Ns now,uint64_t bytes){
        if(!rate)return 0;
        if(now>updated){
            const auto dt=now-updated;
            if(dt>(capacity-tokens)/rate)tokens=capacity;
            else tokens+=dt*rate;
            updated=now;
        }
        const auto cost=bytes*unit;
        if(cost<=tokens)return 0;
        return (cost-tokens-1)/rate+1;
    }
    void debit(uint64_t bytes){tokens-=std::min(tokens,bytes*unit);}
};
constexpr unsigned ef=unsigned(Traffic::Voice),video=unsigned(Traffic::Video);
constexpr unsigned normal=unsigned(Traffic::Normal),background=unsigned(Traffic::Background);
unsigned byPriority(unsigned priority){
    return priority>=6?ef:priority>=4?video:priority==1||priority==2?background:normal;
}
unsigned byDscp(unsigned value){
    switch(value){
    case 44:case 46:return ef;
    case 24:case 26:case 28:case 30:case 32:case 34:case 36:case 38:
    case 40:case 48:case 56:return video;
    case 1:case 8:return background;
    default:return normal;
    }
}
// This profile trusts DSCP on IP, including tagged IP, then top label TC
// on MPLS. For non-IP use VLAN PCP. No application or node type hints.
unsigned trafficClass(const Frame& f){
    if(f.size()<14)return normal;
    const auto p=f.data();
    unsigned off=14,type=rd16(p+12),pcp=0;
    if(type==ETH_VLAN&&f.size()>=18){pcp=p[14]>>5;type=rd16(p+16);off=18;}
    if(type==ETH_IPV4&&f.size()>=off+20&&p[off]>>4==4)return byDscp(p[off+1]>>2);
    if(type==ETH_IPV6&&f.size()>=off+40&&p[off]>>4==6)
        return byDscp(((p[off]&15)<<2)|(p[off+1]>>6));
    if((type==0x8847||type==0x8848)&&f.size()>=off+4)return byPriority((p[off+2]>>1)&7);
    return byPriority(pcp);
}
}

class TrafficQueue {
    struct Job {
        Frame frame;
        int parent;
        uint64_t serial,seed;
        Ns queued,prop;
        double metres;
        bool deferred=false;
        uint64_t cost()const{return frame.size()+24;} // preamble, padded frame, FCS and IFG
    };
    struct Band {
        std::deque<Job> packets;
        uint64_t credit=0;
        unsigned quantum=0;
        RedEstimator red;
        Ns emptySince=0;
    } lanes[4];
    std::deque<unsigned> active;
    Link& wire;
    Engine& clock;
    int dir;
    uint64_t physical,capacity;
    ServiceProfile policy;
    Bucket shape,priority;
    ServiceStats counts;
    Ns due=0;

    // DRR uses bytes, so an ACK and a full data packet do not cost a
    // scheduler the same amount. Idle lanes accumulate no credit.
    unsigned next(){
        if(!lanes[ef].packets.empty())return ef;
        for(;;){
            auto i=active.front();auto& lane=lanes[i];
            if(lane.credit>=lane.packets.front().cost())return i;
            lane.credit+=lane.quantum;
            active.pop_front();active.push_back(i);
        }
    }
    void wake(Ns when){
        if(due&&due<=when)return;
        due=when;
        clock.scheduleEpochFor(&wire,when-clock.now(),&wire.epoch[dir],wire.epoch[dir],[this,when]{
            if(due!=when)return;
            due=0;sendNext();
        });
    }
    Ns available(Ns prop)const{
        auto ready=wire.receiveReady[dir];
        return std::max(wire.busyUntil[dir],ready>prop?ready-prop:Ns(0));
    }
    void sendNext(){
        // A pre-existing FIFO may already own a series of future slots.
        // Leave those reservations intact and retire them as time advances.
        auto now=clock.now();
        wire.egress[dir].retire(now);
        auto& pending=wire.egress[dir].starts;
        if(active.empty()&&lanes[ef].packets.empty())return;
        if(wire.busyUntil[dir]>now){wake(wire.busyUntil[dir]);return;}
        const unsigned i=next();auto& lane=lanes[i];
        auto& packet=lane.packets.front();
        auto cost=packet.cost();
        auto ready=available(packet.prop);
        auto eligible=now+shape.wait(now,cost);
        auto when=std::max(ready,eligible);
        if(eligible>now&&eligible>ready&&!packet.deferred){++counts.deferred;packet.deferred=true;}
        if(when>now){wake(when);return;}
        shape.debit(cost);
        auto job=std::move(packet);
        lane.packets.pop_front();pending.pop_front();
        if(i!=ef){
            lane.credit-=cost;
            if(lane.packets.empty()){active.pop_front();lane.credit=0;}
        }
        if(lane.packets.empty())lane.emptySince=now;
        if(pending.empty())wire.egress[dir].emptySince=now;
        auto& stat=counts.bands[i];
        ++stat.frames;stat.bytes+=cost;
        auto delay=now-job.queued;
        stat.delay+=delay;stat.maximum=std::max(stat.maximum,delay);
        auto slot=bitTime(cost,physical);
        wire.receiveReady[dir]=now+slot+job.prop;
        wire.busyUntil[dir]=now+slot;
        AirResult result;result.duration=bitTime(cost-12,physical);
        result.lost=wire.profile.berExponent&&sample(job.seed)<frameError(wire.profile.ber(),job.frame.size()+4);
        wire.reserve(clock,dir,std::move(job.frame),false,job.parent,job.serial,job.queued,
                     now,job.metres,job.prop,result,policy.active()?int(i):-1);
        if(!active.empty()||!lanes[ef].packets.empty())wake(now+slot);
    }
    bool full(unsigned i,size_t total)const{
        auto limit=wire.profile.queueLimit;
        if(!policy.priority)return total>=limit;
        // Reserve one slot per otherwise empty class. The rest of the
        // transmit buffer is shared. No admitted frame is evicted.
        unsigned guard=0;
        for(unsigned j=0;j<4;++j)if(i!=j&&lanes[j].packets.empty())++guard;
        return total+guard>=limit;
    }
    void admit(unsigned i,Job job){
        auto& lane=lanes[i];
        if(i!=ef&&lane.packets.empty()){active.push_back(i);lane.credit=lane.quantum;}
        lane.packets.push_back(std::move(job));
        wire.egress[dir].starts.push_back(std::numeric_limits<Ns>::max());
    }
    void initialize(const ServiceProfile& value){
        policy=value;capacity=policy.ceiling(physical);
        shape={};
        if(policy.kbps)shape.reset(clock.now(),capacity,policy.burst);
        const auto guaranteed=capacity*policy.voice/100;
        // A 200 ms allowance, never smaller than a full tagged frame.
        priority.reset(clock.now(),guaranteed,std::max<uint64_t>(1538,guaranteed/40));
        lanes[video].quantum=1538*policy.video;
        lanes[normal].quantum=1538*policy.normal;
        lanes[background].quantum=1538;
    }
public:
    TrafficQueue(Link& l,Engine& e,int d,uint64_t rate)
        :wire(l),clock(e),dir(d),physical(rate){initialize(l.profile.service[d]);}
    void change(const ServiceProfile& value){
        // Reclassify waiting packets, not the one already on the wire.
        // Previously accepted packets keep their age and admission, except
        // if a new bucket is too small to ever transmit an oversized frame.
        auto& pending=wire.egress[dir].starts;
        std::vector<Job> jobs;
        for(auto& lane:lanes){
            for(auto& j:lane.packets){jobs.push_back(std::move(j));pending.pop_back();}
            lane=Band{};
        }
        active.clear();due=0;counts={};initialize(value);
        std::sort(jobs.begin(),jobs.end(),[](auto& a,auto& b){return a.serial<b.serial;});
        for(auto& j:jobs){
            unsigned i=policy.priority?trafficClass(j.frame):normal;
            if(policy.kbps&&j.cost()>policy.burst){
                ++counts.oversize;++counts.bands[i].lost;++wire.end[dir]->txDrops;continue;
            }
            j.deferred=false;admit(i,std::move(j));
        }
        sendNext();
    }
    void enqueue(Frame f,int parent,uint64_t serial,uint64_t seed){
        auto now=clock.now();
        wire.egress[dir].retire(now);
        if(due&&due<=now){due=0;sendNext();}
        auto& pending=wire.egress[dir].starts;
        auto& port=*wire.end[dir];
        unsigned i=policy.priority?trafficClass(f):normal;
        auto& stat=counts.bands[i];auto& lane=lanes[i];
        auto reject=[&]{++stat.lost;++port.txDrops;};
        if(f.size()>=EthHdr::LEN&&f.size()<60)f.bytes.resize(60,0);
        const auto cost=f.size()+24;
        if(policy.kbps&&cost>policy.burst){++counts.oversize;reject();return;}
        const bool wait=shape.wait(now,cost)>0;
        const bool busy=wait||!pending.empty()||available(wire.propDelay(dir))>now;
        if(i==ef&&priority.wait(now,cost)&&busy){++stat.policed;reject();return;}
        const auto aqm=wire.profile.queuePolicy;
        auto action=aqm==TailDrop||i==ef?RedEstimator::Pass:
            lane.red.consider(lane.packets.size(),now,lane.emptySince,capacity,wire.profile.queueLimit,seed);
        if(busy&&full(i,pending.size())){reject();return;}
        if(busy&&action!=RedEstimator::Pass){
            auto mark=aqm==RedEcn&&action==RedEstimator::Early?markCongestion(f):Mark::Unavailable;
            if(mark==Mark::Unavailable){++port.earlyDrops;reject();return;}
            if(mark==Mark::Changed){++port.ceMarks;++stat.marks;}
        }
        if(i==ef)priority.debit(cost);
        admit(i,{std::move(f),parent,serial,seed,now,wire.propDelay(dir),wire.lengthM});
        // No irrevocable reservation for a waiting frame. A smaller EF
        // packet can become eligible while the shaper is holding a large one.
        if(!due||i==ef)sendNext();
        port.queuePeak=std::max<uint64_t>(port.queuePeak,pending.size());
    }
    ServiceStats stats()const{
        auto view=counts;
        for(unsigned i=0;i<4;i++){
            const auto& lane=lanes[i];
            auto& out=view.bands[i];
            out.waiting=unsigned(lane.packets.size());
            out.meanDepth=out.waiting?lane.red.average:lane.red.value(clock.now(),lane.emptySince,capacity);
        }
        return view;
    }
};
}
namespace net {
void Link::scheduleTraffic(Engine& clock,int dir,Frame frame,int parent,uint64_t serial,uint64_t rate,uint64_t seed){
    auto& q=shaped[dir];
    if(!q)q=std::make_shared<phy::TrafficQueue>(*this,clock,dir,rate);
    q->enqueue(std::move(frame),parent,serial,seed);
}
void Link::updateService(int dir,const phy::ServiceProfile& policy){
    if(dir<0||dir>1||profile.service[dir]==policy)return;
    profile.service[dir]=policy;
    if(shaped[dir])shaped[dir]->change(policy);
}
phy::ServiceStats Link::trafficStats(int d)const{
    return d>=0&&d<=1&&shaped[d]?shaped[d]->stats():phy::ServiceStats{};
}
}
