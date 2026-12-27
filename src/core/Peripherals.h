#pragma once
#include "StreamHub.h"
#include <array>
namespace net {

class Peripherals {
public:
    using Bytes=std::vector<uint8_t>;
    using Datagram=UdpSock::Dgram;
    enum class Kind { Station,Printer,Phone,Camera,Sensor };
    Host& host;
    StreamHub io;
    Kind kind;
    struct Settings {
        bool enabled=true,autoAnswer=true,lamp=false;
        int temperature=220; // tenths of a degree
    } settings;
    // The print queue and media are transient. Configuration alone is serialized.
    struct Job {uint32_t id;Ipv4 source;std::string title,data;bool done=false;};
    std::deque<Job> jobs;
    std::string result,remoteValue;
    uint32_t sequence=0,jobId=0,total=0;
    uint64_t revision=0;
    struct Voice {
        Ipv4 peer,local;
        bool ringing=false,caller=false,established=false;
        std::string id,invite,accepted,via,from,to;
        uint32_t epoch=0,sent=0,received=0;
        uint16_t txSeq=0;
        Ns started=0;
    } phone;
    struct Camera {
        Ipv4 peer;
        uint32_t generation=0,sent=0,received=0,frames=0;
        uint32_t stamp=0,rows=0,source=0;
        bool active=false;
        std::string session;
        std::weak_ptr<Stream> control;
        Bytes block,frame;
    } video;
    static constexpr int width=48,height=30;
    explicit Peripherals(Host& h,Kind k=Kind::Station):host(h),io(h),kind(k){configure();}
    void configure();
    void reset();
    // Return a validation error, or begin an asynchronous network exchange.
    std::string request(const std::string& action,Ipv4 target,const std::string& data={});
private:
    uint32_t coapToken=0,pending=0;
    uint16_t coapId=0;
    Ipv4 coapPeer;
    void message(const std::string& text);
    bool send(Ipv4 target,uint16_t sport,uint16_t dport,const Bytes& data);
    void servePrint(Stream& s,Stream::Event e);
    bool print(Ipv4 target,const std::string& text);
    void onCoap(const Datagram&);
    void retryCoap(uint32_t token,Bytes payload,int retry);
    void coap(Ipv4 target,const std::string& path,const std::string& value);
    void onSip(const Datagram&);
    void invite(Ipv4 target);
    void accept();
    void finish(bool notify);
    void sendAudio(uint32_t epoch);
    void onAudio(const Datagram&);
    void sendVideo(uint32_t revision);
    void onVideo(const Datagram&);
    void serveCamera(Stream& s,Stream::Event e);
    bool watch(Ipv4 target);
    void closeVideo(bool notify);
};
}
