// OSPFv2, one process, RFC 2328. All five message types traverse the
// simulated link. The database, retransmission lists and SPF use engine time.
#include "Router.h"
#include <queue>
#include <charconv>

namespace net {
namespace {
using Bytes=Router::Bytes;
using Key=Router::LsaKey;
using State=Router::OspfState;
constexpr uint32_t allSpf=0xe0000005,allDr=0xe0000006;
constexpr uint32_t infinity=0xffffff;
constexpr int maxAge=3600,refreshAt=1800;
constexpr size_t maxLsas=4096,bodyLimit=1456;
Key lsaKey(uint32_t area,const uint8_t* b){return {area,b[3],rd32(b+8),rd32(b+4)};}
bool supported(unsigned type){return type==1||type==2||type==3||type==4||type==5;}
bool validLsa(const uint8_t* p,size_t size){
    if(size<24||size>bodyLimit-4||rd16(p+18)!=size||!supported(p[3])||!rd32(p+8)||rd32(p+12)==0x80000000u)return false;
    int x=0,y=0;
    for(size_t k=2;k<size;++k){x=(x+p[k])%255;y=(y+x)%255;}
    if(x||y||!rd16(p+16)||rd16(p)>maxAge)return false;
    auto contiguous=[](uint32_t m){return (~m & (~m+1u))==0;};
    if(p[3]!=1&&!contiguous(rd32(p+20)))return false;
    if(p[3]==1){
        if(rd32(p+4)!=rd32(p+8)||size!=24+12u*rd16(p+22))return false;
        for(size_t k=24;k<size;k+=12)if(p[k+9]||p[k+8]<1||p[k+8]>3||(p[k+8]==3&&!contiguous(rd32(p+k+4))))return false;
        return true;
    }
    if(p[3]==2)return size>=28&&size%4==0;
    return size==(p[3]==5?36u:28u);
}
void checksum(Bytes& b){
    int a=0,c=0;b[16]=b[17]=0;
    for(size_t k=2;k<b.size();++k){a=(a+b[k])%255;c=(c+a)%255;}
    int x=((int(b.size())-17)*a-c)%255;
    if(x<=0)x+=255;
    int y=510-a-x;if(y>255)y-=255;
    b[16]=uint8_t(x);b[17]=uint8_t(y);
}
// RFC 2328 section 13.1. Compare sequence numbers as signed 32-bit values.
int compare(const uint8_t* left,const uint8_t* right){
    auto s=rd32(left+12)^0x80000000u,r=rd32(right+12)^0x80000000u;
    if(s!=r)return s>r?1:-1;
    auto c=rd16(left+16),d=rd16(right+16);
    if(c!=d)return c>d?1:-1;
    int a=rd16(left),b=rd16(right);
    if((a>=maxAge)!=(b>=maxAge))return a>=maxAge?1:-1;
    if(std::abs(a-b)>900)return a<b?1:-1;
    return 0;
}
Bytes update(const Bytes& lsa){
    Bytes b{0,0,0,1};b.insert(b.end(),lsa.begin(),lsa.end());return b;
}
}
std::string Router::ospfStateName(OspfState state){
    static constexpr const char* names[]={"Down","Init","2-Way","ExStart","Exchange","Loading","Full"};
    return names[int(state)];
}
std::optional<uint32_t> Router::parseArea(const std::string& value){
    if(auto dotted=Ipv4::parse(value))return dotted->v;
    uint32_t area=0;auto end=value.data()+value.size();
    auto result=std::from_chars(value.data(),end,area);
    if(result.ec!=std::errc{}||result.ptr!=end)return {};
    return area;
}
std::string Router::ospfLsaName(int type){
    switch(type){
        case 1:return "Router";
        case 2:return "Network";
        case 3:return "Summary";
        case 4:return "ASBR Summary";
        case 5:return "AS External";
        default:return "?";
    }
}
std::string Router::ospfLinkMode(int mode){
    return mode==2?"point-to-point":mode==1?"broadcast":"auto";
}
std::string Router::ospfRole(int i,Ipv4 address)const{
    auto it=ospfPorts.find(i);if(it==ospfPorts.end())return "-";
    auto& p=it->second;
    if(p.passive)return "Passive";
    if(p.point)return "P2P";
    if(p.waiting)return "Waiting";
    return p.dr==address?"DR":p.bdr==address?"BDR":"DROTHER";
}
uint32_t Router::rid()const{
    if(routerId.v)return routerId.v;
    uint32_t high=0;for(auto& f:ifaces)if(f.vrf.empty())high=std::max(high,f.ip.v);
    return high;
}
bool Router::pointToPoint(int i)const{
    if(i<0||i>=int(ifaces.size()))return false;
    auto& in=ifaces[i];
    if(in.ospfMode)return in.ospfMode==2;
    auto p=ports[physical(i)].get();
    if(!p->link||p->linkEnd<0||p->linkEnd>1)return false;
    auto far=p->link->end[1-p->linkEnd];
    // Auto is a teaching convenience for direct router-to-router cables.
    // Shared segments use DR/BDR. Either setting is overridable per port.
    return far&&far->owner&&far->owner->kind==Node::Kind::Router;
}
std::pair<Ipv4,Ipv4> Router::election(int i)const{
    auto it=ospfPorts.find(i);
    if(it==ospfPorts.end())return {};
    return {it->second.dr,it->second.bdr};
}
void Router::ospfReset(bool resetStats){
    ++ospfEpoch;spfScheduled=false;ospfPorts.clear();neighbors.clear();database.clear();ospfOwned.clear();ospfKinds.clear();
    ospfIdentity=0;ospfProcess=0;ospfAdvertised.clear();ospfDiscard.clear();
    if(resetStats)ospfStats={};
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& rt){return rt.origin=='O';}),learned.end());
}
int Router::ospfAge(const Lsa& lsa)const{
    auto elapsed=eng&&eng->now()>=lsa.seen?(eng->now()-lsa.seen)/SEC:0;
    return int(std::min<Ns>(maxAge,elapsed+rd16(lsa.raw.data())));
}
Router::Bytes Router::ospfInstance(const Lsa& item)const{
    auto copy=item.raw;
    wr16(copy.data(),uint16_t(std::min(maxAge,ospfAge(item)+1)));
    return copy;
}
void Router::ospfSchedule(){
    if(!eng||!ospfId||!powered||spfScheduled)return;
    spfScheduled=true;
    eng->scheduleEpochFor(this,25*MS,&ospfEpoch,ospfEpoch,[this](){
        spfScheduled=false;if(ospfId&&powered)ospfRebuild();
    });
}
void Router::ospfSend(int i,int type,const Bytes& body,Ipv4 dst){
    auto it=ospfPorts.find(i);
    if(!eng||!online(i)||it==ospfPorts.end()||passiveOspf.count(i)||body.size()>bodyLimit||type<1||type>5)return;
    auto& line=it->second;
    Bytes b(24);b[0]=2;b[1]=uint8_t(type);wr16(b.data()+2,uint16_t(24+body.size()));
    wr32(b.data()+4,rid());wr32(b.data()+8,line.area);
    b.insert(b.end(),body.begin(),body.end());wr16(b.data()+12,ipChecksum(b.data(),b.size()));
    ++ospfStats.sent[size_t(type)];
    auto me=ifaces[i].ip;
    if(line.point)dst=Ipv4(allSpf);
    if(!dst.v)dst=Ipv4(type==1||line.point||me==line.dr||me==line.bdr?allSpf:allDr);
    if(dst.v==allSpf||dst.v==allDr){
        sendLocalFrame(i,dst,89,b,Mac{{1,0,0x5e,0,0,uint8_t(dst.v)}},1,{},0xc0);
    }else{
        Bytes ip(b.size()+20);Ipv4Hdr h;h.src=me;h.dst=dst;h.ttl=1;h.proto=89;h.tos=0xc0;
        h.id=ipIdCounterLocal++;h.totalLen=uint16_t(ip.size());h.write(ip.data());
        std::copy(b.begin(),b.end(),ip.begin()+20);
        ipOut(i,dst,ip);
    }
}
void Router::hello(int i){
    auto& line=ospfPorts.at(i);auto& f=ifaces[i];
    Bytes b(20);wr32(b.data(),f.mask.v);wr16(b.data()+4,uint16_t(f.helloInterval));
    b[6]=stubAreas.count(line.area)?0:2;b[7]=uint8_t(f.priority);wr32(b.data()+8,f.deadInterval);
    wr32(b.data()+12,line.dr.v);wr32(b.data()+16,line.bdr.v);
    for(auto& [key,nb]:neighbors)if(key.first==i&&b.size()+4<=bodyLimit){
        b.resize(b.size()+4);wr32(b.data()+b.size()-4,key.second);
    }
    line.nextHello=eng->now()+f.helloInterval*SEC;
    ospfSend(i,1,b);
}
void Router::ospfElect(int i){
    auto& link=ospfPorts.at(i);
    if(link.point||link.waiting)return;
    auto me=ifaces[i].ip;
    auto old=std::make_pair(link.dr,link.bdr);
    // Election favours routers already declaring a role. A late participant
    // with higher priority does not displace a healthy designated router.
    for(int round=0;round<2;++round){
        std::pair<int,uint32_t> bestDr{},bestBdr{},bestOther{};
        Ipv4 dr,bdr,other;
        auto candidate=[&](uint32_t id,int priority,Ipv4 ip,Ipv4 declared,Ipv4 backup){
            if(!priority)return;
            auto rank=std::make_pair(priority,id);
            if(ip==declared){if(rank>bestDr){bestDr=rank;dr=ip;}}
            else if(ip==backup){if(rank>bestBdr){bestBdr=rank;bdr=ip;}}
            else if(rank>bestOther){bestOther=rank;other=ip;}
        };
        candidate(rid(),ifaces[i].priority,me,link.dr,link.bdr);
        for(auto& [key,nb]:neighbors)if(key.first==i&&nb.twoWay())candidate(key.second,nb.priority,nb.address,nb.dr,nb.bdr);
        if(!bdr.v)bdr=other;
        if(!dr.v)dr=bdr;
        if(dr==bdr)bdr={};
        bool changedRole=(me==dr)!=(me==link.dr)||(me==bdr)!=(me==link.bdr);
        link.dr=dr;link.bdr=bdr;
        if(!changedRole)break;
    }
    if(old!=std::make_pair(link.dr,link.bdr)){
        hello(i);ospfSchedule();
    }
}
void Router::ospfAdjacencies(int i){
    auto& link=ospfPorts.at(i);auto mine=ifaces[i].ip;
    for(auto& [k,nb]:neighbors)if(k.first==i&&nb.twoWay()){
        bool need=link.point||mine==link.dr||mine==link.bdr||nb.address==link.dr||nb.address==link.bdr;
        if(need&&nb.state==State::TwoWay)ospfTransition(k,State::ExStart);
        else if(!need&&nb.state>State::TwoWay)ospfTransition(k,State::TwoWay);
    }
}
#include "OspfSync.inc"
#include "OspfFlood.inc"
#include "OspfRoutes.inc"
#include "OspfTimer.inc"
}
