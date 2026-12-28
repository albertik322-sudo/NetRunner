// RFC 9438 congestion control in simulated nanoseconds. Kernel timers,
// host scheduling and wall-clock idle periods never enter the calculation.
#pragma once
#include "Types.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace net {
// RFC 9406 §§4.2-4.3. Apply the non-paced limit of 8 SMSS. A round
// ends at the cumulative ACK of the previous flight's sequence boundary.
struct HyStart {
    static constexpr Ns inf=std::numeric_limits<Ns>::max();
    Ns last=inf,minimum=inf,baseline=inf;
    uint32_t end=0;
    unsigned samples=0,rounds=0;
    bool started=false;
    bool css()const{return baseline!=inf;}
    static Ns threshold(Ns minimum){return std::clamp(minimum/8,4*MS,16*MS);}
    bool observe(uint32_t ack,uint32_t next,Ns rtt){
        if(!started){end=next;started=true;}
        if(rtt){
            minimum=std::min(minimum,rtt);++samples;
            if(samples>=8){
                if(css()){
                    if(minimum<baseline){baseline=inf;rounds=0;}
                }else if(last!=inf&&minimum>last&&minimum-last>=threshold(last)){
                    baseline=minimum;rounds=0;
                }
            }
        }
        if(int32_t(ack-end)<0)return false;
        last=minimum;minimum=inf;samples=0;
        end=next;started=int32_t(next-ack)>0;
        return css()&&++rounds>=5;
    }
};
struct Cubic {
    // All window geometry below is in segments, not bytes.
    static constexpr double c=0.4,beta=0.7,alpha=3*(1-beta)/(1+beta);
    static constexpr uint32_t ceiling=1u<<30;
    HyStart startup;
    double prior=0,maximum=0,k=0,estimate=0,residue=0;
    Ns elapsed=0,mark=0;
    uint32_t cuts=0;
    bool initial=true,avoid=false,active=false,fast=true,renoRegion=false;
    bool passedCss=false;
    double window(double seconds)const{
        auto x=seconds-k;
        return c*x*x*x+maximum;
    }
    void clock(Ns now,bool full){
        // Exclude every application- and rwnd-limited interval, including
        // pauses with a nonempty flight (RFC 9438 §§4.2 and 5.8).
        if(avoid&&active&&now>mark)elapsed+=now-mark;
        active=full;mark=now;
    }
    void begin(uint32_t cwnd,uint16_t mss,Ns now){
        initial=false;avoid=true;elapsed=0;mark=now;residue=0;
        estimate=double(cwnd)/mss;
        if(!prior)prior=estimate;
        if(!maximum)maximum=estimate; // CSS exit or the first stage after RTO
        k=std::cbrt((maximum-estimate)/c);renoRegion=false;
    }
    // Return a congestion threshold in bytes. Congestion feedback and
    // packet loss have different lower bounds on the actual window.
    uint32_t decrease(uint32_t cwnd,uint32_t flight,uint16_t mss,bool timeout=false){
        prior=double(cwnd)/mss;
        maximum=timeout?0:(fast&&prior<maximum?prior*(1+beta)/2:prior);
        initial=false;avoid=false;active=false;renoRegion=false;
        startup={};k=0;elapsed=0;residue=0;++cuts;
        return uint32_t(uint64_t(flight)*7/10);
    }
    void restart(){
        // A restart after idling is not a loss event (RFC 5681 §4.1).
        active=false;avoid=false;startup={};
        prior=maximum=estimate=k=residue=0;elapsed=0;renoRegion=false;
    }
    void resize(uint16_t oldMss,uint16_t newMss){
        // Preserve the byte window across PMTU changes. Start a fresh
        // epoch rather than applying a curve scaled to the previous SMSS.
        prior*=double(oldMss)/newMss;maximum*=double(oldMss)/newMss;
        avoid=false;active=false;elapsed=0;residue=0;startup={};
    }
    void acknowledge(uint32_t& cwnd,uint32_t& threshold,uint16_t mss,uint32_t bytes,
                     uint32_t ack,uint32_t next,Ns sample,double srttMs,Ns now){
        if(!bytes||!active||!mss||!cwnd)return;
        clock(now,true);
        if(cwnd<threshold){
            uint32_t growth=std::min(bytes,uint32_t(initial?8:1)*mss);
            if(initial&&startup.css())growth/=4;
            cwnd=std::min(ceiling,cwnd+growth);
            if(initial&&startup.observe(ack,next,sample)){
                passedCss=true;threshold=cwnd;prior=double(cwnd)/mss;maximum=prior;
            }
            if(cwnd>=threshold)begin(cwnd,mss,now);
            return;
        }
        if(!avoid)begin(cwnd,mss,now);
        double at=double(elapsed)/SEC;
        double current=(cwnd+residue)/mss;
        // Byte counting in the Reno-friendly region is important when a
        // single delayed ACK acknowledges several segments (RFC 9438 §4.3).
        estimate+=(estimate>=prior?1.:alpha)*(double(bytes)/mss)/current;
        renoRegion=window(at)<estimate;
        double target=std::clamp(window(at+std::max(srttMs,0.)/1000.),current,1.5*current);
        double updated=renoRegion?std::max(current,estimate):current+(target-current)/current;
        // Keep sub-byte credits instead of rounding every ACK upward.
        double total=std::clamp(updated*mss,double(cwnd),double(ceiling));
        cwnd=uint32_t(total);residue=total-cwnd;
    }
};
}
