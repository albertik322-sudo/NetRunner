// Host.h -- конечный хост (ПК/сервер): настоящий минимальный стек IPv4.
// - ARP по RFC 826: кэш, запросы broadcast, повторы, очередь пакетов в ожидании,
//   обучение на любых ARP, ответ только когда спрашивают наш адрес
// - IPv4: приём только своих/broadcast кадров, решение о next-hop по маске,
//   TTL, контрольные суммы
// - ICMP: echo request/reply (ping), destination unreachable
#pragma once
#include "Node.h"
#include "Udp.h"
#include "Services.h"
#include "Tcp.h"
#include "Dhcp.h"
#include "Dns.h"
#include "Http.h"
#include <map>
#include <deque>
#include <optional>
#include <algorithm>

namespace net {

// ARP-запись: динамическая, время жизни — как в Windows/Linux (минуты)
struct ArpEntry {
    Mac mac;
    Ns learnedAt;
    bool complete = true;
};

// пакет, ждущий разрешения ARP — поведение настоящего стека
struct PendingPkt {
    Ipv4 nextHop;
    std::vector<uint8_t> ipPayload; // собранный IPv4-пакет целиком (начиная с заголовка)
};

struct HostAdapter {
    Ipv4 ip,mask{0xffffff00},gateway,dnsServerAddr;
    int prefixLen=24,metric=10;
    std::map<Ipv4,ArpEntry> arpCache;
    std::deque<PendingPkt> arpWaiters;
    std::map<Ipv4,bool> arpPending;
    uint32_t epochArp=0,svcEpoch=0;
    DhcpClient dhcpClient;
    bool dhcpClientOn=false;
    bool online=false;
    const Link* link=nullptr;
    bool subnet(Ipv4 dst)const{return (dst.v&mask.v)==(ip.v&mask.v);}
    void resetNeighbors(){arpCache.clear();arpWaiters.clear();arpPending.clear();++epochArp;}
};

class Host : public Node, public HostAdapter {
public:
    Engine* eng=nullptr;
    // icmp echo состояние для ping
    uint16_t ipIdCounter = 1;

    // журнал консоли — что команда ping напечатала бы
    std::function<void(const std::string&)> log;

    // активные ping-задачи: ключ — (ident)
    struct PingJob {
        Ipv4 dst;
        uint16_t ident;
        int sent = 0, received = 0;
        int count = 4;          // как в Windows по умолчанию
        Ns rttSum = 0,arpSum=0;
        struct Stamp {Ns sent=0,arp=0;};
        bool running = true;
        uint32_t epoch = 0;
        std::map<uint16_t, Stamp> sentAt; // time at application send + initial neighbour lookup
    };
    std::map<uint16_t, PingJob> pings;
    uint16_t nextIdent = 1;

    // traceroute: TTL от 1, шлём echo, ждём time exceeded
    struct TraceJob {
        Ipv4 dst;
        int ttl = 1;
        int maxHops = 30;
        bool running = true;
        std::map<int, Ipv4> hops;
        uint32_t epoch = 0;
    };
    std::map<uint16_t, TraceJob> traces;
    uint16_t nextTraceId = 32768;
    uint32_t traceGeneration=0;

    // транспортные стеки — настоящие UDP/TCP
    UdpStack udp;
    NetworkServices services;
    TcpStack tcp;
    uint32_t tcpTimerEpoch = 0;
    Ns tcpDue=0;
    bool stacksWired = false;

    // службы
    DhcpServer dhcpServer;
    int dhcpPort=0;
    bool dhcpServerOn = false;
    DnsResolver dns;
    DnsServer dnsServer;
    bool dnsServerOn = false;
    HttpServer httpServer;
    bool httpServerOn = false;
    proxy::Service webProxy;
    std::function<void()> pendingAddress;
    std::function<void()> serveExtras;
    void pumpWeb(){
        if(serveExtras)serveExtras();
        if(httpServerOn)httpServer.pump(tcp,eng);
        if(webProxy.profile.is(proxy::Mode::Server))
            webProxy.pump(tcp,*eng,[this](Ipv4 dst){return sourceFor(dst);});
    }
    void webGet(Ipv4 dst,const std::string& name,const std::string& path,
                std::function<void(bool,const std::string&)> done,uint16_t port=80){
        wireStacks();
        auto& p=webProxy.profile;
        auto src=sourceFor(p.is(proxy::Mode::Client)&&p.route(dst)==proxy::Path::Via?p.relay:dst);
        HttpClient::get(tcp,eng,src,dst,name,path,std::move(done),port,&p);
    }

    // подключить стеки к IP-слою и движку (лениво, при первом использовании)
    void wireStacks() {
        if (stacksWired || !eng) return;
        stacksWired = true;
        services.attach(eng,this,udp,[this](Ipv4 dst){return sourceFor(dst);},
            [this](const std::string& line){if(log)log(line);},[this](){return hostname;});
        udp.output = [this](Ipv4 src, Ipv4 dst, const std::vector<uint8_t>& payload) {
            ipSend(dst, PROTO_UDP, payload, 128,src);
        };
        tcp.output = [this](Ipv4 dst, Ipv4 src, const std::vector<uint8_t>& seg) {
            // исходящий TCP-сегмент уходит от адреса интерфейса
            ipSend(dst, PROTO_TCP, seg, 128,src);
        };
        tcp.now = [this]() { return eng ? eng->now() : 0; };
        tcpDue=0;
        tcp.wakeAt=[this](Ns when){scheduleTcpTick(when);};

        // UDP-сокеты служб
        // DHCP-клиент слушает 68, сервер — 67 (как в жизни)
        udp.bind(68);
        udp.socks[68].onReceive = [this](const UdpSock::Dgram& d) {
            auto pkt = DhcpPkt::parse(d.data.data(), d.data.size());
            auto& iface=adapter(ingress);
            if(iface.dhcpClientOn&&pkt)iface.dhcpClient.handle(*pkt,nic(ingress).mac);
        };
        udp.bind(67);
        udp.socks[67].onReceive = [this](const UdpSock::Dgram& d) {
            if(!dhcpServerOn||ingress!=dhcpPort)return;
            auto pkt = DhcpPkt::parse(d.data.data(), d.data.size());
            if (!pkt) return;
            auto reply = dhcpServer.handle(*pkt, eng ? eng->now() : 0);
            if (reply) {
                std::vector<uint8_t> bytes;
                reply->write(bytes);
                if(!pkt->giaddr.isZero())udp.sendTo(adapter(dhcpPort).ip,67,pkt->giaddr,67,bytes.data(),bytes.size());
                else{
                    // T1 renewal is a routed unicast. Broadcasting the ACK
                    // in the server LAN would strand a client behind a relay.
                    Ipv4 dst=reply->msgType()==DHCP_ACK&&pkt->ciaddr.v&&!(pkt->flags&0x8000)?
                        pkt->ciaddr:Ipv4(0xffffffffu);
                    udp.sendTo(adapter(dhcpPort).ip,67,dst,68,bytes.data(),bytes.size());
                }
            }
        };
        // DNS: сервер на 53 и резолвер на эфемерном
        udp.bind(53);
        udp.socks[53].onReceive = [this](const UdpSock::Dgram& d) {
            if (!dnsServerOn) return;
            auto q = DnsMsg::parse(d.data.data(), d.data.size());
            if (!q || q->qr) return;
            auto ans = dnsServer.answer(*q);
            std::vector<uint8_t> bytes;
            ans.write(bytes);
            udp.sendTo(d.dstIp, 53, d.srcIp, d.srcPort, bytes.data(), bytes.size());
        };
        dns.sendQuery = [this](const std::vector<uint8_t>& q, Ipv4 server) {
            udp.sendTo(sourceFor(server), 53000, server, 53, q.data(), q.size());
        };
        udp.bind(53000);
        udp.socks[53000].onReceive = [this](const UdpSock::Dgram& d) {
            auto m = DnsMsg::parse(d.data.data(), d.data.size());
            if(m&&d.srcIp==dns.server&&d.srcPort==53)dns.handleResponse(*m);
        };
        dns.now = [this]() { return eng ? eng->now() : 0; };
        dns.reschedule = [this](Ns delay) {
            if (eng) eng->scheduleFor(this, delay, [this]() { dns.tick(); });
        };
        for(int i=0;i<adapterCount();++i)wireDhcp(i);
    }

    // Keep at most one live timer at the earliest deadline requested by TCP.
    // Idle hosts have no work in the engine's queue.
    void scheduleTcpTick(Ns when) {
        if(!eng||!when||(tcpDue&&tcpDue<=when))return;
        tcpDue=std::max(when,eng->now()+1);
        auto ep=++tcpTimerEpoch;
        eng->scheduleEpochFor(this,tcpDue-eng->now(),&tcpTimerEpoch,ep,[this](){
            tcpDue=0;
            auto next=tcp.tick();
            pumpWeb();
            if(next)scheduleTcpTick(next);
        });
    }

    explicit Host(Kind k = Kind::Pc) : Node(k) {
        hostname = k == Kind::Server ? "Server" : "PC";
        addPort("eth0");
    }

    #include "HostPorts.inc"

    void onFrame(Port& port, const Frame& frame) override {
        if (!powered) return;
        auto eth = EthHdr::parse(frame);
        if (!eth) return;
        // хост отбрасывает кадры не себе и не broadcast/multicast — как настоящая NIC без promisc
        bool forUs = eth->dst == port.mac || eth->dst.isBroadcast() || eth->dst.isMulticast();
        if (!forUs) {decision="MAC назначения принадлежит другому узлу.";return;}

        const uint8_t* pl = frame.data() + EthHdr::LEN;
        size_t plLen = frame.size() - EthHdr::LEN;

        int i=0;
        if(&port!=ports[0].get()){
            i=adapterIndex(port.name);
            if(i<0)return;
        }
        if (eth->ethertype == ETH_ARP) onArp(pl, plLen,i);
        else if (eth->ethertype == ETH_IPV4) onIpv4(pl, plLen,i);
        else if (eth->ethertype == ETH_IPV6 && receive6) receive6(i,pl,plLen,eth->src);
    }

    void onIpv4(const uint8_t* p,size_t len,int i=0){
        auto ip=adapter(i).ip;
        auto h = Ipv4Hdr::parse(p, len);
        if (!h) return; // битая контрольная сумма — молча отбросить, как в жизни
        if (h->totalLen > len || h->totalLen < Ipv4Hdr::LEN) return; // усечённый/битый — в мусор
        // принимаем только нам или broadcast
        if (h->dst != ip && !isLocalBroadcast(h->dst,i)) { decision="IPv4 предназначен другому узлу."; return; }
        decision = h->dst==ip ? "Адрес IPv4 совпал. Данные переданы протоколу верхнего уровня." : "Принята широковещательная дейтаграмма.";

        const uint8_t* payload = p + Ipv4Hdr::LEN;
        size_t plLen = h->totalLen - Ipv4Hdr::LEN;

        if (h->proto == PROTO_ICMP) {
            if(plLen<4||ipChecksum(payload,plLen)){decision="Ошибка контрольной суммы ICMP.";return;}
            if(h->dst==ip&&!ip.isZero())onIcmp(*h,payload,plLen);
        }
        else if (h->proto == PROTO_UDP) {
            wireStacks();
            int previous=ingress;ingress=i;
            bool consumed=udp.input(h->src,h->dst,payload,plLen);
            ingress=previous;
            if (!consumed && plLen >= 8 && h->dst == ip)
                icmpSendUnreachable(h->src, p, ICMP_UNREACH_PORT); // порт закрыт — как в жизни
        }
        else if (h->proto == PROTO_TCP) {
            wireStacks();
            if(httpServerOn&&!httpServer.running)httpServer.pump(tcp,eng);
            if(tcp.input(h->src,h->dst,payload,plLen))pumpWeb();
        }
    }

    // traceroute: серия echo с нарастающим TTL — каждый маршрутизатор на пути
    // пришлёт time exceeded, а цель — echo reply
    void traceroute(Ipv4 dst, int maxHops = 30) {
        if (!eng) return;
        wireStacks();
        if (traces.size()>=48)for(auto it=traces.begin();it!=traces.end()&&traces.size()>32;){
            if(!it->second.running)it=traces.erase(it);else ++it;
        }
        if(nextTraceId<32768)nextTraceId=32768;
        for(unsigned n=0;n<32768;++n){
            if(!traces.count(nextTraceId))break;
            if(++nextTraceId==0)nextTraceId=32768;
        }
        if(traces.count(nextTraceId)||pings.count(nextTraceId))return;
        uint16_t id = nextTraceId++;
        TraceJob job;
        job.dst = dst; job.maxHops = maxHops;
        traces[id] = job;
        uint32_t ep=traces[id].epoch=++traceGeneration;
        if (log) log("\nТрассировка маршрута к " + dst.str() + ":");
        sendTraceProbe(id, ep);
    }

    void sendTraceProbe(uint16_t id, uint32_t ep) {
        auto it = traces.find(id);
        if (it == traces.end() || !it->second.running || !eng) return;
        auto& job = it->second;
        int ttl = job.ttl;
        std::vector<uint8_t> pl(8 + 32);
        pl[0] = ICMP_ECHO;
        wr16(pl.data() + 4, id);
        wr16(pl.data() + 6, uint16_t(ttl));
        wr16(pl.data() + 2, 0);
        wr16(pl.data() + 2, ipChecksum(pl.data(), pl.size()));
        ipSend(job.dst, PROTO_ICMP, pl, uint8_t(ttl)); // TTL = номеру хопа — суть traceroute!
        eng->scheduleFor(this, 500 * MS, [this, id, ep, ttl]() {
            auto it2 = traces.find(id);
            if (it2 == traces.end() || it2->second.epoch!=ep || !it2->second.running) return;
            auto& j = it2->second;
            if (!j.hops.count(ttl) && log)
                log("  " + std::to_string(ttl) + "   * * *  Превышен интервал ожидания.");
            j.ttl++;
            if (j.ttl <= j.maxHops) sendTraceProbe(id, ep);
            else j.running = false;
        });
    }

    void onIcmp(const Ipv4Hdr& ip4, const uint8_t* p, size_t len) {
        if (len < 4) return;
        uint8_t type = p[0];
        // time exceeded / unreachable: внутри — начало нашего исходного пакета
        if ((type == ICMP_TIME_EXCEEDED || type == ICMP_DEST_UNREACH) && len >= 8 + Ipv4Hdr::LEN + 8) {
            const uint8_t* orig = p + 8;
            auto oh = Ipv4Hdr::parse(orig, len - 8);
            if (oh && oh->proto == PROTO_ICMP) {
                const uint8_t* oicmp = orig + Ipv4Hdr::LEN;
                uint16_t oident = rd16(oicmp + 4);
                int oseq = rd16(oicmp + 6);
                auto tr = traces.find(oident);
                if (tr != traces.end() && tr->second.running && tr->second.dst==oh->dst && oseq==tr->second.ttl) {
                    tr->second.hops[oseq] = ip4.src;
                    if (log) log("  " + std::to_string(oseq) + "   " + ip4.src.str() +
                                 (type == ICMP_TIME_EXCEEDED ? "" : "  [!Н]"));
                } else if (type == ICMP_DEST_UNREACH) {
                    if (log) log("Ответ от " + ip4.src.str() + ": Заданный узел недоступен.");
                }
            }
        }
        if (type == ICMP_ECHO && len >= 8) {
            // echo reply: копируем identifier/sequence/данные, меняем тип на 0
            std::vector<uint8_t> reply(p, p + len);
            reply[0] = ICMP_ECHOREPLY;
            wr16(reply.data() + 2, 0);
            wr16(reply.data() + 2, ipChecksum(reply.data(), reply.size()));
            ipSend(ip4.src, PROTO_ICMP, reply,128,ip4.dst);
        } else if (type == ICMP_ECHOREPLY && len >= 8) {
            uint16_t ident = rd16(p + 4), seq = rd16(p + 6);
            auto tr = traces.find(ident);
            if (tr != traces.end() && tr->second.running && tr->second.dst==ip4.src && seq==tr->second.ttl) {
                tr->second.hops[seq] = ip4.src;
                if (log) log("  " + std::to_string(seq) + "   " + ip4.src.str() + "\nТрассировка завершена.");
                tr->second.running = false;
            }
            auto it = pings.find(ident);
            if (it != pings.end() && it->second.running && it->second.dst==ip4.src) {
                auto st = it->second.sentAt.find(seq);
                if (st != it->second.sentAt.end() && eng) {
                    Ns rtt = eng->now() - st->second.sent;
                    const Ns arp=st->second.arp;
                    it->second.arpSum+=arp;
                    it->second.received++;
                    it->second.rttSum += rtt;
                    it->second.sentAt.erase(st);
                    if (log) log("Ответ от " + ip4.src.str() + ": число байт=" +
                                 std::to_string(len - 8) + " время=" +
                                 durationRu(rtt) + " TTL=" +
                                 std::to_string(ip4.ttl) + (arp?" (из них ARP "+durationRu(arp)+")":""));
                }
            }
        }
    }

    // ICMP destination unreachable с копией начала исходного пакета (RFC 792)
    void icmpSendUnreachable(Ipv4 dst, const uint8_t* origPkt, uint8_t code) {
        std::vector<uint8_t> pl(8 + Ipv4Hdr::LEN + 8);
        pl[0] = ICMP_DEST_UNREACH; pl[1] = code;
        wr16(pl.data() + 2, 0);
        std::copy_n(origPkt, Ipv4Hdr::LEN + 8, pl.data() + 8);
        wr16(pl.data() + 2, ipChecksum(pl.data(), pl.size()));
        ipSend(dst, PROTO_ICMP, pl,128,Ipv4(rd32(origPkt+16)));
    }

    // ---------- ping ----------

    // запуск ping: 4 эхо-запроса с интервалом 1 с (как в Windows)
    void ping(Ipv4 dst, int count = 4) {
        if (!eng) return;
        if(pings.size()>=96)for(auto it=pings.begin();it!=pings.end()&&pings.size()>64;){
            if(!it->second.running)it=pings.erase(it);else ++it;
        }
        if(pings.count(nextIdent)&&pings.at(nextIdent).running)return;
        count=std::clamp(count,1,1000);
        uint16_t ident = nextIdent++;
        if(nextIdent==0||nextIdent>=32768)nextIdent=1;
        PingJob job;
        job.dst = dst; job.ident = ident; job.count = count;
        // Move trace identifiers outside the running ping sequence space.
        pings[ident] = job;
        uint32_t ep = ++pings[ident].epoch;
        if (log) log("Обмен пакетами с " + dst.str() + " по 32 байт:");

        for (int i = 0; i < count; i++) {
            eng->scheduleEpochFor(this, i * SEC, &pings[ident].epoch, ep, [this, ident, i]() {
                auto& job = pings[ident];
                if (!job.running || !powered) return;
                // ICMP echo: type 8, код 0, ident, seq, 32 байта данных (как в Windows)
                std::vector<uint8_t> pl(8 + 32);
                pl[0] = ICMP_ECHO;
                wr16(pl.data() + 4, ident);
                wr16(pl.data() + 6, uint16_t(i + 1));
                for (int k = 0; k < 32; k++) pl[8 + k] = uint8_t(0x61 + (k % 23)); // abc..w
                wr16(pl.data() + 2, 0);
                wr16(pl.data() + 2, ipChecksum(pl.data(), pl.size()));
                job.sent++;
                job.sentAt[uint16_t(i + 1)] = {eng->now(),0};
                ipSend(job.dst, PROTO_ICMP, pl);
            });
        }
        // статистика после окончания + таймаут на последний ответ
        eng->scheduleEpochFor(this, count * SEC + 2 * SEC, &pings[ident].epoch, ep, [this, ident]() {
            auto& job = pings[ident];
            int lost = job.sent - job.received;
            if (log) {
                log("Статистика ping для " + job.dst.str() + ":");
                log("    Пакетов: отправлено = " + std::to_string(job.sent) +
                    ", получено = " + std::to_string(job.received) +
                    ", потеряно = " + std::to_string(lost) +
                    " (" + std::to_string(job.sent ? 100 * lost / job.sent : 0) + "% потерь)");
                if (job.received)
                    log("    Среднее время приема-передачи: " +
                        durationRu(job.rttSum / job.received));
            }
            job.running = false;
        });
    }
};

} // namespace net
