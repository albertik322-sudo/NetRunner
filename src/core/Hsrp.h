// Cisco Hot Standby Router Protocol, version 1 (RFC 2281 wire version 0).
// Only the documented default 8-byte lab field is modelled. No secret storage.
#pragma once
#include "Frame.h"
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace net::hsrp {
constexpr uint16_t port=1985;
constexpr uint32_t allRouters=0xe0000002u;
enum Role : uint8_t { Initial=0,Learn=1,Listen=2,Speak=4,Standby=8,Active=16 };
enum Op : uint8_t { Hello=0,Coup=1,Resign=2 };
inline const char* roleName(Role r) {
    switch(r){
    case Active:return "Active";
    case Standby:return "Standby";
    case Speak:return "Speak";
    case Listen:return "Listen";
    case Learn:return "Learn";
    default:return "Initial";
    }
}
inline const char* opName(Op op){return op==Hello?"Hello":op==Coup?"Coup":"Resign";}
inline Mac virtualMac(int id){return Mac{{0,0,0x0c,0x07,0xac,uint8_t(id)}};}
struct Packet {
    Op op=Hello;
    Role role=Initial;
    uint8_t hello=3,hold=10,priority=100,group=0;
    Ipv4 vip;
    static constexpr uint8_t defaultField[8]={'c','i','s','c','o',0,0,0};
    std::vector<uint8_t> bytes()const{
        std::vector<uint8_t> out{0,uint8_t(op),uint8_t(role),hello,hold,priority,group,0};
        out.resize(20);
        std::copy_n(defaultField,8,out.data()+8);
        wr32(out.data()+16,vip.v);
        return out;
    }
    static std::optional<Packet> parse(const uint8_t* p,size_t n){
        if(!p||n<20||p[0]!=0||p[1]>2||
           (p[2]&&p[2]!=1&&p[2]!=2&&p[2]!=4&&p[2]!=8&&p[2]!=16)||
           !p[3]||p[4]<=p[3]||!std::equal(defaultField,defaultField+8,p+8))return {};
        return Packet{Op(p[1]),Role(p[2]),p[3],p[4],p[5],p[6],Ipv4(rd32(p+16))};
    }
};
struct Group {
    Ipv4 vip;
    int priority=100,hello=3,hold=10;
    bool preempt=false;
    int track=-1,decrement=10;
    Role state=Initial;
    Ipv4 active,backup,source,disagreement;
    int activePriority=0,backupPriority=0,advertised=-1;
    Ns activeUntil=0,standbyUntil=0,nextHello=0,lastChange=0,conflictUntil=0;
    uint32_t transitions=0;
    void restart(){
        state=Initial;active=backup=source=disagreement=Ipv4();
        activePriority=backupPriority=0;advertised=-1;
        activeUntil=standbyUntil=nextHello=conflictUntil=0;
    }
};
} // namespace net::hsrp
