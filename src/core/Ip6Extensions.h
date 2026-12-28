// RFC 8200 §4, 4443, 7112, 8883, 9673. Offsets include the fixed IPv6
// header. Never assume an ICMP quotation contains all the original bytes.
#pragma once
#include "Ip6Packet.h"
#include <algorithm>
namespace net::v6 {
constexpr uint8_t HopOptions=0,Routing=43,Fragment=44,NoNext=59,DestOptions=60;
struct Chain {
    enum Policy { Decode, Destination, Transit, Inspect };
    static constexpr unsigned maxHeaders=16,maxBytes=2048,maxOptions=128;
    unsigned at=40,field=6,fragment=0,pointer=0,count=0;
    unsigned perEnd=40,perField=6;
    int problem=-1;
    uint8_t next=NoNext;
    bool ok()const{return problem==-1;}
    // For TCP the Options are part of the header and must be present in
    // fragment zero. For unknown transports we can check only the chain.
    bool hasHeader(const uint8_t* b,size_t n)const{
        if(!ok()||at>n)return false;
        n-=at;
        if(next==TCP)return n>=20&&(b[at+12]>>4)>=5&&size_t(b[at+12]>>4)*4<=n;
        if(next==UDP||next==ICMP)return n>=8;
        return next!=Fragment;
    }
    static bool extension(int k){return k==HopOptions||k==Routing||k==DestOptions||k==Fragment;}
    static Chain walk(const uint8_t* b,size_t n,Policy policy=Decode,bool first=false){
        Chain c;
        auto fail=[&](int code,unsigned p){c.problem=code;c.pointer=p;return c;};
        if(n<40||b[0]>>4!=6)return fail(0,0);
        n=std::min(n,size_t(40)+rd16(b+4));c.next=b[6];
        // Forwarding routers skip destination-only headers. A stateful
        // firewall must still locate the real transport to enforce policy.
        while(extension(c.next)){
            if(policy==Transit&&c.next!=HopOptions)return c;
            if(c.count==maxHeaders)return fail(8,c.at);
            auto pos=c.at;
            if(c.next==HopOptions&&pos!=40)return fail(1,c.field);
            if(pos+8>n)return fail(0,c.field);
            auto end=pos+(c.next==Fragment?8u:8u*(unsigned(b[pos+1])+1));
            if(end>n)return fail(0,pos+1);
            if(end>40+maxBytes)return fail(7,40+maxBytes);
            ++c.count;
            if(c.next==Fragment){
                if(c.fragment)return fail(1,c.field);
                c.fragment=pos;
                if(!first||(rd16(b+pos+2)&0xfff8u))return c;
            }else if(c.next==Routing){
                // No source routing. An unknown type with Segments Left=0
                // has already reached its final destination (§4.4).
                if(b[pos+3]&&(policy==Destination||policy==Inspect))return fail(0,pos+2);
                if(c.fragment)return fail(1,c.field);
                c.perEnd=end;c.perField=pos;
            }else{
                if(c.next==HopOptions){c.perEnd=end;c.perField=pos;}
                if(policy!=Decode&&(policy==Destination||c.next==HopOptions)){
                    int opts=0;
                    for(unsigned p=pos+2;p<end;){
                        auto type=b[p];
                        if(++opts>int(maxOptions))return fail(9,p);
                        if(!type){++p;continue;} // Pad1
                        if(p+1>=end)return fail(0,p);
                        unsigned stop=p+2+b[p+1];
                        if(stop>end)return fail(0,p+1);
                        if(type==5&&c.next==HopOptions){
                            if(b[p+1]!=2)return fail(0,p+1); // Router Alert
                        }else if(type!=1&&policy==Destination){
                            // Unknown options at an end host. On transit we
                            // use the RFC 9673 skip policy for unsupported HBH.
                            switch(type>>6){
                                case 1:return fail(-2,p); // silent discard
                                case 2:return fail(2,p);
                                case 3:return fail(b[24]==0xff?-2:2,p);
                                default:break;
                            }
                        }
                        p=stop;
                    }
                }
            }
            c.field=pos;c.next=b[pos];c.at=end;
        }
        return c;
    }
};
}
