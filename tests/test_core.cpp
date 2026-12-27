// test_core.cpp -- проверка ядра: два ПК через коммутатор + маршрутизатор.
// Сценарий "как в жизни":
//   PC1 -- SW -- PC2   (одна сеть 192.168.1.0/24)  ping должен пройти
//   PC1 -- R1 -- PC3   (разные сети)               ping через шлюз должен пройти
#include "../src/core/Engine.h"
#include "../src/core/Node.h"
#include "../src/core/Switch.h"
#include "../src/core/Host.h"
#include "../src/core/Router.h"
#include "../src/core/Cli.h"
#include "../src/core/SwitchL2.h"
#include <iostream>
#include <cassert>

using namespace net;

int failed = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::cout << "FAIL: " << msg << "\n"; failed++; } \
                              else std::cout << "ok: " << msg << "\n"; } while(0)

int main() {
    Engine eng;
    std::vector<std::unique_ptr<Link>> links;

    // --- топология 1: PC1 -- Switch -- PC2 ---
    Host pc1, pc2;
    pc1.eng = &eng; pc2.eng = &eng;
    pc1.nic().mac = *Mac::parse("00:11:22:33:44:01");
    pc2.nic().mac = *Mac::parse("00:11:22:33:44:02");
    pc1.ip = Ipv4::bytes(192,168,1,10); pc1.gateway = Ipv4::bytes(192,168,1,1);
    pc2.ip = Ipv4::bytes(192,168,1,20); pc2.gateway = Ipv4::bytes(192,168,1,1);

    Switch sw;
    sw.eng = &eng;
    for (int i = 0; i < 4; i++) {
        std::string nm = "Fa0/" + std::to_string(i + 1);
        auto* p = sw.addPort(nm);
        // у коммутаторных портов свои MAC (как в жизни), но для L2 они не важны
        p->mac = *Mac::parse(("00:aa:bb:cc:dd:0" + std::to_string(i+1)).c_str());
    }

    links.push_back(connect(pc1.ports[0].get(), sw.port("Fa0/1")));
    links.push_back(connect(pc2.ports[0].get(), sw.port("Fa0/2")));

    std::vector<std::string> log1;
    pc1.log = [&](const std::string& s) { log1.push_back(s); };

    // ping PC1 -> PC2
    pc1.ping(Ipv4::bytes(192,168,1,20));
    eng.runIdle();

    // проверки "как в жизни":
    CHECK(!pc1.arpCache.empty(), "PC1 узнал MAC PC2 через ARP");
    CHECK(pc1.arpCache.count(Ipv4::bytes(192,168,1,20)), "в кэше именно адрес PC2");
    CHECK(!sw.macTable.empty(), "коммутатор обучился MAC-адресам");
    CHECK(sw.macTable.count(pc1.nic().mac), "sw знает MAC PC1");
    CHECK(sw.macTable.count(pc2.nic().mac), "sw знает MAC PC2");
    CHECK(sw.macTable[pc1.nic().mac].port->name == "Fa0/1", "MAC PC1 за портом Fa0/1");
    CHECK(sw.macTable[pc2.nic().mac].port->name == "Fa0/2", "MAC PC2 за портом Fa0/2");

    bool gotReply = false, gotStats = false;
    for (auto& l : log1) {
        if (l.find("Ответ от 192.168.1.20") != std::string::npos) gotReply = true;
        if (l.find("получено = 4") != std::string::npos) gotStats = true;
    }
    CHECK(gotReply, "ping PC1->PC2: получены ответы");
    CHECK(gotStats, "ping: 4 из 4 пакетов вернулись");

    // --- топология 2: PC1 -- R1 -- PC3, разные подсети ---
    Engine eng2;
    std::vector<std::unique_ptr<Link>> links2;
    Host pcA, pcB;
    pcA.eng = &eng2; pcB.eng = &eng2;
    pcA.nic().mac = *Mac::parse("00:00:00:00:00:a1");
    pcB.nic().mac = *Mac::parse("00:00:00:00:00:b1");
    pcA.ip = Ipv4::bytes(10,0,0,10);  pcA.gateway = Ipv4::bytes(10,0,0,1);
    pcB.ip = Ipv4::bytes(10,0,1,20);  pcB.gateway = Ipv4::bytes(10,0,1,1);

    Router r;
    r.eng = &eng2;
    r.addIface("Gi0/0")->mac = *Mac::parse("02:00:00:00:00:01");
    r.addIface("Gi0/1")->mac = *Mac::parse("02:00:00:00:00:02");
    r.setIp(0, Ipv4::bytes(10,0,0,1), 24);
    r.setIp(1, Ipv4::bytes(10,0,1,1), 24);

    links2.push_back(connect(pcA.ports[0].get(), r.ports[0].get()));
    links2.push_back(connect(pcB.ports[0].get(), r.ports[1].get()));

    std::vector<std::string> logA;
    pcA.log = [&](const std::string& s) { logA.push_back(s); };
    pcA.ping(Ipv4::bytes(10,0,1,20));
    eng2.runIdle();

    bool replyB = false;
    for (auto& l : logA)
        if (l.find("Ответ от 10.0.1.20") != std::string::npos) replyB = true;
    CHECK(replyB, "ping через маршрутизатор: ответы получены");
    CHECK(pcA.arpCache.count(Ipv4::bytes(10,0,0,1)), "PC-A делал ARP на шлюз, а не на конечный адрес");
    // TTL через маршрутизатор должен уменьшиться: 128 -> 127 в ответе... в ответе TTL от PC-B
    bool ttlOk = false;
    for (auto& l : logA) if (l.find("TTL=127") != std::string::npos) ttlOk = true;
    CHECK(ttlOk, "TTL уменьшился на маршрутизаторе (128 -> 127)");

    // --- проверка: ping на несуществующий адрес не даёт ответов ---
    Engine eng3;
    std::vector<std::unique_ptr<Link>> links3;
    Host pcX;
    pcX.eng = &eng3;
    pcX.nic().mac = *Mac::parse("00:00:00:00:00:c1");
    pcX.ip = Ipv4::bytes(192,168,5,5);
    Switch sw2; sw2.eng = &eng3;
    sw2.addPort("Fa0/1");
    links3.push_back(connect(pcX.ports[0].get(), sw2.port("Fa0/1")));
    std::vector<std::string> logX;
    pcX.log = [&](const std::string& s) { logX.push_back(s); };
    pcX.ping(Ipv4::bytes(192,168,5,99)); // такого хоста нет
    eng3.runIdle();
    bool noReplies = true;
    for (auto& l : logX)
        if (l.find("Ответ от") != std::string::npos) noReplies = false;
    CHECK(noReplies, "ping на пустой адрес: ответов нет (как в жизни)");


    // ============ TCP: реальная передача данных через рукопожатие ============
    {
        Engine eng4;
        std::vector<std::unique_ptr<Link>> ln4;
        Host h1, h2;
        h1.eng = &eng4; h2.eng = &eng4;
        h1.nic().mac = *Mac::parse("02:00:00:00:00:11");
        h2.nic().mac = *Mac::parse("02:00:00:00:00:12");
        h1.ip = Ipv4::bytes(192,168,10,1);
        h2.ip = Ipv4::bytes(192,168,10,2);
        ln4.push_back(connect(h1.ports[0].get(), h2.ports[0].get()));
        h1.wireStacks(); h2.wireStacks();

        h2.tcp.listen(80);
        uint32_t cid = h1.tcp.connect(h1.ip, h2.ip, 80);
        eng4.runUntil(2 * SEC);

        auto& c1 = h1.tcp.conns[cid];
        CHECK(c1.state == TcpState::Established, "TCP: handshake завершён за 3 сегмента");
        bool srvEst = false;
        for (auto& [id, c] : h2.tcp.conns)
            if (c.state == TcpState::Established) srvEst = true;
        CHECK(srvEst, "TCP: серверная сторона ESTABLISHED");

        std::vector<uint8_t> blob(3000, 'x');
        h1.tcp.send(cid, blob.data(), blob.size());
        eng4.runUntil(4 * SEC);
        uint32_t srvGot = 0;
        for (auto& [id, c] : h2.tcp.conns)
            if (c.state == TcpState::Established) srvGot = (uint32_t)c.recvBuf.size();
        CHECK(srvGot == 3000, "TCP: все 3000 байт дошли без потерь");
        CHECK(h1.tcp.conns[cid].unacked.empty(), "TCP: всё подтверждено ACK");

        h1.tcp.closeConn(cid);
        eng4.runUntil(eng4.now() + 500 * MS);
        // серверное приложение увидело EOF (PeerClosed) и закрыло сокет —
        // именно так ведут себя настоящие серверы (HTTP и др.)
        for (auto& [id2, c2] : h2.tcp.conns)
            if (c2.state == TcpState::CloseWait) h2.tcp.closeConn(id2);
        eng4.runUntil(eng4.now() + 5 * SEC);
        CHECK(h1.tcp.conns[cid].state == TcpState::TimeWait ||
              h1.tcp.conns[cid].state == TcpState::Closed,
              "TCP: закрытие через FIN (TIME-WAIT как в RFC)");
    }

    // ============ DHCP: полный обмен DISCOVER/OFFER/REQUEST/ACK ============
    {
        Engine eng5;
        std::vector<std::unique_ptr<Link>> ln5;
        Host srv, cli;
        srv.eng = &eng5; cli.eng = &eng5;
        srv.nic().mac = *Mac::parse("02:00:00:00:00:21");
        cli.nic().mac = *Mac::parse("02:00:00:00:00:22");
        srv.ip = Ipv4::bytes(192,168,1,1);
        srv.gateway = Ipv4::bytes(192,168,1,1);
        ln5.push_back(connect(srv.ports[0].get(), cli.ports[0].get()));
        srv.wireStacks();
        srv.dhcpServerOn = true;
        srv.dhcpServer.poolStart = Ipv4::bytes(192,168,1,100);
        srv.dhcpServer.poolEnd = Ipv4::bytes(192,168,1,199);
        srv.dhcpServer.serverIp = srv.ip;
        srv.dhcpServer.mask = Ipv4(0xffffff00);
        srv.dhcpServer.gateway = Ipv4::bytes(192,168,1,1);
        srv.dhcpServer.dns = Ipv4::bytes(8,8,8,8);

        cli.dhcpStart();
        eng5.runUntil(3 * SEC);
        CHECK(cli.ip == Ipv4::bytes(192,168,1,100), "DHCP: клиент получил первый адрес пула");
        CHECK(cli.gateway == Ipv4::bytes(192,168,1,1), "DHCP: шлюз установлен");
        CHECK(cli.dhcpClient.state == DhcpClient::State::Bound, "DHCP: состояние BOUND");
        CHECK(cli.dnsServerAddr == Ipv4::bytes(8,8,8,8), "DHCP: DNS-сервер получен");
    }

    // ============ DNS: резолюция имени через сервер ============
    {
        Engine eng6;
        std::vector<std::unique_ptr<Link>> ln6;
        Host srv, cli;
        srv.eng = &eng6; cli.eng = &eng6;
        srv.nic().mac = *Mac::parse("02:00:00:00:00:31");
        cli.nic().mac = *Mac::parse("02:00:00:00:00:32");
        srv.ip = Ipv4::bytes(10,1,1,53);
        cli.ip = Ipv4::bytes(10,1,1,10);
        cli.gateway = Ipv4::bytes(10,1,1,1);
        ln6.push_back(connect(srv.ports[0].get(), cli.ports[0].get()));
        srv.wireStacks(); cli.wireStacks();
        srv.dnsServerOn = true;
        srv.dnsServer.addA("server.local", Ipv4::bytes(10,1,1,53));
        srv.dnsServer.addA("www.test.ru", Ipv4::bytes(93,184,216,34));
        cli.dns.server = srv.ip;

        bool resolved = false;
        std::optional<Ipv4> answer;
        cli.dns.resolve("www.test.ru", [&](std::optional<Ipv4> a) {
            resolved = true; answer = a;
        });
        eng6.runUntil(3 * SEC);
        CHECK(resolved && answer && *answer == Ipv4::bytes(93,184,216,34),
              "DNS: имя разрешилось в правильный адрес");
    }

    // ============ VLAN: изоляция широковещательных доменов ============
    {
        Engine eng7;
        std::vector<std::unique_ptr<Link>> ln7;
        SwitchL2 sw;
        sw.eng = &eng7;
        auto* p1 = sw.addSwitchPort("Fa0/1");
        auto* p2 = sw.addSwitchPort("Fa0/2");
        auto* p3 = sw.addSwitchPort("Fa0/3");
        p1->mac = *Mac::parse("02:00:00:00:aa:01");
        p2->mac = *Mac::parse("02:00:00:00:aa:02");
        p3->mac = *Mac::parse("02:00:00:00:aa:03");
        sw.stpEnabled = false;
        sw.vlanCreate(10, "otdel1");
        sw.setAccess(p1, 10);
        sw.setAccess(p2, 10);
        sw.setAccess(p3, 20);

        Host a, b, c;
        a.eng = &eng7; b.eng = &eng7; c.eng = &eng7;
        a.nic().mac = *Mac::parse("02:00:00:00:00:41");
        b.nic().mac = *Mac::parse("02:00:00:00:00:42");
        c.nic().mac = *Mac::parse("02:00:00:00:00:43");
        a.ip = Ipv4::bytes(192,168,0,1);
        b.ip = Ipv4::bytes(192,168,0,2);
        c.ip = Ipv4::bytes(192,168,0,3);
        ln7.push_back(connect(a.ports[0].get(), p1));
        ln7.push_back(connect(b.ports[0].get(), p2));
        ln7.push_back(connect(c.ports[0].get(), p3));

        std::vector<std::string> logA;
        a.log = [&](const std::string& s2) { logA.push_back(s2); };
        a.ping(Ipv4::bytes(192,168,0,2));
        eng7.runUntil(10 * SEC);
        a.ping(Ipv4::bytes(192,168,0,3));
        eng7.runUntil(20 * SEC);

        bool okB = false;
        for (auto& l : logA) if (l.find("Ответ от 192.168.0.2") != std::string::npos) okB = true;
        bool noC = true;
        for (auto& l : logA) if (l.find("Ответ от 192.168.0.3") != std::string::npos) noC = false;
        CHECK(okB, "VLAN: ping внутри VLAN 10 работает");
        CHECK(noC, "VLAN: хост в VLAN 20 недоступен (изоляция)");
        CHECK(c.arpCache.empty(), "VLAN: ARP не протекает между VLAN");
    }

    // ============ NAT: PAT трансляция с подменой портов ============
    {
        Engine eng8;
        std::vector<std::unique_ptr<Link>> ln8;
        Host inside, outside;
        inside.eng = &eng8; outside.eng = &eng8;
        inside.nic().mac = *Mac::parse("02:00:00:00:00:51");
        outside.nic().mac = *Mac::parse("02:00:00:00:00:52");
        inside.ip = Ipv4::bytes(192,168,1,10);
        inside.gateway = Ipv4::bytes(192,168,1,1);
        outside.ip = Ipv4::bytes(200,10,10,5);

        Router r;
        r.eng = &eng8;
        r.addIface("Gi0/0")->mac = *Mac::parse("02:00:00:00:00:61");
        r.addIface("Gi0/1")->mac = *Mac::parse("02:00:00:00:00:62");
        r.setIp(0, Ipv4::bytes(192,168,1,1), 24);
        r.setIp(1, Ipv4::bytes(200,10,10,1), 24);
        r.natInside.insert(0);
        r.natOutside.insert(1);
        r.nat.insideGlobal = Ipv4::bytes(200,10,10,1);
        ln8.push_back(connect(inside.ports[0].get(), r.ports[0].get()));
        ln8.push_back(connect(outside.ports[0].get(), r.ports[1].get()));

        std::vector<std::string> logI;
        inside.log = [&](const std::string& s2) { logI.push_back(s2); };
        inside.ping(Ipv4::bytes(200,10,10,5));
        eng8.runUntil(6 * SEC);
        bool natOk = false;
        for (auto& l : logI) if (l.find("Ответ от 200.10.10.5") != std::string::npos) natOk = true;
        CHECK(natOk, "NAT: ping через PAT работает (ICMP id транслируется)");
        CHECK(!r.nat.table.empty(), "NAT: запись трансляции создана");
        if (!r.nat.table.empty())
            CHECK(r.nat.table[0].insideGlobal == Ipv4::bytes(200,10,10,1),
                  "NAT: подмена на адрес outside-интерфейса");
    }


    // ============ CLI: роутер настраивается только через консоль ============
    {
        Engine eng9;
        std::vector<std::unique_ptr<Link>> ln9;
        Host pc1, pc2;
        pc1.eng = &eng9; pc2.eng = &eng9;
        pc1.nic().mac = *Mac::parse("02:00:00:00:00:11");
        pc2.nic().mac = *Mac::parse("02:00:00:00:00:12");
        pc1.ip = Ipv4::bytes(192,168,1,10);
        pc1.gateway = Ipv4::bytes(192,168,1,1);
        pc2.ip = Ipv4::bytes(10,0,0,10);
        pc2.prefixLen = 8;
        pc2.mask = Ipv4(0xff000000);
        pc2.gateway = Ipv4::bytes(10,0,0,1);
        pc1.wireStacks(); pc2.wireStacks();

        Router r;
        r.eng = &eng9;
        r.addIface("Gi0/0")->mac = *Mac::parse("02:00:00:00:00:61");
        r.addIface("Gi0/1")->mac = *Mac::parse("02:00:00:00:00:62");
        ln9.push_back(connect(pc1.ports[0].get(), r.ports[0].get()));
        ln9.push_back(connect(pc2.ports[0].get(), r.ports[1].get()));

        Cli cli;
        setupRouterCli(cli, r);
        cli.execute("enable");
        CHECK(cli.mode == Cli::Mode::PrivExec, "CLI: enable -> привилегированный режим");
        cli.execute("configure terminal");
        cli.execute("interface Gi0/0");
        cli.execute("ip address 192.168.1.1 255.255.255.0");
        cli.execute("no shutdown");
        cli.execute("exit");
        cli.execute("interface Gi0/1");
        cli.execute("ip address 10.0.0.1 255.0.0.0");
        cli.execute("no shutdown");
        cli.execute("end");
        CHECK(r.ifaces[0].ip == Ipv4::bytes(192,168,1,1), "CLI: адрес интерфейса назначен консолью");
        CHECK(r.ifaces[1].ip == Ipv4::bytes(10,0,0,1), "CLI: второй интерфейс настроен");

        std::string rt = cli.execute("sh ip ro");
        CHECK(rt.find("192.168.1.0") != std::string::npos, "CLI: сокращение 'sh ip ro' как в IOS");

        std::vector<std::string> logLines;
        pc1.log = [&](const std::string& s2) { logLines.push_back(s2); };
        pc1.ping(Ipv4::bytes(10,0,0,10));
        eng9.runUntil(10 * SEC);
        bool pingOk = false;
        for (auto& l : logLines) if (l.find("Ответ от 10.0.0.10") != std::string::npos) pingOk = true;
        CHECK(pingOk, "CLI: ping идёт через роутер, настроенный консолью");

        std::vector<std::string> rlog;
        r.log = [&](const std::string& s2) { rlog.push_back(s2); };
        cli.execute("ping 192.168.1.10");
        eng9.runUntil(eng9.now() + 10 * SEC);
        bool rping = false;
        for (auto& l : rlog) if (l.find("Success rate is 100") != std::string::npos) rping = true;
        CHECK(rping, "CLI: ping с роутера (вывод как в IOS)");

        logLines.clear();
        pc1.traceroute(Ipv4::bytes(10,0,0,10));
        eng9.runUntil(eng9.now() + 10 * SEC);
        bool tr1 = false, tr2 = false;
        for (auto& l : logLines) {
            if (l.find("192.168.1.1") != std::string::npos) tr1 = true;
            if (l.find("Трассировка завершена") != std::string::npos) tr2 = true;
        }
        CHECK(tr1, "tracert: первый хоп — шлюз");
        CHECK(tr2, "tracert: дошёл до цели");
    }

    std::cout << (failed ? "\nЕСТЬ ОШИБКИ\n" : "\nВСЕ ТЕСТЫ ПРОШЛИ\n");
    return failed ? 1 : 0;
}
