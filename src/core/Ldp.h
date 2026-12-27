#pragma once
#include "StreamHub.h"
namespace net::ldp {
// RFC 5036 basic discovery, per-platform IPv4 label space, ordered control
// and downstream unsolicited distribution. Each direct adjacency uses one
// virtual UDP Hello stream and an independent TCP session.
using mpls::Prefix;
using mpls::Bytes;
enum Type:uint16_t {Hello=0x100,Init=0x200,Keepalive=0x201,Address=0x300,WithdrawAddress=0x301,
                    Mapping=0x400,Withdraw=0x402,Release=0x403};
struct Message {
    Type type=Hello;
    Ipv4 router,peer;
    uint32_t id=0,label=0;
    uint16_t hold=15;
    Prefix prefix;
    std::vector<Ipv4> addresses;
    Bytes encode()const;
    static int pduSize(const uint8_t*,size_t);
    static bool decode(const uint8_t*,size_t,std::vector<Message>&);
    std::string name()const;
};
struct Peer {
    Ipv4 rid,address;
    int index=-1;
    Ns expires=0,retry=0,received=0,lastSent=0;
    uint16_t keep=30;
    std::weak_ptr<Stream> socket;
    bool sentInit=false,accepted=false,ready=false;
    std::map<Prefix,uint32_t> offered,advertised;
    std::set<Ipv4> aliases;
    std::vector<Ipv4> previous;
};
class Service {
    Router& r;
    StreamHub& hub;
    Engine& clock;
    Ipv4 self;
    uint32_t sequence=1,cursor=16000;
    Ns lastHello=0;
    bool enabled=false,urgent=true,scheduled=false,dirty=false;
    std::map<Prefix,uint32_t> allocation;
    bool active(int i)const;
    Ipv4 identifier()const;
    void receive(int,const Ipv4Hdr&,const uint8_t*,size_t);
    void event(Stream&,Stream::Event);
    void reset(Peer&);
    void solicit(Peer&);
    bool consume(Peer&,const Message&);
    bool send(Peer&,Message);
    void hello(int);
    void tick();
    void schedule(Ns delay);
    void update();
public:
    std::map<Ipv4,Peer> peers;
    std::map<Prefix,uint32_t> local;
    explicit Service(Router&,StreamHub&);
    Service(const Service&)=delete;
    ~Service();
    void sync();
    void stop();
    std::string show()const;
    Ipv4 routerId()const{return self;}
};
}
