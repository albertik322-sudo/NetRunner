// IPv4 unicast BGP-4. RFC 4271, AS4 (6793), Route Refresh (2918),
// reflection (4456), communities (1997) and error handling (7606).
// Payloads are TCP stream records. Call frameSize first, then consume one
// complete message, retaining any incomplete suffix in the socket buffer.
#pragma once
#include "Frame.h"
#include <algorithm>
#include <charconv>
#include <optional>
#include <string_view>
#include <map>
#include <vector>
#include <set>
#include <tuple>

namespace net::bgp {
using Bytes = std::vector<uint8_t>;
using Prefix = std::pair<uint32_t,uint32_t>; // network, contiguous mask
constexpr uint16_t port=179;
constexpr uint32_t asTrans=23456;
enum Type : uint8_t { Open=1, Update=2, Notification=3, Keepalive=4, Refresh=5 };
enum Stage { Idle,Connect,Active,OpenSent,OpenConfirm,Established };
inline const char* stageName(Stage s){
    static constexpr const char* names[]={"Idle","Connect","Active","OpenSent","OpenConfirm","Established"};
    return names[s];
}
inline bool validAs(uint32_t n){return n && n!=65535 && n!=0xffffffff && n!=asTrans;}
inline bool unicast(Ipv4 ip){return (ip.v>>24)>0 && ip.v<0xe0000000 && (ip.v>>24)!=127;}
inline int length(uint32_t mask){
    int n=0;while(mask&0x80000000u){++n;mask<<=1;}return n;
}
inline std::string label(Prefix p){return Ipv4(p.first).str()+"/"+std::to_string(length(p.second));}
#include "BgpPolicy.inc"
struct Path {
    Ipv4 next;
    std::vector<uint32_t> as;
    uint32_t localPref=100,med=0;
    uint8_t origin=0;
    std::set<uint32_t> communities{};
    Ipv4 originator{};
    std::vector<uint32_t> clusters{};
    bool operator==(const Path& b)const{
        return std::tie(next,as,localPref,med,origin,communities,originator,clusters)==
               std::tie(b.next,b.as,b.localPref,b.med,b.origin,b.communities,b.originator,b.clusters);
    }
    std::string tags()const{
        std::string text;
        for(auto tag:communities)text+=(text.empty()?"":" ")+communityText(tag);
        return text;
    }
    std::string clusterText()const{
        std::string text;
        for(auto id:clusters)text+=(text.empty()?"":" ")+Ipv4(id).str();
        return text;
    }
    std::string attributes()const{
        std::string text;
        if(!communities.empty())text+="  COMMUNITY "+tags();
        if(originator.v)text+="  ORIGINATOR_ID "+originator.str();
        if(!clusters.empty())text+="  CLUSTER_LIST "+clusterText();
        return text;
    }
    std::string pathText()const{
        std::string s;for(auto a:as){if(!s.empty())s+=" ";s+=std::to_string(a);}return s;
    }
};
struct Offer {
    uint32_t asn=0;
    Ipv4 id;
    uint16_t hold=0;
    bool as4=false,refresh=false;
};
struct Delta{
    std::vector<Prefix> withdraw,announce;
    Path path;
    bool treatAsWithdraw=false,hasLocalPref=false;
};
struct Session {
    uint32_t connection=0;
    Ipv4 local,remoteId;
    Stage state=Idle;
    bool as4=false,refresh=false;
    uint16_t hold=0;
    Ns lastRead=0,lastSent=0,since=0,retry=0;
    uint64_t in=0,out=0,rejected=0;
    uint64_t refreshIn=0,refreshOut=0;
    std::string reason,lastReject;
    Bytes buffer;
    std::map<Prefix,Path> received,sent;
};
struct Peer{
    uint32_t asn=0;
    bool nextHopSelf=false;
    // Optional import and export settings for comparing redundant edges.
    uint32_t preference=0,med=0;
    bool client=false,limitReached=false;
    uint32_t maxPrefixes=4096;
    std::string inbound,outbound;
    std::optional<uint32_t> tag;
    Session session;
};
inline void u16(Bytes& b,uint16_t v){auto pos=b.size();b.resize(pos+2);wr16(b.data()+pos,v);}
inline void u32(Bytes& b,uint32_t v){auto pos=b.size();b.resize(pos+4);wr32(b.data()+pos,v);}
inline Bytes record(Type t,const Bytes& data={}){
    if(data.size()>4096-19)return {};
    Bytes b(16,0xff);u16(b,uint16_t(19+data.size()));b.push_back(t);
    b.insert(b.end(),data.begin(),data.end());return b;
}
// Negative results identify the Message Header Error subcode. 0 = need more data.
inline int frameSize(const uint8_t* p,size_t n){
    if(n<19)return 0;
    for(int i=0;i<16;++i)if(p[i]!=0xff)return -1;
    auto size=rd16(p+16);
    if(p[18]<1||p[18]>Refresh)return -3;
    const int minimum[]={0,29,23,21,19,23};
    if(size<minimum[p[18]]||size>4096||(p[18]==Keepalive&&size!=19)||(p[18]==Refresh&&size!=23))return -2;
    return size<=n?size:0;
}
inline Bytes routeRefresh(){return record(Refresh,{0,1,0,1});} // AFI 1 / IPv4 unicast
inline Bytes open(uint32_t asn,Ipv4 id,uint16_t hold,bool refresh=true){
    Bytes b{4};u16(b,asn>65535?uint16_t(asTrans):uint16_t(asn));u16(b,hold);u32(b,id.v);
    b.insert(b.end(),{uint8_t(refresh?10:8),2,uint8_t(refresh?8:6),65,4});u32(b,asn);
    if(refresh)b.insert(b.end(),{2,0});
    return record(Open,b);
}
// OPEN Message Error subcode, or zero.
inline int parseOpen(const uint8_t* p,size_t n,Offer& o){
    if(n<10||n!=10u+p[9])return 0xff;
    if(p[0]!=4)return 1;
    o=Offer{};o.asn=rd16(p+1);o.hold=rd16(p+3);o.id=Ipv4(rd32(p+5));
    if(o.hold && o.hold<3)return 6;
    if(!unicast(o.id))return 3;
    size_t i=10;
    while(i<n){
        if(i+2>n||p[i]!=2)return 4;
        size_t end=i+2+p[i+1];i+=2;if(end>n)return 4;
        while(i<end){
            if(i+2>end)return 4;
            int cap=p[i++],len=p[i++];if(i+len>end)return 4;
            if(cap==2){if(len)return 4;o.refresh=true;}
            if(cap==65){
                if(len!=4||o.as4)return 4;
                auto asn=rd32(p+i);
                if(o.asn!=(asn>65535?asTrans:asn))return 2;
                o.asn=asn;o.as4=true;
            }
            i+=len;
        }
    }
    return validAs(o.asn)?0:2;
}
inline void putPrefix(Bytes& b,Prefix p){
    int bits=length(p.second);b.push_back(uint8_t(bits));
    for(int k=0;k<bits;k+=8)b.push_back(uint8_t(p.first>>(24-k)));
}
inline bool getPrefixes(const uint8_t* p,size_t n,std::vector<Prefix>& list){
    size_t i=0;
    while(i<n){
        int bits=p[i++];if(bits>32||i+(bits+7)/8>n)return false;
        uint32_t net=0;
        for(int k=0;k<bits;k+=8)net|=uint32_t(p[i++])<<(24-k);
        auto mask=maskBits(bits);list.emplace_back(net&mask,mask);
    }
    return true;
}
inline Bytes withdraw(Prefix p){
    Bytes b{0,0};putPrefix(b,p);wr16(b.data(),uint16_t(b.size()-2));u16(b,0);
    return record(Update,b);
}
inline Bytes announce(Prefix prefix,const Path& path,bool internal,bool as4=true){
    if(path.as.size()>128||!unicast(path.next))return {};
    Bytes b{0,0,0,0,0x40,1,1,path.origin};
    int len=path.as.empty()?0:int(2+path.as.size()*(as4?4:2));
    b.push_back(len>255?0x50:0x40);b.push_back(2);
    if(len>255)u16(b,uint16_t(len));else b.push_back(uint8_t(len));
    if(len){
        b.insert(b.end(),{2,uint8_t(path.as.size())});
        for(auto asn:path.as){
            if(as4)u32(b,asn);
            else if(asn<=65535)u16(b,uint16_t(asn));
            else return {}; // No NEW/OLD path reconstruction in this lab.
        }
    }
    b.insert(b.end(),{0x40,3,4});u32(b,path.next.v);
    if(path.med){b.insert(b.end(),{0x80,4,4});u32(b,path.med);}
    if(internal){b.insert(b.end(),{0x40,5,4});u32(b,path.localPref);}
    auto words=[&](uint8_t flags,uint8_t code,const auto& values){
        if(values.empty())return;
        auto bytes=values.size()*4;
        b.push_back(flags|(bytes>255?0x10:0));b.push_back(code);
        if(bytes>255)u16(b,uint16_t(bytes));else b.push_back(uint8_t(bytes));
        for(auto v:values)u32(b,v);
    };
    if(path.communities.size()>1000||path.clusters.size()>1000)return {};
    words(0xc0,8,path.communities);
    if(internal){
        if(path.originator.v){b.insert(b.end(),{0x80,9,4});u32(b,path.originator.v);}
        words(0x80,10,path.clusters);
    }
    wr16(b.data()+2,uint16_t(b.size()-4));putPrefix(b,prefix);
    return record(Update,b);
}
// An invalid attribute is not allowed to install a route, but valid NLRI
// can usually be withdrawn without disrupting unrelated routes (RFC 7606).
inline bool parseUpdate(const uint8_t* p,size_t n,Delta& d,bool as4=true,bool internal=false,bool inspect=false){
    d=Delta{};
    if(n<4)return false;
    size_t w=rd16(p);if(w+4>n||!getPrefixes(p+2,w,d.withdraw))return false;
    size_t i=w+4,end=i+rd16(p+w+2);
    if(end>n||!getPrefixes(p+end,n-end,d.announce))return false;
    std::set<int> seen;
    while(i<end){
        if(i+3>end){d.treatAsWithdraw=true;break;}
        int flags=p[i++],code=p[i++];
        if((flags&16)&&i+2>end){d.treatAsWithdraw=true;break;}
        size_t size=flags&16?rd16(p+i):p[i];i+=flags&16?2:1;
        if(i+size>end){d.treatAsWithdraw=true;break;}
        if(!seen.insert(code).second){d.treatAsWithdraw=true;break;}
        auto a=p+i;i+=size;
        // RFC 7606 sections 7.5, 7.9 and 7.10 discard internal-only
        // attributes from external peers without poisoning the prefix.
        if(!internal&&!inspect&&(code==5||code==9||code==10))continue;
        if(code<=5&&(flags&0xe0)!=(code==4?0x80:0x40))d.treatAsWithdraw=true;
        switch(code){
        case 1:
            if(size!=1||a[0]>2)d.treatAsWithdraw=true;else d.path.origin=a[0];
            break;
        case 2:{
            size_t k=0;
            while(k<size){
                if(k+2>size||a[k]!=2||!a[k+1]){d.treatAsWithdraw=true;break;}
                size_t count=a[k+1],step=as4?4:2;k+=2;
                if(count*step>size-k||d.path.as.size()+count>128){d.treatAsWithdraw=true;break;}
                for(size_t j=0;j<count;++j,k+=step){
                    uint32_t asn=as4?rd32(a+k):rd16(a+k);
                    if(!validAs(asn))d.treatAsWithdraw=true;
                    d.path.as.push_back(asn);
                }
            }
            break;
        }
        case 3:
            if(size!=4||!unicast(Ipv4(rd32(a))))d.treatAsWithdraw=true;else d.path.next=Ipv4(rd32(a));break;
        case 4:
            if(size==4)d.path.med=rd32(a);else d.treatAsWithdraw=true;break;
        case 5:
            if(size==4){d.hasLocalPref=true;d.path.localPref=rd32(a);}else d.treatAsWithdraw=true;break;
        case 8:
            if(!size||size%4||(flags&0xc0)!=0xc0)d.treatAsWithdraw=true;
            else for(size_t k=0;k<size;k+=4)d.path.communities.insert(rd32(a+k));
            break;
        case 9:
            if(size!=4||(flags&0xe0)!=0x80)d.treatAsWithdraw=true;
            else d.path.originator=Ipv4(rd32(a));
            break;
        case 10:
            if(!size||size%4||(flags&0xe0)!=0x80)d.treatAsWithdraw=true;
            else for(size_t k=0;k<size;k+=4)d.path.clusters.push_back(rd32(a+k));
            break;
        default:if(!(flags&0x80))d.treatAsWithdraw=true;break;
        }
    }
    if(!d.announce.empty()&&(!seen.count(1)||!seen.count(2)||!seen.count(3)||(internal&&!seen.count(5))))d.treatAsWithdraw=true;
    return true;
}
} // namespace net::bgp
