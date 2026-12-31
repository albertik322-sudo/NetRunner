// BGP-4 IPv4/IPv6 unicast and VPNv4 (RFC 2545 / 4364 / 4760 / 8277). RFC 4271, AS4 (6793), Route Refresh (2918),
// reflection (4456), communities (1997) and error handling (7606).
// Payloads are TCP stream records. Call frameSize first, then consume one
// complete message, retaining any incomplete suffix in the socket buffer.
#pragma once
#include "Ip6Packet.h"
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
inline bool validTimers(int keep,int hold){
    return (!keep&&!hold)||(keep>0&&keep<hold&&hold>=3&&hold<=65535);
}
inline bool unicast(Ipv4 ip){return (ip.v>>24)>0 && ip.v<0xe0000000 && (ip.v>>24)!=127;}
// The transport family (TCP to the neighbor) and the negotiated
// reachability families (OPEN capabilities) are independent. Retain the
// actual address here: no truncation, projection to IPv4 or ghost routes.
struct Endpoint {
    Ipv4 ip;
    v6::Address ip6;
    Endpoint()=default;
    Endpoint(Ipv4 value):ip(value){}
    Endpoint(v6::Address value):ip6(value){}
    bool native()const{return !ip6.empty();}
    bool present()const{return ip.v||native();}
    std::string str()const{return native()?ip6.str():ip.str();}
    friend bool operator==(const Endpoint& a,const Endpoint& b){return a.ip==b.ip&&a.ip6==b.ip6;}
    friend bool operator!=(const Endpoint& a,const Endpoint& b){return !(a==b);}
    friend bool operator<(const Endpoint& a,const Endpoint& b){
        return std::tie(a.ip,a.ip6)<std::tie(b.ip,b.ip6);
    }
    static std::optional<Endpoint> parse(const std::string& value){
        if(auto a=Ipv4::parse(value);a&&unicast(*a))return Endpoint(*a);
        if(auto a=v6::Address::parse(value);a&&a->usable()&&!a->local())return Endpoint(*a);
        return {};
    }
};
inline int length(uint32_t mask){
    int n=0;while(mask&0x80000000u){++n;mask<<=1;}return n;
}
inline std::string label(Prefix p){return Ipv4(p.first).str()+"/"+std::to_string(length(p.second));}
#include "BgpPolicy.inc"
#include "VpnKeys.inc"
using Aggregator=std::pair<uint32_t,Ipv4>;
struct Path {
    Ipv4 next;
    std::vector<uint32_t> as;
    uint32_t localPref=100,med=0;
    uint8_t origin=0;
    std::set<uint32_t> communities{};
    Ipv4 originator{};
    std::vector<uint32_t> clusters{};
    // Optional transitive attributes unknown to this speaker, including
    // the Partial bit on re-advertisement (RFC 4271, section 5).
    std::map<uint8_t,Bytes> extensions{};
    Targets targets{};
    std::optional<Aggregator> aggregator{};
    bool operator==(const Path& b)const{
        return std::tie(next,as,localPref,med,origin,communities,originator,clusters,extensions,targets,aggregator)==
               std::tie(b.next,b.as,b.localPref,b.med,b.origin,b.communities,b.originator,b.clusters,b.extensions,b.targets,b.aggregator);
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
        if(!targets.empty())text+="  RT "+targetList(targets);
        if(originator.v)text+="  ORIGINATOR_ID "+originator.str();
        if(!clusters.empty())text+="  CLUSTER_LIST "+clusterText();
        if(aggregator)text+="  AGGREGATOR "+std::to_string(aggregator->first)+" "+aggregator->second.str();
        return text;
    }
    static std::string sequenceText(const std::vector<uint32_t>& numbers,size_t start=0){
        std::string s;
        for(size_t i=start;i<numbers.size();++i){if(!s.empty())s+=" ";s+=std::to_string(numbers[i]);}
        return s;
    }
    std::string pathText()const{return sequenceText(as);}
};
struct Path6 {
    Path path;
    v6::Address global,local;
    bool operator==(const Path6& p)const{return global==p.global&&local==p.local&&path==p.path;}
};
struct VpnPath {
    Path path;
    uint32_t service=0;
    bool operator==(const VpnPath& p)const{return service==p.service&&path==p.path;}
};
struct Offer {
    uint32_t asn=0;
    Ipv4 id;
    uint16_t hold=0;
    bool as4=false,refresh=false,vpnv4=false,ipv6=false,ipv4=false;
};
struct Delta{
    std::vector<Prefix> withdraw,announce;
    std::vector<VpnKey> vpnWithdraw;
    std::vector<std::pair<VpnKey,uint32_t>> vpnAnnounce;
    Ipv4 vpnNext;
    bool vpnInvalid=false;
    std::vector<Prefix6> withdraw6,announce6;
    v6::Address global6,local6;
    bool invalid6=false;
    Path path;
    bool treatAsWithdraw=false,hasLocalPref=false;
    size_t restoredAs4=0;
    std::vector<uint32_t> wirePath; // Original AS_PATH, retained only for an inspected transition.
};
struct Session {
    uint32_t connection=0;
    Endpoint local;
    Ipv4 remoteId;
    Stage state=Idle;
    bool as4=false,refresh=false,initiated=false,vpnv4=false,ipv6=false;
    uint16_t hold=0;
    Ns lastRead=0,lastSent=0,since=0,retry=0,timerAt=0;
    uint64_t in=0,out=0,rejected=0;
    uint64_t refreshIn=0,refreshOut=0;
    std::string reason,lastReject;
    Bytes buffer;
    std::map<Prefix,Path> received,sent;
    std::map<Prefix,Ns> lastUpdate;
    std::map<VpnKey,VpnPath> vpnReceived,vpnSent;
    std::map<VpnKey,Ns> vpnLast;
    std::map<Prefix6,Path6> received6,sent6;
    std::map<Prefix6,Ns> last6;
    size_t accepted()const{return received.size()+vpnReceived.size()+received6.size();}
    unsigned deferred=0;
    uint64_t updateCount=0;
};
struct Peer{
    uint32_t asn=0;
    bool nextHopSelf=false;
    // Optional import and export settings for comparing redundant edges.
    uint32_t preference=0,med=0;
    bool client=false,limitReached=false,capabilityBlocked=false;
    bool stopped()const{return limitReached||capabilityBlocked;}
    uint32_t maxPrefixes=4096;
    unsigned interval=0;
    unsigned multihop=0,gtsm=0;
    bool passive=false,skipConnected=false,vpnv4=false,ipv6=false,noCapabilities=false;
    // RFC 5082 with FRR hop counting. A directly adjacent peer is one hop.
    unsigned minTtl()const{return gtsm?256-gtsm:0;}
    uint8_t ttl(bool internal)const{return internal||gtsm?255:multihop?uint8_t(multihop):1;}
    bool routed()const{return multihop>1||gtsm>1||skipConnected;}
    uint64_t ttlDrops=0,collisions=0;
    std::string source; // optional local interface for the TCP session
    std::string inbound,outbound,inbound6,outbound6;
    bool self6=false;
    std::optional<uint32_t> tag;
    Session session;
    // Crossed TCP connections have independent OPEN exchanges, buffers and
    // events until collision resolution selects the session to keep.
    Session alternate;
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
inline Bytes routeRefresh(bool vpn=false){return record(Refresh,{0,1,0,uint8_t(vpn?128:1)});}
inline Bytes routeRefresh6(){return record(Refresh,{0,2,0,1});}
inline Bytes classicOpen(uint16_t asn,Ipv4 id,uint16_t hold){
    Bytes b{4};u16(b,asn);u16(b,hold);u32(b,id.v);b.push_back(0);
    return record(Open,b);
}
inline Bytes open(uint32_t asn,Ipv4 id,uint16_t hold,bool refresh=true,bool vpn=false,bool ipv6=false,bool ipv4=true){
    Bytes b{4};u16(b,asn>65535?uint16_t(asTrans):uint16_t(asn));u16(b,hold);u32(b,id.v);
    b.insert(b.end(),{uint8_t(refresh?10:8),2,uint8_t(refresh?8:6),65,4});u32(b,asn);
    if(refresh)b.insert(b.end(),{2,0});
    auto family=[&](uint8_t afi,uint8_t safi){
        b.insert(b.end(),{1,4,0,afi,0,safi});b[9]+=6;b[11]+=6;
    };
    if((vpn||ipv6)&&ipv4)family(1,1);
    if(vpn)family(1,128);
    if(ipv6)family(2,1);
    return record(Open,b);
}
// OPEN Message Error subcode, or zero.
inline int parseOpen(const uint8_t* p,size_t n,Offer& o){
    if(n<10||n!=10u+p[9])return 0xff;
    if(p[0]!=4)return 1;
    o=Offer{};o.asn=rd16(p+1);o.hold=rd16(p+3);o.id=Ipv4(rd32(p+5));
    if(o.hold && o.hold<3)return 6;
    // RFC 6286 §2.1: this field is an unsigned non-zero identifier.
    if(!o.id.v)return 3;
    size_t i=10;
    while(i<n){
        if(i+2>n||p[i]!=2)return 4;
        size_t end=i+2+p[i+1];i+=2;if(end>n)return 4;
        while(i<end){
            if(i+2>end)return 4;
            int cap=p[i++],len=p[i++];if(i+len>end)return 4;
            if(cap==1){
                if(len!=4)return 4;
                if(rd16(p+i)==1&&p[i+3]==1)o.ipv4=true;
                if(rd16(p+i)==1&&p[i+3]==128)o.vpnv4=true;
                if(rd16(p+i)==2&&p[i+3]==1)o.ipv6=true;
            }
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
#include "BgpTransition.inc"
inline bool pathAttributes(Bytes& b,const Path& path,bool internal,bool as4,bool mp){
    if(path.as.size()>128||(!mp&&!unicast(path.next)))return false;
    b.insert(b.end(),{0x40,1,1,path.origin});
    putSequence(b,path.as,as4,2);
    if(!as4&&std::any_of(path.as.begin(),path.as.end(),[](auto n){return n>65535;}))
        putSequence(b,path.as,true,17);
    if(path.aggregator){
        putAggregator(b,*path.aggregator,as4,7);
        if(!as4&&path.aggregator->first>65535)putAggregator(b,*path.aggregator,true,18);
    }
    if(!mp){b.insert(b.end(),{0x40,3,4});u32(b,path.next.v);}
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
    if(!path.targets.empty()||path.extensions.count(16)){
        Bytes ext;
        if(path.extensions.count(16))ext=path.extensions.at(16);
        if(ext.size()%8||ext.size()+path.targets.size()*8>4096)return false;
        for(auto& tag:path.targets){
            if(!tag.valid())return false;
            auto off=ext.size();ext.resize(off+8);tag.write(ext.data()+off,true);
        }
        b.push_back(ext.size()>255?0xd0:0xc0);b.push_back(16);
        if(ext.size()>255)u16(b,uint16_t(ext.size()));else b.push_back(uint8_t(ext.size()));
        b.insert(b.end(),ext.begin(),ext.end());
    }
    for(auto& [code,data]:path.extensions){
        if(code==7||code==16||code==17||code==18)continue;
        if(data.size()>4096)return {};
        b.push_back(data.size()>255?0xf0:0xe0);b.push_back(code);
        if(data.size()>255)u16(b,uint16_t(data.size()));else b.push_back(uint8_t(data.size()));
        b.insert(b.end(),data.begin(),data.end());
    }
    return true;
}
inline Bytes announce(Prefix prefix,const Path& path,bool internal,bool as4=true){
    Bytes b(4);
    if(!pathAttributes(b,path,internal,as4,false))return {};
    wr16(b.data()+2,uint16_t(b.size()-4));putPrefix(b,prefix);
    return record(Update,b);
}
#include "VpnNlri.inc"
#include "BgpNlri6.inc"
// An invalid attribute is not allowed to install a route, but valid NLRI
// can usually be withdrawn without disrupting unrelated routes (RFC 7606).
inline bool parseUpdate(const uint8_t* p,size_t n,Delta& d,bool as4=true,bool internal=false,bool inspect=false){
    d=Delta{};
    if(n<4)return false;
    size_t w=rd16(p);if(w+4>n||!getPrefixes(p+2,w,d.withdraw))return false;
    size_t i=w+4,end=i+rd16(p+w+2);
    if(end>n||!getPrefixes(p+end,n-end,d.announce))return false;
    std::set<int> seen;
    Transition transition;
    while(i<end){
        if(i+3>end){d.treatAsWithdraw=true;break;}
        int flags=p[i++],code=p[i++];
        if((flags&16)&&i+2>end){d.treatAsWithdraw=true;break;}
        size_t size=flags&16?rd16(p+i):p[i];i+=flags&16?2:1;
        if(i+size>end){d.treatAsWithdraw=true;break;}
        auto a=p+i;i+=size;
        // RFC 7606 §3(g). Duplicate MP attributes would make NLRI ambiguous.
        // For all other codes retain the first occurrence and discard later ones.
        if(!seen.insert(code).second){if(code==14||code==15)return false;continue;}
        // RFC 7606 sections 7.5, 7.9 and 7.10 discard internal-only
        // attributes from external peers without poisoning the prefix.
        if(!internal&&!inspect&&(code==5||code==9||code==10))continue;
        if(code<=5&&(flags&0xe0)!=(code==4?0x80:0x40))d.treatAsWithdraw=true;
        switch(code){
        case 1:
            if(size!=1||a[0]>2)d.treatAsWithdraw=true;else d.path.origin=a[0];
            break;
        case 2:
            if(!getSequence(a,size,as4,false,d.path.as))d.treatAsWithdraw=true;
            break;
        case 3:
            if(size!=4||!unicast(Ipv4(rd32(a))))d.treatAsWithdraw=true;else d.path.next=Ipv4(rd32(a));break;
        case 4:
            if(size==4)d.path.med=rd32(a);else d.treatAsWithdraw=true;break;
        case 5:
            if(size==4){d.hasLocalPref=true;d.path.localPref=rd32(a);}else d.treatAsWithdraw=true;break;
        case 7:
            if((flags&0xc0)==0xc0)d.path.aggregator=getAggregator(a,size,as4);
            break;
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
        case 14: case 15:
            if(size>=3&&rd16(a)==2&&a[2]==1){
                if(!attribute6(code,flags,a,size,d))return false;
            }else if(!vpnAttribute(code,flags,a,size,d))return false;
            break;
        case 16:
            if(!size||size%8||(flags&0xc0)!=0xc0){d.treatAsWithdraw=true;break;}
            for(size_t k=0;k<size;k+=8){
                if(a[k]<=2&&a[k+1]==2){
                    auto tag=RouteTag::read(a+k,true);
                    if(!tag.valid())d.vpnInvalid=true;
                    else d.path.targets.insert(tag);
                }else{
                    auto& other=d.path.extensions[16];other.insert(other.end(),a+k,a+k+8);
                }
            }
            break;
        case 17:
            if(!as4&&(flags&0xc0)==0xc0&&size>=6&&!getSequence(a,size,true,true,transition.path))
                transition.path.clear();
            break;
        case 18:
            if(!as4&&(flags&0xc0)==0xc0)transition.aggregate=getAggregator(a,size,true);
            break;
        default:
            if(!(flags&0x80))d.treatAsWithdraw=true;
            else if((flags&0xc0)==0xc0)d.path.extensions[uint8_t(code)]=Bytes(a,a+size);
            break;
        }
    }
    if(!as4)transition.restore(d,inspect);
    if(!d.announce6.empty()&&(!seen.count(1)||!seen.count(2)||(internal&&!seen.count(5))))d.invalid6=true;
    if(!d.vpnAnnounce.empty()&&(!seen.count(1)||!seen.count(2)||(internal&&!seen.count(5))))d.vpnInvalid=true;
    if(!d.announce.empty()&&(!seen.count(1)||!seen.count(2)||!seen.count(3)||(internal&&!seen.count(5))))d.treatAsWithdraw=true;
    return true;
}
// A standalone captured packet can outlive its TCP session. Only the
// inspector may infer width. For an empty iBGP AS_PATH a six-byte
// AGGREGATOR is the only indication that the peer used two-byte ASNs.
inline bool inspectUpdate(const uint8_t* p,size_t n,Delta& d){
    if(!parseUpdate(p,n,d,true,false,true))return false;
    if(d.treatAsWithdraw||(!d.announce.empty()&&d.path.as.empty()&&!d.path.aggregator)){
        Delta legacy;
        if(parseUpdate(p,n,legacy,false,false,true)&&!legacy.treatAsWithdraw&&
           (d.treatAsWithdraw||legacy.path.aggregator))
            d=std::move(legacy);
    }
    return true;
}
} // namespace net::bgp
