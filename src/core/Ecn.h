// RFC 3168, classic ECN. Only the low two bits of the DS field are ECN.
// The six DSCP bits and the IPv6 flow label must survive every change.
#pragma once
#include <cstdint>
namespace net::ecn {
enum Code:uint8_t { NotEct=0,Ect1=1,Ect0=2,Ce=3 };
inline Code get(uint8_t ds){return Code(ds&3);}
inline uint8_t set(uint8_t ds,Code code){return uint8_t((ds&0xfc)|code);}
inline Code get6(const uint8_t* ip){return get(ip[1]>>4);}
inline void set6(uint8_t* ip,Code code){ip[1]=uint8_t((ip[1]&0xcf)|(code<<4));}

// RFC 6040 §4.2 normal mode, Figure 4. The tunnel copies the two
// inner ECN bits at ingress. Never turn Not-ECT into an ECN transport.
// DSCP is deliberately a separate policy at each tunnel boundary.
inline bool decapsulate(uint8_t& inner,Code outer){
    auto before=get(inner);
    if(before==NotEct)return outer!=Ce;
    if(outer==Ce||(outer==Ect1&&before==Ect0))inner=set(inner,outer);
    return true;
}

// Fragments may have followed different paths. Never erase a CE indication.
// Reject any mix of ECN-capable and non-capable fragments (RFC 3168 §5.3).
struct Merge {
    uint8_t seen=0;
    bool add(Code c){
        seen|=uint8_t(1u<<c);
        return !(seen&1)||seen==1;
    }
    Code result(Code initial)const{return (seen&(1<<Ce))?Ce:initial;}
};
}
