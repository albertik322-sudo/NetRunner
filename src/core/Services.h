#pragma once
#include "Udp.h"
#include "Engine.h"
#include <charconv>
#include <cctype>
#include <limits>
#include <sstream>
#include <iomanip>

// The filesystem, time source and log belong to a simulated node. No OS sockets,
// disk access or wall-clock reads are made by a service.
namespace net {
struct VirtualFiles {
    std::map<std::string,std::string> files;
    uint64_t revision=0;
    static constexpr size_t maxSize=64*1024;
    static constexpr size_t maxTotal=256*1024;
    static bool valid(const std::string& name){
        if(name.empty()||name.size()>80||name[0]=='.'||name.find("..")!=std::string::npos)return false;
        for(unsigned char c:name)if(c<33||c==127||c=='/'||c=='\\'||c==':')return false;
        return true;
    }
    bool write(const std::string& name,const std::string& data){
        if(!valid(name)||data.size()>maxSize||(files.size()>=64&&!files.count(name)))return false;
        size_t used=0;for(auto& file:files)if(file.first!=name)used+=file.second.size();
        if(used+data.size()>maxTotal)return false;
        if(!files.count(name)||files.at(name)!=data){files[name]=data;++revision;}
        return true;
    }
    std::string listing()const{
        if(files.empty())return "Файлов нет.\n";
        std::string text;
        for(auto& file:files)text+=file.first+"    "+std::to_string(file.second.size())+" байт\n";
        return text;
    }
};

struct LogEntry{
    Ns time=0;
    Ipv4 from;
    int priority=0;
    std::string message,received,stamp,device,app;
    bool modern=false;
    int severity()const{return priority%8;}
    int facility()const{return priority/8;}
    static const char* level(int severity);
    static std::optional<LogEntry> decode(const uint8_t* p,size_t n);
};

// NTP seconds and 32-bit fractional seconds, epoch 1900. Our deterministic lab
// clock starts on 2026-01-01. It is never applied to the user's computer.
struct NetworkClock {
    static constexpr uint32_t epoch=3976214400u;
    int64_t correction=0,offset=0,delay=0,rootDelay=0;
    uint8_t stratum=16,master=0,reach=0;
    Ipv4 peer;
    uint64_t transmit=0;
    Ns sample=0;
    struct Sample {Ns time;int64_t estimate,delay;uint8_t stratum;int64_t dispersion,upstreamDelay=0;};
    std::deque<Sample> samples;
    int driftPpm=0;
    int64_t targetSlew=0;
    Ns anchor=0,selected=0;
    double jitter=0,uncertainty=0;
    uint64_t accepted=0,rejected=0,missed=0;
    int64_t now(Ns simulation)const;
    void changeDrift(Ns simulation,int ppm);
    void clearSamples();
    void observe(Ns at,int64_t deviation,int64_t roundTrip,uint8_t level,int64_t dispersion,int64_t upstreamDelay=0);
    void miss();
    std::string status(Ns simulation)const;
    std::string association(Ns simulation)const;
    std::string timestamp(Ns simulation)const;
    static uint64_t stamp(int64_t ns){
        int64_t whole=ns/int64_t(SEC),fraction=ns%int64_t(SEC);
        if(fraction<0){--whole;fraction+=int64_t(SEC);}
        return (uint64_t(epoch+whole)<<32)|((uint64_t(fraction)<<32)/SEC);
    }
    static int64_t read(uint64_t stamp){
        // Select the era nearest to the lab epoch, including the 2036 wrap.
        auto delta=uint32_t(stamp>>32)-epoch;
        auto seconds=int64_t(delta)-(delta&0x80000000u?4294967296ll:0ll);
        return seconds*int64_t(SEC)+int64_t((uint64_t(uint32_t(stamp))*SEC+(1ull<<31))>>32);
    }
    static uint64_t get(const uint8_t* p){return (uint64_t(rd32(p))<<32)|rd32(p+4);}
    static void put(uint8_t* p,uint64_t t){wr32(p,uint32_t(t>>32));wr32(p+4,uint32_t(t));}
    std::string display(Ns simulation)const{
        int64_t ms=now(simulation)/int64_t(MS);
        ms=(ms%86400000+86400000)%86400000;
        std::ostringstream s;
        s<<std::setfill('0')<<std::setw(2)<<ms/3600000<<":"<<std::setw(2)<<ms/60000%60<<":"<<std::setw(2)<<ms/1000%60<<'.'<<std::setw(3)<<ms%1000;
        return s.str();
    }
};

class NetworkServices {
    using Bytes=std::vector<uint8_t>;
    using Datagram=UdpSock::Dgram;
    Engine* eng=nullptr;
    UdpStack* udp=nullptr;
    const void* owner=nullptr;
    std::function<Ipv4(Ipv4)> source;
    std::function<void(const std::string&)> log;
    std::function<std::string()> hostname;
    uint64_t polling=0,nonce=0;
    void print(const std::string& message){if(log)log(message);}
    void send(uint16_t port,Ipv4 remote,uint16_t target,const Bytes& payload,Ipv4 local={}){
        if(!udp)return;
        if(!local.v)local=source(remote);
        if(local.v)udp->sendTo(local,port,remote,target,payload.data(),payload.size());
    }
    template<typename Receiver> void listen(uint16_t port,Receiver receiver){
        if(!udp->socks.count(port))udp->bind(port);
        udp->socks[port].onReceive=receiver;
    }
    uint16_t ntpClientPort=0;
    void ntpSocket(uint16_t port);
    void closeNtpClient(){
        if(ntpClientPort){udp->close(ntpClientPort);ntpClientPort=0;}
        clock.transmit=0;
    }
    void poll(uint64_t revision);
public:
    NetworkClock clock;
    VirtualFiles disk;
    Ipv4 collector;
    bool receiveLogs=false,tftpServer=false,writable=false;
    std::deque<LogEntry> messages;
    std::array<uint64_t,8> logCounts{};
    uint64_t invalidLogs=0;
    void attach(Engine* engine,const void* node,UdpStack& stack,std::function<Ipv4(Ipv4)> address,
                std::function<void(const std::string&)> report,std::function<std::string()> name){
        eng=engine;owner=node;udp=&stack;
        source=std::move(address);log=std::move(report);hostname=std::move(name);
    }
    void configureTime(uint8_t master,Ipv4 peer){
        if(!eng)return;
        ++polling;closeNtpClient();
        clock.master=master<16?master:0;
        clock.clearSamples();clock.peer=peer;
        if(!clock.master&&!peer.v){udp->close(123);return;}
        ntpSocket(123);if(peer.v)eng->scheduleFor(owner,0,[this,revision=polling](){poll(revision);});
    }
    void collect(bool enabled);
    void syslog(Ipv4 to,const std::string& message,int severity=5,int facility=16);
    std::string logText()const;

private:
    // RFC 1350 octet and netascii. The server selects a unique transfer ID
    // and may negotiate options. Block 0 is used only during setup.
    struct Transfer {
        Ipv4 local,peer;
        uint16_t port=0,remote=0,block=0,highest=0,acknowledged=0;
        bool sending=false,client=false,done=false,optionsPending=false;
        bool netascii=false,pendingCr=false;
        unsigned blockSize=512,window=1,timeout=1;
        std::optional<unsigned> expected;
        std::string name,data;
        Bytes last;
        std::map<std::string,unsigned> options;
        uint64_t generation=0;
        unsigned retries=0;
        bool lastBlock()const{return size_t(block)*blockSize>data.size();}
    };
    std::map<uint16_t,Transfer> sessions;
    void closeTransfer(uint16_t port);
    void tftpError(uint16_t port,Ipv4 ip,uint16_t remote,uint16_t code,const std::string& msg);
    void transmit(Transfer& t);
    void armTransfer(Transfer& t);
    void ack(Transfer& t);
    void data(Transfer& t);
    void process(uint16_t port,const Datagram& d);
    Transfer* openSession(Ipv4 local,Ipv4 peer,uint16_t remote,const std::string& name,bool sending,bool client,uint16_t sourcePort=0);
    bool negotiate(Transfer& t,const std::map<std::string,unsigned>& options);
    void request(const Datagram& d);
public:
    uint64_t tftpRetries=0,tftpOacks=0,tftpBlocks=0,tftpAcks=0;
    bool acceptFileOptions=true;
    void serveFiles(bool enabled,bool allowWrites=false);
    std::string transfer(Ipv4 host,const std::string& name,bool upload,unsigned blockSize=0,unsigned window=0,
                         unsigned seconds=0,bool askSize=false,uint16_t localPort=0,bool netascii=false);
    void reset(){
        ++polling;++nonce;closeNtpClient();sessions.clear();messages.clear();
        clock.clearSamples();clock.correction=0;clock.targetSlew=0;clock.anchor=eng?eng->now():0;
        clock.missed=clock.accepted=clock.rejected=0;logCounts={};invalidLogs=0;
        tftpRetries=tftpOacks=tftpBlocks=tftpAcks=0;
    }
    size_t transferCount()const{return sessions.size();}
};
} // namespace net
