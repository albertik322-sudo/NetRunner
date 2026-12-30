// Endpoints on an independent IPv6 socket table. The common TCP/UDP
// implementations compare compact, per-stack endpoint handles. These handles
// are never network addresses on the wire and never enter IPv4 forwarding.
#pragma once
#include "Ipv6.h"
#include "StreamHub.h"

namespace net::perf { class Meter; }
namespace net::v6 {
class Transport {
    Stack& ip;
    Node& node;
    Engine& timer;
    Host* host;
    using Key=std::pair<Address,int>;
    std::map<Key,Ipv4> identifiers;
    std::vector<Key> table{{Address{},-1}};
    Ns due=0;
    uint32_t epoch=0;
    DnsServer emptyZone;
    int scope(Ipv4 id)const;
    std::pair<int,Neighbor*> outgoingNeighbor(Ipv4 from,Ipv4 to);
    void wire(Ipv4 from,Ipv4 to,uint8_t next,const Bytes& payload,ecn::Code code=ecn::NotEct,uint8_t dscp=0);
    void schedule(Ns when);
    void pump();
    friend class Stack;
    bool input(int i,const Header& h,const uint8_t* payload,size_t n);
    bool control(int i,const Header& h,const uint8_t* data,size_t n);
    struct Recent {
        Address from,to;
        uint16_t src=0,dst=0,length=0,sum=0;
        Ns expires=0;
    };
    std::deque<Recent> history;
public:
    std::shared_ptr<unsigned> lifetime=std::make_shared<unsigned>();
    TcpStack tcp;
    UdpStack udp;
    DnsResolver dns;
    HttpServer http;
    http::Browser browser;
    StreamHub streams;
    std::unique_ptr<perf::Meter> speed;
    uint64_t rejected=0,unreachable=0,mtuUpdates=0;
    explicit Transport(Stack& stack);
    ~Transport();
    Transport(const Transport&)=delete;
    Ipv4 endpoint(Address address,int port=-1,bool create=true);
    Address address(Ipv4 id)const;
    Ipv4 source(Ipv4 destination);
    bool ready()const;
    Address firstAddress(const DnsResolver::Result& answer);
    std::optional<Key> resolver()const;
    void services();
    bool resolve(const std::string& name,uint16_t type,DnsResolver::Callback done,
                 bool stream=false,bool useCache=true);
    // User data enters the same sockets and event queue as DNS and HTTP.
    bool datagram(Address destination,uint16_t sport,uint16_t dport,const Bytes& data,int port=-1);
    uint32_t connect(Address destination,uint16_t dport,int port=-1);
    void get(Address destination,uint16_t port,const std::string& name,const std::string& path,
             HttpClient::Callback done,http::Options opts={},bool pooled=true,uint32_t opened=0);
    std::string state()const;
};
} // namespace net::v6
