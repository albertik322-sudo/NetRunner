// Host.h -- конечный хост (ПК/сервер): настоящий минимальный стек IPv4.
// - ARP по RFC 826: кэш, запросы broadcast, повторы, очередь пакетов в ожидании,
//   обновление известных записей, разрешение адреса для своего сегмента
// - IPv4: приём только своих/broadcast кадров, решение о next-hop по маске,
//   TTL, контрольные суммы
// - ICMP: echo request/reply (ping), destination unreachable
#pragma once
#include "Node.h"
#include "Ipv4Fragments.h"
#include "LabelStack.h"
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

// The cache retention limit and positive reachability are different clocks.
struct ArpEntry {
    Mac mac;
    Ns learnedAt=0;
    bool complete = true;
    enum State : uint8_t { Reachable, Stale, Delay, Probe } state=Reachable;
    uint32_t validation=0,binding=0;
    static constexpr Ns hostLifetime=120*SEC,routerLifetime=14400*SEC;
    bool alive(Ns now,Ns ttl=hostLifetime)const{return complete&&now>=learnedAt&&now-learnedAt<ttl;}
};
using ArpTable=std::map<Ipv4,ArpEntry>;
inline ArpTable::iterator currentNeighbor(ArpTable& cache,Ipv4 ip,Ns now,Ns ttl=ArpEntry::hostLifetime){
    auto it=cache.find(ip);
    if(it!=cache.end()&&!it->second.alive(now,ttl)){cache.erase(it);return cache.end();}
    return it;
}
// RFC 826 merge: update an existing sender, but do not populate every
// unrelated host's table merely because an ARP request was broadcast.
inline bool mergeNeighbor(ArpTable& entries,const ArpPkt& a,bool targeted,Ns now,Ns ttl){
    if(!a.spa.v||a.spa.v>=0xe0000000||a.sha.isMulticast()||a.sha.isZero())return false;
    auto row=currentNeighbor(entries,a.spa,now,ttl);
    if(!targeted&&row==entries.end())return false;
    if(row==entries.end()&&entries.size()>=4096){
        auto oldest=std::min_element(entries.begin(),entries.end(),[](auto& l,auto& r){return l.second.learnedAt<r.second.learnedAt;});
        entries.erase(oldest);
    }
    entries[a.spa]={a.sha,now,true};return true;
}

// пакет, ждущий разрешения ARP — поведение настоящего стека
struct PendingPkt {
    Ipv4 nextHop;
    std::vector<uint8_t> ipPayload; // собранный IPv4-пакет целиком (начиная с заголовка)
    int parent=0;
    Ns since=0;
};

struct HostAdapter {
    Ipv4 ip,mask{0xffffff00},gateway,dnsServerAddr;
    int prefixLen=24,metric=10;
    unsigned ipMtu=1500;
    std::map<Ipv4,ArpEntry> arpCache;
    std::deque<PendingPkt> arpWaiters;
    std::map<Ipv4,uint32_t> arpPending;
    uint32_t epochArp=0,svcEpoch=0,arpSerial=0;
    DhcpClient dhcpClient;
    bool dhcpClientOn=false;
    bool online=false;
    const Link* link=nullptr;
    bool subnet(Ipv4 dst)const{return (dst.v&mask.v)==(ip.v&mask.v);}
    std::pair<int,Ipv4> route(Ipv4 dst)const{
        if(dst.isLimitedBroadcast()||dst==ip)return {32,dst};
        bool direct=subnet(dst);
        int bits=direct?prefixLen:gateway.v?0:-1;
        Ipv4 hop=direct?dst:gateway;
        if(dhcpClientOn&&dhcpClient.usable())for(const auto& r:dhcpClient.routes){
            if(r.bits>bits&&r.matches(dst)){bits=r.bits;hop=r.gateway.v?r.gateway:dst;}
        }
        return {bits,hop};
    }
    void resetNeighbors(){arpCache.clear();arpWaiters.clear();arpPending.clear();++epochArp;}
};

class Host : public Node, public HostAdapter {
    uint8_t configuredTtl=0;
    uint32_t nextBinding=0;
public:
    // One IPv4 stack per host. Only locally originated packets use this default.
    uint8_t profileTtl() const { return kind==Kind::Server ? 64 : 128; }
    uint8_t defaultTtl() const { return configuredTtl ? configuredTtl : profileTtl(); }
    bool setDefaultTtl(int hops) {
        if(hops<1||hops>255)return false;
        configuredTtl=uint8_t(hops);
        return true;
    }

    Engine* eng=nullptr;
    // icmp echo состояние для ping
    uint16_t ipIdCounter = 1;
    ip4::Reassembly fragments;
    uint64_t fragmentsSent=0,mtuErrors=0;

    // журнал консоли — что команда ping напечатала бы
    std::function<void(const std::string&)> log;

    // активные ping-задачи: ключ — (ident)
    struct PingJob {
        Ipv4 dst,bound,source;
        std::string failure;
        uint16_t ident;
        int sent = 0, received = 0;
        int count = 4;          // как в Windows по умолчанию
        Ns rttSum = 0,arpSum=0;
        int bytes=32;uint8_t ttl=0,traffic=0;bool df=false;uint16_t reportedMtu=0;
        struct Stamp {Ns sent=0,arp=0;Ipv4 source;};
        bool running = true;
        uint32_t epoch = 0;
        std::map<uint16_t, Stamp> sentAt; // time at application send + initial neighbour lookup
    };
    std::map<uint16_t, PingJob> pings;
    uint16_t nextIdent = 1;
    // Observe validated echo replies independently of interactive ping jobs.
    std::function<void(Ipv4,const uint8_t*,size_t)> onEchoReply;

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
    // Linux server profiles accept ECN on incoming connections by default.
    // The existing desktop profile actively negotiates it.
    int tcpSetting(const std::string& key)const{
        const auto& c=tcp.cfg;
        if(key=="ecn")return c.ecnMode();
        if(key=="sack")return c.sack;
        if(key=="timestamps")return c.timestampMode();
        if(key=="window_scaling")return c.scaling;
        return -1;
    }
    bool setTcpSetting(const std::string& key,int value){
        if(kind!=Kind::Server||value<0||value>2)return false;
        auto& c=tcp.cfg;
        if(key=="ecn"){c.classicEcn=value!=0;c.passiveEcn=value==2;}
        else if(key=="timestamps"){c.timestamps=value!=0;c.zeroTimestampOffset=value==2;}
        else if(key=="sack"&&value<=1)c.sack=value!=0;
        else if(key=="window_scaling"&&value<=1)c.scaling=value!=0;
        else return false;
        return true;
    }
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
    http::Browser browser;
    bool httpServerOn = false;
    proxy::Service webProxy;
    std::function<void()> pendingAddress;
    std::function<void()> serveExtras;
    void pumpWeb(){
        dns.pump();
        if(serveExtras)serveExtras();
        if(httpServerOn)httpServer.pump(tcp,eng);
        if(webProxy.profile.is(proxy::Mode::Server))
            webProxy.pump(tcp,*eng,[this](Ipv4 dst){return sourceFor(dst);});
    }
    void webGet(Ipv4 dst,const std::string& name,const std::string& path,
                std::function<void(bool,const std::string&)> done,uint16_t port=80,
                http::Options opts={},bool pooled=false,uint32_t opened=0){
        wireStacks();
        auto& p=webProxy.profile;
        auto src=sourceFor(p.is(proxy::Mode::Client)&&p.route(dst)==proxy::Path::Via?p.relay:dst);
        HttpClient::get(tcp,eng,src,dst,name,path,std::move(done),port,&p,std::move(opts),pooled?&browser:nullptr,opened);
    }

    // подключить стеки к IP-слою и движку (лениво, при первом использовании)
    void wireStacks() {
        if (stacksWired || !eng) return;
        stacksWired = true;
        tcp.clientPorts.seed(nic().mac,6,eng->now());
        udp.clientPorts.seed(nic().mac,17,eng->now());
        services.attach(eng,this,udp,[this](Ipv4 dst){return sourceFor(dst);},
            [this](const std::string& line){if(log)log(line);},[this](){return hostname;});
        udp.output = [this](Ipv4 src, Ipv4 dst, const std::vector<uint8_t>& payload) {
            auto sock=payload.size()>=2?udp.socks.find(rd16(payload.data())):udp.socks.end();
            ipSend(dst,PROTO_UDP,payload,defaultTtl(),src,false,sock==udp.socks.end()?0:sock->second.dscp);
        };
        httpServer.localTime=[this](){return Ns(std::max<int64_t>(0,services.clock.now(eng->now())));};
        tcp.routeMtu=[this](Ipv4 source,Ipv4 remote){
            auto i=egress(remote,source);return i>=0?adapter(i).ipMtu:1500u;
        };
        if(kind==Kind::Server){
            tcp.identifyPath=[this](Ipv4 local,Ipv4 remote){
                auto row=outgoingNeighbor(local,remote);
                return row?row->binding:0u;
            };
            tcp.confirmPath=[this](Ipv4 local,Ipv4 remote,uint32_t binding){
                // A late ACK cannot validate a new next hop. The return
                // path may be asymmetric, so check the outbound mapping.
                auto row=outgoingNeighbor(local,remote);
                if(row&&row->binding==binding){
                    row->state=ArpEntry::Reachable;row->validation=0;row->learnedAt=eng->now();
                }
            };
        }
        tcp.output = [this](Ipv4 dst, Ipv4 src, const std::vector<uint8_t>& seg,ecn::Code code,uint8_t dscp) {
            // исходящий TCP-сегмент уходит от адреса интерфейса
            ipSend(dst, PROTO_TCP, seg, defaultTtl(),src,true,dscp,code);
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
            if(d.srcPort==67&&iface.dhcpClientOn&&pkt&&
               (isLocalBroadcast(d.dstIp,ingress)||d.dstIp==pkt->yiaddr))
                iface.dhcpClient.handle(*pkt,nic(ingress).mac);
        };
        udp.bind(67);
        udp.socks[67].onReceive = [this](const UdpSock::Dgram& d) {
            if(!dhcpServerOn||ingress!=dhcpPort)return;
            auto pkt = DhcpPkt::parse(d.data.data(), d.data.size());
            if(!pkt||pkt->hops>16||d.srcPort!=(pkt->giaddr.v?67:68))return;
            auto origin=pkt->giaddr.v?pkt->giaddr:(pkt->ciaddr.v?pkt->ciaddr:adapter(dhcpPort).ip);
            if((origin.v^dhcpServer.poolStart.v)&dhcpServer.mask.v)return;
            auto reply = dhcpServer.handle(*pkt, eng ? eng->now() : 0);
            if (reply) {
                auto dst=reply->clientDestination();
                if(!pkt->giaddr.v&&!pkt->ciaddr.v&&!dst.isLimitedBroadcast()){
                    sendLocalDhcp(dhcpPort,*reply,adapter(dhcpPort).ip,dst,reply->chaddr);
                    return;
                }
                std::vector<uint8_t> bytes;
                reply->write(bytes);
                if(!pkt->giaddr.isZero())udp.sendTo(adapter(dhcpPort).ip,67,pkt->giaddr,67,bytes.data(),bytes.size());
                else{
                    // T1 renewal is a routed unicast. Broadcasting the ACK
                    // in the server LAN would strand a client behind a relay.
                    udp.sendTo(adapter(dhcpPort).ip,67,dst,68,bytes.data(),bytes.size());
                }
            }
        };
        dns.attach(*eng,this,udp,tcp,dnsServer,[this](Ipv4 dst){return sourceFor(dst);});
        dns.listen(dnsServerOn);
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
        tcp.cfg.passiveEcn=k==Kind::Server;
        if(k==Kind::Server)tcp.cfg.rxWindow.reset();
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
        if (eth->ethertype == ETH_ARP) onArp(pl,plLen,i,eth->dst==port.mac);
        else if (eth->ethertype == ETH_IPV4) onIpv4(pl, plLen,i);
        else if (eth->ethertype == ETH_IPV6 && receive6) receive6(i,pl,plLen,eth->src);
    }

    void onIpv4(const uint8_t* p,size_t len,int i=0){
        auto ip=adapter(i).ip;
        auto h = Ipv4Hdr::parse(p, len);
        if (!h) return; // битая контрольная сумма — молча отбросить, как в жизни
        if (h->totalLen > len || h->totalLen < Ipv4Hdr::LEN) return; // усечённый/битый — в мусор
        // A raw DHCP listener can receive an OFFER/ACK before binding
        // yiaddr. Check the UDP ports after fragment reassembly.
        bool earlyDhcp=h->dst!=ip&&!isLocalBroadcast(h->dst,i);
        if(earlyDhcp&&(ip.v||h->proto!=PROTO_UDP||!adapter(i).dhcpClientOn||
                      !adapter(i).dhcpClient.awaitingUnicast(h->dst))){
            decision="IPv4 предназначен другому узлу.";return;
        }
        if(!ip4::valid(*h)) {decision="Некорректные флаги или размер IPv4.";return;}
        if(ip4::fragmented(*h)){
            if(!eng)return;
            auto result=fragments.input(*eng,this,i,*h,p,[this](int port,const auto& first){
                if(powered&&port>=0&&port<adapterCount()&&adapter(port).ip.v==rd32(first.data()+16))
                    icmpSendError(Ipv4(rd32(first.data()+12)),first.data(),first.size(),ICMP_TIME_EXCEEDED,1);
            });
            if(result.status==ip4::Reassembly::Result::Delivered){
                onIpv4(result.packet.data(),result.packet.size(),i);
                decision=result.explanation()+" "+decision;
            }else decision=result.explanation();
            return;
        }
        const uint8_t* payload = p + Ipv4Hdr::LEN;
        size_t plLen = h->totalLen - Ipv4Hdr::LEN;
        if(earlyDhcp&&(plLen<UdpHdr::LEN||rd16(payload)!=67||rd16(payload+2)!=68)){
            decision="IPv4 предназначен другому узлу.";return;
        }
        decision = earlyDhcp ? "Ответ DHCP на предложенный адрес передан клиенту до настройки IPv4." :
            h->dst==ip ? "Адрес IPv4 совпал. Данные переданы протоколу верхнего уровня." : "Принята широковещательная дейтаграмма.";

        if (h->proto == PROTO_ICMP) {
            if(plLen<4||ipChecksum(payload,plLen)){decision="Ошибка контрольной суммы ICMP.";return;}
            if(h->dst==ip&&!ip.isZero())onIcmp(*h,payload,plLen);
        }
        else if (h->proto == PROTO_UDP) {
            wireStacks();
            if(plLen>=8&&rd16(payload+2)==DNS_PORT){
                if(h->dst!=ip||!ip.v)return;
                dns.listen(dnsServerOn);
            }
            int previous=ingress;ingress=i;
            bool consumed=udp.input(h->src,h->dst,payload,plLen);
            ingress=previous;
            if (!consumed && plLen >= 8 && h->dst == ip)
                icmpSendError(h->src,p,len,ICMP_DEST_UNREACH,ICMP_UNREACH_PORT);
        }
        else if (h->proto == PROTO_TCP) {
            if(h->dst!=ip||!ip.v||!h->src.v||isLocalBroadcast(h->src,i)||(h->src.v>>28)>=14){
                decision="TCP принимает только одноадресные сегменты.";return;
            }
            wireStacks();
            if(plLen>=20&&rd16(payload+2)==DNS_PORT)dns.listen(dnsServerOn);
            if(httpServerOn&&!httpServer.running)httpServer.pump(tcp,eng);
            if(tcp.input(h->src,h->dst,payload,plLen,ecn::get(h->tos)))pumpWeb();
        }else if(h->dst==ip&&ip.v){
            icmpSendError(h->src,p,len,ICMP_DEST_UNREACH,ICMP_UNREACH_PROTO);
            decision="Протокол IPv4 не поддерживается. Возвращаем ICMP Protocol Unreachable.";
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
            if(oh&&oh->proto==PROTO_TCP&&type==ICMP_DEST_UNREACH&&p[1]==4){
                if(tcp.tooBig(ip4.dst,orig,len-8,rd16(p+6))){
                    ++mtuErrors;
                    decision="TCP получил ICMP 3/4. MTU пути к "+oh->dst.str()+" снижен до "+
                        std::to_string(tcp.paths.at({ip4.dst,oh->dst}).mtu)+" байт. Крупные сегменты переданы заново.";
                }else decision="ICMP 3/4 не соответствует ожидающему подтверждения TCP-сегменту или не уменьшает MTU.";
                return;
            }
            if (oh && oh->proto == PROTO_ICMP && !ip4::start(*oh) && oh->src==ip4.dst) {
                const uint8_t* oicmp = orig + Ipv4Hdr::LEN;
                uint16_t oident = rd16(oicmp + 4);
                int oseq = rd16(oicmp + 6);
                if(oicmp[0]!=ICMP_ECHO||oicmp[1])return;
                auto tr = traces.find(oident);
                if (tr != traces.end() && tr->second.running && tr->second.dst==oh->dst && oseq==tr->second.ttl) {
                    tr->second.hops[oseq] = ip4.src;
                    auto labels=mpls::quotedLabels(p,len);
                    if (log) log("  " + std::to_string(oseq) + "   " + ip4.src.str() +
                                 (type == ICMP_TIME_EXCEEDED ? "" : "  [!Н]")+(labels.empty()?"":"   MPLS "+labels));
                }else if(auto job=pings.find(oident);job!=pings.end()&&job->second.running&&
                          job->second.dst==oh->dst){
                    auto& waiting=job->second.sentAt;
                    auto stamp=waiting.find(uint16_t(oseq));
                    if(stamp==waiting.end()||stamp->second.source!=oh->src)return;
                    waiting.erase(stamp);
                    std::string reason="узел недоступен";
                    if(type==ICMP_TIME_EXCEEDED)reason=p[1]==1?"истекло время сборки IPv4":"исчерпан TTL";
                    else if(p[1]==4){
                        ++mtuErrors;job->second.reportedMtu=rd16(p+6);
                        reason="требуется фрагментация, но установлен DF";
                        if(rd16(p+6))reason+=". MTU следующего участка "+std::to_string(rd16(p+6))+" байт";
                    }else if(!p[1])reason="сеть недоступна";
                    if(auto labels=mpls::quotedLabels(p,len);!labels.empty())reason+=". MPLS "+labels;
                    job->second.failure="Ответ от "+ip4.src.str()+". "+reason+".";
                    if(log)log("Ответ от "+ip4.src.str()+": "+reason+".");
                }
            }
        }
        if (type == ICMP_ECHO && len >= 8 && !p[1]) {
            // echo reply: копируем identifier/sequence/данные, меняем тип на 0
            std::vector<uint8_t> reply(p, p + len);
            reply[0] = ICMP_ECHOREPLY;
            wr16(reply.data() + 2, 0);
            wr16(reply.data() + 2, ipChecksum(reply.data(), reply.size()));
            // Reflect the received DS octet, but originate a fresh TTL (Linux icmp_reply).
            ipSend(ip4.src,PROTO_ICMP,reply,defaultTtl(),ip4.dst,false,ip4.tos>>2,ecn::get(ip4.tos));
        } else if (type == ICMP_ECHOREPLY && len >= 8 && !p[1]) {
            uint16_t ident = rd16(p + 4), seq = rd16(p + 6);
            if(onEchoReply)onEchoReply(ip4.src,p,len);
            auto tr = traces.find(ident);
            if (tr != traces.end() && tr->second.running && tr->second.dst==ip4.src && seq==tr->second.ttl && len==40 &&
                std::all_of(p+8,p+len,[](uint8_t v){return v==0;})) {
                tr->second.hops[seq] = ip4.src;
                if (log) log("  " + std::to_string(seq) + "   " + ip4.src.str() + "\nТрассировка завершена.");
                tr->second.running = false;
            }
            auto it = pings.find(ident);
            if (it != pings.end() && it->second.running && it->second.dst==ip4.src) {
                auto st = it->second.sentAt.find(seq);
                if (st != it->second.sentAt.end() && eng && ip4.dst==st->second.source &&
                    len==8u+size_t(it->second.bytes)) {
                    for(size_t k=8;k<len;++k)if(p[k]!=uint8_t('a'+(k-8)%23))return;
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
    void icmpSendError(Ipv4 dst,const uint8_t* origPkt,size_t available,uint8_t type,uint8_t code){
        auto pl=ip4::errorMessage(origPkt,available,type,code);
        if(pl.empty())return;
        ipSend(dst,PROTO_ICMP,pl,defaultTtl(),Ipv4(rd32(origPkt+16)));
    }

    // ---------- ping ----------

    // запуск ping: 4 эхо-запроса с интервалом 1 с (как в Windows)
    void ping(Ipv4 dst,int count=4,int bytes=32,bool df=false){
        ping(dst,count,bytes,df,defaultTtl());
    }
    void ping(Ipv4 dst,int count,int bytes,bool df,int ttl,Ipv4 bound={},uint8_t traffic=0){
        if(!eng||bytes<0||bytes>65500||ttl<1||ttl>255)return;
        if(pings.size()>=96)for(auto it=pings.begin();it!=pings.end()&&pings.size()>64;){
            if(!it->second.running)it=pings.erase(it);else ++it;
        }
        if(pings.count(nextIdent)&&pings.at(nextIdent).running)return;
        count=std::clamp(count,1,1000);
        uint16_t ident = nextIdent++;
        if(nextIdent==0||nextIdent>=32768)nextIdent=1;
        PingJob job;
        job.dst=dst;job.bound=bound;job.ident=ident;job.count=count;job.bytes=bytes;job.df=df;job.ttl=uint8_t(ttl);
        job.traffic=traffic;
        // Move trace identifiers outside the running ping sequence space.
        pings[ident] = job;
        uint32_t ep = ++pings[ident].epoch;
        if(log)log("Обмен пакетами с "+dst.str()+" по "+std::to_string(bytes)+" байт"+(df?"   DF":"")+":");

        for (int i = 0; i < count; i++) {
            eng->scheduleEpochFor(this, i * SEC, &pings[ident].epoch, ep, [this, ident, i]() {
                auto& job = pings[ident];
                if (!job.running || !powered) return;
                std::vector<uint8_t> pl(8+job.bytes);
                pl[0] = ICMP_ECHO;
                wr16(pl.data() + 4, ident);
                wr16(pl.data() + 6, uint16_t(i + 1));
                for (int k = 0; k < job.bytes; k++) pl[8 + k] = uint8_t(0x61 + (k % 23)); // abc..w
                wr16(pl.data() + 2, 0);
                wr16(pl.data() + 2, ipChecksum(pl.data(), pl.size()));
                job.sent++;
                int out=egress(job.dst,job.bound);
                if(out<0){
                    job.failure="Нет маршрута к "+job.dst.str()+". Проверьте адрес, шлюз и подключение.";
                    if(log)log(job.failure);
                    return;
                }
                job.source=adapter(out).ip;job.failure.clear();
                job.sentAt[uint16_t(i + 1)] = {eng->now(),0,job.source};
                ipSendFrom(job.source,job.dst,PROTO_ICMP,pl,job.ttl,out,job.df,job.traffic>>2,ecn::get(job.traffic));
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
