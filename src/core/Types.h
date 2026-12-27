// Types.h -- базовые типы: время, MAC-адрес, IPv4-адрес
// Всё как в жизни: адреса — реальные 48/32 бита, время — наносекунды.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <array>
#include <optional>

namespace net {

// Виртуальное время симуляции в наносекундах с момента старта
using Ns = uint64_t;
constexpr Ns US  = 1'000;           // микросекунда
constexpr Ns MS  = 1'000'000;       // миллисекунда
constexpr Ns SEC = 1'000'000'000;   // секунда

// Preserve nanoseconds even for a short classroom link. No locale dependence.
inline std::string timingNumber(Ns value,Ns unit,char point='.') {
    std::string number=std::to_string(value/unit);
    if(auto rest=value%unit){
        auto fraction=std::to_string(unit+rest).substr(1);
        while(fraction.back()=='0')fraction.pop_back();
        number+=point+fraction;
    }
    return number;
}
inline std::string durationRu(Ns value){
    if(value<US)return std::to_string(value)+" нс";
    return value<MS?timingNumber(value,US,',')+" мкс":timingNumber(value,MS,',')+" мс";
}

// ---------- MAC-адрес (IEEE 802, 48 бит) ----------
struct Mac {
    std::array<uint8_t, 6> b{};

    static Mac broadcast() { return Mac{{0xff,0xff,0xff,0xff,0xff,0xff}}; }
    static Mac zero()      { return Mac{}; }

    bool isBroadcast() const { return *this == broadcast(); }
    // групповой адрес: младший бит первого октета
    bool isMulticast() const { return (b[0] & 1) != 0; }
    bool isZero() const { return *this == zero(); }

    bool operator==(const Mac& o) const { return b == o.b; }
    bool operator!=(const Mac& o) const { return b != o.b; }
    bool operator<(const Mac& o) const { return b < o.b; }

    std::string str() const {
        char buf[18];
        snprintf(buf, sizeof buf, "%02x:%02x:%02x:%02x:%02x:%02x",
                 b[0], b[1], b[2], b[3], b[4], b[5]);
        return buf;
    }
    static std::optional<Mac> parse(const std::string& s) {
        Mac m;
        if (sscanf(s.c_str(), "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
                   &m.b[0], &m.b[1], &m.b[2], &m.b[3], &m.b[4], &m.b[5]) != 6)
            return std::nullopt;
        return m;
    }
};

// ---------- IPv4-адрес (32 бита, host byte order) ----------
struct Ipv4 {
    uint32_t v = 0;

    constexpr Ipv4() = default;
    constexpr explicit Ipv4(uint32_t x) : v(x) {}
    // конструктор из октетов: Ipv4::bytes(192,168,1,10)
    static constexpr Ipv4 bytes(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
        return Ipv4((uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(c) << 8) | d);
    }

    uint8_t octet(int i) const { return (v >> (24 - 8 * i)) & 0xff; }

    bool operator==(const Ipv4& o) const { return v == o.v; }
    bool operator!=(const Ipv4& o) const { return v != o.v; }
    bool operator<(const Ipv4& o) const { return v < o.v; }

    // ограниченное широковещание 255.255.255.255
    bool isLimitedBroadcast() const { return v == 0xffffffff; }
    bool isZero() const { return v == 0; }

    std::string str() const {
        char buf[16];
        snprintf(buf, sizeof buf, "%u.%u.%u.%u", octet(0), octet(1), octet(2), octet(3));
        return buf;
    }
    static std::optional<Ipv4> parse(const std::string& s) {
        uint32_t result = 0;
        size_t pos = 0;
        for (int field = 0; field < 4; ++field) {
            unsigned v = 0;
            size_t begin = pos;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
                v = v * 10 + (s[pos++] - '0');
                if (v > 255 || pos - begin > 3) return std::nullopt;
            }
            if (begin == pos || (pos - begin > 1 && s[begin] == '0')) return std::nullopt;
            result = (result << 8) | v;
            if (field != 3 && (pos >= s.size() || s[pos++] != '.')) return std::nullopt;
        }
        if (pos != s.size()) return std::nullopt;
        return Ipv4(result);
    }
};

// префиксная маска в виде числа бит -> адрес маски
inline uint32_t maskBits(int prefix) {
    return prefix <= 0 ? 0 : prefix >= 32 ? 0xffffffffu : (0xffffffffu << (32 - prefix));
}

// является ли адрес directed-broadcast для сети net/prefix
inline bool isDirectedBroadcast(Ipv4 addr, Ipv4 net, int prefix) {
    if (prefix >= 31) return false;
    uint32_t m = maskBits(prefix);
    return (addr.v & m) == (net.v & m) && (addr.v & ~m) == (~m & 0xffffffffu);
}

} // namespace net
