// AirMac.h -- single-user Wi-Fi DCF and WMM EDCA.
// An AP is one transmitter with one FIFO per access category shared across its clients.
// RFC 8325 §§ 6.1-6.2 and RFC 9119 § 3. Shared multicast uses one transmission.
#pragma once
#include "LinkPhysics.h"
#include "Engine.h"
#include "WifiRate.h"
#include <map>
#include <set>
#include <memory>

namespace net::phy {
class AirSpectrum;
struct Reception;
struct ForeignSignal {
    int ap=0,transmitter=0;
    Ns time=0;
    unsigned overlaps=0,failures=0;
    double minSinr=200,peakMw=0;
    bool locked=false;
};
enum class Access:unsigned { Dcf,Background,Best,Video,Voice,Management };
inline const char* accessName(Access ac){
    switch(ac){
    case Access::Background:return "AC_BK";
    case Access::Best:return "AC_BE";
    case Access::Video:return "AC_VI";
    case Access::Voice:return "AC_VO";
    case Access::Management:return "Управление";
    default:return "DCF";
    }
}
inline Access priority(unsigned up){
    if(up==1||up==2)return Access::Background;
    if(up==4||up==5)return Access::Video;
    if(up==6||up==7)return Access::Voice;
    return Access::Best;
}
// RFC 8325, table 1. Treat CS6/CS7 at the untrusted edge as best effort.
// LE (1) also maps to low priority, see RFC 8622.
inline Access classify(unsigned dscp){
    switch(dscp){
        case 46:case 44:return Access::Voice;
        case 40:case 34:case 36:case 38:case 32:case 26:
        case 28:case 30:case 24:return Access::Video;
        case 8:case 1:return Access::Background;
        default:return Access::Best;
    }
}
inline Access category(const uint8_t* frame,size_t bytes,bool trust=true){
    if(!trust||bytes<14)return Access::Best;
    auto type=(frame[12]<<8)|frame[13];
    auto p=frame+14;
    if(type==0x888e)return Access::Management;
    if(bytes<16)return Access::Best;
    if(type==0x8100)return priority(p[0]>>5);
    if(type==0x8847&&bytes>=18)return priority((p[2]>>1)&7); // MPLS TC is in the third byte
    if(type==0x0800&&(p[0]>>4)==4)return classify(p[1]>>2);
    if(type==0x86dd&&(p[0]>>4)==6)return classify(((p[0]&15)<<2)|(p[1]>>6));
    return Access::Best;
}
struct AirFormat {
    int band=50,streams=1,guardNs=800;
    unsigned phyMbps=0;
    // Keep the modulation index for both DATA and ACK. A synthetic link
    // without a negotiated mode has only its bit rate.
    int width=20,mcs=-1;
    unsigned rtsThreshold[2]={2347,2347}; // transmitter's MPDU threshold in octets
    bool he=false,protectedData=false,trustDscp=true,mixed24=false;
    double share=1;
    double margin[2]={100,100}; // effective dB above the selected decoding point
    Ns sifs()const{return (band==24?10:16)*US;}
    Ns difs()const{return sifs()+18*US;}
    Ns aifs(Access ac)const{
        unsigned count=ac==Access::Background?7:ac==Access::Best?3:2;
        return sifs()+count*(9*US);
    }
    // A broadcast sent TO an AP has an individual receiver and needs an ACK.
    // OFDM rates are in Mb/s. DSSS uses 500 kb/s units, as in Supported Rates.
    static Ns basic(size_t octets,unsigned rate){
        const auto bits=16+8*octets+6;
        return (20+4*((bits+4*rate-1)/(4*rate)))*US;
    }
    static Ns dsss(size_t psdu,unsigned rate500,bool shortPreamble=false){
        if(rate500!=2&&rate500!=4&&rate500!=11&&rate500!=22)return 0;
        // IEEE 802.11-2016 §16.2.2. Include PLCP preamble and header.
        // Payload duration rounds up once, without an ERP-OFDM extension.
        const Ns header=shortPreamble&&rate500!=2?72+24:144+48;
        return (header+(16*psdu+rate500-1)/rate500)*US;
    }
    unsigned serviceRate500()const{return band==24&&mixed24?2:12;}
    Ns service(size_t psdu)const{
        const auto rate=serviceRate500();
        return rate==2?dsss(psdu,rate):basic(psdu,rate/2)+(band==24?6*US:0);
    }
    // CF-End: FC, Duration, receiver, BSSID and FCS, at the broadcast basic rate.
    Ns cfEndDuration()const{return service(2+2+6+6+4);}
    uint32_t bits6()const{return dataSixths(he,width,streams,mcs);}
    size_t mpduBytes(size_t octets,bool management)const{
        return (octets>=14?octets-14:octets)+26+8+4+(protectedData&&!management?16:0);
    }
    size_t psduBytes(size_t octets,bool management,bool group=false)const{
        // VHT and HE carry even one MPDU in an A-MPDU subframe. Its
        // delimiter is outside the MPDU. Group and service use legacy rates.
        const bool single=!group&&!management&&(he||band==50);
        return mpduBytes(octets,management)+(single?4:0);
    }
    Ns preamble()const;
    Ns duration(size_t octets,uint64_t bps,bool group,bool management)const;
    Ns response(bool group,bool management,Ns propagation)const{
        if(group)return 0;
        if(management)return sifs()+service(14)+2*propagation;
        // IEEE 802.11 non-HT reference rate, reduced to the OFDM basic
        // set (6/12/24). More tones or spatial streams do not raise it.
        const unsigned basicRate=bits6()?(mcs==0?6:mcs<=2?12:24)
                                        :(phyMbps<12?6:phyMbps<24?12:24);
        return sifs()+basic(14,basicRate)+(band==24?6*US:0)+2*propagation;
    }
    // A planning approximation, NOT a measured packet-error curve. At the
    // selected sensitivity use the 10%/4096-octet test boundary. Model an
    // equivalent independent bit channel with an AWGN-like Q-function slope.
    static double bitError(double db){
        if(db>=14)return 0;
        if(db<=-40)return 1;
        constexpr double inv=3.189; // erfc(x)/2 near the reference bit probability
        const double anchor=-std::expm1(std::log(.90)/(4096.*8.));
        const double prob=anchor*std::erfc(inv*std::pow(10.,db/20.))/std::erfc(inv);
        return std::min(1.,prob);
    }
    static double per(size_t bytes,double db){
        return frameError(bitError(db),bytes);
    }
};
struct AirResult {
    Ns duration=0,ack=0;
    unsigned attempt=0,collisions=0;
    bool group=false,lost=false;
    Access access=Access::Dcf;
    // The overlap is known when the receiver gets its last symbol.
    // start is the original DATA timestamp, independent of observer timing.
    Ns start=0,rts=0;
    unsigned requests=0,hidden=0;
    bool captured=false,noData=false;
    ForeignSignal foreign={};
};
class AirMedium : public std::enable_shared_from_this<AirMedium> {
public:
    using Weak=std::weak_ptr<AirMedium>;
    struct Recipient {
        std::weak_ptr<unsigned> lifetime;
        uint64_t seed;
        double per;
        std::function<void(const AirResult&)> finish;
        uint64_t station=0; // 0 is the AP. A group has one id per receiver.
        std::shared_ptr<Reception> listening={};
        ForeignSignal foreign={};
        bool missed=false;
        Ns flight=0; // independent propagation per broadcast receiver
    };
    struct Job {
        std::vector<Recipient> recipients;
        Ns difs=0,duration=0,ack=0;
        Ns cfEnd=AirFormat{}.cfEndDuration();
        Ns request=0,protection=0;
        double handshakeLoss=0,ackLoss=0,ctsLoss=0;
        unsigned rtsTries=0,rtsFailures=0,longFailures=0,hidden=0;
        void protect(const AirFormat& format,Ns propagation,double loss=0){
            cfEnd=format.cfEndDuration();
            sifs=format.sifs();this->propagation=propagation;
            Ns extension=format.band==24?6*US:0;
            request=AirFormat::basic(20,6)+extension+format.sifs()+propagation;
            protection=request+AirFormat::basic(14,6)+extension+format.sifs()+propagation;
            handshakeLoss=loss;
        }
        uint64_t groupId=0,seed=0;
        double share=1;
        unsigned tries=0,collisions=0,internal=0;
        Access access=Access::Dcf;
        bool group=false;
        size_t bytes=0;
        Ns propagation=0,sifs=16*US;
        bool delivered=false;
        bool prune(){
            recipients.erase(std::remove_if(recipients.begin(),recipients.end(),
                [](const Recipient& r){return r.lifetime.expired();}),recipients.end());
            return recipients.empty();
        }
    };
    // These totals count actual transmissions including retries, not the
    // number of associated receivers or copies of a broadcast on the bridge.
    uint64_t sent=0,groups=0,retries=0,collisions=0,drops=0,stationIds=0;
    Ns busy=0,airtime=0;
    uint64_t internalCollisions=0;
    std::array<uint64_t,6> transmitted{};
    std::vector<Weak> nearby; // legacy carrier sensing
    std::shared_ptr<AirSpectrum> spectrum;
    int cell=0;
    uint64_t deferred=0,foreignOverlaps=0,foreignLosses=0,foreignCaptures=0;
    uint64_t ackLoss=0,duplicates=0,unconfirmed=0;
    Ns externalWait=0,overlapTime=0;
    ForeignSignal worst={};
    // Directed pairs (listener, transmitter) inside this BSS. A client
    // may hear its neighbour even when the reverse direction is blocked.
    std::set<std::pair<uint64_t,uint64_t>> hidden;
    struct Signal { double level,required; };
    std::map<uint64_t,Signal> atAP;
    uint64_t hiddenHits=0,captures=0,rtsSent=0,ctsSent=0,rtsLost=0;
    bool senses(uint64_t listener,uint64_t sender)const{
        return !sender||!listener||sender==listener||!hidden.count({listener,sender});
    }
    Ns available(Ns earliest,uint64_t listener=0)const;
    size_t pending()const;
    static unsigned draw(uint64_t seed,unsigned previousFailures,Access ac=Access::Dcf){
        const unsigned lo=ac==Access::Voice?2:ac==Access::Video?3:4;
        const unsigned hi=ac==Access::Voice?3:ac==Access::Video?4:10;
        const unsigned bits=std::min(hi,lo+previousFailures);
        return unsigned(mix(seed+previousFailures)&((1u<<bits)-1));
    }
    bool submit(Engine& clock,uint64_t sender,Job job,unsigned limit);
private:
    friend class AirSpectrum;
    static constexpr Ns slot=9*US;
    using Key=std::pair<uint64_t,Access>;
    struct Attempt {
        Key key;
        Job job;
        Ns start=0,check=0,release=0;
        // Absolute end of this EDCA grant, anchored at the first RTS or
        // DATA. Background utilization is billed once the grant ends.
        Ns txopEnd=0,loadWait=0;
        Ns releaseAt(Ns period);
        bool requesting=false,failed=false,overlap=false,blind=false;
        bool waitingCts=false,waitingAck=false,waitingNext=false,ending=false;
        std::shared_ptr<Reception> control;
    };
    struct Station {
        std::deque<Job> jobs;
        std::shared_ptr<Attempt> active;
        Ns ready=0;
        unsigned remaining=0;
        void fresh(Ns start){
            const auto& j=jobs.front();
            remaining=draw(j.seed,j.tries+j.internal,j.access);
            ready=start+j.difs+remaining*slot;
        }
        void freeze(Ns now,Ns end){
            // Preserve only unconsumed backoff slots when another sender wins.
            if(active||ready<now||jobs.empty())return;
            remaining=unsigned(std::min<Ns>(remaining,(ready-now+slot-1)/slot));
            ready=std::max(ready,end+jobs.front().difs+remaining*slot);
        }
    };
    std::map<Key,Station> stations;
    std::map<uint64_t,Ns> reservations;
    Ns next=0,occupiedThrough=0;
    void request(Engine&,Ns);
    void arm(Engine&);
    void resolve(Engine&);
    void reserve(Engine&,uint64_t sender,Ns until);
    void cover(Ns start,Ns until);
    void interference(Ns now);
    void startAttempt(Engine&,Key,Station&,Ns txopEnd=0,Ns loadWait=0);
    static bool fitsTxop(const Attempt&,const Station&,Ns start);
    void waitResult(Engine&,const std::shared_ptr<Attempt>&);
    void finish(Engine&,const std::shared_ptr<Attempt>&);
    void beginRadio(Engine&,Attempt&);
    void receive(Attempt&,Recipient&);
    void deliver(Attempt&,Recipient&);
    void notify(Attempt&);
    bool disrupted(const std::shared_ptr<Reception>& signal,Recipient& recipient,double per,double draw);
    void release(Engine&,Station&,Attempt&,bool retry,Ns idle=0);
};
} // namespace net::phy
