// Tcp.h -- TCP по RFC 9293: конечный автомат из 11 состояний, трёхстороннее
// рукопожатие, окна передачи/приёма, ретрансляция с RTO по RFC 6298,
// управление перегрузкой CUBIC (RFC 9438, 9406) или NewReno (RFC 5681, 6582),
// fast retransmit/recovery, delayed ACK, Nagle, zero-window probes, TIME-WAIT.
// Порт семантики jfnetworker (MIT), упрощения помечены.
//
//   TcpStack      TCP-часть ОС устройства: соединения, слушающие сокеты, счётчики
//   Tcb           одно соединение (Transmission Control Block — как в RFC)
//   Состояния     CLOSED, LISTEN, SYN-SENT, SYN-RECEIVED, ESTABLISHED,
//                 FIN-WAIT-1, FIN-WAIT-2, CLOSE-WAIT, CLOSING, LAST-ACK, TIME-WAIT
#pragma once
#include "Types.h"
#include "Frame.h"
#include "Ecn.h"
#include "TcpCubic.h"
#include <map>
#include <deque>
#include <vector>
#include <optional>
#include <functional>
#include <memory>
#include <cmath>
#include <algorithm>

namespace net {

// ---- заголовок TCP (RFC 9293, 20 байт без опций) ----
constexpr uint8_t TCP_FIN = 0x01;
constexpr uint8_t TCP_SYN = 0x02;
constexpr uint8_t TCP_RST = 0x04;
constexpr uint8_t TCP_PSH = 0x08;
constexpr uint8_t TCP_ACK = 0x10;
constexpr uint8_t TCP_ECE = 0x40;
constexpr uint8_t TCP_CWR = 0x80;
constexpr uint8_t TCP_ECN = TCP_ECE|TCP_CWR;

// сравнение порядковых номеров с учётом wraparound (RFC 1982)
inline bool seqLt(uint32_t a, uint32_t b) { return int32_t(a - b) < 0; }
inline bool seqLe(uint32_t a, uint32_t b) { return int32_t(a - b) <= 0; }
inline bool seqGt(uint32_t a, uint32_t b) { return int32_t(a - b) > 0; }
inline bool seqGe(uint32_t a, uint32_t b) { return int32_t(a - b) >= 0; }

struct TcpHdr {
    uint16_t sport = 0, dport = 0;
    uint32_t seq = 0, ack = 0;
    uint8_t flags = 0;
    uint16_t window = 0;
    uint16_t urgPtr = 0;
    std::vector<uint8_t> options;

    static constexpr size_t LEN = 20;

    static std::optional<TcpHdr> parse(const uint8_t* p, size_t len) {
        if (len < LEN) return std::nullopt;
        size_t dataOff = (p[12] >> 4) * 4;
        if (dataOff < LEN || len < dataOff) return std::nullopt;
        TcpHdr h;
        h.sport = rd16(p); h.dport = rd16(p + 2);
        h.seq = rd32(p + 4); h.ack = rd32(p + 8);
        h.flags = p[13];
        h.window = rd16(p + 14);
        h.urgPtr = rd16(p + 18);
        h.options.assign(p + LEN, p + dataOff);
        return h;
    }

    void write(uint8_t* p) const {
        wr16(p, sport); wr16(p + 2, dport);
        wr32(p + 4, seq); wr32(p + 8, ack);
        size_t dataOff = LEN + paddedOptLen();
        p[12] = uint8_t((dataOff / 4) << 4);
        p[13] = flags;
        wr16(p + 14, window);
        wr16(p + 16, 0); // checksum — считается отдельно с псевдозаголовком
        wr16(p + 18, urgPtr);
        // Header options end on a 32-bit boundary. A bare RST has no tail.
        for (size_t i = LEN; i < dataOff; ++i)
            p[i] = i - LEN < options.size() ? options[i - LEN] : 0;
    }

    size_t paddedOptLen() const { return (options.size() + 3) / 4 * 4; }
    size_t headerLen() const { return LEN + paddedOptLen(); }

    // опция MSS (kind=2, len=4)
    std::optional<uint16_t> mssOption() const {
        for (size_t i = 0; i + 1 < options.size();) {
            if (options[i] == 0) break;          // end of options
            if (options[i] == 1) { i++; continue; } // nop
            if (i + 1 >= options.size()) break;
            uint8_t ln = options[i + 1];
            if (ln < 2 || i + ln > options.size()) break;
            if (options[i] == 2 && ln == 4) return rd16(&options[i + 2]);
            i += ln;
        }
        return std::nullopt;
    }
    const uint8_t* option(uint8_t kind,size_t* bytes=nullptr)const{
        for(size_t i=0;i<options.size();){
            if(!options[i])break;
            if(options[i]==1){++i;continue;}
            if(i+1>=options.size())break;
            size_t len=options[i+1];
            if(len<2||i+len>options.size())break;
            if(options[i]==kind){if(bytes)*bytes=len;return options.data()+i;}
            i+=len;
        }
        return nullptr;
    }
    std::optional<uint8_t> windowScale()const{
        size_t n=0;auto p=option(3,&n);
        if(!p||n!=3)return {};
        return p[2];
    }
    using Timestamps=std::pair<uint32_t,uint32_t>;
    std::optional<Timestamps> timestamp()const{
        size_t n=0;auto p=option(8,&n);
        if(!p||n!=10)return {};
        return Timestamps{rd32(p+2),rd32(p+6)};
    }
    bool sackPermitted()const{
        size_t n=0;return option(4,&n)&&n==2;
    }
    using Sack=std::pair<uint32_t,uint32_t>;
    std::vector<Sack> sacks()const{
        std::vector<Sack> out;
        size_t n=0;auto p=option(5,&n);
        if(!p||n<10||n>34||(n-2)%8)return out;
        for(size_t i=2;i<n;i+=8){
            auto a=rd32(p+i),b=rd32(p+i+4);
            if(!seqLt(a,b))return {};
            out.emplace_back(a,b);
        }
        return out;
    }
    static std::vector<uint8_t> sackOptions(std::vector<Sack> ranges){
        if(ranges.empty())return {};
        if(ranges.size()>4)ranges.resize(4);
        std::vector<uint8_t> o{1,1,5,uint8_t(2+8*ranges.size())};
        for(auto& range:ranges){
            auto size=o.size();o.resize(size+8);wr32(o.data()+size,range.first);wr32(o.data()+size+4,range.second);
        }
        return o;
    }
    static std::vector<uint8_t> mssOpt(uint16_t mss) {
        return {2, 4, uint8_t(mss >> 8), uint8_t(mss)};
    }
};

// контрольная сумма TCP с псевдозаголовком IPv4 (RFC 793/1071)
inline uint16_t tcpChecksum(Ipv4 src, Ipv4 dst, const uint8_t* tcp, size_t len) {
    uint32_t sum = 0;
    // псевдозаголовок: src, dst, zero+proto, tcp length
    uint8_t ph[12];
    wr32(ph, src.v); wr32(ph + 4, dst.v);
    ph[8] = 0; ph[9] = PROTO_TCP;
    wr16(ph + 10, uint16_t(len));
    for (size_t i = 0; i < 12; i += 2) sum += rd16(ph + i);
    const uint8_t* p = tcp;
    size_t n = len;
    while (n > 1) { sum += rd16(p); p += 2; n -= 2; }
    if (n) sum += uint16_t(p[0]) << 8;
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return uint16_t(~sum);
}
inline uint16_t udpChecksum(Ipv4 src, Ipv4 dst, const uint8_t* udp, size_t len) {
    uint32_t sum = 0;
    uint8_t ph[12];
    wr32(ph, src.v); wr32(ph + 4, dst.v);
    ph[8] = 0; ph[9] = PROTO_UDP;
    wr16(ph + 10, uint16_t(len));
    for (size_t i = 0; i < 12; i += 2) sum += rd16(ph + i);
    const uint8_t* p = udp;
    size_t n = len;
    while (n > 1) { sum += rd16(p); p += 2; n -= 2; }
    if (n) sum += uint16_t(p[0]) << 8;
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return uint16_t(~sum); // сырой результат: при проверке корректный пакет даёт 0
}

// для передачи: по RFC 768 нулевая вычисленная сумма передаётся как 0xffff
inline uint16_t udpChecksumTx(Ipv4 src, Ipv4 dst, const uint8_t* udp, size_t len) {
    uint16_t r = udpChecksum(src, dst, udp, len);
    return r ? r : 0xffff;
}

// ---------------- конфигурация стека (как у настоящих ОС) ----------------
struct TcpCfg {
    // как в Linux
    // Explicit overrides are in payload bytes. The Linux server profile has
    // a socket memory budget instead (Linux 6.12, tcp_rmem in the lab VM).
    std::optional<uint32_t> rxWindow=131070u;
    static constexpr uint32_t rmemDefault=128u*1024, rmemMax=6u*1024*1024;
    bool scaling=true,timestamps=true;
    uint16_t mssLocal = 1460;       // MTU 1500 - 40
    uint32_t rtoInitMs = 1000;      // RFC 6298: начальное RTO 1 с
    uint32_t rtoMinMs = 200;        // Linux: 200 мс
    uint32_t rtoMaxMs = 120000;     // Linux: 120 с
    uint32_t delayedAckMs = 40;     // Linux quickack/hold
    uint32_t timeWaitSec = 60;      // 2MSL
    int synRetries = 6;             // Linux: 6 (сдаётся через 127 с)
    int dataRetries = 15;
    uint32_t initialCwndSegs = 10;  // RFC 6928
    bool nagle = true;
    unsigned quickAcks = 16;
    bool sack=true;
    bool ipv6=false;
    bool classicEcn=true;
    bool passiveEcn=false,zeroTimestampOffset=false;
    int ecnMode()const{return classicEcn?(passiveEcn?2:1):0;}
    int timestampMode()const{return timestamps?(zeroTimestampOffset?2:1):0;}
    bool cubic=true,fastConvergence=true;
};

enum class TcpState {
    Closed, Listen, SynSent, SynReceived, Established,
    FinWait1, FinWait2, CloseWait, Closing, LastAck, TimeWait
};

inline const char* tcpStateName(TcpState s) {
    switch (s) {
    case TcpState::Closed: return "CLOSED";
    case TcpState::Listen: return "LISTEN";
    case TcpState::SynSent: return "SYN-SENT";
    case TcpState::SynReceived: return "SYN-RECEIVED";
    case TcpState::Established: return "ESTABLISHED";
    case TcpState::FinWait1: return "FIN-WAIT-1";
    case TcpState::FinWait2: return "FIN-WAIT-2";
    case TcpState::CloseWait: return "CLOSE-WAIT";
    case TcpState::Closing: return "CLOSING";
    case TcpState::LastAck: return "LAST-ACK";
    case TcpState::TimeWait: return "TIME-WAIT";
    }
    return "?";
}

// ---------------- события сокета для приложения ----------------
struct SockEvent {
    enum Kind { Connected, ConnRefused, ConnUnreachable, DataReady, CanSend,
                PeerClosed, Closed, AcceptReady, Reset } kind;
    uint32_t bytes = 0;
};

// один сегмент в очереди передачи (для ретрансляции)
struct TcpSeg {
    uint32_t seq = 0;         // первый байт данных (или SYN/FIN)
    uint32_t len = 0;         // длина данных + SYN/FIN считаются за 1
    uint8_t flags = 0;
    std::vector<uint8_t> data;
    Ns sentAt = 0;            // когда последний раз отправлен
    int retries = 0;
    bool acked = false,resized=false,uniqueTime=true;
    uint32_t pathId=0;
};

// ---------------- TCB: одно соединение ----------------
struct Tcb {
    uint32_t id = 0;
    TcpState state = TcpState::Closed;
    // пара адресов: локальный и удалённый
    Ipv4 localIp, remoteIp;
    uint16_t localPort = 0, remotePort = 0;

    // SND (RFC 9293 3.4)
    uint32_t sndUna = 0;     // старейший неподтверждённый
    uint32_t sndNxt = 0;     // следующий для передачи
    uint32_t sndWnd = 0, maxWnd = 0;     // окно передачи (от партнёра)
    uint32_t iss = 0;        // initial send sequence
    // RCV
    uint32_t rcvNxt = 0;     // следующий ожидаемый
    uint32_t rcvWnd = 0;     // наше окно приёма
    uint32_t irs = 0;        // initial receive sequence

    uint16_t sndMss = 536;   // MSS партнёра (по умолчанию как в RFC — 536)
    uint16_t rcvMss = 1460;  // наш MSS

    // очереди
    std::deque<TcpSeg> unacked;       // отправлено, ждёт ACK
    std::vector<uint8_t> sendBuf;     // данные приложения, ещё не в сегментах
    std::vector<uint8_t> recvBuf;     // принятые данные для приложения
    unsigned quickAcks=0;
    bool noDelay=false;
    bool finQueued = false;           // приложение закрыло запись — FIN в очереди
    bool finSent = false;
    bool sack=false,activeOpen=false,inRecovery=false;
    uint32_t lastOutOfOrder=0,windowSeq=0,windowAck=0;
    bool timestamps=false,scaled=false;
    uint8_t sndShift=0,rcvShift=0;
    uint32_t rcvCapacity=65535,recent=0,tsOffset=0,lastAckSent=0,advertisedEnd=0;
    Ns readSince=0,receiveRtt=0;
    std::optional<Ns> receiveSince=std::nullopt;
    uint32_t readPeak=0,readBytes=0,receiveTarget=0,receiveEcho=0;
    bool tuneReceive=false;
    Ns recentAt=0;
    std::optional<uint32_t> pendingFin;

    // RFC 3168: Echo is sticky until CWR arrives. Signal a reduction on
    // the first following NEW segment and react at most once per flight.
    uint8_t dscp=0; // set per connected stream, independent of ECN negotiation
    bool offeredEcn=false,ecnOk=false,echoCe=false,cwr=false;
    std::optional<uint32_t> reducedUntil;
    uint64_t marked=0,reductions=0;
    uint64_t freshBytes=0,repeatedBytes=0,repeatedSegments=0;

    // таймеры (в нс виртуального времени, 0 = неактивен)
    Ns rtoDeadline = 0;
    Ns delayedAckDeadline = 0;
    Ns timeWaitDeadline = 0;
    Ns retireDeadline = 0, finWaitDeadline = 0;
    Ns zeroProbeDeadline = 0,probeInterval=0,swsDeadline=0;
    Ns ecnDeadline=0,ecnBackoff=0;

    // RTO по RFC 6298
    double srtt = -1;        // сглаженное RTT (мс)
    double rttvar = 0;
    double rto = 1000;       // текущее RTO в мс
    int synRetries = 0;
    int dataRetries = 0;

    // Congestion control and flow-control windows are measured in bytes.
    bool usesCubic=false;
    Cubic cubic;
    Ns sample=0,lastFresh=0;
    uint32_t peakCwnd=0,cuts=0;
    uint32_t cwnd = 0;
    uint32_t ssthresh = 65535;
    int dupAcks = 0;
    bool timedOut=false,sackRecovery=false;
    uint32_t highRxt=0,rescue=0,limited=0;
    uint32_t recover = 0;    // fast recovery: точка выхода

    // внеочередная сборка: сегменты вне порядка (seq -> данные)
    std::map<uint32_t, std::vector<uint8_t>> oooSegs;

    // события для приложения
    std::deque<SockEvent> events;
    bool appClosed = false;
};

// Dynamic ports for a simulated OS. Each transport has a reproducible
// stream, independent of discovery order elsewhere in the topology. A new
// start and an odd stride cover all 2^14 candidates even with many binds.
// This is simulation state, never a source of secrets or real socket IDs.
struct ClientPorts {
    static constexpr unsigned first=49152,count=16384;
    uint32_t state=0;
    void seed(Mac mac,uint32_t salt,Ns time){
        if(state)return;
        uint32_t s=salt^uint32_t(time)^uint32_t(time>>32);
        for(auto byte:mac.b)s=(s^byte)*16777619u;
        state=s?s:1;
    }
    template<class InUse> uint16_t choose(InUse used){
        if(!state)state=1;
        state^=state<<13;state^=state>>17;state^=state<<5;
        unsigned offset=state>>16,step=(state&0xffff)|1;
        for(unsigned i=0;i<count;++i,offset+=step){
            auto port=uint16_t(first+offset%count);
            if(!used(port))return port;
        }
        return 0;
    }
};

// ---------------- TCP-стек устройства ----------------
class TcpStack {
public:
    TcpCfg cfg;
    // Both families share a host's handshake policy. A stack can restrict
    // its local capabilities further, e.g. IPv6 without ECN support.
    const TcpCfg* hostOptions=nullptr;
    TcpCfg options()const{
        auto result=cfg;
        if(hostOptions){
            result.classicEcn=cfg.classicEcn&&hostOptions->classicEcn;
            result.passiveEcn=cfg.passiveEcn||hostOptions->passiveEcn;
            result.sack=cfg.sack&&hostOptions->sack;
            result.timestamps=cfg.timestamps&&hostOptions->timestamps;
            result.scaling=cfg.scaling&&hostOptions->scaling;
            result.zeroTimestampOffset=cfg.zeroTimestampOffset||hostOptions->zeroTimestampOffset;
        }
        return result;
    }
    std::map<uint32_t, Tcb> conns;
    std::map<uint16_t, bool> listeners; // порт -> слушается
    uint32_t nextConnId = 1;
    uint32_t isnCounter = 0;
    ClientPorts clientPorts;

    // статистика, как ss -s
    uint64_t segsOut = 0, segsIn = 0, retransmitted = 0, rstSent = 0;

    // отправка сегмента вниз по стеку: (dst, payload tcp с данными)
    std::function<void(Ipv4 dst, Ipv4 srcIp, const std::vector<uint8_t>&,ecn::Code,uint8_t)> output;
    std::function<Ns()> now;
    std::function<unsigned(Ipv4,Ipv4)> routeMtu;
    std::function<uint32_t(Ipv4,Ipv4)> identifyPath;
    std::function<void(Ipv4,Ipv4,uint32_t)> confirmPath;
    // The transport demultiplexer needs only stable endpoint identities.
    // A native IPv6 socket table supplies its own pseudo-header function.
    std::function<uint16_t(Ipv4,Ipv4,const uint8_t*,size_t)> pseudo;
    uint16_t checksum(Ipv4 src,Ipv4 dst,const uint8_t* data,size_t n)const{
        return pseudo?pseudo(src,dst,data,n):tcpChecksum(src,dst,data,n);
    }
    unsigned fixedHeaders()const{return cfg.ipv6?60:40;}
    uint16_t defaultMss()const{return cfg.ipv6?1220:536;}
    struct Path {unsigned mtu;Ns expires;};
    std::map<std::pair<Ipv4,Ipv4>,Path> paths;
    uint64_t mtuUpdates=0,fastRetransmits=0,timeouts=0,partialAcks=0,sacked=0,outOfOrder=0;
    uint64_t challengeAcks=0,zeroProbes=0;
    uint64_t ecnMarks=0,ecnReductions=0,ecnFallbacks=0;
    uint64_t pawsDrops=0,missingTimestamp=0,timestampSamples=0;
    #include "TcpOptions.inc"
    unsigned interfaceMss(Ipv4 local,Ipv4 remote)const{
        unsigned mtu=routeMtu?routeMtu(local,remote):1500;
        return std::clamp(std::min<unsigned>(cfg.mssLocal,std::max(cfg.ipv6?1280u:68u,mtu)-fixedHeaders()),1u,65535u-fixedHeaders());
    }
    uint16_t effective(Tcb& t,uint16_t advertised){
        auto limit=interfaceMss(t.localIp,t.remoteIp);
        auto it=paths.find({t.localIp,t.remoteIp});
        if(it!=paths.end()){
            if(now&&it->second.expires<=now())paths.erase(it);
            else limit=std::min(limit,it->second.mtu-fixedHeaders());
        }
        // RFC 6691. Advertise the MSS without options, subtract their
        // actual padded length from the data in each outgoing segment.
        unsigned base=std::clamp<unsigned>(advertised,1u,limit);
        return uint16_t(t.timestamps?(base>12?base-12:1):base);
    }
    // RFC 1191. Check the original tuple and sequence against outstanding
    // data before accepting a smaller MTU. Never infer an increase from ICMP.
    bool tooBig(Ipv4 local,const uint8_t* q,size_t n,unsigned hint){
        auto ip=Ipv4Hdr::parse(q,n);
        if(!now||!ip||ip->proto!=6||ip->src!=local||!(ip->flagsFrag&0x4000)||
           (ip->flagsFrag&0x3fff)||ip->totalLen<=40||n<28)return false;
        if(!hint){
            for(unsigned point:{65535,32000,17914,8166,4352,2002,1492,1006,508,296,68})
                if(point<ip->totalLen){hint=point;break;}
        }
        if(hint<68||hint>=ip->totalLen)return false;
        return !cfg.ipv6&&reducePath(local,ip->dst,q+20,ip->totalLen,hint);
    }
    // RFC 8201: IPv6 Packet Too Big carries the original source, destination,
    // TCP ports and sequence, just like RFC 1191 with a different IP header.
    bool reducePath(Ipv4 local,Ipv4 remote,const uint8_t* tcp,unsigned original,unsigned hint){
        if(!now||hint<(cfg.ipv6?1280u:68u)||hint>=original||!tcp)return false;
        const auto seq=rd32(tcp+4);
        for(auto& [id,t]:conns){
            const auto headers=fixedHeaders()+(t.timestamps?12u:0u);
            if(t.state==TcpState::Closed||t.unacked.empty()||t.localIp!=local||t.remoteIp!=remote||
               t.localPort!=rd16(tcp)||t.remotePort!=rd16(tcp+2)||!seqLe(t.sndUna,seq)||!seqLt(seq,t.sndNxt)||
               hint>=unsigned(t.sndMss)+headers)continue;
            bool matched=false;
            for(auto& seg:t.unacked)if(seg.seq==seq&&seg.data.size()+headers==original){matched=true;break;}
            if(!matched)continue;
            if(paths.size()>=256&&!paths.count({t.localIp,t.remoteIp}))paths.erase(paths.begin());
            paths[{t.localIp,t.remoteIp}]={hint,now()+600*SEC};
            ++mtuUpdates;
            resizeFlight(t,uint16_t(hint-headers));
            return true;
        }
        return false;
    }
    void resizeFlight(Tcb& t,uint16_t mss){
        if(t.usesCubic)t.cubic.resize(t.sndMss,mss);
        t.sndMss=mss;
        std::deque<TcpSeg> smaller;
        for(auto& old:t.unacked){
            if(old.data.size()<=mss||old.acked){smaller.push_back(std::move(old));continue;}
            for(size_t off=0;off<old.data.size();off+=mss){
                auto n=std::min<size_t>(mss,old.data.size()-off);
                TcpSeg seg;seg.seq=old.seq+uint32_t(off);seg.len=uint32_t(n);
                seg.flags=old.flags;
                if(off+n<old.data.size())seg.flags&=~TCP_PSH;
                seg.data.assign(old.data.begin()+off,old.data.begin()+off+n);
                seg.sentAt=now();seg.retries=old.retries+1;seg.resized=true;
                seg.uniqueTime=tsAt(t,old.sentAt)!=tsAt(t,seg.sentAt);
                smaller.push_back(std::move(seg));
            }
        }
        t.unacked=std::move(smaller);
        // PMTU discovery does not imply congestion. Keep the byte window
        // and retransmit only segments that exceeded the newly learned MTU.
        for(auto& seg:t.unacked)if(seg.resized){
            seg.resized=false;
            buildAndSend(t,seg.flags,seg.data.data(),seg.data.size(),seg.seq);++retransmitted;
        }
        t.rtoDeadline=0;armRto(t);
    }
    #include "TcpRecovery.inc"
    bool recordSacks(Tcb& t,const TcpHdr& h){
        if(!t.sack)return false;
        bool fresh=false;
        for(auto [left,right]:h.sacks()){
            if(!seqGt(left,h.ack)||seqGt(right,t.sndNxt))continue;
            for(auto& seg:t.unacked){
                if(!seg.acked&&seqGe(seg.seq,left)&&seqLe(seg.seq+seg.len,right)){
                    seg.acked=true;++sacked;fresh=true;
                }
            }
        }
        return fresh;
    }
    void handshakeRtt(Tcb& t){
        if(!t.unacked.empty()&&t.unacked.front().retries&&t.rto<3000)t.rto=3000;
        ackUnacked(t,t.sndNxt);t.rtoDeadline=0;
    }

    std::function<void(Ns)> wakeAt;
    // A socket owns its application callback. Never poll all clients every tick.
    // Copy before invocation so a terminal callback can unsubscribe itself.
    std::map<uint32_t,std::function<void()>> callbacks;
    void notifyReady(uint32_t id){
        auto it=callbacks.find(id);
        if(it!=callbacks.end()){
            auto run=it->second;
            run();
        }
    }
    std::function<void(const std::string&)> dbg; // трассировка для отладки

    // сгенерировать ISN — в жизни криптослучайный; у нас детерминированный генератор
    uint32_t genIsn() {
        // RFC 6528-подобная монотонно растущая составляющая + счётчик
        isnCounter = isnCounter * 1103515245 + 12345;
        return isnCounter ^ uint32_t(now ? now() / 4000 : 0);
    }

    // ---- API сокетов (вызывают приложения) ----

    bool listen(uint16_t port) {
        if (listeners.count(port)) return false;
        listeners[port] = true;
        return true;
    }
    void unlisten(uint16_t port,bool finishClosing=false) {
        if(!listeners.erase(port))return;
        for(auto& [id,t]:conns)if(t.localPort==port&&t.state!=TcpState::TimeWait&&!(finishClosing&&t.appClosed))abortConn(id);
    }

    // активное открытие соединения (connect)
    uint32_t connect(Ipv4 srcIp, Ipv4 dstIp, uint16_t dstPort, uint16_t srcPort = 0) {
        if (srcPort == 0) srcPort = nextEphemeralPort();
        if(!srcPort||!dstPort)return 0;
        for(auto& [key,conn]:conns)if(conn.state!=TcpState::Closed&&conn.localIp==srcIp&&
            conn.remoteIp==dstIp&&conn.localPort==srcPort&&conn.remotePort==dstPort)return 0;
        Tcb t;
        setAlgorithm(t,cfg.cubic);
        t.id = nextConnId++;
        t.state = TcpState::SynSent;t.activeOpen=true;
        t.offeredEcn=options().ecnMode()==1;
        t.localIp = srcIp; t.remoteIp = dstIp;
        t.localPort = srcPort; t.remotePort = dstPort;
        t.iss = genIsn();
        t.sndUna = t.iss;
        t.sndNxt = t.iss + 1;   // SYN занимает один номер
        t.rcvMss = uint16_t(interfaceMss(t.localIp,t.remoteIp));
        offerExtensions(t);
        initialWindow(t);
        t.cwnd = cfg.initialCwndSegs * t.sndMss;
        t.rto = cfg.rtoInitMs;
        // SYN-сегмент в очередь неподтверждённых
        TcpSeg syn;
        syn.seq = t.iss; syn.len = 1; syn.flags = TCP_SYN;
        unackedPush(t, syn);
        conns[t.id] = t;
        sendSyn(conns[t.id]);
        armRto(conns[t.id]);
        return t.id;
    }

    void unackedPush(Tcb& t, TcpSeg& seg) {
        seg.sentAt = now ? now() : 0;
        if(identifyPath)seg.pathId=identifyPath(t.localIp,t.remoteIp);
        t.unacked.push_back(seg);
    }

    void confirmProgress(const Tcb& t)const{
        if(!confirmPath||t.unacked.empty())return;
        const auto& first=t.unacked.front();
        if(first.pathId&&!first.retries&&!first.resized)
            confirmPath(t.localIp,t.remoteIp,first.pathId);
    }

    uint16_t nextEphemeralPort() {
        return clientPorts.choose([&](uint16_t port){return portInUse(port);});
    }
    bool portInUse(uint16_t port) {
        for (auto& [id, t] : conns)
            if (t.localPort == port && t.state != TcpState::Closed) return true;
        return listeners.count(port) > 0;
    }

    // ---- формирование и передача сегментов ----

    void buildAndSend(Tcb& t, uint8_t flags, const uint8_t* data, size_t len, uint32_t seq,bool freshData=false) {
        TcpHdr h;
        h.sport = t.localPort; h.dport = t.remotePort;
        h.seq = seq;
        h.ack = t.rcvNxt;
        h.flags = flags | TCP_ACK;
        if (t.state == TcpState::SynSent) h.flags = flags; // первый SYN без ACK
        if(len){
            if(freshData)t.freshBytes+=len;
            else{t.repeatedBytes+=len;++t.repeatedSegments;}
        }
        auto code=ecn::NotEct;
        if(flags&TCP_SYN){
            if(t.state==TcpState::SynSent&&t.offeredEcn)h.flags|=TCP_ECN;
            if(t.state==TcpState::SynReceived&&t.ecnOk)h.flags|=TCP_ECE;
        }else if(t.ecnOk){
            if(t.echoCe&&(h.flags&TCP_ACK))h.flags|=TCP_ECE;
            if(len&&freshData){
                code=ecn::Ect0;
                if(t.cwr){h.flags|=TCP_CWR;t.cwr=false;}
            }
        }
        writeExtensions(t,h);
        if(!(flags&TCP_SYN)&&!len&&flags==TCP_ACK&&t.sack&&!t.oooSegs.empty()){
            std::vector<TcpHdr::Sack> ranges;
            for(auto& [left,part]:t.oooSegs){
                auto right=left+uint32_t(part.size());
                if(seqGe(t.lastOutOfOrder,left)&&seqLt(t.lastOutOfOrder,right))
                    ranges.insert(ranges.begin(),{left,right});
                else if(ranges.size()<4)ranges.emplace_back(left,right);
            }
            if(t.timestamps&&ranges.size()>3)ranges.resize(3);
            auto option=TcpHdr::sackOptions(std::move(ranges));
            h.options.insert(h.options.end(),option.begin(),option.end());
        }

        size_t hdrLen = h.headerLen();
        std::vector<uint8_t> seg(hdrLen + len);
        h.write(seg.data());
        if (len) std::copy(data, data + len, seg.data() + hdrLen);
        wr16(seg.data() + 16, 0);
        wr16(seg.data() + 16, checksum(t.localIp,t.remoteIp,seg.data(),seg.size()));
        segsOut++;
        if (dbg) dbg("seg OUT: seq=" + std::to_string(seq) + " len=" + std::to_string(len) +
                     " flags=" + std::to_string((int)h.flags));
        if (output) output(t.remoteIp, t.localIp, seg, code,t.dscp);
    }

    void sendSyn(Tcb& t) {
        buildAndSend(t, TCP_SYN, nullptr, 0, t.iss);
    }

    void sendAck(Tcb& t) {
        buildAndSend(t, TCP_ACK, nullptr, 0, t.sndNxt);
    }

    void sendRst(Ipv4 srcIp, Ipv4 dstIp, uint16_t sport, uint16_t dport,
                 uint32_t seq, uint32_t ack, bool withAck) {
        TcpHdr h;
        h.sport = sport; h.dport = dport;
        h.seq = seq; h.ack = ack;
        h.flags = TCP_RST | (withAck ? TCP_ACK : 0);
        h.window = 0;
        std::vector<uint8_t> seg(h.headerLen());
        h.write(seg.data());
        wr16(seg.data() + 16, 0);
        wr16(seg.data() + 16, checksum(srcIp,dstIp,seg.data(),seg.size()));
        rstSent++;
        if (output) output(dstIp, srcIp, seg, ecn::NotEct,0);
    }

    // передача данных из буфера с учётом окна и Nagle
    void pushData(Tcb& t) {
        const auto instant=now?now():0;
        // RFC 3168 §6.1.2. At the one-MSS limit a further CE requires
        // a timer. Only new data waits, ACKs and loss repairs still flow.
        if(t.ecnDeadline>instant&&!t.timedOut&&!t.inRecovery)return;
        if(t.ecnDeadline)t.ecnDeadline=0;
        if(!t.ecnBackoff&&!t.sendBuf.empty()&&t.freshBytes&&t.sndNxt==t.sndUna&&instant>t.lastFresh&&
           instant-t.lastFresh>Ns(t.rto*MS)){
            // RFC 5681 §4.1. The peer may have sent data during our idle time.
            t.cwnd=std::min(t.cwnd,cfg.initialCwndSegs*t.sndMss);
            if(t.usesCubic)t.cubic.restart();
        }
        const bool restoring=t.timedOut||(t.inRecovery&&t.sackRecovery);
        bool writable=t.state==TcpState::Established||t.state==TcpState::CloseWait;
        if(!restoring&&!writable)return;
        while (restoring || !t.sendBuf.empty() || (t.finQueued && !t.finSent)) {
            uint32_t inFlight = t.sndNxt - t.sndUna;
            uint32_t usableWnd = t.sndWnd > inFlight ? t.sndWnd - inFlight : 0;
            uint32_t limit=t.cwnd;
            bool limited=!t.inRecovery&&!t.timedOut&&t.dupAcks>0&&t.dupAcks<3;
            if(limited)limit+=uint32_t(t.dupAcks)*t.sndMss;
            auto score=restoring?(t.timedOut?timeoutFlight(t):scoreboard(t)):Score{};
            auto pipe=restoring?score.pipe:inFlight;
            uint32_t cwndLeft=limit>pipe?limit-pipe:0;
            uint32_t canSend = std::min(usableWnd, cwndLeft);
            if (t.sndWnd == 0) {
                t.swsDeadline=0;
                if (!t.zeroProbeDeadline && now) {
                    t.probeInterval=Ns(t.rto*1'000'000);
                    t.zeroProbeDeadline=now()+t.probeInterval;
                    if(wakeAt)wakeAt(t.zeroProbeDeadline);
                }
                break;
            }

            if(restoring){
                if(!t.timedOut&&cwndLeft<t.sndMss)break;
                bool fresh=writable&&!t.sendBuf.empty()&&canSend&&
                    (!cfg.nagle||t.noDelay||!inFlight||t.finQueued||(canSend>=t.sndMss&&t.sendBuf.size()>=t.sndMss));
                if(repair(t,score,cwndLeft,fresh))continue;
                if(!writable||score.lost)break;
            }
            if (t.sendBuf.empty()) {
                // только FIN
                if (t.finQueued && !t.finSent && canSend > 0) {
                    TcpSeg fin;
                    fin.seq = t.sndNxt; fin.len = 1; fin.flags = TCP_FIN | TCP_ACK;
                    unackedPush(t,fin);
                    buildAndSend(t, TCP_FIN, nullptr, 0, t.sndNxt);
                    t.sndNxt += 1;
                    t.finSent=true;
                    t.state=t.state==TcpState::CloseWait?TcpState::LastAck:TcpState::FinWait1;
                    armRto(t);
                    continue;
                }
                break;
            }
            if (canSend == 0) break;
            size_t chunk = std::min<size_t>({t.sendBuf.size(), (size_t)canSend, (size_t)t.sndMss});
            // Nagle: не отправлять короткий сегмент, если есть неподтверждённые данные
            if (cfg.nagle && !t.noDelay && chunk < t.sndMss && inFlight > 0 && !t.finQueued)
                break;
            if(!restoring&&smallWindow(t,usableWnd))break;
            t.swsDeadline=0;
            TcpSeg seg;
            seg.seq = t.sndNxt;
            seg.len = uint32_t(chunk);
            if(limited)t.limited+=seg.len;
            seg.flags = TCP_ACK | TCP_PSH;
            seg.data.assign(t.sendBuf.begin(), t.sendBuf.begin() + chunk);
            t.lastFresh=instant;
            seg.sentAt=instant;
            if(identifyPath)seg.pathId=identifyPath(t.localIp,t.remoteIp);
            buildAndSend(t, seg.flags, seg.data.data(), chunk, seg.seq, true);
            t.unacked.push_back(std::move(seg));
            t.sendBuf.erase(t.sendBuf.begin(), t.sendBuf.begin() + chunk);
            t.sndNxt += uint32_t(chunk);
            armRto(t);
        }
        if(t.usesCubic){
            const auto flight=t.sndNxt-t.sndUna;
            // Nagle can leave less than one MSS of the window unused.
            const bool busy=flight&&t.sndWnd>=t.cwnd&&
                (flight>=t.cwnd||(flight+t.sndMss>t.cwnd&&!t.sendBuf.empty()));
            t.cubic.clock(instant,busy);
        }
        t.peakCwnd=std::max(t.peakCwnd,t.cwnd);
    }
    void setAlgorithm(Tcb& t,bool cubic){
        t.usesCubic=cubic;t.cubic={};t.cubic.fast=cfg.fastConvergence;
        t.ssthresh=cubic?Cubic::ceiling:65535;
    }
    bool mark(uint32_t connId,unsigned dscp){
        auto it=conns.find(connId);
        if(it==conns.end()||dscp>=64)return false;
        it->second.dscp=uint8_t(dscp);return true;
    }
    bool algorithm(uint32_t connId,bool cubic){
        auto it=conns.find(connId);
        if(it==conns.end()||it->second.freshBytes)return false;
        setAlgorithm(it->second,cubic);
        return true;
    }
    // приложение пишет данные в сокет
    bool send(uint32_t connId, const uint8_t* data, size_t len) {
        auto it = conns.find(connId);
        if (it == conns.end()) return false;
        Tcb& t = it->second;
        if (t.appClosed || (t.state != TcpState::Established && t.state != TcpState::CloseWait))
            return false;
        if(!len)return true;
        if(!data)return false;
        t.sendBuf.insert(t.sendBuf.end(), data, data + len);
        pushData(t);
        return true;
    }

    bool noDelay(uint32_t connId,bool enable=true){
        auto it=conns.find(connId);
        if(it==conns.end())return false;
        it->second.noDelay=enable;
        if(enable&&!it->second.sendBuf.empty())pushData(it->second);
        return true;
    }
    // приложение читает принятые данные
    std::vector<uint8_t> recv(uint32_t connId, size_t maxLen) {
        auto it = conns.find(connId);
        if (it == conns.end()) return {};
        Tcb& t = it->second;
        size_t n = std::min(maxLen, t.recvBuf.size());
        std::vector<uint8_t> out(t.recvBuf.begin(), t.recvBuf.begin() + n);
        t.recvBuf.erase(t.recvBuf.begin(), t.recvBuf.begin() + n);
        if (n && t.state!=TcpState::Closed && t.state!=TcpState::TimeWait){
            receiveSample(t,uint32_t(n));
            replenish(t);
        }
        return out;
    }

    // Give a slow reader time to collect its final event. A detached
    // application cannot leave a permanent CLOSED entry in an idle stack.
    void finish(Tcb& t, SockEvent::Kind reason) {
        if(t.state==TcpState::Closed)return;
        t.state=TcpState::Closed;
        t.ecnDeadline=t.ecnBackoff=t.rtoDeadline=t.swsDeadline=t.zeroProbeDeadline=t.delayedAckDeadline=t.timeWaitDeadline=t.finWaitDeadline=0;
        t.events.push_back({reason,0});
        t.retireDeadline=(now?now():0)+2*SEC;
        if(wakeAt)wakeAt(t.retireDeadline);
    }

    // graceful close: FIN после отправки остатка
    void closeConn(uint32_t connId) {
        auto it = conns.find(connId);
        if (it == conns.end()) return;
        Tcb& t = it->second;
        t.appClosed = true;
        switch (t.state) {
        case TcpState::Listen: case TcpState::SynSent:
            finish(t,SockEvent::Closed);
            break;
        case TcpState::Established:
        case TcpState::CloseWait:
            // Remain able to send buffered bytes while flow control blocks
            // the FIN. pushData transitions state only when it emits the FIN.
            t.finQueued = true;
            pushData(t);
            break;
        default: break;
        }
    }

    // abort: RST немедленно (RFC 9293 3.5.3)
    void abortConn(uint32_t connId) {
        auto it = conns.find(connId);
        if (it == conns.end()) return;
        Tcb& t = it->second;
        if (t.state != TcpState::Closed && t.state != TcpState::Listen) {
            buildAndSend(t, TCP_RST, nullptr, 0, t.sndNxt);
        }
        finish(t,SockEvent::Closed);
    }

    // ---- RTO-таймер (RFC 6298) ----
    void armRto(Tcb& t) {
        if (t.unacked.empty()) { t.rtoDeadline = 0; return; }
        if(t.rtoDeadline)return;
        Ns base = now ? now() : 0;
        t.rtoDeadline = base + Ns(t.rto * 1'000'000);
        if(wakeAt)wakeAt(t.rtoDeadline);
    }

    // ---- входящий сегмент: демультиплексирование ----
    // вызывается из IP-стека; возвращает true если сегмент принят стеком
    bool input(Ipv4 srcIp, Ipv4 dstIp, const uint8_t* p, size_t len,ecn::Code code=ecn::NotEct,bool finishOnly=false) {
        auto h = TcpHdr::parse(p, len);
        if(!h||!h->sport||!h->dport||(h->flags&TCP_SYN&&h->flags&TCP_FIN))return false;
        // контрольная сумма — как в жизни, битые молча роняем
        if (checksum(srcIp,dstIp,p,len) != 0) return false;
        size_t hdrLen = h->headerLen();
        const uint8_t* data = p + hdrLen;
        size_t dataLen = len - hdrLen;

        // найти соединение по паре (адреса+порты)
        Tcb* t = nullptr;
        for (auto& [id, c] : conns) {
            if (c.localPort == h->dport && c.remotePort == h->sport &&
                c.remoteIp == srcIp && c.localIp == dstIp &&
                c.state != TcpState::Closed) {
                t = &c; break;
            }
        }

        if(finishOnly&&(!t||!t->appClosed||(h->flags&TCP_SYN)))return false;
        segsIn++;
        if (!t) {
            // нет соединения — может быть SYN к слушающему сокету
            if ((h->flags & TCP_SYN) && !(h->flags & (TCP_ACK|TCP_RST)) && listeners.count(h->dport)) {
                // RFC 9293: если пришёл ACK — он не может быть SYN'ом к listen
                passiveOpen(srcIp, dstIp, *h);
                return true;
            }
            // RFC 9293 3.5.1: сегмент несуществующему соединению -> RST
            if (!(h->flags & TCP_RST)) {
                if (h->flags & TCP_ACK)
                    sendRst(dstIp, srcIp, h->dport, h->sport, h->ack, 0, false);
                else
                    sendRst(dstIp, srcIp, h->dport, h->sport, 0, h->seq + dataLen + ((h->flags & TCP_SYN) ? 1 : 0) + ((h->flags & TCP_FIN) ? 1 : 0), true);
            }
            return true;
        }
        processSegment(*t, *h, data, dataLen,code);
        if(!t->events.empty())notifyReady(t->id);
        return true;
    }

    // пассивное открытие: SYN к слушающему порту -> SYN-RECEIVED
    void passiveOpen(Ipv4 srcIp, Ipv4 dstIp, const TcpHdr& h) {
        Tcb t;
        setAlgorithm(t,cfg.cubic);
        t.id = nextConnId++;
        t.state = TcpState::SynReceived;
        t.ecnOk=options().classicEcn&&(h.flags&TCP_ECN)==TCP_ECN;
        t.localIp = dstIp; t.remoteIp = srcIp;
        t.localPort = h.dport; t.remotePort = h.sport;
        t.iss = genIsn();
        t.sndUna = t.iss;
        t.sndNxt = t.iss + 1;
        t.irs = h.seq;
        t.rcvNxt = h.seq + 1;
        t.rcvMss = uint16_t(interfaceMss(t.localIp,t.remoteIp));
        offerExtensions(t);
        negotiateExtensions(t,h);
        initialWindow(t);
        t.sndMss=effective(t,h.mssOption().value_or(defaultMss()));
        t.sndWnd=t.maxWnd=h.window;
        t.windowSeq=h.seq;
        t.cwnd = cfg.initialCwndSegs * t.sndMss;
        t.rto = cfg.rtoInitMs;
        TcpSeg synack;
        synack.seq = t.iss; synack.len = 1; synack.flags = TCP_SYN | TCP_ACK;
        unackedPush(t,synack);
        conns[t.id] = t;
        Tcb& ref = conns[t.id];
        buildAndSend(ref, TCP_SYN, nullptr, 0, ref.iss);
        armRto(ref);
    }

    // ---------------- главный автомат состояний ----------------
    void processSegment(Tcb& t, const TcpHdr& h, const uint8_t* data, size_t dataLen,ecn::Code code=ecn::NotEct) {
        bool ack = (h.flags & TCP_ACK) != 0;
        bool syn = (h.flags & TCP_SYN) != 0;
        bool fin = (h.flags & TCP_FIN) != 0;
        bool rst = (h.flags & TCP_RST) != 0;
        uint32_t segEnd = h.seq + uint32_t(dataLen) + (syn ? 1 : 0) + (fin ? 1 : 0);

        // --- проверка приемлемости сегмента (RFC 9293 3.5.4.1) ---
        if (t.state != TcpState::SynSent && t.state != TcpState::SynReceived) {
            bool acceptable;
            if (segEnd==h.seq && t.rcvWnd == 0)
                acceptable = h.seq == t.rcvNxt;
            else if (segEnd==h.seq)
                acceptable = seqLe(t.rcvNxt, h.seq) && seqLt(h.seq, t.rcvNxt + t.rcvWnd);
            else if (t.rcvWnd == 0)
                acceptable = false;
            else
                acceptable = (seqLe(t.rcvNxt, h.seq) && seqLt(h.seq, t.rcvNxt + t.rcvWnd)) ||
                             (seqLe(t.rcvNxt, segEnd - 1) && seqLt(segEnd - 1, t.rcvNxt + t.rcvWnd));
            if(!acceptable&&rst)return;
            if (!acceptable && !rst) {
                if(fin&&t.state==TcpState::TimeWait&&segEnd==t.rcvNxt)enterTimeWait(t);
                sendAck(t); // challenge ACK (RFC 5961 — упрощённо)
                return;
            }
        }

        if(!acceptTimestamp(t,h))return;
        // --- RST: разрыв по правилам RFC 9293 3.5.3.1 ---
        if (rst) {
            if (t.state == TcpState::SynSent) {
                if (ack && h.ack == t.sndNxt) {
                    finish(t,SockEvent::ConnRefused);
                }
                return;
            }
            if(h.seq==t.rcvNxt)finish(t,SockEvent::Reset);
            else if(seqGe(h.seq,t.rcvNxt)&&seqLt(h.seq,t.rcvNxt+t.rcvWnd)){
                ++challengeAcks;sendAck(t);
            }
            return;
        }
        if(t.state==TcpState::SynSent&&!ack){
            if(!syn)return;
            // Both active opens crossed on the wire. Reuse the original ISN.
            t.state=TcpState::SynReceived;t.irs=h.seq;t.rcvNxt=h.seq+1;
            negotiateExtensions(t,h);
            t.ecnOk=t.offeredEcn&&(h.flags&TCP_ECN)==TCP_ECN;
            t.sndMss=effective(t,h.mssOption().value_or(defaultMss()));
            t.cwnd=cfg.initialCwndSegs*t.sndMss;
            if(!t.unacked.empty())t.unacked.front().flags=TCP_SYN|TCP_ACK;
            buildAndSend(t,TCP_SYN,nullptr,0,t.iss);return;
        }
        if(t.state==TcpState::SynReceived){
            if(syn&&!ack&&h.seq==t.irs){
                if((h.flags&TCP_ECN)!=TCP_ECN)t.ecnOk=false;
                retransmitUnacked(t);return;
            }
            if((syn&&(!t.activeOpen||h.seq!=t.irs))||(!syn&&h.seq!=t.rcvNxt)){
                sendAck(t);return;
            }
        }
        if(!ack&&!syn)return;
        // --- SYN в установленном — ошибка, по RFC шлём challenge ACK ---
        if (syn && t.state != TcpState::SynReceived && t.state != TcpState::SynSent) {
            sendAck(t);
            return;
        }

        // A data packet that both confirms a previous reduction and carries
        // a new CE must leave ECE asserted. Never trust an out-of-window ACK.
        if(t.ecnOk&&!syn&&ack&&dataLen&&seqLe(h.ack,t.sndNxt)){
            if(h.flags&TCP_CWR)t.echoCe=false;
            if(code==ecn::Ce){t.echoCe=true;++t.marked;++ecnMarks;}
        }
        // --- обработка ACK ---
        if (ack) {
            if (t.state == TcpState::SynSent) {
                // ожидаем ACK нашего SYN: SND.UNA <= SEG.ACK <= SND.NXT
                if (h.ack==t.sndNxt) {
                    if (syn) {
                        // SYN-ACK: handshake завершён
                        negotiateExtensions(t,h);
                        t.ecnOk=t.offeredEcn&&(h.flags&TCP_ECN)==TCP_ECE;
                        t.sndUna = h.ack;
                        confirmProgress(t);
                        t.irs = h.seq;
                        t.rcvNxt = h.seq + 1;
                        t.sndWnd = t.maxWnd = h.window;
                        t.sndMss=effective(t,h.mssOption().value_or(defaultMss()));
                        t.windowSeq=h.seq;t.windowAck=h.ack;
                        t.cwnd = cfg.initialCwndSegs * t.sndMss;
                        handshakeRtt(t);
                        t.state = TcpState::Established;
                        startReceive(t);
                        t.events.push_back({SockEvent::Connected, 0});
                        sendAck(t);
                        pushData(t);
                        return;
                    }
                } else if (!rst) {
                    // неверный ACK на SYN — RST (RFC 9293)
                    sendRst(t.localIp, t.remoteIp, t.localPort, t.remotePort, h.ack, 0, false);
                    return;
                }
            } else if (t.state == TcpState::SynReceived) {
                if (h.ack==t.sndNxt) {
                    if(syn&&(h.flags&TCP_ECN)!=TCP_ECE)t.ecnOk=false;
                    t.sndUna = h.ack;
                    confirmProgress(t);
                    t.sndWnd = uint32_t(h.window)<<(syn?0:t.sndShift);
                    t.maxWnd=std::max(t.maxWnd,t.sndWnd);
                    t.windowSeq=h.seq;t.windowAck=h.ack;handshakeRtt(t);
                    t.state = TcpState::Established;
                    startReceive(t);
                    t.events.push_back({t.activeOpen?SockEvent::Connected:SockEvent::AcceptReady,0});
                    if(syn)sendAck(t);
                    pushData(t);
                } else {
                    sendRst(t.localIp, t.remoteIp, t.localPort, t.remotePort, h.ack, 0, false);
                    return;
                }
            } else {
                // установленные состояния: обработка подтверждения
                if (seqLe(t.sndUna, h.ack) && seqLe(h.ack, t.sndNxt)) {
                    bool newAck = seqGt(h.ack, t.sndUna);
                    if(t.reducedUntil&&seqGt(h.ack,*t.reducedUntil))t.reducedUntil.reset();
                    const bool feedback=t.ecnOk&&(h.flags&TCP_ECE);
                    if(feedback&&!t.inRecovery&&!t.reducedUntil&&t.sndNxt!=t.sndUna){
                        // Treat congestion without a loss as a single window
                        // reduction, without a retransmission (RFC 3168 §6.1.2).
                        auto flight=t.sndNxt-t.sndUna;++t.cuts;
                        if(t.cwnd<=t.sndMss){
                            t.ecnBackoff=t.ecnBackoff?std::min(t.ecnBackoff*2,cfg.rtoMaxMs*MS):Ns(t.rto*MS);
                            t.ecnDeadline=(now?now():0)+t.ecnBackoff;
                            if(wakeAt)wakeAt(t.ecnDeadline);
                        }
                        if(t.usesCubic){
                            auto reduced=t.cubic.decrease(t.cwnd,flight,t.sndMss);
                            t.ssthresh=std::max<uint32_t>(2*t.sndMss,reduced);
                            t.cwnd=std::max<uint32_t>(t.sndMss,reduced);
                            if(t.cwnd>=t.ssthresh)t.cubic.begin(t.cwnd,t.sndMss,now?now():0);
                        }else{
                            t.ssthresh=std::max<uint32_t>(2*t.sndMss,flight/2);
                            t.cwnd=std::max<uint32_t>(t.sndMss,std::min(t.cwnd/2,t.ssthresh));
                        }
                        t.reducedUntil=t.sndNxt;t.cwr=true;++t.reductions;++ecnReductions;
                    }
                    bool fresh=seqGt(h.seq,t.windowSeq)||(h.seq==t.windowSeq&&seqGe(h.ack,t.windowAck));
                    uint32_t offered=uint32_t(h.window)<<t.sndShift;
                    bool windowUpdate=fresh&&t.sndWnd!=offered;
                    if(fresh){t.maxWnd=std::max(t.maxWnd,offered);t.sndWnd=offered;t.windowSeq=h.seq;t.windowAck=h.ack;}
                    bool newSack=recordSacks(t,h);
                    if(t.sndWnd)t.zeroProbeDeadline=t.probeInterval=0;
                    if (newAck) {
                        uint32_t ackedBytes = h.ack - t.sndUna;
                        t.sndUna = h.ack;
                        confirmProgress(t);
                        ackUnacked(t,h.ack,h.timestamp());
                        t.dupAcks = 0;t.limited=0;
                        if(t.timedOut&&seqGe(t.sndUna,t.recover))t.timedOut=false;
                        if(t.inRecovery){
                            if(seqLt(t.sndUna,t.recover)){
                                // RFC 6582. A partial ACK closes one hole but
                                // there is more missing data from this flight.
                                ++partialAcks;
                                if(!t.sackRecovery){
                                    t.cwnd=std::max<uint32_t>(t.sndMss,t.cwnd>ackedBytes?t.cwnd-ackedBytes:0);
                                    if(ackedBytes>=t.sndMss)t.cwnd+=t.sndMss;
                                    retransmitUnacked(t);
                                }
                            }else{
                                t.cwnd=t.ssthresh;t.inRecovery=t.sackRecovery=false;
                                if(t.usesCubic)t.cubic.begin(t.cwnd,t.sndMss,now?now():0);
                            }
                        }else if(!feedback){
                            t.ecnBackoff=0;
                            if(t.usesCubic)t.cubic.acknowledge(t.cwnd,t.ssthresh,t.sndMss,ackedBytes,
                                h.ack,t.sndNxt,t.sample,t.srtt,now?now():0);
                            else if(t.cwnd<t.ssthresh)t.cwnd+=std::min(ackedBytes,uint32_t(t.sndMss));
                            else t.cwnd+=std::max<uint32_t>(1,uint32_t(t.sndMss)*t.sndMss/t.cwnd);
                        }
                        if(newSack&&!t.inRecovery&&!t.timedOut&&scoreboard(t).headLost)
                            enterLossRecovery(t,true);
                        t.rtoDeadline=0;armRto(t);
                        // приложению можно писать
                        if (!t.sendBuf.empty() || t.finQueued)
                            t.events.push_back({SockEvent::CanSend, 0});
                        // подтверждение нашего FIN
                        if (t.state == TcpState::FinWait1 && t.finSent && h.ack == t.sndNxt) {
                            t.state = TcpState::FinWait2;
                            t.finWaitDeadline=(now?now():0)+60*SEC;
                            if(wakeAt)wakeAt(t.finWaitDeadline);
                        } else if (t.state == TcpState::Closing && t.finSent && h.ack == t.sndNxt) {
                            enterTimeWait(t);
                            return;
                        } else if (t.state == TcpState::LastAck && h.ack == t.sndNxt) {
                            finish(t,SockEvent::Closed);
                            return;
                        }
                    } else if (!t.timedOut&&!t.unacked.empty()&&h.ack==t.sndUna&&
                               (newSack||(!windowUpdate&&!dataLen&&!syn&&!fin))) {
                        // A new SACK range is evidence of delivery even when
                        // the ACK also changes the advertised window.
                        auto score=(t.sack&&newSack)?scoreboard(t):Score{};
                        if(!t.sack||newSack||h.sacks().empty())++t.dupAcks;
                        if(!t.inRecovery&&(t.dupAcks>=3||score.headLost)){
                            enterLossRecovery(t,score.reported);
                        }else if(t.inRecovery&&!t.sackRecovery&&t.dupAcks>3&&t.dupAcks<=int(t.unacked.size())+3){
                            t.cwnd+=t.sndMss;
                        }
                    }
                    pushData(t);
                } else if (seqGt(h.ack, t.sndNxt)) {
                    // ACK на данные, которые мы не отправляли — challenge ACK
                    sendAck(t);
                    return;
                }
            }
        }

        // --- обработка данных ---
        if (dbg) dbg("seg in: seq=" + std::to_string(h.seq) + " len=" + std::to_string(dataLen) +
                     " ack=" + std::to_string(h.ack) + " rcvNxt=" + std::to_string(t.rcvNxt) +
                     " state=" + tcpStateName(t.state));
        auto previousNxt=t.rcvNxt;
        // Accept a retransmission overlapping RCV.NXT, keeping the already
        // buffered bytes. Storage is bounded by the advertised receive window.
        bool receiver=t.state==TcpState::Established||t.state==TcpState::FinWait1||t.state==TcpState::FinWait2;
        uint32_t first=h.seq+(syn?1:0),end=first+uint32_t(dataLen);
        if(receiver&&fin&&seqGe(end,t.rcvNxt)&&seqLt(end,t.rcvNxt+t.rcvWnd))
            t.pendingFin=end;
        if(receiver&&dataLen){
            bool gap=seqGt(first,t.rcvNxt)||!t.oooSegs.empty();
            uint32_t skip=seqLt(first,t.rcvNxt)?std::min(uint32_t(dataLen),t.rcvNxt-first):0;
            first+=skip;
            if(dataLen>skip&&seqGe(first,t.rcvNxt)&&seqLt(first,t.rcvNxt+t.rcvWnd)){
                auto n=std::min<size_t>(dataLen-skip,t.rcvWnd-(first-t.rcvNxt));
                if(t.pendingFin)n=std::min<size_t>(n,seqLe(*t.pendingFin,first)?0:*t.pendingFin-first);
                if(n){
                    if(!gap){
                        t.recvBuf.insert(t.recvBuf.end(),data+skip,data+skip+n);t.rcvNxt+=uint32_t(n);
                    }else{
                        if(seqGt(first,t.rcvNxt))++outOfOrder;
                        bufferSegment(t,first,data+skip,uint32_t(n));
                    }
                }
            }
            if(t.rcvNxt!=previousNxt){
                t.rcvWnd-=t.rcvNxt-previousNxt;
                measureReceive(t,h,dataLen);
                t.events.push_back({SockEvent::DataReady,uint32_t(t.recvBuf.size())});
                if(gap)sendAck(t);else scheduleDelayedAck(t);
            }else sendAck(t);
        }
        if(fin&&(!t.pendingFin||*t.pendingFin!=t.rcvNxt))sendAck(t);
        if(t.pendingFin){
            auto finSeq=*t.pendingFin;
            if(finSeq==t.rcvNxt){
                t.pendingFin.reset();t.oooSegs.clear();
                t.rcvNxt = finSeq + 1;
                sendAck(t);
                switch (t.state) {
                case TcpState::Established:
                    t.state = TcpState::CloseWait;
                    t.events.push_back({SockEvent::PeerClosed, 0});
                    break;
                case TcpState::FinWait1:
                    if (t.finSent && t.sndUna == t.sndNxt) {
                        enterTimeWait(t);
                    } else {
                        t.state = TcpState::Closing;
                    }
                    break;
                case TcpState::FinWait2:
                    enterTimeWait(t);
                    break;
                case TcpState::TimeWait:
                    // повторный FIN — переармим TIME-WAIT
                    enterTimeWait(t);
                    break;
                default: break;
                }
            }
        }
    }

    void bufferSegment(Tcb& t,uint32_t seq,const uint8_t* data,uint32_t n){
        // Express offsets relative to the next expected byte so that a
        // contiguous interval straddling 2^32 is still a single SACK block.
        auto start=seq-t.rcvNxt;
        uint32_t left=start,right=start+n;
        for(auto& [key,old]:t.oooSegs){
            uint32_t a=key-t.rcvNxt,b=a+uint32_t(old.size());
            if(b<left||a>right)continue;
            left=std::min(left,a);right=std::max(right,b);
        }
        std::vector<uint8_t> part(right-left);
        std::copy_n(data,n,part.begin()+(start-left));
        for(auto it=t.oooSegs.begin();it!=t.oooSegs.end();){
            auto a=it->first-t.rcvNxt,b=a+uint32_t(it->second.size());
            if(a<left||b>right){++it;continue;}
            std::copy(it->second.begin(),it->second.end(),part.begin()+(a-left));
            it=t.oooSegs.erase(it);
        }
        if(left){
            if(t.oooSegs.size()>=256)return;
            t.lastOutOfOrder=seq;
            t.oooSegs.emplace(t.rcvNxt+left,std::move(part));
        }else{
            if(t.pendingFin&&seqLe(t.rcvNxt,*t.pendingFin)&&*t.pendingFin-t.rcvNxt<part.size())
                part.resize(*t.pendingFin-t.rcvNxt);
            t.recvBuf.insert(t.recvBuf.end(),part.begin(),part.end());
            t.rcvNxt+=uint32_t(part.size());
        }
    }

    void scheduleDelayedAck(Tcb& t) {
        if(t.quickAcks){
            --t.quickAcks;sendAck(t);return;
        }
        if(!cfg.delayedAckMs||!now){sendAck(t);return;}
        // если delayed ACK уже висит — второй сегмент подряд: ACK немедленно
        if (t.delayedAckDeadline) {
            t.delayedAckDeadline = 0;
            sendAck(t);
        } else {
            t.delayedAckDeadline = now() + cfg.delayedAckMs * MS;
            if(wakeAt)wakeAt(t.delayedAckDeadline);
        }
    }

    void ackUnacked(Tcb& t,uint32_t ack,std::optional<TcpHdr::Timestamps> stamp={}){
        t.sample=0;
        // RTTM can disambiguate a retransmission by its echoed timestamp.
        // Match the wire tick to the sender's high-resolution simulation
        // time. Otherwise apply Karn's rule, including for cumulative ACKs.
        if(!t.unacked.empty()&&now){
            bool ambiguous=false,sampled=false;
            for(auto& seg:t.unacked){
                if(!seqLt(seg.seq,ack))break;
                if(seg.retries)ambiguous=true;
                if(t.timestamps&&stamp&&seg.uniqueTime&&tsAt(t,seg.sentAt)==stamp->second
                   &&seg.sentAt<=now()&&seqLe(seg.seq+seg.len,ack)){
                    updateRtt(t,now()-seg.sentAt);++timestampSamples;sampled=true;break;
                }
            }
            auto& first=t.unacked.front();
            if(!sampled&&!ambiguous&&seqLe(first.seq+first.len,ack)&&first.sentAt<=now())
                updateRtt(t,now()-first.sentAt);
        }
        while (!t.unacked.empty()) {
            TcpSeg& s = t.unacked.front();
            if(seqLe(s.seq+s.len,ack))t.unacked.pop_front();
            else{
                if(seqLt(s.seq,ack)&&s.data.size()==s.len){
                    auto n=ack-s.seq;s.data.erase(s.data.begin(),s.data.begin()+n);
                    s.seq=ack;s.len-=n;
                }
                break;
            }
        }
    }

    // RFC 6298: SRTT/RTTVAR/RTO
    void updateRtt(Tcb& t, Ns rttNs) {
        t.sample=rttNs;
        double rtt = rttNs / 1'000'000.0; // в мс
        if (t.srtt < 0) {
            t.srtt = rtt;
            t.rttvar = rtt / 2;
        } else {
            t.rttvar = 0.75 * t.rttvar + 0.25 * std::abs(t.srtt - rtt);
            t.srtt = 0.875 * t.srtt + 0.125 * rtt;
        }
        t.rto = t.srtt + std::max(10.0, 4 * t.rttvar);
        if (t.rto < cfg.rtoMinMs) t.rto = cfg.rtoMinMs;
        if (t.rto > cfg.rtoMaxMs) t.rto = cfg.rtoMaxMs;
    }

    void retransmitUnacked(Tcb& t) {
        if (t.unacked.empty()) return;
        auto at=std::find_if(t.unacked.begin(),t.unacked.end(),[](auto& seg){return !seg.acked;});
        if(at==t.unacked.end())return;
        retransmit(t,*at);
    }

    void enterTimeWait(Tcb& t) {
        t.state = TcpState::TimeWait;t.finWaitDeadline=0;
        t.timeWaitDeadline = (now ? now() : 0) + cfg.timeWaitSec * SEC;
        if(wakeAt)wakeAt(t.timeWaitDeadline);
    }

    // ---------------- тик таймеров: вызывается движком периодически ----------------
    // возвращает, когда следующий раз нужен тик (0 = не нужен)
    Ns tick() {
        if (!now) return 0;
        Ns t0 = now();
        Ns nextWanted = 0;
        std::vector<uint32_t> toRemove;
        for (auto& [id, t] : conns) {
            if (t.state == TcpState::Closed) {
                if(t.events.empty()||t.retireDeadline<=t0)toRemove.push_back(id);
                else if(!nextWanted||nextWanted>t.retireDeadline)nextWanted=t.retireDeadline;
                continue;
            }
            if(t.state==TcpState::FinWait2&&t.finWaitDeadline&&t0>=t.finWaitDeadline){
                finish(t,SockEvent::Closed);
                continue;
            }
            // RTO timeout
            if (t.rtoDeadline && t0 >= t.rtoDeadline) {
                if (!t.unacked.empty()) {
                    bool opening=t.state==TcpState::SynSent||t.state==TcpState::SynReceived;
                    if(t.unacked.front().retries>=(opening?cfg.synRetries:cfg.dataRetries)){
                        // сдались — соединение мертво (как в жизни)
                        finish(t,SockEvent::ConnUnreachable);
                        continue;
                    }
                    // экспоненциальный backoff: RTO удваивается (RFC 6298 5.5)
                    t.rto = std::min(t.rto * 2, (double)cfg.rtoMaxMs);
                    ++timeouts;
                    // The receiver may discard its SACK queue on timeout.
                    for(auto& s:t.unacked)s.acked=false;
                    t.inRecovery=t.sackRecovery=false;t.dupAcks=0;t.limited=0;
                    t.timedOut=!opening;
                    t.recover=t.sndNxt;
                    t.highRxt=t.unacked.front().seq+t.unacked.front().len;
                    if(t.state==TcpState::SynSent&&t.offeredEcn){
                        // Retry without the ECN proposal after a lost SYN.
                        t.offeredEcn=false;++ecnFallbacks;
                    }else if(!opening&&t.ecnOk){t.cwr=true;t.reducedUntil=t.sndNxt;}
                    if(!t.unacked.front().retries){
                        auto flight=t.sndNxt-t.sndUna;
                        if(!opening)++t.cuts;
                        if(!opening||!t.usesCubic){
                            auto reduced=t.usesCubic?t.cubic.decrease(t.cwnd,flight,t.sndMss,true):flight/2;
                            t.ssthresh=std::max<uint32_t>(reduced,2*t.sndMss);
                        }
                    }
                    t.cwnd = t.sndMss;
                    if(!opening&&t.usesCubic){
                        // A timeout can follow a fast retransmit of the
                        // very same segment. Forget the old curve even when
                        // ssthresh has already been reduced for this loss.
                        auto prior=t.cubic.prior;
                        t.cubic.restart();t.cubic.prior=prior;t.cubic.initial=false;
                        t.cubic.clock(t0,t.sndWnd>=t.cwnd);
                    }
                    retransmitUnacked(t);
                    t.rtoDeadline = t0 + Ns(t.rto * 1'000'000);
                } else {
                    t.rtoDeadline = 0;
                }
            }
            // delayed ACK
            if (t.delayedAckDeadline && t0 >= t.delayedAckDeadline) {
                t.delayedAckDeadline = 0;
                sendAck(t);
            }
            // TIME-WAIT expiry
            if (t.state == TcpState::TimeWait && t.timeWaitDeadline && t0 >= t.timeWaitDeadline) {
                finish(t,SockEvent::Closed);
                continue;
            }
            if(t.ecnDeadline&&t0>=t.ecnDeadline)pushData(t);
            if(t.swsDeadline&&t0>=t.swsDeadline){
                pushData(t);
                if(t.swsDeadline<=t0)t.swsDeadline=0;
            }
            // zero-window probe
            if ((t.state == TcpState::Established || t.state == TcpState::CloseWait) &&
                t.sndWnd == 0 && (!t.sendBuf.empty()||t.finQueued)) {
                if (!t.zeroProbeDeadline) {
                    t.probeInterval=Ns(t.rto*1'000'000);
                    t.zeroProbeDeadline=t0+t.probeInterval;
                } else if (t0 >= t.zeroProbeDeadline) {
                    // Request a fresh window advertisement without consuming
                    // a pending byte the sender has not accounted for.
                    ++zeroProbes;buildAndSend(t, TCP_ACK, nullptr, 0, t.sndNxt-1);
                    t.probeInterval=std::min(t.probeInterval*2,Ns(cfg.rtoMaxMs)*MS);
                    t.zeroProbeDeadline=t0+t.probeInterval;
                }
            }
            else t.zeroProbeDeadline=0;
            // вычисляем ближайший дедлайн
            for (Ns dl : {t.rtoDeadline, t.delayedAckDeadline, t.timeWaitDeadline, t.zeroProbeDeadline,t.finWaitDeadline,t.swsDeadline,t.ecnDeadline}) {
                if (dl>t0 && (nextWanted == 0 || dl < nextWanted)) nextWanted = dl;
            }
        }
        if(!callbacks.empty()){
            std::vector<uint32_t> ready;
            for(auto& [id,_]:callbacks){
                auto it=conns.find(id);
                if(it!=conns.end()&&!it->second.events.empty())ready.push_back(id);
            }
            for(uint32_t id:ready)notifyReady(id);
        }
        for (uint32_t id : toRemove) { callbacks.erase(id);conns.erase(id); }
        return nextWanted;
    }

    // события приложения
    std::optional<SockEvent> pollEvent(uint32_t connId) {
        auto it = conns.find(connId);
        if (it == conns.end() || it->second.events.empty()) return std::nullopt;
        auto ev = it->second.events.front();
        it->second.events.pop_front();
        return ev;
    }

    // принять входящее соединение (accept): найти Established на этом порту
    std::optional<uint32_t> accept(uint16_t port) {
        for (auto& [id, t] : conns) {
            if (t.localPort == port && (t.state == TcpState::Established||t.state == TcpState::CloseWait)) {
                for(auto it=t.events.begin();it!=t.events.end();++it) {
                    if(it->kind==SockEvent::AcceptReady){t.events.erase(it);return id;}
                }
            }
        }
        return std::nullopt;
    }
};

} // namespace net
