#pragma once
#include "Frame.h"
#include <map>

// Wire codecs shared by the switch, packet inspector and the regression tests.
// Only locally simulated Ethernet frames are consumed or produced.
namespace net::l2 {
using Bytes = std::vector<uint8_t>;
inline constexpr Mac slow{{1,128,194,0,0,2}};
inline constexpr Mac shared{{1,0,12,204,204,204}};
inline constexpr uint16_t lacp=0x8809, pagp=0x0104, dtp=0x2004, vtp=0x2003;
inline Frame snap(Mac from,uint16_t pid,const Bytes& payload) {
    Bytes buf{0xaa,0xaa,3,0,0,12,uint8_t(pid>>8),uint8_t(pid)};
    buf.insert(buf.end(),payload.begin(),payload.end());
    return makeFrame(shared,from,uint16_t(buf.size()),buf);
}
struct View {
    uint16_t pid;
    const uint8_t* data;
    size_t size;
};
inline View parse(const EthHdr& h, const Frame& frame) {
    if(frame.size()<EthHdr::LEN) return {};
    auto p=frame.data()+EthHdr::LEN;
    size_t n=frame.size()-EthHdr::LEN;
    if(h.dst==slow && h.ethertype==lacp && n>=2 && p[0]==1 && p[1]==1) return {lacp,p,n};
    if(h.dst==shared && h.ethertype>=8 && h.ethertype<=1500 && n>=h.ethertype &&
       rd32(p)==0xaaaa0300 && rd16(p+4)==12) return {rd16(p+6),p+8,size_t(h.ethertype-8)};
    return {};
}
// IEEE 802.1D LLC and per-VLAN Cisco SNAP BPDUs. The Ethernet length
// excludes padding and the optional 802.1Q tag. PVST+ pads the original
// configuration BPDU to 36 octets before the Originating VLAN TLV.
inline constexpr Mac pvst{{1,0,12,204,204,205}};
inline Frame pvstFrame(Mac from,uint16_t origin,uint16_t native,const Bytes& bpdu){
    Bytes body;
    bool tagged=origin!=native;
    if(tagged)body={uint8_t(0xe0|(origin>>8)),uint8_t(origin),0,0};
    body.insert(body.end(),{0xaa,0xaa,3,0,0,12,1,11});
    body.insert(body.end(),bpdu.begin(),bpdu.end());
    if(bpdu.size()==35)body.push_back(0);
    body.insert(body.end(),{0,0,0,2,uint8_t(origin>>8),uint8_t(origin)});
    if(tagged)wr16(body.data()+2,uint16_t(body.size()-4));
    return makeFrame(pvst,from,tagged?ETH_VLAN:uint16_t(body.size()),body);
}
struct PerVlan {
    const uint8_t* bpdu=nullptr;
    size_t size=0;
    uint16_t origin=0,tag=0;
};
inline std::optional<PerVlan> parsePvst(const EthHdr& h,const Frame& frame){
    if(h.dst!=pvst||frame.size()<EthHdr::LEN)return {};
    auto p=frame.data()+EthHdr::LEN;
    size_t n=frame.size()-EthHdr::LEN;
    uint16_t tag=0,length=h.ethertype;
    if(length==ETH_VLAN){
        if(n<4)return {};
        tag=rd16(p)&4095;length=rd16(p+2);p+=4;n-=4;
        if(!tag||tag==4095)return {};
    }
    if(length<18||length>1500||n<length||rd32(p)!=0xaaaa0300||rd32(p+4)!=0x000c010b)return {};
    p+=8;n=length-8;
    if(rd16(p))return {};
    const bool tcn=!p[2]&&p[3]==0x80;
    const size_t offset=tcn?4:36;
    if(n<offset+6||(!tcn&&(p[35]||!((!p[2]&&!p[3])||(p[2]==2&&p[3]==2)))))return {};
    uint16_t origin=0;
    for(size_t i=offset;i<n;){
        if(n-i<4)return {};
        auto type=rd16(p+i),len=rd16(p+i+2);i+=4;
        if(len>n-i)return {};
        if(!type){
            if(len!=2||origin)return {};
            origin=rd16(p+i);
            if(!origin||origin>4094)return {};
        }
        i+=len;
    }
    if(!origin)return {};
    return PerVlan{p,offset,origin,tag};
}
struct Endpoint {
    Mac system;
    uint16_t key=0,port=0;
    uint8_t flags=0;
    uint16_t systemPriority=32768,portPriority=32768;
    bool same(const Endpoint& rhs) const {
        return system==rhs.system&&key==rhs.key&&port==rhs.port&&
            systemPriority==rhs.systemPriority&&portPriority==rhs.portPriority;
    }
    bool present() const {return !system.isZero() && !system.isMulticast() && key && port;}
};
struct Exchange {
    Endpoint actor,partner;
    Frame encode(Mac from, bool ieee) const {
        if(ieee) {
            Bytes body(110,0);
            body[0]=1;body[1]=1;
            auto fill=[](uint8_t* p,const Endpoint& e,uint8_t type){
                p[0]=type;p[1]=20;
                wr16(p+2,e.systemPriority);
                std::copy_n(e.system.b.begin(),6,p+4);
                wr16(p+10,e.key);wr16(p+12,e.portPriority);wr16(p+14,e.port);p[16]=e.flags;
            };
            fill(body.data()+2,actor,1);fill(body.data()+22,partner,2);
            body[42]=3;body[43]=16;
            return makeFrame(slow,from,lacp,body);
        }
        Bytes body(46,0);
        body[0]=1;body[1]=actor.flags;
        auto fill=[](uint8_t* p,const Endpoint& e){
            std::copy_n(e.system.b.begin(),6,p);p[6]=1;p[7]=128;
            wr32(p+8,e.port);wr32(p+12,e.key);wr32(p+16,e.key);
        };
        fill(body.data()+2,actor);fill(body.data()+22,partner);
        wr16(body.data()+42,partner.present()?1:0);
        return snap(from,pagp,body);
    }
    static std::optional<Exchange> decode(View v) {
        auto p=v.data; Exchange msg;
        if(v.pid==lacp) {
            if(v.size<60||rd16(p)!=0x0101||rd16(p+2)!=0x0114||rd16(p+22)!=0x0214||
               rd16(p+42)!=0x0310||rd16(p+58)!=0) return {};
            auto fill=[](const uint8_t* p,Endpoint& e){
                e.systemPriority=rd16(p+2);e.portPriority=rd16(p+12);
                std::copy_n(p+4,6,e.system.b.begin());e.key=rd16(p+10);e.port=rd16(p+14);e.flags=p[16];
            };
            fill(p+2,msg.actor);fill(p+22,msg.partner);
        } else if(v.pid==pagp) {
            if(v.size<46||p[0]!=1) return {};
            auto fill=[](const uint8_t* p,Endpoint& e){
                std::copy_n(p,6,e.system.b.begin());e.key=uint16_t(rd32(p+12));e.port=uint16_t(rd32(p+8));
            };
            fill(p+2,msg.actor);fill(p+22,msg.partner);msg.actor.flags=p[1];
        } else return {};
        if(!msg.actor.present())return {};
        return msg;
    }
};
struct Trunk {
    uint8_t mode=0;
    bool operational=false;
    std::string domain;
    Frame encode(Mac from) const {
        Bytes body{1,0,1,0,uint8_t(domain.size()+5)};
        body.insert(body.end(),domain.begin(),domain.end());
        body.insert(body.end(),{0,0,2,0,5,uint8_t(mode|(operational?0x80:0)),0,3,0,5,0xa5,0,4,0,10});
        body.insert(body.end(),from.b.begin(),from.b.end());
        return snap(from,dtp,body);
    }
    static std::optional<Trunk> decode(View v) {
        if(v.pid!=dtp||v.size<6||v.data[0]!=1)return {};
        Trunk trunk;
        for(size_t pos=1;pos<v.size;) {
            if(v.size-pos<4)return {};
            auto p=v.data+pos;
            unsigned type=rd16(p),length=rd16(p+2);
            if(length<4||length>v.size-pos)return {};
            if(type==1) {
                if(length>37)return {};
                trunk.domain.assign(reinterpret_cast<const char*>(p+4),length-4);
                if(!trunk.domain.empty()&&!trunk.domain.back())trunk.domain.pop_back();
            }
            if(type==2 && length==5){trunk.mode=p[4]&7;trunk.operational=p[4]&128;}
            pos+=length;
        }
        if(!trunk.mode||trunk.mode>4)return {};
        return trunk;
    }
};
// VTP v2, Ethernet VLAN records. Split the advertisements below the Ethernet MTU.
// This teaching domain has no password and accepts only a complete ordered revision.
using VlanSet=std::map<uint16_t,std::string>;
struct Vtp {
    std::string domain;
    uint32_t revision=0;
    uint8_t code=0,sequence=0;
    VlanSet vlans;
    uint16_t startValue=0;
    Bytes request(uint16_t first=0)const{
        auto b=header(3,0);b.resize(38);wr16(b.data()+36,first);return b;
    }
    Bytes header(uint8_t kind,uint8_t number) const {
        Bytes data(kind==1?72:40,0);
        data[0]=2;data[1]=kind;data[2]=number;
        data[3]=uint8_t(std::min<size_t>(32,domain.size()));
        std::copy_n(domain.begin(),data[3],data.begin()+4);
        wr32(data.data()+36,revision);
        return data;
    }
    std::vector<Bytes> encode() const {
        std::vector<Bytes> messages{header(1,0)};
        for(auto& [id,name]:vlans){
            size_t len=std::min<size_t>(name.size(),96);
            size_t size=12+((len+3)&~size_t(3));
            if(messages.size()==1||messages.back().size()+size>1492){
                if(messages.size()==256)return {};
                messages.push_back(header(2,uint8_t(messages.size())));
            }
            auto& m=messages.back();size_t pos=m.size();
            m.resize(pos+size);uint8_t* p=m.data()+pos;
            p[0]=uint8_t(size);p[1]=0;p[2]=1;p[3]=uint8_t(len);
            wr16(p+4,id);wr16(p+6,1500);wr32(p+8,100000+id);
            std::copy_n(name.begin(),len,p+12);
        }
        messages.front()[2]=uint8_t(messages.size()-1);
        return messages;
    }
    static std::optional<Vtp> decode(View v) {
        auto p=v.data;
        if(v.pid!=vtp||v.size<38||p[0]!=2||p[3]>32||!p[3])return {};
        Vtp msg;msg.code=p[1];msg.sequence=p[2];
        msg.domain.assign(reinterpret_cast<const char*>(p+4),p[3]);
        if(msg.code==3){
            if(msg.sequence||v.size!=38)return {};
            msg.startValue=rd16(p+36);return msg;
        }
        if(v.size<40)return {};
        msg.revision=rd32(p+36);
        if(msg.code==1 && v.size>=72)return msg;
        if(msg.code!=2||!msg.sequence)return {};
        for(size_t pos=40;pos<v.size;){
            auto record=p+pos;
            unsigned size=record[0];
            if(size<12||size>v.size-pos||size%4||record[2]!=1||record[3]>96||record[3]>size-12)return {};
            auto id=rd16(record+4);
            if(id<1||id>4094||msg.vlans.count(id))return {};
            std::string name(reinterpret_cast<const char*>(record+12),record[3]);
            if(name.empty()||name.find_first_of(" \n\r\t?")!=std::string::npos||name.find('\0')!=std::string::npos)return {};
            msg.vlans[id]=std::move(name);pos+=size;
        }
        return msg;
    }
};
} // namespace net::l2

