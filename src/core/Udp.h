// Udp.h -- UDP-сокеты по RFC 768: привязка портов, демультиплексирование,
// контрольная сумма с псевдозаголовком, ICMP port unreachable когда некому.
// Основа для служб: DHCP, DNS, TFTP, NTP, syslog, SNMP.
#pragma once
#include "Types.h"
#include "Frame.h"
#include "Tcp.h" // udpChecksum
#include <map>
#include <deque>
#include <functional>

namespace net {

// один UDP-сокет: порт + очередь входящих датаграмм
struct UdpSock {
    uint16_t port = 0;
    Ipv4 bindIp;           // 0.0.0.0 = все интерфейсы
    uint8_t dscp=0;         // set by the application, not inferred from port numbers
    struct Dgram {
        Ipv4 srcIp;
        uint16_t srcPort;
        Ipv4 dstIp;
        std::vector<uint8_t> data;
    };
    std::deque<Dgram> inbox;
    // коллбэк вместо чтения очереди — для служб
    std::function<void(const Dgram&)> onReceive;
};

class UdpStack {
public:
    uint64_t in=0,out=0,noPort=0,lengthErrors=0,badChecksums=0,overflows=0;
    std::map<uint16_t, UdpSock> socks;
    ClientPorts clientPorts;
    // отправка вниз: (srcIp, dstIp, udp payload целиком)
    std::function<void(Ipv4 srcIp, Ipv4 dstIp, const std::vector<uint8_t>&)> output;

    // A custom pseudo-header belongs to an IPv6 instance. Checksum zero is
    // forbidden there even though it represents "none" for ordinary IPv4.
    std::function<uint16_t(Ipv4,Ipv4,const uint8_t*,size_t)> pseudo;
    bool bind(uint16_t port, Ipv4 ip = Ipv4()) {
        if (socks.count(port)) return false;
        socks[port].port = port;
        socks[port].bindIp = ip;
        return true;
    }
    void close(uint16_t port) { socks.erase(port); }

    uint16_t ephemeralPort() {
        return clientPorts.choose([&](uint16_t port){return socks.count(port);});
    }

    // послать датаграмму
    void sendTo(Ipv4 srcIp, uint16_t sport, Ipv4 dstIp, uint16_t dport,
                const uint8_t* data, size_t len) {
        if(len>(pseudo?65527u:65507u)||(!data&&len))return;
        std::vector<uint8_t> udp(UdpHdr::LEN + len);
        wr16(udp.data(), sport);
        wr16(udp.data() + 2, dport);
        wr16(udp.data() + 4, uint16_t(udp.size()));
        wr16(udp.data() + 6, 0);
        if (len) std::copy(data, data + len, udp.data() + UdpHdr::LEN);
        uint16_t value=pseudo?pseudo(srcIp,dstIp,udp.data(),udp.size()):
                              udpChecksumTx(srcIp,dstIp,udp.data(),udp.size());
        wr16(udp.data()+6,value?value:0xffff);
        if (output){++out;output(srcIp, dstIp, udp);}
    }

    // входящая датаграмма из IP-стека; возвращает false если порт закрыт
    bool input(Ipv4 srcIp, Ipv4 dstIp, const uint8_t* p, size_t len) {
        auto h = UdpHdr::parse(p, len);
        if (!h||h->len<UdpHdr::LEN||h->len>len){++lengthErrors;return true;}
        // checksum: у IPv4 может быть 0 (=отключена); иначе проверяем честно
        uint16_t sum = rd16(p + 6);
        if(pseudo?(!sum||pseudo(srcIp,dstIp,p,h->len)!=0):(sum&&udpChecksum(srcIp,dstIp,p,h->len)!=0)){
            ++badChecksums;return true;
        }

        auto it = socks.find(h->dport);
        if (it == socks.end()){++noPort;return false;} // никто не слушает — IP-стек пошлёт unreachable
        UdpSock& s = it->second;
        if(s.bindIp.v&&s.bindIp!=dstIp){++noPort;return false;}
        if(!s.onReceive&&s.inbox.size()>=512){++overflows;return true;}
        ++in;
        UdpSock::Dgram d;
        d.srcIp = srcIp; d.srcPort = h->sport; d.dstIp = dstIp;
        d.data.assign(p + UdpHdr::LEN, p + h->len);
        if (s.onReceive) { auto callback=s.onReceive;callback(d); }
        else s.inbox.push_back(std::move(d));
        return true;
    }
};

} // namespace net
