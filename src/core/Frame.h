// Frame.h -- кадры как настоящие байты: Ethernet II, ARP, IPv4, ICMP, UDP, TCP.
// Разбор и сборка побайтно по RFC, контрольные суммы вычисляются честно (RFC 1071).
#pragma once
#include "Types.h"
#include <vector>
#include <algorithm>
#include <optional>
#include <cstddef>

namespace net {

// --- чтение/запись целых в сетевом порядке байт (big-endian) ---
inline uint16_t rd16(const uint8_t* p) { return (uint16_t(p[0]) << 8) | p[1]; }
inline uint32_t rd32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
inline void wr16(uint8_t* p, uint16_t x) { p[0] = uint8_t(x >> 8); p[1] = uint8_t(x); }
inline void wr32(uint8_t* p, uint32_t x) { p[0] = uint8_t(x >> 24); p[1] = uint8_t(x >> 16); p[2] = uint8_t(x >> 8); p[3] = uint8_t(x); }

// Контрольная сумма интернета (RFC 1071): дополнение до единицы суммы 16-битных слов
inline uint16_t ipChecksum(const uint8_t* data, size_t len) {
    uint32_t sum = 0;
    while (len > 1) { sum += rd16(data); data += 2; len -= 2; }
    if (len) sum += uint16_t(data[0]) << 8;
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return uint16_t(~sum);
}

// EtherType
constexpr uint16_t ETH_IPV4 = 0x0800;
constexpr uint16_t ETH_IPV6 = 0x86dd;
constexpr uint16_t ETH_ARP  = 0x0806;
constexpr uint16_t ETH_VLAN = 0x8100;

// протоколы IPv4
constexpr uint8_t PROTO_ICMP = 1;
constexpr uint8_t PROTO_TCP  = 6;
constexpr uint8_t PROTO_UDP  = 17;

// Кадр — настоящие байты, как пошли бы по проводу (без преамбулы и FCS:
// FCS рассчитывается отдельно, ошибки канала учитывает Link)
struct Frame {
    std::vector<uint8_t> bytes;

    // Simulator-side observations of the sender. Never serialized or
    // included in length, packet matching, checksums or exported bytes.
    struct Resolution {
        Ns elapsed=0;
        int learnedFrom=0;
        bool ndp=false;
    };
    Resolution resolution{};

    size_t size() const { return bytes.size(); }
    const uint8_t* data() const { return bytes.data(); }
    uint8_t* data() { return bytes.data(); }
};

// ---------------- Ethernet II заголовок (14 байт) ----------------
struct EthHdr {
    Mac dst, src;
    uint16_t ethertype = 0;

    static constexpr size_t LEN = 14;

    static std::optional<EthHdr> parse(const Frame& f) {
        if (f.size() < LEN) return std::nullopt;
        EthHdr h;
        std::copy_n(f.data(), 6, h.dst.b.begin());
        std::copy_n(f.data() + 6, 6, h.src.b.begin());
        h.ethertype = rd16(f.data() + 12);
        return h;
    }
    void write(uint8_t* p) const {
        std::copy_n(dst.b.begin(), 6, p);
        std::copy_n(src.b.begin(), 6, p + 6);
        wr16(p + 12, ethertype);
    }
};

// ---------------- ARP (RFC 826, Ethernet/IPv4, 28 байт) ----------------
struct ArpPkt {
    uint16_t op = 0;   // 1 — запрос, 2 — ответ
    Mac sha;           // MAC отправителя
    Ipv4 spa;          // IP отправителя
    Mac tha;           // MAC цели (в запросе — нули)
    Ipv4 tpa;          // IP цели

    static constexpr uint16_t REQUEST = 1;
    static constexpr uint16_t REPLY   = 2;
    static constexpr size_t LEN = 28;

    static std::optional<ArpPkt> parse(const uint8_t* p, size_t len) {
        if (len < LEN) return std::nullopt;
        if (rd16(p) != 1 || rd16(p + 2) != ETH_IPV4) return std::nullopt; // htype ethernet, ptype ipv4
        if (p[4] != 6 || p[5] != 4) return std::nullopt;                  // hlen/plen
        ArpPkt a;
        a.op = rd16(p + 6);
        std::copy_n(p + 8, 6, a.sha.b.begin());
        a.spa = Ipv4(rd32(p + 14));
        std::copy_n(p + 18, 6, a.tha.b.begin());
        a.tpa = Ipv4(rd32(p + 24));
        return a;
    }
    void write(uint8_t* p) const {
        wr16(p, 1); wr16(p + 2, ETH_IPV4);
        p[4] = 6; p[5] = 4;
        wr16(p + 6, op);
        std::copy_n(sha.b.begin(), 6, p + 8);
        wr32(p + 14, spa.v);
        std::copy_n(tha.b.begin(), 6, p + 18);
        wr32(p + 24, tpa.v);
    }
};

// ---------------- IPv4 заголовок (RFC 791, 20 байт без опций) ----------------
struct Ipv4Hdr {
    uint8_t  tos = 0;
    uint16_t totalLen = 0;
    uint16_t id = 0;
    uint8_t  ttl = 64;
    uint8_t  proto = 0;
    Ipv4     src, dst;
    // Флаги и смещение в единицах по 8 байт (RFC 791).
    uint16_t flagsFrag = 0x4000; // DF по умолчанию

    static constexpr size_t LEN = 20;

    // parse: проверяет версию, IHL, контрольную сумму — как настоящий стек
    static std::optional<Ipv4Hdr> parse(const uint8_t* p, size_t len) {
        if (len < LEN) return std::nullopt;
        if ((p[0] >> 4) != 4) return std::nullopt;
        size_t ihl = (p[0] & 0x0f) * 4;
        if (ihl != LEN || len < ihl) return std::nullopt;
        if (ipChecksum(p, ihl) != 0) return std::nullopt; // битая сумма — кадр отбрасывается
        Ipv4Hdr h;
        h.tos = p[1];
        h.totalLen = rd16(p + 2);
        h.id = rd16(p + 4);
        h.flagsFrag = rd16(p + 6);
        h.ttl = p[8];
        h.proto = p[9];
        h.src = Ipv4(rd32(p + 12));
        h.dst = Ipv4(rd32(p + 16));
        return h;
    }

    // сборка: пишет заголовок и считает контрольную сумму
    void write(uint8_t* p) const {
        p[0] = 0x45; // версия 4, IHL 5
        p[1] = tos;
        wr16(p + 2, totalLen);
        wr16(p + 4, id);
        wr16(p + 6, flagsFrag);
        p[8] = ttl;
        p[9] = proto;
        wr16(p + 10, 0);
        wr32(p + 12, src.v);
        wr32(p + 16, dst.v);
        wr16(p + 10, ipChecksum(p, LEN));
    }
};

// ---------------- ICMP (RFC 792) ----------------
constexpr uint8_t ICMP_ECHOREPLY      = 0;
constexpr uint8_t ICMP_DEST_UNREACH   = 3;
constexpr uint8_t ICMP_TIME_EXCEEDED  = 11;
constexpr uint8_t ICMP_ECHO           = 8;

constexpr uint8_t ICMP_UNREACH_NET     = 0;
constexpr uint8_t ICMP_UNREACH_HOST    = 1;
constexpr uint8_t ICMP_UNREACH_PROTO   = 2;
constexpr uint8_t ICMP_UNREACH_PORT    = 3;

// ---------------- UDP (RFC 768, 8 байт) ----------------
struct UdpHdr {
    uint16_t sport = 0, dport = 0, len = 0;
    static constexpr size_t LEN = 8;
    static std::optional<UdpHdr> parse(const uint8_t* p, size_t n) {
        if (n < LEN) return std::nullopt;
        return UdpHdr{rd16(p), rd16(p + 2), rd16(p + 4)};
    }
};

// утилита: собрать ethernet-кадр
inline Frame makeFrame(Mac dst, Mac src, uint16_t ethertype, const std::vector<uint8_t>& payload) {
    if(payload.size()>65535u)return {};
    Frame f{std::vector<uint8_t>(EthHdr::LEN+payload.size())};
    EthHdr{dst, src, ethertype}.write(f.data());
    std::copy(payload.begin(), payload.end(), f.data() + EthHdr::LEN);
    return f;
}

} // namespace net
