// Tcp.h -- TCP по RFC 9293: конечный автомат из 11 состояний, трёхстороннее
// рукопожатие, окна передачи/приёма, ретрансляция с RTO по RFC 6298,
// управление перегрузкой Reno по RFC 5681 (slow start, congestion avoidance,
// fast retransmit/recovery), delayed ACK, Nagle, zero-window probes, TIME-WAIT.
// Порт семантики jfnetworker (MIT), упрощения помечены.
//
//   TcpStack      TCP-часть ОС устройства: соединения, слушающие сокеты, счётчики
//   Tcb           одно соединение (Transmission Control Block — как в RFC)
//   Состояния     CLOSED, LISTEN, SYN-SENT, SYN-RECEIVED, ESTABLISHED,
//                 FIN-WAIT-1, FIN-WAIT-2, CLOSE-WAIT, CLOSING, LAST-ACK, TIME-WAIT
#pragma once
#include "Types.h"
#include "Frame.h"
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
        std::copy(options.begin(), options.end(), p + LEN);
        // padding опций до кратности 4
        for (size_t i = LEN + options.size(); i < dataOff; i++) p[i] = 0;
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
    uint16_t rxWindow = 64240;      // буфер приёма, округление по MSS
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
    bool acked = false;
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
    uint32_t sndWnd = 0;     // окно передачи (от партнёра)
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
    bool finQueued = false;           // приложение закрыло запись — FIN в очереди
    bool finSent = false;

    // таймеры (в нс виртуального времени, 0 = неактивен)
    Ns rtoDeadline = 0;
    Ns delayedAckDeadline = 0;
    Ns timeWaitDeadline = 0;
    Ns retireDeadline = 0, finWaitDeadline = 0;
    Ns zeroProbeDeadline = 0;

    // RTO по RFC 6298
    double srtt = -1;        // сглаженное RTT (мс)
    double rttvar = 0;
    double rto = 1000;       // текущее RTO в мс
    int synRetries = 0;
    int dataRetries = 0;

    // Reno (RFC 5681), в байтах
    uint32_t cwnd = 0;
    uint32_t ssthresh = 65535;
    int dupAcks = 0;
    uint32_t recover = 0;    // fast recovery: точка выхода

    // внеочередная сборка: сегменты вне порядка (seq -> данные)
    std::map<uint32_t, std::vector<uint8_t>> oooSegs;

    // события для приложения
    std::deque<SockEvent> events;
    bool appClosed = false;
};

// ---------------- TCP-стек устройства ----------------
class TcpStack {
public:
    TcpCfg cfg;
    std::map<uint32_t, Tcb> conns;
    std::map<uint16_t, bool> listeners; // порт -> слушается
    uint32_t nextConnId = 1;
    uint32_t isnCounter = 0;
    uint16_t nextEphemeral = 49152;  // как в современных ОС (IANA)

    // статистика, как ss -s
    uint64_t segsOut = 0, segsIn = 0, retransmitted = 0, rstSent = 0;

    // отправка сегмента вниз по стеку: (dst, payload tcp с данными)
    std::function<void(Ipv4 dst, Ipv4 srcIp, const std::vector<uint8_t>&)> output;
    std::function<Ns()> now;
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
    void unlisten(uint16_t port) {
        if(!listeners.erase(port))return;
        for(auto& [id,t]:conns)if(t.localPort==port&&t.state!=TcpState::TimeWait)abortConn(id);
    }

    // активное открытие соединения (connect)
    uint32_t connect(Ipv4 srcIp, Ipv4 dstIp, uint16_t dstPort, uint16_t srcPort = 0) {
        if (srcPort == 0) srcPort = nextEphemeralPort();
        if(!srcPort)return 0;
        Tcb t;
        t.id = nextConnId++;
        t.state = TcpState::SynSent;
        t.localIp = srcIp; t.remoteIp = dstIp;
        t.localPort = srcPort; t.remotePort = dstPort;
        t.iss = genIsn();
        t.sndUna = t.iss;
        t.sndNxt = t.iss + 1;   // SYN занимает один номер
        t.rcvWnd = cfg.rxWindow;
        t.rcvMss = cfg.mssLocal;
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
        t.unacked.push_back(seg);
    }

    uint16_t nextEphemeralPort() {
        // пропускаем занятые, как в жизни
        constexpr unsigned low=49152,high=65535;
        for(unsigned tries=0; tries<high-low+1; ++tries){
            uint16_t port=nextEphemeral;
            nextEphemeral=port==high?low:port+1;
            if(!portInUse(port))return port;
        }
        return 0;
    }
    bool portInUse(uint16_t port) {
        for (auto& [id, t] : conns)
            if (t.localPort == port && t.state != TcpState::Closed) return true;
        return listeners.count(port) > 0;
    }

    // ---- формирование и передача сегментов ----

    void buildAndSend(Tcb& t, uint8_t flags, const uint8_t* data, size_t len, uint32_t seq) {
        TcpHdr h;
        h.sport = t.localPort; h.dport = t.remotePort;
        h.seq = seq;
        h.ack = t.rcvNxt;
        h.flags = flags | TCP_ACK;
        if (t.state == TcpState::SynSent) h.flags = flags; // первый SYN без ACK
        h.window = uint16_t(std::min<uint32_t>(t.rcvWnd, 65535));
        if (h.flags & TCP_ACK) t.delayedAckDeadline=0;
        if (flags & TCP_SYN) h.options = TcpHdr::mssOpt(t.rcvMss);

        size_t hdrLen = h.headerLen();
        std::vector<uint8_t> seg(hdrLen + len);
        h.write(seg.data());
        if (len) std::copy(data, data + len, seg.data() + hdrLen);
        wr16(seg.data() + 16, 0);
        wr16(seg.data() + 16, tcpChecksum(t.localIp, t.remoteIp, seg.data(), seg.size()));
        segsOut++;
        if (dbg) dbg("seg OUT: seq=" + std::to_string(seq) + " len=" + std::to_string(len) +
                     " flags=" + std::to_string((int)flags));
        if (output) output(t.remoteIp, t.localIp, seg);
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
        std::vector<uint8_t> seg(TcpHdr::LEN);
        h.write(seg.data());
        wr16(seg.data() + 16, 0);
        wr16(seg.data() + 16, tcpChecksum(srcIp, dstIp, seg.data(), seg.size()));
        rstSent++;
        if (output) output(dstIp, srcIp, seg);
    }

    // передача данных из буфера с учётом окна и Nagle
    void pushData(Tcb& t) {
        if (t.state != TcpState::Established && t.state != TcpState::CloseWait)
            return;
        while (!t.sendBuf.empty() || (t.finQueued && !t.finSent)) {
            uint32_t inFlight = t.sndNxt - t.sndUna;
            uint32_t usableWnd = t.sndWnd > inFlight ? t.sndWnd - inFlight : 0;
            uint32_t cwndLeft = t.cwnd > inFlight ? t.cwnd - inFlight : 0;
            uint32_t canSend = std::min(usableWnd, cwndLeft);
            if (t.sndWnd == 0) {
                if (!t.zeroProbeDeadline && now) {
                    t.zeroProbeDeadline = now()+Ns(t.rto*1'000'000);
                    if(wakeAt)wakeAt(t.zeroProbeDeadline);
                }
                break;
            }

            if (t.sendBuf.empty()) {
                // только FIN
                if (t.finQueued && !t.finSent && canSend > 0) {
                    TcpSeg fin;
                    fin.seq = t.sndNxt; fin.len = 1; fin.flags = TCP_FIN | TCP_ACK;
                    fin.sentAt = now ? now() : 0;
                    t.unacked.push_back(fin);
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
            if (cfg.nagle && chunk < t.sndMss && inFlight > 0 && t.sendBuf.size() > chunk)
                break;
            TcpSeg seg;
            seg.seq = t.sndNxt;
            seg.len = uint32_t(chunk);
            seg.flags = TCP_ACK | TCP_PSH;
            seg.data.assign(t.sendBuf.begin(), t.sendBuf.begin() + chunk);
            seg.sentAt = now ? now() : 0;
            buildAndSend(t, seg.flags, seg.data.data(), chunk, seg.seq);
            t.unacked.push_back(seg);
            t.sendBuf.erase(t.sendBuf.begin(), t.sendBuf.begin() + chunk);
            t.sndNxt += uint32_t(chunk);
            armRto(t);
        }
    }

    // приложение пишет данные в сокет
    bool send(uint32_t connId, const uint8_t* data, size_t len) {
        auto it = conns.find(connId);
        if (it == conns.end()) return false;
        Tcb& t = it->second;
        if (t.appClosed || (t.state != TcpState::Established && t.state != TcpState::CloseWait))
            return false;
        t.sendBuf.insert(t.sendBuf.end(), data, data + len);
        pushData(t);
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
        // The advertised window tracks unread application bytes. Reopen
        // immediately after a zero window, without advertising extra space.
        if (n && t.state!=TcpState::Closed && t.state!=TcpState::TimeWait) {
            t.rcvWnd=uint32_t(cfg.rxWindow-std::min<size_t>(cfg.rxWindow,t.recvBuf.size()));
            sendAck(t);
        }
        return out;
    }

    // Give a slow reader time to collect its final event. A detached
    // application cannot leave a permanent CLOSED entry in an idle stack.
    void finish(Tcb& t, SockEvent::Kind reason) {
        if(t.state==TcpState::Closed)return;
        t.state=TcpState::Closed;
        t.rtoDeadline=t.zeroProbeDeadline=t.delayedAckDeadline=t.timeWaitDeadline=t.finWaitDeadline=0;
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
        Ns base = now ? now() : 0;
        t.rtoDeadline = base + Ns(t.rto * 1'000'000);
        if(wakeAt)wakeAt(t.rtoDeadline);
    }

    // ---- входящий сегмент: демультиплексирование ----
    // вызывается из IP-стека; возвращает true если сегмент принят стеком
    bool input(Ipv4 srcIp, Ipv4 dstIp, const uint8_t* p, size_t len) {
        auto h = TcpHdr::parse(p, len);
        if (!h) return false;
        // контрольная сумма — как в жизни, битые молча роняем
        if (tcpChecksum(srcIp, dstIp, p, len) != 0) return false;
        segsIn++;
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
        processSegment(*t, *h, data, dataLen);
        if(!t->events.empty())notifyReady(t->id);
        return true;
    }

    // пассивное открытие: SYN к слушающему порту -> SYN-RECEIVED
    void passiveOpen(Ipv4 srcIp, Ipv4 dstIp, const TcpHdr& h) {
        Tcb t;
        t.id = nextConnId++;
        t.state = TcpState::SynReceived;
        t.localIp = dstIp; t.remoteIp = srcIp;
        t.localPort = h.dport; t.remotePort = h.sport;
        t.iss = genIsn();
        t.sndUna = t.iss;
        t.sndNxt = t.iss + 1;
        t.irs = h.seq;
        t.rcvNxt = h.seq + 1;
        t.rcvWnd = cfg.rxWindow;
        t.rcvMss = cfg.mssLocal;
        t.sndMss = std::clamp<uint16_t>(h.mssOption().value_or(536),1,cfg.mssLocal); // RFC: без опции — 536
        t.cwnd = cfg.initialCwndSegs * t.sndMss;
        t.rto = cfg.rtoInitMs;
        TcpSeg synack;
        synack.seq = t.iss; synack.len = 1; synack.flags = TCP_SYN | TCP_ACK;
        synack.sentAt = now ? now() : 0;
        t.unacked.push_back(synack);
        conns[t.id] = t;
        Tcb& ref = conns[t.id];
        buildAndSend(ref, TCP_SYN, nullptr, 0, ref.iss);
        armRto(ref);
    }

    // ---------------- главный автомат состояний ----------------
    void processSegment(Tcb& t, const TcpHdr& h, const uint8_t* data, size_t dataLen) {
        bool ack = (h.flags & TCP_ACK) != 0;
        bool syn = (h.flags & TCP_SYN) != 0;
        bool fin = (h.flags & TCP_FIN) != 0;
        bool rst = (h.flags & TCP_RST) != 0;
        uint32_t segEnd = h.seq + uint32_t(dataLen) + (syn ? 1 : 0) + (fin ? 1 : 0);

        // --- проверка приемлемости сегмента (RFC 9293 3.5.4.1) ---
        if (t.state != TcpState::SynSent && t.state != TcpState::SynReceived) {
            bool acceptable;
            if (dataLen == 0 && t.rcvWnd == 0)
                acceptable = h.seq == t.rcvNxt;
            else if (dataLen == 0)
                acceptable = seqLe(t.rcvNxt, h.seq) && seqLt(h.seq, t.rcvNxt + t.rcvWnd);
            else if (t.rcvWnd == 0)
                acceptable = false;
            else
                acceptable = (seqLe(t.rcvNxt, h.seq) && seqLt(h.seq, t.rcvNxt + t.rcvWnd)) ||
                             (seqLe(t.rcvNxt, segEnd - 1) && seqLt(segEnd - 1, t.rcvNxt + t.rcvWnd));
            if (!acceptable && !rst) {
                sendAck(t); // challenge ACK (RFC 5961 — упрощённо)
                return;
            }
        }

        // --- RST: разрыв по правилам RFC 9293 3.5.3.1 ---
        if (rst) {
            if (t.state == TcpState::SynSent) {
                if (ack && h.ack == t.sndNxt) {
                    finish(t,SockEvent::ConnRefused);
                }
                return;
            }
            // в остальных состояниях валидный RST — разрыв
            if (seqLe(t.rcvNxt, h.seq) && seqLt(h.seq, t.rcvNxt + t.rcvWnd + 1)) {
                finish(t,SockEvent::Reset);
            }
            return;
        }

        // --- SYN в установленном — ошибка, по RFC шлём challenge ACK ---
        if (syn && t.state != TcpState::SynReceived && t.state != TcpState::SynSent) {
            sendAck(t);
            return;
        }

        // --- обработка ACK ---
        if (ack) {
            if (t.state == TcpState::SynSent) {
                // ожидаем ACK нашего SYN: SND.UNA <= SEG.ACK <= SND.NXT
                if (h.ack==t.sndNxt) {
                    if (syn) {
                        // SYN-ACK: handshake завершён
                        t.sndUna = h.ack;
                        t.irs = h.seq;
                        t.rcvNxt = h.seq + 1;
                        t.sndWnd = h.window;
                        t.sndMss = std::clamp<uint16_t>(h.mssOption().value_or(536),1,cfg.mssLocal);
                        t.cwnd = cfg.initialCwndSegs * t.sndMss;
                        t.unacked.clear(); t.rtoDeadline=0; // SYN подтверждён
                        // замер RTT по SYN'у — для первого RTO
                        updateRtt(t, Ns(cfg.rtoInitMs * 1'000'000 / 2));
                        t.state = TcpState::Established;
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
                    t.sndUna = h.ack;
                    t.sndWnd = h.window;
                    ackUnacked(t, h.ack);t.rtoDeadline=0;
                    t.state = TcpState::Established;
                    t.events.push_back({SockEvent::AcceptReady, 0});
                    pushData(t);
                } else {
                    sendRst(t.localIp, t.remoteIp, t.localPort, t.remotePort, h.ack, 0, false);
                    return;
                }
            } else {
                // установленные состояния: обработка подтверждения
                if (seqLe(t.sndUna, h.ack) && seqLe(h.ack, t.sndNxt)) {
                    bool newAck = seqGt(h.ack, t.sndUna);
                    bool windowUpdate=t.sndWnd!=h.window;
                    t.sndWnd=h.window;
                    if(t.sndWnd)t.zeroProbeDeadline=0;
                    if (newAck) {
                        uint32_t ackedBytes = h.ack - t.sndUna;
                        t.sndUna = h.ack;
                        ackUnacked(t, h.ack);
                        t.dupAcks = 0;
                        // Reno: рост cwnd
                        if (seqLt(t.sndUna, t.recover) || t.recover == 0) {
                            if (t.cwnd < t.ssthresh)
                                t.cwnd += std::min(ackedBytes, (uint32_t)t.sndMss); // slow start
                            else
                                t.cwnd += std::max<uint32_t>(1, t.sndMss * t.sndMss / t.cwnd); // congestion avoidance
                        }
                        if (seqLe(t.recover,t.sndUna) && t.recover != 0) {
                            // выход из fast recovery
                            t.cwnd = t.ssthresh;
                            t.recover = 0;
                        }
                        armRto(t);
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
                    } else if (!windowUpdate && !t.unacked.empty() && h.ack == t.sndUna && dataLen == 0 && !syn && !fin) {
                        // дубликат ACK — fast retransmit (RFC 5681)
                        t.dupAcks++;
                        if (t.dupAcks == 3) {
                            t.ssthresh = std::max<uint32_t>(t.cwnd / 2, 2 * t.sndMss);
                            t.recover = t.sndNxt;
                            t.cwnd = t.ssthresh + 3 * t.sndMss;
                            retransmitUnacked(t);
                        } else if (t.dupAcks > 3) {
                            t.cwnd += t.sndMss; // inflated window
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
        if (dataLen > 0) {
            if (t.state == TcpState::Established || t.state == TcpState::FinWait1 ||
                t.state == TcpState::FinWait2) {
                if (h.seq == t.rcvNxt) {
                    // in-order: копируем в буфер приёма
                    auto count=std::min<size_t>(dataLen,t.rcvWnd);
                    t.recvBuf.insert(t.recvBuf.end(), data, data + count);
                    t.rcvNxt += uint32_t(count);
                    // сборка внеочередных сегментов, ставших теперь in-order
                    reassembleOoo(t);
                    t.rcvWnd=uint32_t(cfg.rxWindow-std::min<size_t>(cfg.rxWindow,t.recvBuf.size()));
                    t.events.push_back({SockEvent::DataReady, uint32_t(t.recvBuf.size())});
                    // delayed ACK по RFC 1122: ждём до 500 мс (у нас cfg), но не более 2 сегментов
                    scheduleDelayedAck(t);
                } else if (seqGt(h.seq, t.rcvNxt)) {
                    // вне порядка — буферизуем и ACK немедленно (RFC 5681: dup ACK)
                    if (seqLt(h.seq, t.rcvNxt + t.rcvWnd)) {
                        auto count=std::min<size_t>(dataLen,t.rcvWnd-(h.seq-t.rcvNxt));
                        t.oooSegs[h.seq] = {data, data + count};
                    }
                    sendAck(t);
                } else {
                    // старый дубликат — ACK немедленно
                    sendAck(t);
                }
            }
            // в CloseWait/Closing/LastAck/TimeWait данные игнорируем (приём закрыт)
        }

        // --- обработка FIN ---
        if (fin) {
            uint32_t finSeq = h.seq + uint32_t(dataLen);
            if (finSeq == t.rcvNxt) {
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

    void reassembleOoo(Tcb& t) {
        while (true) {
            auto it = t.oooSegs.find(t.rcvNxt);
            if (it == t.oooSegs.end()) break;
            t.recvBuf.insert(t.recvBuf.end(), it->second.begin(), it->second.end());
            t.rcvNxt += uint32_t(it->second.size());
            t.oooSegs.erase(it);
        }
    }

    void scheduleDelayedAck(Tcb& t) {
        if (!now) { return; }
        // если delayed ACK уже висит — второй сегмент подряд: ACK немедленно
        if (t.delayedAckDeadline) {
            t.delayedAckDeadline = 0;
            sendAck(t);
        } else {
            t.delayedAckDeadline = now() + cfg.delayedAckMs * MS;
            if(wakeAt)wakeAt(t.delayedAckDeadline);
        }
    }

    void ackUnacked(Tcb& t, uint32_t ack) {
        // замер RTT по первому неподтверждённому сегменту (без Karn-исключений — упрощение)
        if (!t.unacked.empty() && t.unacked.front().retries == 0 && now) {
            Ns sentAt = t.unacked.front().sentAt;
            if (sentAt <= now()) updateRtt(t, now() - sentAt);
        }
        while (!t.unacked.empty()) {
            TcpSeg& s = t.unacked.front();
            if (seqLe(s.seq + s.len, ack)) t.unacked.pop_front();
            else break;
        }
    }

    // RFC 6298: SRTT/RTTVAR/RTO
    void updateRtt(Tcb& t, Ns rttNs) {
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
        TcpSeg& s = t.unacked.front();
        s.retries++;
        s.sentAt = now ? now() : 0;
        buildAndSend(t, s.flags, s.data.data(), s.data.size(), s.seq);
        retransmitted++;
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
                    if (t.unacked.front().retries >= cfg.dataRetries) {
                        // сдались — соединение мертво (как в жизни)
                        finish(t,SockEvent::ConnUnreachable);
                        continue;
                    }
                    // экспоненциальный backoff: RTO удваивается (RFC 6298 5.5)
                    t.rto = std::min(t.rto * 2, (double)cfg.rtoMaxMs);
                    // Reno: при таймауте ssthresh=cwnd/2, cwnd=1 MSS
                    t.ssthresh = std::max<uint32_t>(t.cwnd / 2, 2 * t.sndMss);
                    t.cwnd = t.sndMss;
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
            // SYN retry limit
            if (t.state == TcpState::SynSent && t.unacked.empty() == false) {
                if (t.unacked.front().retries > cfg.synRetries) {
                    finish(t,SockEvent::ConnUnreachable);
                    continue;
                }
            }
            // zero-window probe
            if ((t.state == TcpState::Established || t.state == TcpState::CloseWait) &&
                t.sndWnd == 0 && (!t.sendBuf.empty()||t.finQueued)) {
                if (!t.zeroProbeDeadline) {
                    t.zeroProbeDeadline = t0 + Ns(t.rto * 1'000'000);
                } else if (t0 >= t.zeroProbeDeadline) {
                    // Request a fresh window advertisement without consuming
                    // a pending byte the sender has not accounted for.
                    buildAndSend(t, TCP_ACK, nullptr, 0, t.sndNxt-1);
                    t.zeroProbeDeadline = t0 + Ns(t.rto * 1'000'000);
                    t.rto = std::min(t.rto * 2, (double)cfg.rtoMaxMs);
                }
            }
            else t.zeroProbeDeadline=0;
            // вычисляем ближайший дедлайн
            for (Ns dl : {t.rtoDeadline, t.delayedAckDeadline, t.timeWaitDeadline, t.zeroProbeDeadline,t.finWaitDeadline}) {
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
