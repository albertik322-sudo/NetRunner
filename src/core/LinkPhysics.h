// LinkPhysics.h -- unit conversions, repeatable channel errors and FIFO occupancy.
// No wall-clock time, process-global RNG, or dependency on an attached observer.
#pragma once
#include "Types.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <cstddef>
#include <cstdint>

namespace net::phy {
inline Ns bitTime(uint64_t octets,uint64_t bps){
    const auto n=octets*8'000'000'000ull;
    return n/bps+(n%bps!=0);
}
// Maximum insertion loss for the Belden 2149A reference cable at 100 MHz.
// This is not a prediction of bit errors: termination and noise are separate.
inline double insertion100(double metres){return 19.3*metres/100.;}
inline uint32_t fcs(const uint8_t* p,size_t bytes){
    uint32_t crc=0xffffffffu;
    while(bytes--){
        crc^=*p++;
        for(int i=0;i<8;i++)crc=(crc>>1)^((crc&1)?0xedb88320u:0);
    }
    return ~crc;
}
inline double frameError(double ber,uint64_t bytes){
    if(ber<=0||!bytes)return 0;
    if(ber>=1)return 1;
    return -std::expm1((8.*bytes)*std::log1p(-ber));
}
// SplitMix sequence for simulation only. Never used for keys or handshakes.
inline uint64_t mix(uint64_t z){
    z+=0x9e3779b97f4a7c15ull;
    z=(z^(z>>30))*0xbf58476d1ce4e5b9ull;
    z=(z^(z>>27))*0x94d049bb133111ebull;
    return z^(z>>31);
}
inline double sample(uint64_t key){return double(mix(key)>>11)*0x1p-53;}
inline uint64_t macIndex(const Mac& mac){
    uint64_t n=0;
    for(uint8_t b:mac.b)n=(n<<8)|b;
    return n;
}
// Floyd & Jacobson RED, packet mode. Measure the backlog before admission,
// separately at each transmitter. Unlike the queue length at one instant,
// the EWMA can distinguish a short burst from persistent congestion.
enum QueuePolicy:unsigned { TailDrop=0, Red=1, RedEcn=2 };
struct RedEstimator {
    enum Decision { Pass,Early,Hard };
    double average=0;
    int count=-1;
    Ns last=0;
    static constexpr double weight=1./64,maxProbability=0.1;
    static double low(unsigned limit){return double(limit)/8;}
    static double high(unsigned limit){return double(limit)*3/8;}
    // During idle periods decay the EWMA as though a 1024-byte packet
    // slot were sampled empty. This also keeps scaled simulation exact.
    double value(Ns now,Ns empty,uint64_t bps)const{
        auto since=std::max(last,empty);
        if(now<=since||!bps||!average)return average;
        return average*std::pow(1.-weight,double(now-since)*double(bps)/8.192e12);
    }
    Decision consider(size_t waiting,Ns now,Ns empty,uint64_t bps,unsigned limit,uint64_t seed){
        if(!waiting)average=value(now,empty,bps);
        average+=weight*(double(waiting)-average);last=now;
        if(average<low(limit)||waiting<2){count=-1;return Pass;}
        if(average>=high(limit)){count=0;return Hard;}
        ++count;
        double pb=maxProbability*(average-low(limit))/(high(limit)-low(limit));
        double remaining=1.-count*pb;
        if(remaining<=pb||sample(seed^0x872da9b4874a63efull)*remaining<pb){count=0;return Early;}
        return Pass;
    }
};
struct Egress {
    RedEstimator red;
    Ns emptySince=0;
    void reset(){starts.clear();emptySince=0;red={};}
    std::deque<Ns> starts;
    // The packet being serialized has left the waiting buffer.
    void retire(Ns now){
        if(!starts.empty()&&starts.back()<=now)emptySince=starts.back();
        while(!starts.empty()&&starts.front()<=now)starts.pop_front();
    }
    double mean(Ns now,uint64_t bps)const{
        return waiting(now)?red.average:red.value(now,starts.empty()?emptySince:starts.back(),bps);
    }
    size_t waiting(Ns now)const{
        return size_t(starts.end()-std::upper_bound(starts.begin(),starts.end(),now));
    }
};
enum DuplexMode : unsigned { Full, Half, HalfLeft, HalfRight };
// Directional Ethernet service. Shaping controls the total line rate seen
// by this transmitter, classification decides which waiting packet goes next.
// The regular FIFO fast path is unchanged for an unconfigured endpoint.
enum class Traffic : unsigned { Voice, Video, Normal, Background };
struct ServiceProfile {
    bool priority=false;
    unsigned kbps=0;              // zero keeps the negotiated physical rate
    unsigned burst=3072;         // total wire bytes, including IFG
    unsigned voice=20;           // percentage of the shaped rate under contention
    unsigned video=3,normal=2;   // DRR quantum ratios relative to Background
    bool active()const{return priority||kbps;}
    bool valid()const{
        return (!kbps||(kbps>=64&&kbps<=1'000'000))&&burst>=1538&&burst<=1048576&&
               voice>=1&&voice<=90&&video>=1&&video<=16&&normal>=1&&normal<=16;
    }
    bool operator==(const ServiceProfile& b)const{
        return priority==b.priority&&kbps==b.kbps&&burst==b.burst&&voice==b.voice&&video==b.video&&normal==b.normal;
    }
    uint64_t ceiling(uint64_t physical)const{
        return kbps?std::min(physical,uint64_t(kbps)*1000):physical;
    }
};
struct ServiceStats {
    struct Band {
        uint64_t frames=0,bytes=0,lost=0,policed=0,marks=0;
        Ns delay=0,maximum=0;
        unsigned waiting=0;
        double meanDepth=0;
    };
    Band bands[4];
    uint64_t deferred=0,oversize=0;
};
// Transparent point-to-point service between the two local Ethernet ends.
// Only the configured fibre route and fixed per-direction delay are modelled.
// Admission, queueing and serialization still occur at the actual ports.
struct Transit {
    unsigned fiberKm=0;
    unsigned delayMs[2]{};
    bool active()const{return fiberKm||delayMs[0]||delayMs[1];}
    bool valid()const{return fiberKm<=40000&&delayMs[0]<=1000&&delayMs[1]<=1000;}
    Ns fiber()const{
        // 204,000 km/s, Bozkurt et al. (2018). Round only once, to nanoseconds.
        return (Ns(fiberKm)*SEC+102000)/204000;
    }
    Ns delay(int dir)const{return fiber()+Ns(delayMs[dir?1:0])*MS;}
};
struct WireProfile {
    uint32_t queueLimit=128;      // waiting packets per output, not on-wire packets
    unsigned speedMbps=0;        // 0 means the common port speed
    unsigned berExponent=0;      // 0: clean, otherwise BER = 10^-n
    bool checkReach=false;       // installation policy, not a physical cliff
    unsigned queuePolicy=TailDrop;
    unsigned duplex=Full;
    ServiceProfile service[2]{};
    Transit transit{};
    bool half(int end)const{return duplex==Half||duplex==(end?HalfRight:HalfLeft);}
    bool mismatch()const{return duplex==HalfLeft||duplex==HalfRight;}
    uint64_t rate(uint64_t a,uint64_t b) const {
        auto r=std::min(a,b);
        if(duplex!=Full)r=std::min<uint64_t>(r,100'000'000);
        return speedMbps?std::min<uint64_t>(r,uint64_t(speedMbps)*1'000'000):r;
    }
    bool supports(double metres)const{return !checkReach||metres<=100.+1.e-9;}
    double ber()const{return berExponent?std::pow(10.,-int(berExponent)):0.;}
    bool valid()const{
        for(const auto& policy:service)if(!policy.valid()||
                (policy.active()&&duplex!=Full)||(policy.priority&&queueLimit<4))return false;
        return transit.valid()&&(!transit.active()||duplex==Full)&&duplex<=HalfRight&&(!duplex||speedMbps<=100)&&
               queuePolicy<=RedEcn&&queueLimit>=1&&queueLimit<=2048&&(speedMbps==0||speedMbps==10||speedMbps==100||speedMbps==1000)
               &&(!berExponent||(berExponent>=4&&berExponent<=12));
    }
};
} // namespace net::phy
