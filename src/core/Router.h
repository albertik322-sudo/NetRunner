// Router.h -- маршрутизатор: честная пересылка IPv4 по RFC 1812.
// - на каждом интерфейсе свой IP/маска, свой ARP-кэш
// - connected-сети появляются из настроек интерфейсов, статические маршруты — из конфига
// - longest prefix match — как в настоящей таблице маршрутизации
// - TTL-- при пересылке; TTL=0 -> ICMP time exceeded отправителю
// - нет маршрута -> ICMP net unreachable; нет ARP -> повторы, потом host unreachable
// - пакеты на собственные адреса принимаются (echo reply и т.п.)
#pragma once
#include "Node.h"
#include "Host.h" // ArpEntry
#include "Nat.h"
#include "Hsrp.h"
#include "Bgp.h"
#include "Eigrp.h"
#include "Tunnel.h"
#include "Firewall.h"
#include "LabelStack.h"
#include <map>
#include <vector>
#include <deque>
#include <set>
#include <algorithm>
#include <tuple>

namespace net {

struct Route {
    Ipv4 net;
    Ipv4 mask;
    Ipv4 nextHop;     // нулевой = directly connected
    int ifIndex = -1; // для connected
    bool connected = false;
    int distance=1, metric=0;
    char origin='S';
    int prefixLen() const {
        int n = 0; uint32_t m = mask.v;
        while (m & 0x80000000u) { n++; m <<= 1; }
        return n;
    }
};

// интерфейс маршрутизатора: свой IP, маска, ARP-кэш — как в жизни
struct Iface {
    Ipv4 ip, mask;
    int prefixLen = 0;
    int parent=-1, vlan=0, cost=1, priority=1;
    int ospfMode=0,helloInterval=10,deadInterval=40,retransmit=5;
    uint32_t bandwidth=0,delay=0; // EIGRP metric inputs, not a physical rate limit
    Ipv4 helper;
    std::string vrf;
    bool mpls=false,ldp=false;
    std::map<Ipv4, ArpEntry> arp;
    std::map<Ipv4, bool> arpPending;
};

class Router : public Node {
public:
    Engine* eng = nullptr;
    // журнал консоли — сюда печатает ping и системные сообщения
    std::function<void(const std::string&)> log;

    UdpStack udp;
    std::function<void(Ipv4,Ipv4,const uint8_t*,size_t)> serviceInput;
    NetworkServices services;
    Ipv4 sourceFor(Ipv4 dst){
        Route r;if(!lookup(dst,r))return {};
        int out=r.connected?r.ifIndex:direct(r.nextHop);
        return out>=0?ifaces[out].ip:Ipv4();
    }
    void wireServices(){
        if(!eng||udp.output)return;
        udp.output=[this](Ipv4 src,Ipv4 dst,const std::vector<uint8_t>& payload){ipSendLocal(dst,PROTO_UDP,payload,src);};
        services.attach(eng,this,udp,[this](Ipv4 dst){return sourceFor(dst);},
            [this](const std::string& s){if(log)log(s);},[this](){return hostname;});
    }
    std::vector<Iface> ifaces;
    mpls::Table labels;
    std::function<void(int,const Ipv4Hdr&,const uint8_t*,size_t)> ldpHello;
    std::function<void()> ldpChanged;
    std::function<std::string()> ldpNeighbors;
    Ipv4 ldpId;
    std::vector<Route> staticRoutes;
    bool ipRouting = true;
    std::vector<Route> learned;
    std::map<std::string,DhcpServer> pools;
    std::vector<std::pair<Ipv4,Ipv4>> exclusions;
    std::string natList;
    int natPort=-1;
    int physical(int i) const {return ifaces[i].parent<0?i:ifaces[i].parent;}
    bool online(int i) const {
        return i>=0 && i<int(ifaces.size()) && ports[i]->up && carrier(*ports[physical(i)]) &&
            (ifaces[i].parent<0 || ifaces[i].vlan>0);
    }
    int direct(Ipv4 dst,const std::string& table={}) const {
        int idx=-1;
        for(int i=0;i<int(ifaces.size());++i) {
            auto& in=ifaces[i];
            if(in.vrf==table && online(i) && !in.ip.isZero() && ((in.ip.v^dst.v)&in.mask.v)==0 &&
                (idx<0 || ifaces[idx].prefixLen<in.prefixLen)) idx=i;
        }
        return idx;
    }
    int addSub(int parent,const std::string& name){
        auto mac=ports[parent]->mac;
        auto* p=addIface(name,ports[parent]->speed);p->mac=mac;
        ifaces.back().parent=parent;
        return int(ifaces.size())-1;
    }
    int findAcl(const std::string& name)const{
        if(name.empty())return -1;
        for(size_t i=0;i<acls.size();++i) if(acls[i].name==name)return int(i);
        return -1;
    }

    int storeAcl(Acl list){
        if(list.name.empty()||findAcl(list.name)>=0)return -1;
        for(int i=0;i<int(acls.size());++i)if(acls[i].name.empty()){
            acls[i]=std::move(list);return i;
        }
        if(acls.size()>=512)return -1;
        acls.push_back(std::move(list));return int(acls.size()-1);
    }
    void removeAcl(int k){
        if(k<0||k>=int(acls.size()))return;
        for(auto it=aclBind.begin();it!=aclBind.end();)
            if(it->second==k)it=aclBind.erase(it);else ++it;
        if(!natList.empty()&&natList==acls[k].name){natList.clear();natPort=-1;nat.clearDynamic();}
        acls[k]=Acl{};
        while(!acls.empty()&&acls.back().name.empty())acls.pop_back();
    }
    // NAT/ACL
    fw::Screen firewall;
    int securityZone(int port)const{
        int use=port>=0&&!firewall.zones.count(port)?physical(port):port;
        return firewall.zone(use);
    }
    Nat nat;
    std::set<int> natInside, natOutside;
    std::vector<Acl> acls;
    std::map<std::pair<int, bool>, int> aclBind; // (ifIndex, inbound) -> index в acls

    // очередь ожидающих ARP пакетов на интерфейс
    struct Waiting { int ifIndex; Ipv4 nextHop; std::vector<uint8_t> pkt; int parent=0; uint16_t etherType=ETH_IPV4; };
    std::deque<Waiting> waiters;
    uint32_t epochArp = 0;

    Router() : Node(Kind::Router) { hostname = "Router"; }

    Port* addIface(const std::string& name, uint64_t speed = 100'000'000) {
        Port* p = addPort(name, speed);
        ifaces.push_back({});
        return p;
    }

    int ifIndexOf(Port& port) {
        for (size_t i = 0; i < ports.size(); i++)
            if (ports[i].get() == &port) return (int)i;
        return -1;
    }

    void setIp(int ifIndex, Ipv4 addr, int prefix) {
        if(ifIndex<0||ifIndex>=int(ifaces.size())||prefix<0||prefix>32) return;
        ifaces[ifIndex].arp.clear();ifaces[ifIndex].arpPending.clear();
        ifaces[ifIndex].ip = addr;
        if(natPort==ifIndex&&nat.insideGlobal!=addr){nat.insideGlobal=addr;nat.table.clear();}
        ifaces[ifIndex].prefixLen = prefix;
        ifaces[ifIndex].mask = Ipv4(maskBits(prefix));
    }

    void addStaticRoute(Ipv4 net, int prefix, Ipv4 nextHop,int distance=1) {
        for(auto& rt:staticRoutes) if(rt.net==net && rt.prefixLen()==prefix && rt.nextHop==nextHop){rt.distance=distance;return;}
        staticRoutes.push_back({net, Ipv4(maskBits(prefix)), nextHop, -1, false,distance});
    }

    // собираем таблицу: connected + статика; longest prefix match
    bool lookup(Ipv4 dst, Route& best, bool includeBgp=true,Ipv4 source={}) {
        int bestLen = -1;
        bool found = false;
        auto consider = [&](const Route& r) {
            if ((dst.v & r.mask.v) != (r.net.v & r.mask.v)) return;
            if(!r.connected && direct(r.nextHop)<0) return;
            if (r.prefixLen()>bestLen || (r.prefixLen()==bestLen && std::tie(r.distance,r.metric)<std::tie(best.distance,best.metric))) {
                best = r; bestLen = r.prefixLen(); found = true;
            }
        };
        for (size_t i = 0; i < ifaces.size(); i++) {
            if (!ifaces[i].vrf.empty() || ifaces[i].ip.isZero() || !online(int(i))) continue;
            Route r;
            r.net = Ipv4(ifaces[i].ip.v & ifaces[i].mask.v);
            r.mask = ifaces[i].mask;
            r.ifIndex = (int)i;
            r.connected = true; r.distance=0;
            consider(r);
        }
        for (auto& r : staticRoutes) consider(r);
        for(auto& r:learned)if(includeBgp||r.origin!='B') consider(r);
        // Do not feed holes in an active area range back through a less
        // specific route (in particular the upstream default).
        if(found)for(auto& block:ospfDiscard)
            if(block.second>best.mask.v&&(dst.v&block.second)==block.first)return false;
        if(found&&source.v&&best.origin=='O'&&ospfPaths>1){
            // Preserve ordering within a flow, including fragments.
            // Use a stable 32-bit flow key and equal-sized next-hop regions.
            std::array<const Route*,16> paths{};
            unsigned count=0;
            for(auto& rt:learned)if(rt.origin=='O'&&rt.net==best.net&&rt.mask==best.mask&&
                rt.distance==best.distance&&rt.metric==best.metric&&direct(rt.nextHop)>=0&&count<paths.size())paths[count++]=&rt;
            if(count>1){
                uint32_t key=source.v*0x9e3779b1u+dst.v;
                key^=key>>16;key*=0x85ebca6bu;key^=key>>13;
                best=*paths[(uint64_t(key)*count)>>32];
            }
        }
        return found;
    }

    bool isOwnAddress(Ipv4 a) const {
        for (int i=0;i<int(ifaces.size());++i) if (ifaces[i].vrf.empty() && !a.isZero() && ((ifaces[i].ip==a && online(i))||!standbyAddress(i,a).isZero())) return true;
        return false;
    }

    // ---------- приём ----------

    void onFrame(Port& port, const Frame& frame) override {
        if (!powered) return;
        auto eth = EthHdr::parse(frame);
        if (!eth) return;
        bool forUs = eth->dst == port.mac || eth->dst.isBroadcast() || eth->dst.isMulticast();

        int idx = ifIndexOf(port);
        const uint8_t* pl = frame.data() + EthHdr::LEN;
        size_t plLen = frame.size() - EthHdr::LEN;

        if(eth->ethertype==ETH_VLAN) {
            if(plLen<4)return;
            int tag=rd16(pl)&4095;
            int match=-1;
            for(int i=0;i<int(ifaces.size());++i)
                if(ifaces[i].parent==idx && ifaces[i].vlan==tag && online(i)){match=i;break;}
            if(match<0){decision="Для VLAN "+std::to_string(tag)+" нет активного подынтерфейса.";return;}
            idx=match;eth->ethertype=rd16(pl+2);pl+=4;plLen-=4;
        }
        if(!forUs&&!standbyMac(idx,eth->dst))return;
        if (eth->ethertype == ETH_ARP) onArp(idx, pl, plLen);
        else if (eth->ethertype == ETH_IPV4) onIpv4(idx, pl, plLen);
        else if (eth->ethertype == ETH_IPV6 && receive6) receive6(idx,pl,plLen,eth->src);
        else if(eth->ethertype==mpls::etherType){
            if(receiveMpls)receiveMpls(idx,pl,plLen,eth->src);
            else labelInput(idx,pl,plLen);
        }
    }

    void onArp(int ifIndex, const uint8_t* p, size_t len) {
        auto a = ArpPkt::parse(p, len);
        if (!a) return;
        Iface& iface = ifaces[ifIndex];
        if (!a->spa.isZero()) {
            iface.arp[a->spa] = {a->sha, eng ? eng->now() : 0, true};
            iface.arpPending.erase(a->spa);
        }
        decision="Обновлена таблица ARP на "+ports[ifIndex]->name+".";
        Mac vmac=standbyAddress(ifIndex,a->tpa);
        bool proxy=!vmac.isZero();
        if(iface.vrf.empty()&&natOutside.count(ifIndex)&&nat.owns(a->tpa))proxy=true;
        if (a->op == ArpPkt::REQUEST && !a->tpa.isZero() && (a->tpa == iface.ip || proxy)) {
            decision+=" Отправлен ARP-ответ.";
            ArpPkt r;
            r.op = ArpPkt::REPLY;
            r.sha = vmac.isZero()?ports[ifIndex]->mac:vmac; r.spa = a->tpa;
            r.tha = a->sha; r.tpa = a->spa;
            std::vector<uint8_t> pl(ArpPkt::LEN);
            r.write(pl.data());
            ethSend(ifIndex, a->sha, ETH_ARP, pl.data(), pl.size(),r.sha);
        }
        flushWaiters(ifIndex);
    }

    void onIpv4(int inIf, const uint8_t* p, size_t len) {
        auto h = Ipv4Hdr::parse(p, len);
        if (!h) return;
        if (h->totalLen > len || h->totalLen < Ipv4Hdr::LEN) return; // усечённый/битый — в мусор

        if((h->flagsFrag&0x3fff)!=0) {decision="Фрагментация не поддерживается.";return;}
        if(!aclCheck(inIf,true,*h,p))return;
        if(inIf>=0&&!ifaces[inIf].vrf.empty()){
            isolatedIp(inIf,ifaces[inIf].vrf,*h,p);return;
        }
        if(inIf>=0&&ifaces[inIf].ldp&&ldpHello&&h->dst.v==0xe0000002U&&h->proto==PROTO_UDP){
            ldpHello(inIf,*h,p+20,h->totalLen-20);return;
        }
        bool own = isOwnAddress(h->dst);
        bool bcast = h->dst.isLimitedBroadcast();
        if (!bcast) for (auto& i : ifaces)
            if (i.vrf.empty() && !i.ip.isZero() && isDirectedBroadcast(h->dst, i.ip, i.prefixLen)) { bcast = true; break; }

        if(inIf>=0&&own&&!bcast&&tunnelInput(*h,p+20,h->totalLen-20))return;
        if (inIf>=0&&controlPacket(inIf,*h,p+20,h->totalLen-20,own||bcast)) return;
        if((h->dst.v>>28)==14) return;
        // NAT на outside-интерфейсе срабатывает ДО проверки "пакет нам":
        // ответный трафик приходит на inside global адрес (= адрес роутера!),
        // но это транзит — как в жизни (RFC 3022, Cisco NAT order of operation)
        if (!bcast && natOutside.count(inIf)) {
            std::vector<uint8_t> pkt(p,p+h->totalLen);
            if(nat.translateIn(pkt,eng?eng->now():0)){
                auto parsed=Ipv4Hdr::parse(pkt.data(),pkt.size());
                if(!parsed||!ipRouting)return;
                std::string before=h->dst.str(),after=parsed->dst.str();
                if((h->proto==PROTO_TCP||h->proto==PROTO_UDP)&&h->totalLen>=28){
                    before+=":"+std::to_string(rd16(p+22));after+=":"+std::to_string(rd16(pkt.data()+22));
                }
                forward(inIf,*parsed,pkt.data(),pkt.size());
                decision="DNAT "+before+" → "+after+". "+decision;
                return;
            }
            if(!own&&nat.owns(h->dst)){
                decision="Для внешнего адреса нет подходящей трансляции или опубликованного порта.";return;
            }
        }

        if (own || bcast) {
            decision="Локальный адрес маршрутизатора. Пакет принят.";
            if(bcast || (h->proto==PROTO_ICMP && ipChecksum(p+20,h->totalLen-20)))return;
            // пакет самому роутеру: отвечаем на ICMP echo — как настоящий
            const uint8_t* payload = p + Ipv4Hdr::LEN;
            if (h->proto == PROTO_ICMP)
                onLocalIcmp(*h, payload, h->totalLen - Ipv4Hdr::LEN);
            if(inIf>=0&&h->proto==PROTO_TCP&&h->totalLen>=40){
                if(rd16(payload)==bgp::port||rd16(payload+2)==bgp::port)bgpInput(*h,payload,h->totalLen-20);
                else if(serviceInput)serviceInput(h->src,h->dst,payload,h->totalLen-20);
            }
            if(h->proto==PROTO_UDP){
                wireServices();
                if(!udp.input(h->src,h->dst,payload,h->totalLen-20))icmpSend(ICMP_DEST_UNREACH,ICMP_UNREACH_PORT,h->src,p);
            }
            if (h->proto == PROTO_ICMP && h->totalLen >= Ipv4Hdr::LEN + 8 && payload[0] == ICMP_ECHO) {
                size_t icmpLen = h->totalLen - Ipv4Hdr::LEN;
                std::vector<uint8_t> reply(payload, payload + icmpLen);
                reply[0] = ICMP_ECHOREPLY;
                wr16(reply.data() + 2, 0);
                wr16(reply.data() + 2, ipChecksum(reply.data(), reply.size()));
                ipSendLocal(h->src, PROTO_ICMP, reply,h->dst);
            }
            return;
        }

        if (!ipRouting) return;
        forward(inIf, *h, p, len);
    }

    // ---------- ping с консоли устройства ----------
    struct RPingJob {
        Ipv4 dst;
        uint16_t ident;
        int sent = 0, received = 0, count = 5; // в IOS по умолчанию 5!
        Ns rttSum = 0,minimum=0,maximum=0;
        bool running=true;
        std::map<uint16_t, Ns> sentAt;
        uint32_t epoch = 0;
    };
    std::map<uint16_t, RPingJob> pingJobs;
    uint16_t nextPingIdent = 1;
    uint16_t ipIdCounterLocal = 1;

    void ping(Ipv4 dst, int count = 5) {
        if (!eng) return;
        if(pingJobs.size()>=96)for(auto it=pingJobs.begin();it!=pingJobs.end()&&pingJobs.size()>64;){
            if(!it->second.running)it=pingJobs.erase(it);else ++it;
        }
        if(pingJobs.count(nextPingIdent)&&pingJobs.at(nextPingIdent).running)return;
        count=std::clamp(count,1,1000);
        uint16_t ident = nextPingIdent++;
        RPingJob job;
        job.dst = dst; job.ident = ident; job.count = count;
        pingJobs[ident] = job;
        pingJobs[ident].epoch++;
        uint32_t ep = pingJobs[ident].epoch;
        if (log) log("Type escape sequence to abort.\nSending " + std::to_string(count) +
                     ", 64-byte ICMP Echos to " + dst.str() + ", timeout is 2 seconds:");
        for (int i = 0; i < count; i++) {
            eng->scheduleEpochFor(this, i * SEC, &pingJobs[ident].epoch, ep, [this, ident, i]() {
                auto& j = pingJobs[ident];
                std::vector<uint8_t> pl(8 + 64);
                pl[0] = ICMP_ECHO;
                wr16(pl.data() + 4, ident);
                wr16(pl.data() + 6, uint16_t(i + 1));
                for (int k = 0; k < 64; k++) pl[8 + k] = uint8_t(0x30 + (k % 10));
                wr16(pl.data() + 2, 0);
                wr16(pl.data() + 2, ipChecksum(pl.data(), pl.size()));
                j.sent++;
                j.sentAt[uint16_t(i + 1)] = eng->now();
                ipSendLocal(j.dst, PROTO_ICMP, pl);
            });
        }
        eng->scheduleEpochFor(this, count * SEC + 2 * SEC, &pingJobs[ident].epoch, ep, [this, ident]() {
            auto& j = pingJobs[ident];
            j.running=false;
            int lost = j.sent - j.received;
            int pct = j.sent ? (j.received * 100 / j.sent) : 0;
            if (log) {
                std::string dots;
                for (int k = 0; k < j.received; k++) dots += "!";
                for (int k = 0; k < lost; k++) dots += ".";
                log(dots);
                log("Success rate is " + std::to_string(pct) + " percent (" +
                    std::to_string(j.received) + "/" + std::to_string(j.sent) + ")" +
                    (j.received ? ", round-trip min/avg/max = " +
                        std::to_string(j.minimum / MS) + "/" +
                        std::to_string(j.rttSum / j.received / MS) + "/" +
                        std::to_string(j.maximum / MS) + " ms" : ""));
            }
        });
    }

    // приём ответов на собственный ping
    bool onLocalIcmp(const Ipv4Hdr& packet, const uint8_t* p, size_t len) {
        if (len < 8) return false;
        if (p[0] == ICMP_ECHOREPLY) {
            uint16_t ident = rd16(p + 4), seq = rd16(p + 6);
            auto it = pingJobs.find(ident);
            if (it != pingJobs.end() && eng && it->second.running && it->second.dst==packet.src) {
                auto st = it->second.sentAt.find(seq);
                if (st != it->second.sentAt.end()) {
                    auto& job=it->second;
                    auto delay=eng->now()-st->second;
                    if(!job.received||delay<job.minimum)job.minimum=delay;
                    job.maximum=std::max(job.maximum,delay);job.rttSum+=delay;
                    ++job.received;job.sentAt.erase(st);
                }
            }
            return true;
        }
        return false;
    }

    // ---------- пересылка (RFC 1812) ----------

    void forward(int inIf, const Ipv4Hdr& h, const uint8_t* p, size_t len) {
        (void)len;
        // TTL истёк — время жизни превышено
        if (h.ttl <= 1) {
            decision="TTL исчерпан. Возвращаем ICMP Time Exceeded.";
            icmpSend(ICMP_TIME_EXCEEDED, 0, h.src, p);
            return;
        }
        auto tunnel=inIf>=0?tunnelFor(h.src,h.dst):nullptr;
        Route r;
        bool knownRoute=!tunnel&&lookup(h.dst,r,true,h.src);
        if(!tunnel&&(!labels.routes.empty()||!labels.learned.empty())&&imposeLabel(inIf,{},h,p,knownRoute?&r:nullptr))return;
        if (!tunnel&&!knownRoute) {
            decision="Маршрут не найден. Возвращаем ICMP Network Unreachable.";
            icmpSend(ICMP_DEST_UNREACH, ICMP_UNREACH_NET, h.src, p);
            return;
        }


        // собрать новый пакет: TTL-1, пересчёт контрольной суммы
        std::vector<uint8_t> pkt(p, p + h.totalLen);
        pkt[8] = h.ttl - 1;
        wr16(pkt.data() + 10, 0);
        wr16(pkt.data() + 10, ipChecksum(pkt.data(), Ipv4Hdr::LEN));
        auto now=eng?eng->now():0;
        std::optional<fw::Result> verdict;
        auto inspect=[&](int out){
            auto& fwFilter=firewall;
            if(!fwFilter.enabled)return true;
            fwFilter.expire(now);
            verdict=fwFilter.decide(fw::Flow::parse(securityZone(inIf),securityZone(out),
                h.src.str(),h.dst.str(),h.proto,p+20,h.totalLen-20),now);
            if(verdict->allow)return true;
            fwFilter.commit(*verdict,now);
            decision=fwFilter.explain(*verdict);
            return false;
        };
        if(tunnel){
            if(!inspect(-tunnel->cfg.id))return;
            if(verdict)firewall.commit(*verdict,now);
            tunnelSend(*tunnel,std::move(pkt));return;
        }

        int outIf;
        Ipv4 nextHop;
        if (r.connected) { outIf = r.ifIndex; nextHop = h.dst; }
        else {
            // рекурсивный lookup для next-hop
            outIf=direct(r.nextHop);if(outIf<0)return;nextHop=r.nextHop;
        }
        if(!inspect(outIf))return;
        // NAT: inside -> outside транслируем источник
        if (natInside.count(inIf) && natOutside.count(outIf)) {
            int index=findAcl(natList);
            bool hasPorts=(h.proto==PROTO_TCP||h.proto==PROTO_UDP)&&h.totalLen>=28;
            bool dynamic=(natPort<0||natPort==outIf)&&(natList.empty()||(index>=0&&acls[index].permits(h.src,h.dst,h.proto,
                 hasPorts?rd16(p+20):0,hasPorts?rd16(p+22):0,h.proto==PROTO_TCP&&h.totalLen>=40?p[33]:0,
                 h.proto==PROTO_ICMP&&h.totalLen>=28?p[20]:-1,h.proto==PROTO_ICMP&&h.totalLen>=28?p[21]:-1)));
            if(!nat.translateOut(pkt,eng?eng->now():0,dynamic)&&nat.failed){
                decision="В пуле NAT закончились свободные адреса или порты. Пакет отброшен.";return;
            }
        }
        // ACL на выходе
        if(!aclCheckVec(outIf,false,pkt))return;
        decision="Выбран "+ports[outIf]->name+", следующий узел "+nextHop.str()+". TTL "+std::to_string(h.ttl)+" → "+std::to_string(h.ttl-1)+".";
        if(rd32(pkt.data()+12)!=h.src.v){
            auto before=h.src.str(),after=Ipv4(rd32(pkt.data()+12)).str();
            if((h.proto==PROTO_TCP||h.proto==PROTO_UDP)&&h.totalLen>=28){
                before+=":"+std::to_string(rd16(p+20));after+=":"+std::to_string(rd16(pkt.data()+20));
            }
            decision+=" SNAT "+before+" → "+after+".";
        }
        if(verdict){firewall.commit(*verdict,now);decision=firewall.explain(*verdict)+" "+decision;}
        ipOut(outIf, nextHop, pkt);
    }

    void ipOut(int ifIndex, Ipv4 nextHop, const std::vector<uint8_t>& pkt,uint16_t etherType=ETH_IPV4) {
        Iface& iface = ifaces[ifIndex];
        auto it = iface.arp.find(nextHop);
        if (it != iface.arp.end() && it->second.complete) {
            ethSend(ifIndex, it->second.mac, etherType, pkt.data(), pkt.size());
            return;
        }
        if (int(waiters.size()) < 256) // защита от переполнения, как в жизни
            waiters.push_back({ifIndex, nextHop, pkt,receiving,etherType});
        arpResolve(ifIndex, nextHop);
    }

    void arpResolve(int index,Ipv4 target,int attempt=1){
        if(!eng || ifaces[index].arpPending.count(target))return;
        ifaces[index].arpPending[target]=true;
        arpSendRequest(index,target);
        eng->scheduleFor(this,SEC,[this,index,target,attempt](){
            auto& in=ifaces[index];
            if(!in.arpPending.erase(target) || in.arp.count(target))return;
            if(attempt<3) return arpResolve(index,target,attempt+1);
            std::vector<std::vector<uint8_t>> expired;
            for(auto it=waiters.begin();it!=waiters.end();) {
                if(it->ifIndex==index && it->nextHop==target){
                    if(it->etherType==ETH_IPV4&&in.vrf.empty())expired.push_back(std::move(it->pkt));
                    it=waiters.erase(it);
                } else ++it;
            }
            for(const auto& pkt:expired){
                auto h=Ipv4Hdr::parse(pkt.data(),pkt.size());
                if(h && !isOwnAddress(h->src)) icmpSend(ICMP_DEST_UNREACH,1,h->src,pkt.data());
            }
        });
    }

    void arpSendRequest(int ifIndex, Ipv4 target) {
        Iface& iface = ifaces[ifIndex];
        ArpPkt a;
        a.op = ArpPkt::REQUEST;
        a.sha = ports[ifIndex]->mac;
        a.spa = iface.ip;
        a.tha = Mac::zero();
        a.tpa = target;
        std::vector<uint8_t> pl(ArpPkt::LEN);
        a.write(pl.data());
        ethSend(ifIndex, Mac::broadcast(), ETH_ARP, pl.data(), pl.size());
    }

    void flushWaiters(int ifIndex) {
        Iface& iface = ifaces[ifIndex];
        auto it = waiters.begin();
        while (it != waiters.end()) {
            if (it->ifIndex == ifIndex) {
                auto e = iface.arp.find(it->nextHop);
                if (e != iface.arp.end() && e->second.complete) {
                    int previous=receiving;
                    receiving=it->parent;
                    ethSend(ifIndex, e->second.mac, it->etherType, it->pkt.data(), it->pkt.size());
                    receiving=previous;
                    it = waiters.erase(it);
                    continue;
                }
            }
            ++it;
        }
    }

    // пакет от самого роутера (ответы ICMP) — выбор исходящего интерфейса
    void ipSendLocal(Ipv4 dst, uint8_t proto, const std::vector<uint8_t>& payload,Ipv4 src={},uint8_t ttl=255,bool outer=false) {
        if(!outer&&!tunnels.empty()&&proto==PROTO_ICMP){
            if(!src.v)for(auto& [id,t]:tunnels)if(t.cfg.remote.contains(dst))
                for(size_t i=0;i<ifaces.size();++i)if(ifaces[i].vrf.empty()&&online(int(i))&&ifaces[i].ip.v&&t.cfg.local.contains(ifaces[i].ip)){
                    src=ifaces[i].ip;break;
                }
            if(auto t=tunnelFor(src,dst)){
                Bytes inner(20+payload.size());
                Ipv4Hdr h;h.src=src;h.dst=dst;h.ttl=ttl;h.totalLen=uint16_t(inner.size());
                h.id=ipIdCounterLocal++;h.proto=proto;h.write(inner.data());
                std::copy(payload.begin(),payload.end(),inner.begin()+20);
                tunnelSend(*t,std::move(inner),false);return;
            }
        }
        Route r;
        if (!lookup(dst, r)) return;
        int outIf;
        Ipv4 nextHop;
        if (r.connected) { outIf = r.ifIndex; nextHop = dst; }
        else {
            outIf=direct(r.nextHop);if(outIf<0)return;nextHop=r.nextHop;
        }
        std::vector<uint8_t> pkt(Ipv4Hdr::LEN + payload.size());
        Ipv4Hdr h;
        h.totalLen = uint16_t(pkt.size());
        h.id = ipIdCounterLocal++;
        h.ttl = ttl; // ICMP от роутера — как в жизни, TTL 255
        h.proto = proto;
        h.src=src.v?src:ifaces[outIf].ip; h.dst=dst;
        h.write(pkt.data());
        std::copy(payload.begin(), payload.end(), pkt.data() + Ipv4Hdr::LEN);
        if(outer&&!aclCheckVec(outIf,false,pkt))return;
        ipOut(outIf, nextHop, pkt);
    }

    void icmpSend(uint8_t type, uint8_t code, Ipv4 dst, const uint8_t* origPkt,uint16_t mtu=0) {
        auto n=std::min<int>(rd16(origPkt+2),28);
        if(n<20||dst.isZero()||dst.isLimitedBroadcast())return;
        if(n>20 && origPkt[9]==PROTO_ICMP && origPkt[20]!=ICMP_ECHO && origPkt[20]!=ICMP_ECHOREPLY)return;
        std::vector<uint8_t> pl(8+n);
        pl[0] = type; pl[1] = code;
        if(mtu)wr16(pl.data()+6,mtu);
        std::copy_n(origPkt, n, pl.data() + 8);
        wr16(pl.data() + 2, 0);
        wr16(pl.data() + 2, ipChecksum(pl.data(), pl.size()));
        ipSendLocal(dst, PROTO_ICMP, pl);
    }

    void ethSend(int ifIndex, Mac dst, uint16_t type, const uint8_t* pl, size_t len, Mac source={}) {
        if (!eng) return;
        Frame f = makeFrame(dst, source.isZero()?ports[ifIndex]->mac:source, type, {pl, pl + len});
        if(!online(ifIndex))return;
        if(ifaces[ifIndex].parent>=0) {
            f.bytes.insert(f.bytes.begin()+12,4,0);
            wr16(f.data()+12,ETH_VLAN);wr16(f.data()+14,ifaces[ifIndex].vlan);
        }
        sendFrame(*eng, *ports[physical(ifIndex)], std::move(f));
    }

    // Optional observation for a lesson that checks a specific ICMP denial.
    std::function<void(Ipv4,Ipv4,uint16_t)> deniedEcho;
    // проверка ACL по заголовку
    bool aclCheck(int ifIndex, bool inbound, const Ipv4Hdr& h, const uint8_t* pkt) {
        auto it = aclBind.find({ifIndex, inbound});
        if(it==aclBind.end()||it->second<0||it->second>=int(acls.size())||ifIndex<0||ifIndex>=int(ports.size()))return true;
        auto& list=acls[it->second];
        AclFlow f{h.src,h.dst,h.proto};
        const uint8_t* l4=pkt+Ipv4Hdr::LEN;
        int need=h.proto==PROTO_TCP?20:(h.proto==PROTO_ICMP||h.proto==PROTO_UDP)?8:0;
        if(h.totalLen<Ipv4Hdr::LEN+need){
            decision="Слишком короткий заголовок для проверки ACL.";return false;
        }
        if(h.proto==PROTO_TCP||h.proto==PROTO_UDP){
            f.sport=rd16(l4);f.dport=rd16(l4+2);
            if(h.proto==PROTO_TCP)f.flags=l4[13];
        }else if(h.proto==PROTO_ICMP){f.icmpType=l4[0];f.icmpCode=l4[1];}
        auto verdict=list.count(f);
        if(verdict.index>=0){
            auto& e=list.entries[verdict.index];
            if(e.log&&eng&&(!e.logged||eng->now()>=e.logged+5*SEC)){
                e.logged=std::max<Ns>(1,eng->now());
                std::string message="ACL "+list.name+" #"+std::to_string(list.seq(verdict.index))+
                    (verdict.permit?" permit ":" deny ")+f.src.str()+" > "+f.dst.str()+
                    " proto "+std::to_string(int(f.proto))+" "+ports[ifIndex]->name+(inbound?" in":" out");
                if(log)log(message+"\n");
                services.syslog(services.collector,message,verdict.permit?6:4);
            }
        }
        if(!verdict.permit){
            decision="Пакет отклонён "+std::string(inbound?"входным":"исходящим")+" ACL "+list.name+" на "+ports[ifIndex]->name+
                (verdict.index<0?". Не сработало ни одно разрешение. Действует неявный запрет.":". Правило "+std::to_string(list.seq(verdict.index))+" запрещает передачу.");
            if(deniedEcho&&h.proto==PROTO_ICMP&&l4[0]==8)deniedEcho(h.src,h.dst,rd16(l4+4));
        }
        return verdict.permit;
    }
    bool aclCheckVec(int ifIndex, bool inbound, const std::vector<uint8_t>& pkt) {
        auto h = Ipv4Hdr::parse(pkt.data(), pkt.size());
        if (!h) return false;
        return aclCheck(ifIndex, inbound, *h, pkt.data());
    }

    #include "ControlPlane.inc"
    #include "LabelSwitching.inc"

    // show ip route
    std::string routeTableStr() const {
        std::string out = "Таблица маршрутизации\n";
        for (size_t i = 0; i < ifaces.size(); i++) {
            if (!ifaces[i].vrf.empty() || ifaces[i].ip.isZero() || !online(int(i))) continue;
            Ipv4 net(ifaces[i].ip.v & ifaces[i].mask.v);
            out += "C    " + net.str() + "/" + std::to_string(ifaces[i].prefixLen) +
                   " подключена напрямую, " + ports[i]->name + "\n";
        }
        for (auto& r : staticRoutes)
            out += "S    " + r.net.str() + "/" + std::to_string(r.prefixLen()) +
                   " через " + r.nextHop.str() + "\n";
        for(auto& r:learned)out+=(r.origin=='O'?ospfRouteName(r):std::string(1,r.origin))+"    "+r.net.str()+"/"+std::to_string(r.prefixLen())+" ["+std::to_string(r.distance)+"/"+std::to_string(r.metric)+"] через "+r.nextHop.str()+"\n";
        for(auto& [id,t]:tunnels)out+="T    "+t.cfg.remote.str()+" из "+t.cfg.local.str()+" через Tunnel"+std::to_string(id)+" ("+vpn::label(t.cfg.kind)+")"+(t.cfg.enabled?"":" · выключен")+"\n";
        return out;
    }
};

} // namespace net
