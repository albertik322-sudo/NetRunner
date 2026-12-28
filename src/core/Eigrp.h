// Classic EIGRP, IPv4 unicast family. RFC 7868 sections 5 and 6.
// Frames are encoded explicitly. The simulation does not exchange routing
// tables through a global view of the topology.
#pragma once
#include "Frame.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace net::eigrp {
using Bytes = std::vector<uint8_t>;
using Prefix = std::pair<uint32_t,uint32_t>; // network, mask
inline constexpr uint8_t proto=88, update=1, query=3, reply=4, hello=5, siaQuery=10, siaReply=11;
inline constexpr uint8_t active=4;
inline constexpr uint16_t connected=1,summary=4,receiveOnly=32;
inline constexpr uint32_t allRouters=0xe000000a, infinity=0xffffffffu;
inline constexpr uint32_t init=1, end=8;
inline constexpr size_t headerLength=20;
inline int prefixLength(uint32_t mask){
    int n=0;for(;mask&0x80000000u;mask<<=1)++n;
    return n;
}
inline std::string destination(Prefix p){
    return Ipv4(p.first).str()+"/"+std::to_string(prefixLength(p.second));
}
struct Metric {
    uint32_t delay=infinity;       // 10 microseconds, in units of 1/256
    uint32_t bandwidth=0;          // 256 * 10^7 / minimum kbit/s
    uint32_t mtu=1500;
    uint8_t hops=0;
    uint32_t value()const{
        if(delay==infinity||hops>100||!bandwidth)return infinity;
        return uint32_t(std::min<uint64_t>(0x7ffffffe,uint64_t(bandwidth)+delay));
    }
    bool reachable()const{return value()!=infinity;}
    Metric via(const Metric& link)const{
        if(!reachable()||!link.reachable()||uint64_t(delay)+link.delay>=infinity||hops>=100)return {};
        return {delay+link.delay,std::max(bandwidth,link.bandwidth),std::min(mtu,link.mtu),uint8_t(hops+1)};
    }
    bool operator==(const Metric& other)const{
        return delay==other.delay&&bandwidth==other.bandwidth&&mtu==other.mtu&&hops==other.hops;
    }
    bool operator!=(const Metric& other)const{return !(*this==other);}
};
inline Metric cost(uint32_t kbps,uint32_t tensOfMicros){
    if(!kbps||!tensOfMicros||tensOfMicros>16777215)return {};
    // RFC 7868 §5.6.1.1: truncate the inverse bandwidth FIRST and
    // then scale. Classic metrics saturate at the 10 Gbit/s baseline.
    return {tensOfMicros*256u,std::max(1u,10'000'000u/kbps)*256u,1500,0};
}
struct Advertisement {
    Prefix prefix;
    Metric metric;
    uint8_t flags=0,tag=0;
};
struct Packet {
    uint8_t opcode=hello;
    uint16_t asn=0;
    uint32_t sequence=0,ack=0,flags=0;
    uint16_t hold=15,stub=0;
    bool parameters=false;
    std::array<uint8_t,6> coefficients{1,0,1,0,0,0};
    std::vector<Advertisement> routes;
    bool standardWeights()const{return coefficients==std::array<uint8_t,6>{1,0,1,0,0,0};}
    bool goodbye()const{
        return opcode==hello&&parameters&&!ack&&
            std::all_of(coefficients.begin(),coefficients.begin()+5,[](auto x){return x==255;});
    }
    std::string name()const{
        switch(opcode){
        case update:return flags&init?"UPDATE INIT":flags&end?"UPDATE EOT":"UPDATE";
        case query:return "QUERY";
        case reply:return "REPLY";
        case siaQuery:return "SIA-QUERY";
        case siaReply:return "SIA-REPLY";
        case hello:return ack?"ACK":goodbye()?"GOODBYE":"HELLO";
        default:return "?";
        }
    }
    Bytes encode()const{
        Bytes data(headerLength);
        data[0]=2;data[1]=opcode;
        wr32(data.data()+4,flags);wr32(data.data()+8,sequence);
        wr32(data.data()+12,ack);wr16(data.data()+18,asn);
        if(parameters){
            size_t k=data.size();data.resize(k+12);
            uint8_t* t=data.data()+k;
            wr16(t,1);wr16(t+2,12);
            std::copy(coefficients.begin(),coefficients.end(),t+4);
            wr16(t+10,hold);
        }
        if(stub){
            size_t k=data.size();data.resize(k+6);auto t=data.data()+k;
            wr16(t,6);wr16(t+2,6);wr16(t+4,stub);
        }
        for(auto& ad:routes){
            int bits=prefixLength(ad.prefix.second);
            size_t size=25+(bits+7)/8;
            size_t k=data.size();data.resize(k+size);
            auto t=data.data()+k;
            wr16(t,0x0102);wr16(t+2,uint16_t(size)); // next hop 0 = this sender
            auto& m=ad.metric;
            wr32(t+8,m.delay);wr32(t+12,m.bandwidth);
            wr32(t+16,(m.mtu<<8)|m.hops);t[20]=255;t[21]=1;
            t[22]=ad.tag;t[23]=ad.flags;t[24]=uint8_t(bits);
            for(size_t j=0;j<size-25;++j)t[25+j]=uint8_t(ad.prefix.first>>(24-8*j));
        }
        wr16(data.data()+2,ipChecksum(data.data(),data.size()));
        return data;
    }
    static std::optional<Packet> parse(const uint8_t* data,size_t n){
        if(!data||n<headerLength||n>65515||data[0]!=2||ipChecksum(data,n)||rd16(data+16))return {};
        Packet p;
        p.opcode=data[1];p.flags=rd32(data+4);p.sequence=rd32(data+8);
        p.ack=rd32(data+12);p.asn=rd16(data+18);
        if(!p.asn||(p.opcode!=hello&&p.opcode!=update&&p.opcode!=query&&p.opcode!=reply&&
            p.opcode!=siaQuery&&p.opcode!=siaReply))return {};
        for(size_t i=headerLength;i<n;){
            if(n-i<4)return {};
            auto t=data+i;
            auto type=rd16(t);auto len=rd16(t+2);
            if(len<4||size_t(len)>n-i)return {};
            if(type==1){
                if(len!=12||p.parameters)return {};
                p.parameters=true;
                std::copy_n(t+4,6,p.coefficients.begin());
                p.hold=rd16(t+10);
            }else if(type==6){
                if(len!=6||p.stub)return {};
                p.stub=rd16(t+4);
            }else if(type==0x0102){
                if(len<25||t[24]>32||len!=25+(t[24]+7)/8||p.routes.size()>=256)return {};
                uint32_t net=0,mask=maskBits(t[24]);
                for(int j=25;j<len;++j)net|=uint32_t(t[j])<<(24-8*(j-25));
                if(net&~mask)return {};
                Metric m{rd32(t+8),rd32(t+12),rd32(t+16)>>8,t[19]};
                p.routes.push_back({{net,mask},m,t[23],t[22]});
            }
            i+=len;
        }
        if(p.opcode==hello&&(!p.routes.empty()||p.sequence||(!p.ack&&!p.parameters)))return {};
        if(p.opcode!=hello&&!p.sequence)return {};
        if((p.opcode==siaQuery||p.opcode==siaReply)&&p.routes.empty())return {};
        return p;
    }
};
} // namespace net::eigrp
