// A display key derived from bytes on the wire, independent of the simulator's
// internal object IDs. For DHCP it must survive a change of relay endpoints.
#pragma once
#include "Dhcp.h"
#include "Ip6Packet.h"
namespace net::trace {
struct Exchange {
    enum Kind { Transport, Echo, Arp, Neighbor, Lease, Dns };
    Kind kind=Transport;
    struct End {
        Ipv4 ip;
        v6::Address ip6;
        uint16_t port=0;
        bool operator==(const End& rhs)const{return ip==rhs.ip&&ip6==rhs.ip6&&port==rhs.port;}
    };
    bool six=false;
    unsigned protocol=0;
    End a,b;
    uint32_t id=0;
    uint16_t seq=0;
    Mac requester{};
    v6::Bytes duid;
    bool echo()const{return kind==Echo;}
    bool same(const Exchange& r)const{
        if(kind!=r.kind||six!=r.six||protocol!=r.protocol||id!=r.id||seq!=r.seq)return false;
        if(kind==Lease)return six?duid==r.duid:requester==r.requester;
        if(kind==Arp||kind==Neighbor)return a==r.a&&b==r.b&&requester==r.requester;
        return (a==r.a&&b==r.b)||(a==r.b&&b==r.a);
    }
    bool resolve(const ArpPkt& p){
        if(p.op!=1&&p.op!=2)return false;
        kind=Arp;
        a.ip=p.op==1?p.spa:p.tpa;
        b.ip=p.op==1?p.tpa:p.spa;
        requester=p.op==1?p.sha:p.tha;
        return true;
    }
    bool icmp(const uint8_t* p,size_t n){
        if(n<8||p[1])return false;
        if(six&&(p[0]==135||p[0]==136)){
            if(n<24)return false;
            kind=Neighbor;
            // NDP replies can be sent by a router on the target's behalf.
            // Match on the Target Address, not the solicited-node multicast.
            if(p[0]==136)a.ip6=b.ip6==v6::Address::group(1)?v6::Address{}:b.ip6;
            b.ip6=v6::Address::read(p+8);
            return b.ip6.usable();
        }
        if(six?(p[0]!=128&&p[0]!=129):(p[0]!=0&&p[0]!=8))return false;
        kind=Echo;id=rd16(p+4);seq=rd16(p+6);
        return true;
    }
    void udp(const uint8_t* p,size_t n){
        // Fall back to the transport endpoints when application data is
        // incomplete, including an initial fragment of a large UDP datagram.
        const auto src=a.port,dst=b.port;
        if(!six&&((src==68&&dst==67)||(src==67&&(dst==67||dst==68)))){
            if(auto d=DhcpPkt::parse(p,n);d&&d->msgType()){
                kind=Lease;id=d->xid;requester=d->chaddr;
            }
        }else if(six&&((src==546&&dst==547)||(src==547&&(dst==546||dst==547)))){
            v6::Bytes body;
            for(unsigned depth=0;depth<=v6::Relay::limit&&n&&(p[0]==12||p[0]==13);++depth){
                auto relay=v6::Relay::parse(p,n);if(!relay)return;
                body=std::move(relay->inner);p=body.data();n=body.size();
            }
            if(auto d=v6::Dhcp::parse(p,n);d&&!d->client.empty()){
                kind=Lease;id=d->xid;duid=std::move(d->client);
            }
        }else if((src==53||dst==53)&&n>=12){
            kind=Dns;id=rd16(p);
        }
    }
};
}
