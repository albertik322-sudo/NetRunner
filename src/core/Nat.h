// Nat.h -- NAT/PAT по RFC 2663/3022: overload (masquerade) с трансляцией портов,
// статические записи, таймауты трансляций (UDP 5 мин, TCP 24 ч, ICMP 1 мин —
// как в реальных устройствах), inside/outside интерфейсы.
#pragma once
#include "Types.h"
#include "Frame.h"
#include "AccessList.h"
#include <map>
#include <vector>
#include <optional>

namespace net {

// ---------------- NAT ----------------
struct NatTranslation {
    Ipv4 insideLocal;
    Ipv4 insideGlobal;
    uint16_t ilPort = 0, igPort = 0;  // для PAT
    uint8_t proto = 0;                // 0 = простая трансляция адреса
    Ns lastUsed = 0;
    bool isStatic = false;
};

class Nat {
public:
    // inside global адрес — обычно адрес outside-интерфейса
    Ipv4 insideGlobal;
    bool patEnabled = true;    // overload
    uint16_t nextPort = 1024;  // Cisco начинает PAT-порты с 1024
    std::vector<NatTranslation> table;
    // статические записи: inside local -> inside global
    std::map<uint32_t, Ipv4> staticNat;

    #include "Translation.inc"
};

} // namespace net
