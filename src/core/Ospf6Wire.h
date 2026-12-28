// OSPFv3, IPv6 unicast address family (RFC 5340 A.3 and A.4).
// PDU parsing is also used by the inspector, without access to the topology.
#pragma once
#include "Ip6Packet.h"
#include "OspfWire.h"
#include <tuple>
namespace net::v6::o6 {
constexpr uint8_t protocol=89;
constexpr uint32_t options=0x13; // V6, E, R
constexpr uint16_t linkType=8,routerType=0x2001,networkType=0x2002,
                   interType=0x2003,asbrType=0x2004,externalType=0x4005,intraType=0x2009;
constexpr unsigned infinity=0xffffff;
inline const Address allSpf=Address::group(5),allDr=Address::group(6);
inline const char* messageName(unsigned t){
    switch(t){
    case 1:return "Hello";
    case 2:return "Database Description";
    case 3:return "Link State Request";
    case 4:return "Link State Update";
    case 5:return "Link State Acknowledgment";
    default:return "?";
    }
}
inline const char* lsaName(unsigned t){
    switch(t){
    case routerType:return "Router";
    case networkType:return "Network";
    case linkType:return "Link";
    case interType:return "Inter-Area-Prefix";
    case asbrType:return "Inter-Area-Router";
    case externalType:return "AS-External";
    case intraType:return "Intra-Area-Prefix";
    default:return "?";
    }
}
inline bool known(unsigned t){
    return t==routerType||t==networkType||t==linkType||t==interType||t==intraType||t==asbrType||t==externalType;
}
inline bool packetOk(const Header& h,const uint8_t* b,size_t n){
    return n>=16&&n<=65535&&b[0]==3&&b[1]>=1&&b[1]<=5&&rd16(b+2)==n&&
           rd32(b+4)&&h.next==protocol&&h.sum(b,n)==0;
}
inline Bytes packet(const Header& h,uint8_t type,uint32_t rid,uint32_t area,uint8_t instance,const Bytes& body){
    if(body.size()>65519)return {};
    Bytes b{3,type};add16(b,uint16_t(16+body.size()));add32(b,rid);add32(b,area);
    add16(b,0);b.push_back(instance);b.push_back(0);
    b.insert(b.end(),body.begin(),body.end());wr16(b.data()+12,h.sum(b.data(),b.size()));
    return h.packet(std::move(b),false);
}
// Link-local scope includes the receiving port. An area-scope key never has
// a port: the same LSA received on two interfaces must be installed once.
struct Key {
    uint32_t area=0;
    int port=-1;
    uint16_t type=0;
    uint32_t id=0,adv=0;
    bool operator<(const Key& k)const{
        return std::tie(area,port,type,id,adv)<std::tie(k.area,k.port,k.type,k.id,k.adv);
    }
    bool scope(uint32_t a,int i)const{return type==externalType||(a==area&&(port<0||port==i));}
};
inline Key key(uint32_t area,int port,const uint8_t* p){
    // One database entry per external LSA across all normal areas.
    auto type=rd16(p+2);return {type==externalType?0u:area,type==linkType?port:-1,type,rd32(p+4),rd32(p+8)};
}
struct Prefix {
    Address net;
    uint8_t bits=0,flags=0;
    uint16_t metric=0;
};
inline void append(Bytes& b,Prefix p){
    b.push_back(p.bits);b.push_back(p.flags);add16(b,p.metric);
    auto a=p.net.network(p.bits);b.insert(b.end(),a.b.begin(),a.b.begin()+4*((p.bits+31)/32));
}
template<class Visit>
bool prefixes(const uint8_t* p,size_t n,unsigned count,Visit visit){
    for(unsigned i=0;i<count;++i){
        if(n<4||p[0]>128)return false;
        size_t used=4*((p[0]+31u)/32);
        if(n<4+used)return false;
        Prefix prefix{{},p[0],p[1],rd16(p+2)};
        std::copy_n(p+4,used,prefix.net.b.begin());
        prefix.net=prefix.net.network(p[0]);
        visit(prefix);p+=4+used;n-=4+used;
    }
    return n==0;
}
// RFC 5340 A.4.7. Prefix length controls the position of all optional
// fields. A route tag of zero can be present and is not an omitted field.
struct External {
    Prefix prefix;
    bool e2=false,tagged=false;
    unsigned cost=0;
    Address forward;
    uint32_t tag=0,reference=0;
};
inline bool external(const uint8_t* b,size_t n,External& result){
    if(n<28||rd16(b+2)!=externalType||b[24]>128)return false;
    size_t bytes=4*((b[24]+31u)/32),at=28+bytes;
    bool forward=b[20]&2,tagged=b[20]&1,ref=rd16(b+26)!=0;
    if(n!=at+16*forward+4*tagged+4*ref)return false;
    External x;
    x.e2=b[20]&4;x.cost=rd32(b+20)&infinity;x.tagged=tagged;
    if(!prefixes(b+24,4+bytes,1,[&](Prefix p){x.prefix=p;}))return false;
    if(forward){
        x.forward=Address::read(b+at);at+=16;
        if(!x.forward.usable()||x.forward.local())return false;
    }
    if(tagged){x.tag=rd32(b+at);at+=4;}
    if(ref)x.reference=rd32(b+at);
    result=x;return true;
}
inline Bytes externalBody(const External& x){
    if(x.cost>infinity||x.prefix.bits>128||
       (!x.forward.empty()&&(x.forward.local()||!x.forward.usable())))return {};
    Bytes body;
    add32(body,(x.e2?1u<<26:0)|(x.forward.empty()?0:1u<<25)|(x.tagged?1u<<24:0)|x.cost);
    append(body,x.prefix);
    if(!x.forward.empty())body.insert(body.end(),x.forward.b.begin(),x.forward.b.end());
    if(x.tagged)add32(body,x.tag);
    if(x.prefix.metric)add32(body,x.reference);
    return body;
}
inline bool validHeader(const uint8_t* p){
    return known(rd16(p+2))&&rd32(p+8)&&rd32(p+12)!=0x80000000u&&
        rd16(p+16)&&rd16(p)<=ospf_wire::maxAge&&rd16(p+18)>=24&&rd16(p+18)%4==0;
}
inline bool valid(const uint8_t* p,size_t n){
    if(n<24||rd16(p+18)!=n||!validHeader(p)||!ospf_wire::validChecksum(p,n))return false;
    auto ignore=[](const Prefix&){};
    switch(rd16(p+2)){
    case routerType:
        if((n-24)%16)return false;
        for(size_t pos=24;pos<n;pos+=16){
            auto e=p+pos;
            if((e[0]!=1&&e[0]!=2&&e[0]!=4)||!rd16(e+2)||!rd32(e+12))return false;
        }
        return true;
    case networkType:
        return n>=28;
    case asbrType:
        return n==32&&rd32(p+28);
    case externalType:{
        External decoded;return external(p,n,decoded);
    }
    case interType:
        return n>=28&&prefixes(p+24,n-24,1,ignore);
    case linkType:
        return n>=44&&Address::read(p+24).local()&&prefixes(p+44,n-44,rd32(p+40),ignore);
    case intraType:
        return n>=32&&(rd16(p+22)==routerType||rd16(p+22)==networkType)&&rd32(p+28)==rd32(p+8)&&
               prefixes(p+32,n-32,rd16(p+20),ignore);
    default:return false;
    }
}
inline Bytes lsa(const Key& k,uint32_t sequence,const Bytes& body){
    Bytes b;add16(b,0);add16(b,k.type);add32(b,k.id);add32(b,k.adv);
    add32(b,sequence);add16(b,0);add16(b,uint16_t(body.size()+20));
    b.insert(b.end(),body.begin(),body.end());ospf_wire::checksum(b);return b;
}
} // namespace net::v6::o6
