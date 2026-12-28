// Common LS age, instance ordering and Fletcher checksum for OSPFv2 and
// OSPFv3. The first two bytes (age) change at every hop without a new LSA.
#pragma once
#include "Frame.h"
#include <cstdlib>
namespace net::ospf_wire {
constexpr int maxAge=3600,refreshAt=1800;
// RFC 2328 Appendix D, seconds. Apply independently to each LSA key.
constexpr int minInterval=5,minArrival=1;
inline bool validChecksum(const uint8_t* p,size_t size){
    if(size<20||size>65535)return false;
    int x=0,y=0;
    for(size_t k=2;k<size;++k){x=(x+p[k])%255;y=(y+x)%255;}
    if(x||y||!rd16(p+16)||rd16(p)>maxAge)return false;
    return true;
}
inline void checksum(std::vector<uint8_t>& b){
    int a=0,c=0;b[16]=b[17]=0;
    for(size_t k=2;k<b.size();++k){a=(a+b[k])%255;c=(c+a)%255;}
    int x=((int(b.size())-17)*a-c)%255;
    if(x<=0)x+=255;
    int y=510-a-x;if(y>255)y-=255;
    b[16]=uint8_t(x);b[17]=uint8_t(y);
}
// RFC 2328 section 13.1. Compare sequence numbers as signed 32-bit values.
inline int compare(const uint8_t* left,const uint8_t* right){
    auto s=rd32(left+12)^0x80000000u,r=rd32(right+12)^0x80000000u;
    if(s!=r)return s>r?1:-1;
    auto c=rd16(left+16),d=rd16(right+16);
    if(c!=d)return c>d?1:-1;
    int a=rd16(left),b=rd16(right);
    if((a>=maxAge)!=(b>=maxAge))return a>=maxAge?1:-1;
    if(std::abs(a-b)>900)return a<b?1:-1;
    return 0;
}
} // namespace net::ospf_wire
