#pragma once
#include "StreamHub.h"
#include <array>
#include "Coap.h"
#include "Media.h"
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
        int pagesPerMinute=20;
        int temperature=220; // tenths of a degree
    } settings;
    // The print queue and media are transient. Configuration alone is serialized.
    struct Job {
        uint32_t id;Ipv4 source;std::string title,data;
        bool done=false;
        uint32_t state=3,pages=1,printed=0;
        bool active()const{return state<7;}
    };
    struct PrintStatus {
        Ipv4 peer;
        uint32_t id=0,state=0,pages=0,printed=0,queued=0,ppm=0;
        bool busy=false;
    } lastPrint;
    std::deque<Job> jobs;
    std::string result,remoteValue;
    uint32_t sequence=0,jobId=0,total=0;
    uint64_t revision=0;
    struct Subscription {
        Ipv4 peer;
        std::string path,value;
        uint32_t token=0,serial=0,changes=0;
        Ns updated=0;
    } following;
    uint32_t duplicateMessages=0,repeatedMessages=0;
    size_t observerCount()const{return observers.size();}
    struct Voice {
        Ipv4 peer,local;
        bool ringing=false,caller=false,established=false;
        std::string id,invite,accepted,via,from,to;
        uint32_t epoch=0,sent=0,received=0;
        uint16_t txSeq=0;
        Ns started=0;
        media::Session stats;
        uint16_t mediaPort=4000;
        unsigned duration=8;
        Ns playout=60*MS;
        bool provisional=false,cancelled=false,adaptive=false,xr=false;
        uint32_t retries=0;
    } phone;
    struct Camera {
        Ipv4 peer;
        uint32_t generation=0,sent=0,received=0,frames=0;
        uint32_t stamp=0,rows=0,source=0;
        bool active=false;
        std::string session;
        std::weak_ptr<Stream> control;
        Bytes block,frame;
        media::Session stats;
        uint16_t mediaPort=5004;
        unsigned duration=8,cseq=0;
        bool paused=false,established=false,waiting=false;
        Ns remaining=0,resumed=0;
        uint32_t epoch=0;
        uint32_t badFrames=0;
        std::string action;
    } video;
    static constexpr int width=48,height=30;
    explicit Peripherals(Host& h,Kind k=Kind::Station):host(h),io(h),kind(k){configure();}
    void configure();
    void reset();
    // Return a validation error, or begin an asynchronous network exchange.
    std::string request(const std::string& action,Ipv4 target,const std::string& data={},unsigned seconds=8,unsigned bufferMs=60,bool adaptive=false);
private:
    struct Exchange {
        Ipv4 peer;
        uint16_t port=0,id=0;
        Ns until=0;
        Bytes response;
    };
    struct Observer {
        Ipv4 peer;
        uint16_t port=0,id=0;
        Bytes key,packet;
        std::string path,value;
        unsigned epoch=0;
    };
    std::deque<Exchange> exchanges;
    std::vector<Observer> observers;
    uint32_t pending=0,resourceVersion=0,subscriptionEpoch=0;
    uint16_t coapId=0;
    int observeAction=-1;
    Ipv4 coapPeer;
    std::string resourcePath;
    void message(const std::string& text);
    bool send(Ipv4 target,uint16_t sport,uint16_t dport,const Bytes& data);
    void servePrint(Stream& s,Stream::Event e);
    uint32_t printEpoch=0;
    void printNext();
    bool print(Ipv4 target,const std::string& text,uint16_t operation);
    void onCoap(const Datagram&);
    void retryCoap(uint32_t token,Bytes payload,int retry);
    void resource(Ipv4 target,const std::string& path,const std::string& value,int observe=-1);
    void updateSensors();
    void notifyObserver(uint32_t epoch,int retry);
    void refreshSubscription(uint32_t token,Ns updated);
    std::string sensorValue(const std::string& path)const;
    void reportTimer(bool camera,uint32_t epoch);
    void sendReport(bool camera,bool bye=false);
    void audioReport(const Datagram&);
    void videoReport(const Datagram&);
    struct SipTransaction {
        Ipv4 peer;
        std::string dialog,cseq,branch,wire;
        uint32_t serial=0;
        Ns deadline=0;
        bool reply=false,acked=false;
    };
    uint32_t transactionId=0;
    std::deque<SipTransaction> transactions;
    void sipSend(Ipv4 peer,const std::string& data,bool wait=false);
    void sipRetry(uint32_t serial,Ns delay);
    void onSip(const Datagram&);
    void invite(Ipv4 target,unsigned seconds,Ns playout,bool adaptive);
    void playAudio(uint32_t epoch);
    void accept();
    void finish(bool notify);
    void sendAudio(uint32_t epoch);
    void onAudio(const Datagram&);
    void sendVideo(uint32_t revision);
    void onVideo(const Datagram&);
    void serveCamera(Stream& s,Stream::Event e);
    bool watch(Ipv4 target,unsigned seconds);
    void videoCommand(const std::string& method);
    void videoPlayback();
    void closeVideo(bool notify);
};
}
