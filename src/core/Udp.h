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
    std::map<uint16_t, UdpSock> socks;
    uint16_t nextEphemeral = 49152;
    // отправка вниз: (srcIp, dstIp, udp payload целиком)
    std::function<void(Ipv4 srcIp, Ipv4 dstIp, const std::vector<uint8_t>&)> output;

    bool bind(uint16_t port, Ipv4 ip = Ipv4()) {
        if (socks.count(port)) return false;
        socks[port].port = port;
        socks[port].bindIp = ip;
        return true;
    }
    void close(uint16_t port) { socks.erase(port); }

    uint16_t ephemeralPort() {
        for(int i=32768;i<=60999;++i){
            auto port=nextEphemeral++;
            if(nextEphemeral>60999)nextEphemeral=32768;
            if(!socks.count(port))return port;
        }
        return 0;
    }

    // послать датаграмму
    void sendTo(Ipv4 srcIp, uint16_t sport, Ipv4 dstIp, uint16_t dport,
                const uint8_t* data, size_t len) {
        if(len>65507||(!data&&len))return;
        std::vector<uint8_t> udp(UdpHdr::LEN + len);
        wr16(udp.data(), sport);
        wr16(udp.data() + 2, dport);
        wr16(udp.data() + 4, uint16_t(udp.size()));
        wr16(udp.data() + 6, 0);
        if (len) std::copy(data, data + len, udp.data() + UdpHdr::LEN);
        wr16(udp.data() + 6, udpChecksumTx(srcIp, dstIp, udp.data(), udp.size()));
        if (output) output(srcIp, dstIp, udp);
    }

    // входящая датаграмма из IP-стека; возвращает false если порт закрыт
    bool input(Ipv4 srcIp, Ipv4 dstIp, const uint8_t* p, size_t len) {
        auto h = UdpHdr::parse(p, len);
        if (!h) return false;
        // checksum: у IPv4 может быть 0 (=отключена); иначе проверяем честно
        uint16_t sum = rd16(p + 6);
        if(h->len<UdpHdr::LEN || h->len>len)return true; // silently discard corrupt datagrams
        if(sum!=0&&udpChecksum(srcIp,dstIp,p,h->len)!=0)return true;

        auto it = socks.find(h->dport);
        if (it == socks.end()) return false; // никто не слушает — IP-стек пошлёт unreachable
        UdpSock& s = it->second;
        if(s.bindIp.v&&s.bindIp!=dstIp)return false;
        UdpSock::Dgram d;
        d.srcIp = srcIp; d.srcPort = h->sport; d.dstIp = dstIp;
        d.data.assign(p + UdpHdr::LEN, p + h->len);
        if (s.onReceive) { auto callback=s.onReceive;callback(d); }
        else {
            if (s.inbox.size() < 512) // переполнение буфера — потеря, как в жизни
                s.inbox.push_back(std::move(d));
        }
        return true;
    }
};

} // namespace net
