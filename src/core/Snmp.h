// SNMPv2c over the simulator's UDP sockets. Device data is only sampled on
// receipt of a real request. A manager never sees an agent's memory.
#pragma once
#include "Udp.h"
#include "Node.h"
#include <optional>

namespace net::snmp {
using Bytes=std::vector<uint8_t>;
using Oid=std::vector<uint32_t>;
enum Tag : uint8_t {
    Integer=2,Octets=4,Null=5,Object=6,Sequence=0x30,Address=0x40,Counter=0x41,
    Gauge=0x42,TimeTicks=0x43,Counter64=0x46,NoObject=0x80,NoInstance=0x81,End=0x82,
    Get=0xa0,GetNext=0xa1,Response=0xa2,Set=0xa3,Bulk=0xa5,Inform=0xa6,Trap=0xa7
};
Oid oid(const std::string& dotted);
std::string dotted(const Oid& value);
std::string label(const Oid& value);
std::string kind(Tag t);
struct Value {
    Tag tag=Null;
    uint64_t number=0;
    std::string bytes;
    Oid path;
    Value()=default;
    Value(Tag t,uint64_t val=0):tag(t),number(val){}
    explicit Value(std::string text):tag(Octets),bytes(std::move(text)){}
    explicit Value(Oid obj):tag(Object),path(std::move(obj)){}
    std::string show()const;
};
struct Var {Oid name;Value value;};
struct Message {
    Tag type=Get;
    int32_t id=1;
    int status=0,index=0; // non-repeaters, max-repetitions for GetBulk
    std::string community="lab";
    std::vector<Var> fields;
    Bytes encode()const;
    static std::optional<Message> read(const uint8_t* p,size_t n);
};
struct AgentOptions {
    bool enabled=false,receiver=false,inform=false;
    std::string community="lab",location,contact;
    Ipv4 target,source;
    int prefix=0;
};
struct Point {
    Ns when=0;
    bool valid=false;
    uint32_t uptime=0;
    uint64_t rx=0,tx=0;
    double inBps=0,outBps=0;
    int admin=0,oper=0;
    uint32_t mbps=0,ports=0,errors=0,discards=0,retriesFailed=0,discontinuity=0,mtu=0;
    uint64_t broadcastIn=0,multicastIn=0;
    std::string host,name;
};
struct Notice {
    Ns when;
    Ipv4 peer;
    int kind,index;
    std::string name;
    bool inform=false;
};
class Service {
    Node& node;
    Engine& clock;
    UdpStack& udp;
    std::function<Ipv4(Ipv4)> source;
    Ns started=0;
    uint16_t port=0;
    int32_t next=1;
    uint32_t session=0,cycle=0;
    Message request;
    struct PendingNotice {Ipv4 from;Bytes packet,expected;};
    std::map<int32_t,PendingNotice> confirmations;
    struct Remember {Ipv4 peer;uint16_t port;int32_t id;Ns until;Bytes packet;};
    std::deque<Remember> received;
    Oid walkRoot;
    uint32_t noticesEpoch=0;
    void retryNotice(int32_t id,int pass);
    std::map<int,std::pair<bool,Ns>> links;
    uint32_t time(Ns since) const;
    void onAgent(const UdpSock::Dgram&);
    void onManager(const UdpSock::Dgram&);
    void onNotification(const UdpSock::Dgram&);
    void sendNotice(int code,int idx);
    void emitPacket(Ipv4 src,uint16_t sport,Ipv4 dst,uint16_t dport,const Bytes& data);
    void sample();
    void attempt(int count);
    void finish(bool success,const std::string& error={});
    void wire();
public:
    AgentOptions options;
    uint64_t confirmed=0,noticeRetries=0,expired=0;
    std::function<unsigned(int)> mtuOf;
    bool walking=false;
    uint64_t accepted=0,filtered=0,bad=0,sent=0,lost=0,replies=0;
    bool polling=false,pending=false,good=false;
    int interval=2,ifIndex=1;
    std::string state;
    Ipv4 target;
    std::vector<Var> results;
    std::deque<Point> chart;
    std::deque<Notice> notices;
    Service(Node&,Engine&,UdpStack&,std::function<Ipv4(Ipv4)>);
    ~Service();
    void configure(AgentOptions);
    void reboot();
    void linksChanged(bool notify=true);
    std::map<Oid,Value> snapshot()const;
    Message response(const Message&)const;
    bool query(Ipv4 dst,const std::string& group,Oid o,Tag type,int rows=10);
    bool walk(Ipv4 dst,const std::string& group,Oid root,int batch=16);
    bool start(Ipv4 dst,const std::string& group,int index,int seconds);
    void stop();
};
}
