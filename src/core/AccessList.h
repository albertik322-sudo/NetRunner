#pragma once
#include "Frame.h"
#include "Tcp.h"
#include "Dscp.h"
#include <algorithm>
#include <limits>
#include <string>
#include <vector>

namespace net {
// IPv4 ACLs are shared by packet forwarding, the NAT selector and the
// rule inspector. A preview is a pure query. Only actual packets count.
struct AclEntry {
    bool permit=true;
    uint8_t proto=0;
    Ipv4 src,srcWild,dst,dstWild{0xffffffffu};
    int srcPortOp=0;
    uint16_t srcPort=0,srcPort2=0;
    int dstPortOp=0;
    uint16_t dstPort=0,dstPort2=0;
    bool established=false;
    int icmpType=-1,icmpCode=-1;
    int sequence=0;
    std::string remark;
    bool log=false;
    uint64_t hits=0;
    Ns logged=0;
    int dscp=-1,precedence=-1;
};
struct AclFlow {
    Ipv4 src,dst;
    uint8_t proto=0;
    uint16_t sport=0,dport=0;
    uint8_t flags=0;
    int icmpType=-1,icmpCode=-1;
    int dscp=0;
};
struct AclVerdict {
    bool permit=false;
    int index=-1;
    bool empty=false;
};
struct Acl {
    int number=0;
    std::string name;
    bool extended=false;
    std::vector<AclEntry> entries;
    uint64_t implicitHits=0;
    static constexpr int limit=512;
    static constexpr int maxSequence=2147483647;
    int seq(int i)const{return entries[i].sequence>0?entries[i].sequence:10*(i+1);}
    int findSequence(int number)const{
        for(int i=0;i<int(entries.size());++i)if(seq(i)==number)return i;
        return -1;
    }
    bool insert(AclEntry rule){
        if(entries.size()>=limit||rule.sequence<0)return false;
        int i=int(entries.size());
        if(!rule.sequence){
            int last=i?seq(i-1):0;
            if(last>maxSequence-10)return false;
            rule.sequence=last+10;
        }else{
            for(i=0;i<int(entries.size())&&seq(i)<rule.sequence;++i){}
            if(i<int(entries.size())&&seq(i)==rule.sequence)return false;
        }
        for(int j=0;j<int(entries.size());++j)entries[j].sequence=seq(j);
        entries.insert(entries.begin()+i,std::move(rule));
        return true;
    }
    bool resequence(int start,int step){
        if(start<1||step<1||(!entries.empty()&&int64_t(start)+int64_t(entries.size()-1)*step>maxSequence))return false;
        for(int i=0;i<int(entries.size());++i)entries[i].sequence=start+i*step;
        return true;
    }
    void clearCounters(){
        implicitHits=0;
        for(auto& e:entries){e.hits=0;e.logged=0;}
    }
    static bool matchIp(Ipv4 addr,Ipv4 base,Ipv4 wild){
        return !((addr.v^base.v)&~wild.v);
    }
    static bool matchPort(uint16_t port,int op,uint16_t v1,uint16_t v2){
        switch(op){
        case 0:return true;
        case 1:return port==v1;
        case 2:return port>v1;
        case 3:return port<v1;
        case 4:return port>=v1&&port<=v2;
        case 5:return port!=v1;
        default:return false;
        }
    }
    static bool matches(const AclEntry& e,const AclFlow& f){
        return e.remark.empty()&&(!e.proto||e.proto==f.proto)&&
            (e.dscp<0||e.dscp==f.dscp)&&(e.precedence<0||e.precedence==(f.dscp>>3))&&
            matchIp(f.src,e.src,e.srcWild)&&matchIp(f.dst,e.dst,e.dstWild)&&
            matchPort(f.sport,e.srcPortOp,e.srcPort,e.srcPort2)&&
            matchPort(f.dport,e.dstPortOp,e.dstPort,e.dstPort2)&&
            (!e.established||(f.proto==PROTO_TCP&&(f.flags&(TCP_ACK|TCP_RST))))&&
            (e.icmpType<0||e.icmpType==f.icmpType)&&(e.icmpCode<0||e.icmpCode==f.icmpCode);
    }
    AclVerdict check(const AclFlow& f)const{
        bool empty=true;
        for(int i=0;i<int(entries.size());++i){
            auto& e=entries[i];
            if(!e.remark.empty())continue;
            empty=false;
            if(matches(e,f))return {e.permit,i,false};
        }
        // An applied but empty IOS interface ACL lets traffic through. The
        // implicit deny starts only when a filtering rule actually exists.
        return {empty,-1,empty};
    }
    AclVerdict count(const AclFlow& f){
        auto verdict=check(f);
        if(verdict.index>=0)++entries[verdict.index].hits;
        else if(!verdict.empty)++implicitHits;
        return verdict;
    }
    bool permits(Ipv4 src,Ipv4 dst,uint8_t proto,uint16_t sport,uint16_t dport,
                 uint8_t tcpFlags=0,int icmpType=-1,int icmpCode=-1,int dscp=0)const{
        auto result=check({src,dst,proto,sport,dport,tcpFlags,icmpType,icmpCode,dscp});
        return !result.empty&&result.permit; // a NAT selector requires a positive entry
    }

    // Only warn about a guaranteed shadow. Includes non-contiguous
    // wildcards and closed port intervals, without enumerating addresses.
    static bool covers(const AclEntry& a,const AclEntry& b){
        if(!a.remark.empty()||!b.remark.empty()||(a.proto&&a.proto!=b.proto)||
           (a.dscp>=0&&a.dscp!=b.dscp)||
           (a.precedence>=0&&a.precedence!=(b.dscp>=0?b.dscp>>3:b.precedence))||
           (a.established&&!b.established)||(a.icmpType>=0&&a.icmpType!=b.icmpType)||
           (a.icmpCode>=0&&a.icmpCode!=b.icmpCode))return false;
        auto addresses=[](Ipv4 outer,Ipv4 wild,Ipv4 inner,Ipv4 sub){
            return !(sub.v&~wild.v)&&matchIp(inner,outer,wild);
        };
        auto interval=[](int op,int lo,int hi)->std::pair<int,int>{
            switch(op){
            case 1:return {lo,lo};
            case 2:return {lo+1,65535};
            case 3:return {0,lo-1};
            case 4:return {lo,hi};
            default:return {0,65535};
            }
        };
        auto ports=[&](int ao,int a1,int a2,int bo,int b1,int b2){
            if(ao==0)return true;
            if(ao==5)return !matchPort(uint16_t(a1),bo,uint16_t(b1),uint16_t(b2));
            auto outer=interval(ao,a1,a2),inner=interval(bo,b1,b2);
            if(bo==5){if(b1==0)inner.first=1;if(b1==65535)inner.second=65534;}
            return inner.first<=inner.second&&outer.first<=inner.first&&outer.second>=inner.second;
        };
        return addresses(a.src,a.srcWild,b.src,b.srcWild)&&addresses(a.dst,a.dstWild,b.dst,b.dstWild)&&
               ports(a.srcPortOp,a.srcPort,a.srcPort2,b.srcPortOp,b.srcPort,b.srcPort2)&&
               ports(a.dstPortOp,a.dstPort,a.dstPort2,b.dstPortOp,b.dstPort,b.dstPort2);
    }
    int shadow(int i)const{
        if(i<0||i>=int(entries.size()))return -1;
        for(int j=0;j<i;++j)if(covers(entries[j],entries[i]))return j;
        return -1;
    }
};
}
