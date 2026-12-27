// Switch.h -- коммутатор уровня 2: обучающийся мост по IEEE 802.1D.
// - изучает source MAC каждого кадра -> порт (таблица с временем жизни 300 с, как в жизни)
// - известный unicast -> только в нужный порт; если он же входной — отбросить (фильтрация)
// - broadcast/multicast/неизвестный unicast -> лавинная рассылка во все порты, кроме входного
// - store-and-forward: кадр пересылается только после полного приёма (это уже
//   обеспечено моделью кабеля: кадр "приходит" после полной сериализации)
#pragma once
#include "Node.h"
#include <map>

namespace net {

class Switch : public Node {
public:
    struct MacEntry {
        Port* port;
        Ns learnedAt;
    };

    Engine* eng = nullptr;
    std::map<Mac, MacEntry> macTable;
    Ns agingTime = 300 * SEC;   // стандартное время жизни записи
    bool learning = true;

    Switch() : Node(Kind::Switch) { hostname = "Switch"; }

    void onFrame(Port& port, const Frame& frame) override {
        if (!powered) return;
        auto eth = EthHdr::parse(frame);
        if (!eth) return; // битый кадр — в мусор, как настоящий

        // обучение: источник кадра находится за этим портом
        if (learning && !eth->src.isMulticast() && !eth->src.isZero()) {
            macTable[eth->src] = {&port, eng ? eng->now() : 0};
        }

        if (!eng) return;
        Ns now = eng->now();

        if (eth->dst.isBroadcast() || eth->dst.isMulticast()) {
            flood(port, frame);
            return;
        }
        auto it = macTable.find(eth->dst);
        if (it == macTable.end()) {
            flood(port, frame);            // неизвестный unicast — лавина
        } else if (now - it->second.learnedAt > agingTime) {
            macTable.erase(it);            // запись протухла
            flood(port, frame);
        } else if (it->second.port != &port) {
            sendFrame(*eng, *it->second.port, frame);   // точечная пересылка
        }
        // иначе dst за тем же портом — фильтруем (не шлём обратно)
    }

    void flood(Port& ingress, const Frame& frame) {
        for (auto& p : ports) {
            if (p.get() != &ingress && p->up && p->link)
                sendFrame(*eng, *p, frame);
        }
    }

    // show mac address-table — как на Cisco
    std::string macTableStr() const {
        std::string out = "Таблица MAC-адресов\n  MAC              Порт\n";
        for (auto& [mac, e] : macTable)
            out += "  " + mac.str() + "   " + e.port->name + "\n";
        return out;
    }
};

} // namespace net
