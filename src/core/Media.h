#pragma once
#include "Frame.h"
#include <bitset>

namespace net::media {
using Bytes=std::vector<uint8_t>;
enum class Outcome { Fresh, Late, Duplicate, Invalid, Early };
// A 20 ms G.711 talkspurt. The emulated decoder consumes complete slots,
// irrespective of the order in which they reach the UDP socket.
struct Playout {
    static constexpr Ns step=20*MS,capacity=320*MS;
    static constexpr unsigned limit=3300; // 65 second call plus teardown margin.
    bool enabled=false,adaptive=false,negotiated=false;
    Ns delay=0,target=0,deadline=0,low=0,high=0,peak=0;
    uint32_t next=0,end=0,played=0,missed=0,gap=0,longest=0,early=0;
    std::bitset<32> pending;
    std::bitset<50> silence,tardy;
    std::vector<int> samples;
    size_t index=0;
    void start(Ns wait,bool adapt,bool xr);
    void advance(Ns now);
    Outcome push(uint32_t slot,Ns now,Ns first);
};
struct BufferReport {
    uint16_t nominal=0,maximum=0,high=0,low=0;
    bool valid=false,adaptive=false;
};
BufferReport bufferReport(const uint8_t* data,size_t bytes,uint32_t source);

// A unicast audio or video session with a single remote synchronization source.
// RTP packet arrival, playout deadline and RTCP feedback are separate clocks.
struct Session {
    uint32_t rate=8000,source=0,remote=0,origin=0;
    uint16_t startSequence=0;
    Ns started=0,firstArrival=0,buffer=60*MS;
    uint32_t firstStamp=0,base=0,highest=0,priorTransit=0,unique=0;
    uint32_t late=0,duplicates=0,reordered=0,invalid=0;
    double jitter=0;
    std::bitset<128> seen;
    uint32_t reported=0,seenBefore=0,expectedBefore=0;
    uint32_t sent=0,octets=0,reportsOut=0,reportsIn=0;
    uint32_t lsr=0,previousSr=0,latestSr=0,peerPackets=0,peerOctets=0,peerJitter=0;
    int32_t peerLoss=0;
    uint8_t peerFraction=0;
    Ns lastReportAt=0,rtt=0;
    bool bye=false,hasRtt=false;
    Playout playout;
    BufferReport peerBuffer;
    Ns xrStart=0;
    uint32_t xrFirst=0,xrLast=0;
    bool xrNew=false;
    void start(uint32_t seed,Ns now,uint32_t frequency,Ns wait);
    Outcome receive(uint32_t ssrc,uint16_t seq,uint32_t stamp,Ns now);
    uint32_t expected()const{return unique?highest-base+1:0;}
    uint32_t missing()const{return expected()>unique?expected()-unique:0;}
    double jitterMs()const{return jitter*1000./rate;}
    uint32_t stampAt(Ns now)const;
    Ns nextInterval()const;
    Bytes report(Ns now,uint64_t ntp,const std::string& cname,bool goodbye=false);
    bool listen(const uint8_t* p,size_t size,Ns now,uint64_t ntp);
};
}
