// A single-stream iperf3 profile running entirely on simulated sockets.
// The peer is identified only by the endpoint visible on the virtual wire.
// No physical adapters, OS processes, network calls or machine clock.
#pragma once
#include "StreamHub.h"
#include <set>
namespace net::perf {
using Text=std::string;
constexpr uint16_t port=5201;
enum Packet:uint8_t {
    Start=1,Running=2,End=4,Parameters=9,Create=10,StopServer=11,
    StopClient=12,Results=13,Display=14,Done=16,Denied=255
};
struct Config {
    bool udp=false,reverse=false;
    unsigned seconds=0,bytes=1u<<20,rate=0,block=16384,dscp=0;
    bool cubic=true;
    bool valid()const;
};
struct Sample {
    Ns since=0;
    uint64_t bytes=0;
    double mbps=0;
    uint32_t cwnd=0;
    double rtt=0;
};
struct Report {
    uint64_t bytes=0,packets=0,gaps=0,late=0,duplicates=0,retries=0,repeatedBytes=0;
    uint64_t marks=0,reductions=0,cwnd=0,peakWindow=0,cuts=0,css=0;
    Ns span=0;
    bool ecn=false;
    double jitter=0,rtt=0; // milliseconds
    double mbps()const{return span>0?8000.*bytes/span:0.;}
};
namespace wire {
constexpr size_t cookieSize=37,limit=16384;
Text cookie(Ns time,uint64_t serial);
bool validCookie(const Text& id);
Text frame(const Text& json);
int extract(Text& buf,Text& json);
Text parameters(const Config& cfg);
bool parameters(const Text& json,Config& cfg);
Text results(const Report& r,bool sender,bool tcp);
bool results(const Text& json,Report& r);
const char* name(uint8_t kind);
}

class Meter {
public:
    enum Phase {Idle,Connecting,Negotiating,Opening,Measuring,Finishing,Complete,Stopped,Failed};
    explicit Meter(StreamHub& streams,UdpStack& datagrams):io(streams),udp(datagrams),clock(io.clock){}
    ~Meter();
    Meter(const Meter&)=delete;
    bool listen(bool on);
    bool serving()const{return enabled;}
    bool active()const{return state>=Connecting&&state<=Finishing;}
    bool sender()const{return client!=config.reverse;}
    bool start(Ipv4 dst,Config cfg);
    void cancel();
    void reset();
    Phase state=Idle;
    bool client=false;
    Config config;
    Ipv4 peer;
    Text message;
    Report local,remote;
    std::vector<Sample> samples;
    const Report& sent()const{return sender()?local:remote;}
    const Report& received()const{return sender()?remote:local;}
    uint64_t loss()const{
        return sent().packets>received().packets?sent().packets-received().packets:0;
    }
    Ns elapsed()const{return started&&active()?clock.now()-started:local.span;}
    std::function<void()> changed;
private:
    StreamHub& io;
    UdpStack& udp;
    Engine& clock;
    bool enabled=false;
    uint64_t tests=0;
    std::shared_ptr<unsigned> lifetime=std::make_shared<unsigned>();
    std::shared_ptr<Stream> ctrl,data;
    uint32_t generation=0;
    uint16_t sport=0,dport=0;
    Ns started=0,deadline=0,nextTick=0,previous=0,nextProbe=0;
    Ns firstPayload=0,lastDatagram=0,period=0;
    uint64_t previousBytes=0,submitted=0,base=0;
    uint32_t highest=0;
    int64_t transit=0;
    std::set<uint32_t> seen;
    bool gotStart=false,exchanged=false;
    Text cookie;
    uint8_t expected=0;
    void clear();
    void announce(const Text& reason);
    void finish(Phase final,const Text& reason);
    void fail(const Text& reason);
    void serve(Stream&,Stream::Event);
    void control(Stream&,Stream::Event);
    void command(uint8_t kind);
    bool acceptJson(const Text& json);
    void open();
    void stream(Stream&,Stream::Event);
    bool datagrams(uint16_t source);
    void datagram(const UdpSock::Dgram&);
    void sendProbe();
    void go();
    void record(bool final=false);
    void udpSend();
    void tcpSend();
    bool drained()const;
    void exchange();
    void tick();
    void arm(Ns delay);
};
}
