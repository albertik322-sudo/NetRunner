// RFC 3032 MPLS unicast shim, top label first. Traffic class is three bits
// (RFC 5462). The implicit-null label is a signal, never sent on a link.
#pragma once
#include "Frame.h"
#include <map>
#include <set>
#include <vector>
#include <algorithm>
#include <string>
namespace net::mpls {
using Bytes=std::vector<uint8_t>;
inline constexpr uint16_t etherType=0x8847;
inline constexpr uint32_t implicitNull=3,limit=1048575;
inline constexpr size_t maxStack=8;
inline bool regular(uint32_t value){return value>=16&&value<=limit;}
struct Label {
    uint32_t value=0;
    uint8_t tc=0,ttl=255;
};
struct Packet {
    std::vector<Label> labels;
    Bytes payload;
    Bytes wire()const{
        if(labels.empty()||labels.size()>maxStack||payload.size()>65535)return {};
        Bytes out(labels.size()*4+payload.size());
        for(size_t i=0;i<labels.size();++i){
            auto& e=labels[i];
            if((!regular(e.value)&&(e.value!=0||i+1!=labels.size()))||e.tc>7||!e.ttl)return {};
            wr32(out.data()+i*4,(e.value<<12)|(uint32_t(e.tc)<<9)|(i+1==labels.size()?256:0)|e.ttl);
        }
        std::copy(payload.begin(),payload.end(),out.begin()+4*labels.size());return out;
    }
    static std::optional<Packet> parse(const uint8_t* p,size_t n){
        if(!p||n<5||n>65535+maxStack*4)return {};
        Packet packet;
        while(packet.labels.size()<maxStack&&n>=4){
            uint32_t entry=rd32(p);p+=4;n-=4;
            auto label=entry>>12;
            if(!regular(label)&&(label!=0||!(entry&256)))return {};
            packet.labels.push_back({label,uint8_t((entry>>9)&7),uint8_t(entry)});
            if(entry&256){
                if(n==0)return {};
                packet.payload.assign(p,p+n);return packet;
            }
        }
        return {};
    }
};
// ICMPv4 length is in 32-bit words. RFC 4884 requires a minimum
// 128-byte quoted area, followed by the RFC 4950 incoming label object.
inline Bytes errorMessage(const Packet& frame,uint8_t type,uint8_t code,uint16_t mtu=0){
    const auto count=frame.labels.size();
    if(!count||count>maxStack||frame.payload.size()<20)return {};
    Bytes data(8+128+8+4*count);
    data[0]=type;data[1]=code;data[5]=32;wr16(data.data()+6,mtu);
    std::copy_n(frame.payload.data(),std::min<size_t>(128,frame.payload.size()),data.data()+8);
    auto ext=data.data()+136;ext[0]=0x20;
    wr16(ext+4,uint16_t(4+4*count));ext[6]=1;ext[7]=1;
    for(size_t i=0;i<count;i++){
        const auto& l=frame.labels[i];
        wr32(ext+8+4*i,(l.value<<12)|(uint32_t(l.tc)<<9)|(i+1==count?256:0)|l.ttl);
    }
    wr16(ext+2,ipChecksum(ext,data.size()-136));
    wr16(data.data()+2,ipChecksum(data.data(),data.size()));
    return data;
}
inline std::string quotedLabels(const uint8_t* p,size_t n){
    if(n<148||(p[0]!=ICMP_TIME_EXCEEDED&&p[0]!=ICMP_DEST_UNREACH)||p[5]<32)return {};
    size_t off=8+4*p[5];
    if(off+12>n||p[off]>>4!=2||(rd16(p+off+2)&&ipChecksum(p+off,n-off)))return {};
    for(off+=4;off+4<=n;){
        size_t length=rd16(p+off);
        if(length<4||length%4||off+length>n)return {};
        if(p[off+2]==1&&p[off+3]==1){
            if(length<8||length>4+4*maxStack)return {};
            std::string result;
            for(size_t j=4;j<length;j+=4){
                auto entry=rd32(p+off+j);
                if(bool(entry&256)!=(j+4==length))return {};
                if(!result.empty())result+=", ";
                result+=std::to_string(entry>>12)+" (TTL "+std::to_string(entry&255)+")";
            }
            return result;
        }
        off+=length;
    }
    return {};
}
struct Prefix {
    Ipv4 network;
    int length=0;
    bool valid()const{return length>=0&&length<=32&&!(network.v&~maskBits(length));}
    bool contains(Ipv4 ip)const{return (ip.v&maskBits(length))==network.v;}
    bool operator<(const Prefix& other)const{
        return network.v!=other.network.v?network.v<other.network.v:length<other.length;
    }
    bool operator==(const Prefix& other)const{return network==other.network&&length==other.length;}
    std::string str()const{return network.str()+"/"+std::to_string(length);}
};
using Stack=std::vector<uint32_t>;
inline std::string list(const Stack& labels){
    std::string out;
    for(auto n:labels){if(!out.empty())out+=',';out+=std::to_string(n);}
    return out;
}
inline bool nameOk(const std::string& value){
    if(value.empty()||value.size()>24||value=="default"||value=="global")return false;
    for(unsigned char c:value)if(!(c>='a'&&c<='z')&&!(c>='A'&&c<='Z')&&!(c>='0'&&c<='9')&&c!='-'&&c!='_')return false;
    return true;
}
inline bool hostIp(Ipv4 ip){return ip.octet(0)>0&&ip.octet(0)<224&&ip.octet(0)!=127;}
inline bool validStack(const Stack& labels){
    if(labels.size()>maxStack)return false;
    for(size_t i=0;i<labels.size();++i)if(!regular(labels[i])&&(labels[i]!=0||i+1!=labels.size()))return false;
    return true;
}
struct Route {
    std::string vrf;
    Prefix prefix;
    Ipv4 next;
    Stack labels;
    uint64_t hits=0;
};
struct Binding {
    enum Action { Swap,Pop,Deliver };
    uint32_t input=0;
    Action action=Swap;
    Ipv4 next;
    uint32_t output=0;
    std::string vrf;
    uint64_t hits=0;
};
struct Table {
    std::set<std::string> instances;
    std::map<std::pair<std::string,Prefix>,Route> routes;
    std::map<uint32_t,Binding> labels;
    // The dynamic label space is deliberately separate from static entries.
    std::map<Prefix,Route> learned;
    std::map<uint32_t,Binding> dynamic;
    // LDP implicit-null is a downstream mapping, even though no transport
    // shim is pushed. Keep its exact FEC and advertising next hop.
    std::map<Prefix,Ipv4> php;
    std::map<std::pair<std::string,Prefix>,Route> vpnRoutes;
    std::map<uint32_t,Binding> vpnBindings;
    uint32_t serviceCursor=24000;
    bool reserved(uint32_t label)const{return labels.count(label)||vpnBindings.count(label);}
    uint32_t allocateService(const std::string& table){
        if(table.empty()||!instances.count(table))return 0;
        for(auto& [key,v]:vpnBindings)if(v.vrf==table)return key;
        while(reserved(serviceCursor)||dynamic.count(serviceCursor))
            if(++serviceCursor>limit)serviceCursor=24000;
        auto id=serviceCursor;if(++serviceCursor>limit)serviceCursor=24000;
        vpnBindings.emplace(id,Binding{id,Binding::Deliver,{},0,table});
        return id;
    }
    bool known(const std::string& s)const{return s.empty()||instances.count(s);}
    bool add(const std::string& name){
        if(!nameOk(name)||(instances.size()>=64&&!instances.count(name)))return false;
        instances.insert(name);return true;
    }
    bool route(const Route& v){
        if(!known(v.vrf)||!hostIp(v.next)||!v.prefix.valid()||!validStack(v.labels)||(v.vrf.empty()&&v.labels.empty()))return false;
        auto key=std::make_pair(v.vrf,v.prefix);
        if(routes.size()>=512&&!routes.count(key))return false;
        routes[key]=v;return true;
    }
    bool bind(const Binding& v){
        if(!regular(v.input)||!known(v.vrf)||vpnBindings.count(v.input)||dynamic.count(v.input)||(labels.size()>=512&&!labels.count(v.input)))return false;
        if(v.action==Binding::Deliver){if(v.next.v||v.output)return false;}
        else if(!hostIp(v.next)||!v.vrf.empty()||(v.action==Binding::Swap?(!regular(v.output)&&v.output!=0):v.output!=0))return false;
        labels[v.input]=v;return true;
    }
    void reset(){
        learned.clear();dynamic.clear();php.clear();vpnRoutes.clear();vpnBindings.clear();
        for(auto& [key,v]:labels)v.hits=0;
        for(auto& [key,v]:routes)v.hits=0;
    }
};
}
