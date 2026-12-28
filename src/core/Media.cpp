#include "Media.h"
#include <cmath>

namespace net::media {
namespace {
uint32_t mix(uint32_t x){
    x^=x>>16;x*=0x7feb352dU;x^=x>>15;x*=0x846ca68bU;x^=x>>16;return x;
}
uint32_t ticks(Ns now,uint32_t rate){
    return uint32_t((now/SEC)*rate+(now%SEC)*rate/SEC);
}
int64_t diff(uint32_t a,uint32_t b){
    uint32_t d=a-b;
    return (d&0x80000000U)?int64_t(d)-0x100000000LL:int64_t(d);
}
void word(Bytes& b,uint32_t n){
    auto offset=b.size();b.resize(offset+4);wr32(b.data()+offset,n);
}
}
void Playout::start(Ns wait,bool adapt,bool xr){
    *this={};enabled=true;adaptive=adapt;negotiated=xr;
    delay=target=low=high=peak=adapt?60*MS:std::min(wait,250*MS);
}
void Playout::advance(Ns now){
    // Exactly on the boundary is still in time. Later arrivals cannot
    // repair a gap that has already been rendered.
    while(end&&next<limit&&deadline<now){
        silence<<=1;tardy<<=1;silence.set(0,!pending[0]);
        if(pending[0]){++played;gap=0;}
        else{++missed;longest=std::max(longest,++gap);}
        pending>>=1;++next;
        // Smooth changes over successive simulated playback intervals.
        auto before=delay;
        if(target>delay)delay+=std::min(2*MS,target-delay);
        else delay-=std::min(250*US,delay-target);
        deadline+=step+delay-before;
        low=std::min(low,delay);high=std::max(high,delay);peak=std::max(peak,delay);
    }
}
Outcome Playout::push(uint32_t slot,Ns now,Ns first){
    if(!end)deadline=first+delay;
    advance(now);
    end=std::max(end,slot+1);
    // Relative delay, without requiring the two NTP clocks to agree.
    // Aim at the 95th percentile of the last 2 seconds plus one frame.
    if(adaptive){
        int ms=int(std::clamp((int64_t(now-first)-int64_t(slot*step))/int64_t(MS),int64_t(0),int64_t(220)));
        if(samples.size()<100)samples.push_back(ms);
        else{samples[index]=ms;index=(index+1)%100;}
        if(samples.size()>=10){
            std::array<int,100> ordered{};
            std::copy(samples.begin(),samples.end(),ordered.begin());
            auto p=ordered.begin()+((samples.size()*95+99)/100-1);
            std::nth_element(ordered.begin(),p,ordered.begin()+samples.size());
            target=step+*p*MS;
        }
    }
    if(slot<next){
        if(next-slot<=tardy.size())tardy.set(next-slot-1);
        return Outcome::Late;
    }
    auto offset=slot-next;
    if(offset>=pending.size()||deadline+offset*step>now+capacity){++early;return Outcome::Early;}
    pending.set(offset);
    return Outcome::Fresh;
}
void Session::start(uint32_t seed,Ns now,uint32_t frequency,Ns wait){
    *this={};source=mix(seed^0x7d1b3201U)|1U;origin=mix(seed^0x6a718b64U);
    startSequence=uint16_t(mix(seed+173));started=now;rate=std::max(1U,frequency);buffer=wait;
}
uint32_t Session::stampAt(Ns now)const{
    return origin+ticks(now>started?now-started:0,rate);
}
Outcome Session::receive(uint32_t ssrc,uint16_t seq,uint32_t stamp,Ns now){
    auto reject=[&]{++invalid;return Outcome::Invalid;};
    if((remote&&ssrc!=remote)||!ssrc||ssrc==source)return reject();
    auto transit=ticks(now,rate)-stamp;
    if(playout.enabled&&unique){
        auto delta=diff(stamp,firstStamp);
        if(delta<0||delta%160!=0||delta/160>=Playout::limit||
           uint16_t(base+delta/160)!=seq)return reject();
    }
    if(!unique){
        remote=ssrc;highest=base=seq;firstArrival=now;firstStamp=stamp;
    }else{
        // Extend the 16-bit sequence by the shortest signed displacement.
        int d=uint16_t(seq-uint16_t(highest));
        if(d>32767)d-=65536;
        if(d>=3000||d< -100)return reject();
        if(d>0){
            highest+=uint32_t(d);seen<<=size_t(d);
        }else if(seen[size_t(-d)]){
            ++duplicates;return Outcome::Duplicate;
        }else{
            // A packet from before the start of this short presentation.
            if(uint32_t(-d)>highest-base)return reject();
            ++reordered;
        }
        // RFC 3550 6.4.1: use consecutive arrivals, in RTP timestamp units.
        jitter+=(std::abs(double(diff(transit,priorTransit)))-jitter)/16.;
    }
    priorTransit=transit;seen.set(uint16_t(highest-seq));++unique;
    auto delta=diff(stamp,firstStamp);
    if(playout.enabled){
        if(!xrNew){xrFirst=base+uint32_t(delta/160);xrNew=true;}
        xrLast=base+uint32_t(delta/160);
        auto outcome=playout.push(uint32_t(delta/160),now,firstArrival);
        if(outcome==Outcome::Late)++late;
        return outcome;
    }
    auto budget=int64_t(buffer)+delta*int64_t(SEC)/rate;
    if(int64_t(now-firstArrival)>budget){++late;return Outcome::Late;}
    return Outcome::Fresh;
}
Ns Session::nextInterval()const{
    // At two participants the RFC 3550 minimum dominates the RTCP bandwidth
    // calculation. Halve it for the first report, randomize, then compensate.
    double variation=0.5+(mix(source^(reportsOut*977U))&65535)/65536.;
    return Ns((reportsOut?5.:2.5)*SEC*variation/1.21828);
}
// RFC 6776 + 7005. A buffer sample has no meaning unless the compound
// packet also identifies the measured stream and reporting interval.
BufferReport bufferReport(const uint8_t* p,size_t bytes,uint32_t source){
    bool measured=false;
    BufferReport r;
    if(!source||bytes<8||bytes%4)return {};
    for(size_t at=0;at<bytes;){
        size_t length=(1u+rd16(p+at+2))*4;
        if(length<8||length>bytes-at||(p[at]>>6)!=2)return {};
        if(p[at+1]==207){
            size_t end=at+length;
            if(p[at]&32){
                auto pad=p[end-1];if(!pad||pad%4||pad>length-8)return {};
                end-=pad;
            }
            for(size_t i=at+8;i<end;){
                auto* b=p+i;
                size_t block=(1u+rd16(b+2))*4;
                if(block>end-i)return {};
                if(block>=8&&rd32(b+4)==source){
                    if(b[0]==14&&block==32)measured=true;
                    if(b[0]==23&&block==16&&(b[1]>>6)==1)
                        r={rd16(b+8),rd16(b+10),rd16(b+12),rd16(b+14),true,(b[1]&32)!=0};
                }
                i+=block;
            }
        }
        at+=length;
    }
    return measured?r:BufferReport{};
}
Bytes Session::report(Ns now,uint64_t ntp,const std::string& cname,bool goodbye){
    // RFC 3550 6.4 SR / RR + SDES CNAME, optional BYE (one SSRC).
    Bytes b{uint8_t(0x80+(unique?1:0)),uint8_t(sent?200:201),0,uint8_t((sent?6:1)+(unique?6:0))};
    word(b,source);
    if(sent){
        word(b,uint32_t(ntp>>32));word(b,uint32_t(ntp));word(b,stampAt(now));word(b,sent);word(b,octets);
        previousSr=latestSr;latestSr=uint32_t(ntp>>16);
    }
    if(unique){
        word(b,remote);
        auto count=unique+duplicates;
        auto increment=expected()-expectedBefore,got=count-seenBefore;
        auto fraction=increment>got?uint32_t((uint64_t(increment-got)<<8)/increment):0;
        seenBefore=count;expectedBefore=expected();
        auto lost=std::clamp(int64_t(expected())-count,int64_t(-8388608),int64_t(8388607));
        word(b,(std::min(255U,fraction)<<24)|(uint32_t(lost)&0xffffffU));
        word(b,highest);word(b,uint32_t(jitter));
        word(b,lsr);word(b,lsr?ticks(now-lastReportAt,65536):0);
    }
    auto pos=b.size();b.insert(b.end(),{0x81,202,0,0});word(b,source);
    b.push_back(1);b.push_back(uint8_t(std::min<size_t>(cname.size(),255)));
    b.insert(b.end(),cname.begin(),cname.begin()+b.back());
    do{b.push_back(0);}while(b.size()%4);
    wr16(b.data()+pos+2,uint16_t((b.size()-pos)/4-1));
    if(playout.negotiated&&xrNew){
        auto elapsed=now-firstArrival;
        b.insert(b.end(),{0x80,207,0,13});word(b,source);
        b.insert(b.end(),{14,0,0,7});word(b,remote);word(b,uint16_t(base));
        word(b,xrFirst);word(b,xrLast);word(b,ticks(xrStart?now-xrStart:elapsed,65536));
        word(b,uint32_t(elapsed/SEC));word(b,uint32_t(((elapsed%SEC)<<32)/SEC));
        b.insert(b.end(),{23,uint8_t(playout.adaptive?0x60:0x40),0,3});word(b,remote);
        auto ms=[](Ns t){return uint32_t((t+MS/2)/MS);};
        auto cap=ms(Playout::capacity);
        word(b,ms(playout.delay)<<16|cap);
        word(b,playout.adaptive?(ms(playout.high)<<16|ms(playout.low)):(cap<<16|cap));
        xrNew=false;xrStart=now;playout.high=playout.low=playout.delay;
    }
    if(goodbye){b.insert(b.end(),{0x81,203,0,1});word(b,source);}
    ++reportsOut;
    return b;
}
bool Session::listen(const uint8_t* p,size_t size,Ns now,uint64_t ntp){
    if(size<12||size%4||size>1400||(p[1]!=200&&p[1]!=201))return false;
    auto sender=rd32(p+4);
    if(!sender||sender==source||(remote&&sender!=remote))return false;
    auto updated=*this;updated.remote=sender;
    size_t off=0;bool named=false;
    while(off<size){
        const auto* part=p+off;size_t bytes=(1u+rd16(part+2))*4;
        if(bytes>size-off||bytes<8||(part[0]&0xe0)!=0x80||rd32(part+4)!=sender)return false;
        size_t count=part[0]&31;
        if(part[1]==200||part[1]==201){
            size_t index=part[1]==200?28:8;
            if(index+count*24!=bytes||off!=0)return false;
            if(part[1]==200){
                updated.lsr=rd32(part+10);updated.lastReportAt=now;
                updated.peerPackets=rd32(part+20);updated.peerOctets=rd32(part+24);
            }
            for(size_t j=0;j<count;++j){
                auto* r=part+index+j*24;
                if(rd32(r)!=source)continue;
                updated.peerFraction=r[4];
                auto loss=int32_t(rd32(r+4)&0xffffffU);
                updated.peerLoss=(loss&0x800000)?loss-0x1000000:loss;
                updated.peerJitter=rd32(r+12);updated.reported=rd32(r+8);
                uint32_t reference=rd32(r+16);
                if(reference&&(reference==latestSr||reference==previousSr)){
                    auto delta=uint32_t(ntp>>16)-reference-rd32(r+20);
                    if(delta<65536U*120){
                        updated.rtt=Ns(delta)*SEC/65536;updated.hasRtt=true;
                    }
                }
            }
        }else if(part[1]==202){
            if(count!=1||bytes<12||part[8]!=1||!part[9]||10u+part[9]>=bytes)return false;
            named=true;
        }else if(part[1]==203){
            if(count!=1||off+bytes!=size)return false;
            updated.bye=true;
        }
        off+=bytes;
    }
    if(!named)return false;
    if(playout.negotiated){
        auto sample=bufferReport(p,size,source);
        if(sample.valid)updated.peerBuffer=sample;
    }
    ++updated.reportsIn;*this=updated;return true;
}
}
