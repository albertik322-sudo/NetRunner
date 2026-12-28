// HSRP for IPv4. RFC 2281 uses wire version 0. Version 2 uses Group State
// and Text Authentication TLVs. No credentials are accepted or persisted.
#pragma once
#include "Frame.h"
#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace net::hsrp {
constexpr uint16_t port=1985;
constexpr uint32_t allRouters=0xe0000002u,allV2=0xe0000066u;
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
inline int limit(int version){return version==2?4095:255;}
inline uint32_t destination(int version){return version==2?allV2:allRouters;}
inline Mac virtualMac(int id,int version=1){
    if(version==2)return Mac{{0,0,0x0c,0x9f,uint8_t(0xf0|(id>>8)),uint8_t(id)}};
    return Mac{{0,0,0x0c,0x07,0xac,uint8_t(id)}};
}
inline std::string interval(int ms){return ms%1000?std::to_string(ms)+" ms":std::to_string(ms/1000)+" s";}
inline std::string timerToken(int ms){return ms%1000?"msec "+std::to_string(ms):std::to_string(ms/1000);}
// Follow IOS seconds and msec ranges. The simulator supports millisecond
// advertisements in v2 only. A 1 s hold after a 990 ms hello is too short.
inline bool timers(int version,int hello,int hold){
    if(hello<15||hello>254000||hold<50||hold>255000)return false;
    if(hello%1000&&(version!=2||hello>999))return false;
    if(hold%1000)return version==2&&hold<=3000&&hold>=3*hello;
    return hold>=hello+50;
}
struct Packet {
    Op op=Hello;
    Role role=Initial;
    int helloMs=3000,holdMs=10000;
    uint8_t priority=100;
    uint16_t group=0;
    Ipv4 vip;
    uint8_t version=1;
    Mac identifier{};
    static constexpr uint8_t defaultField[8]={'c','i','s','c','o',0,0,0};
    // v2 uses sequential states 1..6 (0 is disabled), not the v1 bit values.
    static constexpr Role states[6]={Initial,Learn,Listen,Speak,Standby,Active};
    std::vector<uint8_t> bytes()const{
        auto state=std::find(states,states+6,role);
        if(state==states+6||op>Resign||group>limit(version)||!timers(version,helloMs,holdMs))return {};
        if(version==2){
            if(identifier.isZero()||identifier.isMulticast())return {};
            // The address occupies 16 bytes even for IPv4, with trailing zeros.
            std::vector<uint8_t> out{1,40,2,uint8_t(op),uint8_t(1+(state-states)),4};
            out.resize(52);
            wr16(out.data()+6,group);
            std::copy_n(identifier.b.data(),6,out.data()+8);
            wr32(out.data()+14,priority);
            wr32(out.data()+18,helloMs);
            wr32(out.data()+22,holdMs);
            wr32(out.data()+26,vip.v);
            out[42]=3;out[43]=8;
            std::copy_n(defaultField,8,out.data()+44);
            return out;
        }
        if(version!=1)return {};
        std::vector<uint8_t> out{0,uint8_t(op),uint8_t(role),uint8_t(helloMs/1000),uint8_t(holdMs/1000),priority,uint8_t(group),0};
        out.resize(20);
        std::copy_n(defaultField,8,out.data()+8);
        wr32(out.data()+16,vip.v);
        return out;
    }
    static std::optional<Packet> parse(const uint8_t* p,size_t n){
        if(!p||n<20)return {};
        if(p[0]==1){
            if((n!=52&&n!=42)||p[1]!=40||p[2]!=2||p[3]>2||p[4]<1||p[4]>6||
               p[5]!=4||rd16(p+6)>4095||rd32(p+14)>255)return {};
            if(n==52&&(p[42]!=3||p[43]!=8||!std::equal(defaultField,defaultField+8,p+44)))return {};
            auto hello=rd32(p+18),hold=rd32(p+22);
            if(hello>254000||hold>255000||!timers(2,int(hello),int(hold)))return {};
            Mac sender;std::copy_n(p+8,6,sender.b.data());
            if(sender.isZero()||sender.isMulticast())return {};
            return Packet{Op(p[3]),states[p[4]-1],int(hello),int(hold),p[17],rd16(p+6),Ipv4(rd32(p+26)),2,sender};
        }
        if(n!=20||p[0]!=0||p[1]>2||
           std::find(states,states+6,Role(p[2]))==states+6||
           (p[1]==Hello&&(!p[3]||p[4]<=p[3]))||!std::equal(defaultField,defaultField+8,p+8))return {};
        return Packet{Op(p[1]),Role(p[2]),1000*p[3],1000*p[4],p[5],p[6],Ipv4(rd32(p+16))};
    }
};
struct Group {
    Ipv4 vip;
    int priority=100,helloMs=3000,holdMs=10000;
    bool preempt=false,explicitTimers=false;
    int preemptDelay=0,learnedHello=0,learnedHold=0;
    int periodMs()const{return explicitTimers||!learnedHello?helloMs:learnedHello;}
    int lifetimeMs()const{return explicitTimers||!learnedHold?holdMs:learnedHold;}
    Ns periodNs()const{return periodMs()*MS;}
    Ns lifetimeNs()const{return lifetimeMs()*MS;}
    Ns preemptAt=0;
    unsigned serial=0;
    std::map<int,int> tracking;
    Role state=Initial;
    Ipv4 active,backup,source,disagreement,mismatch;
    Mac activeId,backupId;
    int activePriority=0,backupPriority=0,advertised=-1;
    Ns activeUntil=0,standbyUntil=0,nextHello=0,lastChange=0,conflictUntil=0,mismatchUntil=0;
    uint32_t transitions=0;
    void restart(){
        state=Initial;active=backup=source=disagreement=mismatch=Ipv4();
        activeId=backupId=Mac{};
        activePriority=backupPriority=0;advertised=-1;
        activeUntil=standbyUntil=nextHello=conflictUntil=preemptAt=mismatchUntil=0;
        learnedHello=learnedHold=0;serial=0;
    }
};
} // namespace net::hsrp
