// Dhcp.h -- DHCP по RFC 2131/2132: настоящий формат пакетов (BOOTP-совместимый),
// полный обмен DISCOVER/OFFER/REQUEST/ACK, аренда с продлением (T1=50%, T2=87.5%),
// пул адресов на сервере, привязка по MAC, decline и nak.
// Клиент: broadcast-флаги, повторные попытки, принятие адреса только после ACK.
#pragma once
#include "Types.h"
#include "Frame.h"
#include "Udp.h"
#include "Engine.h"
#include <map>
#include <vector>
#include <optional>
#include <set>
#include <algorithm>

namespace net {

// типы сообщений (опция 53)
constexpr uint8_t DHCP_DISCOVER = 1;
constexpr uint8_t DHCP_OFFER    = 2;
constexpr uint8_t DHCP_REQUEST  = 3;
constexpr uint8_t DHCP_DECLINE  = 4;
constexpr uint8_t DHCP_ACK      = 5;
constexpr uint8_t DHCP_NAK      = 6;
constexpr uint8_t DHCP_RELEASE  = 7;
constexpr uint8_t DHCP_INFORM   = 8;

// фиксированная часть BOOTP/DHCP-пакета — 236 байт + magic cookie + опции
struct DhcpPkt {
    uint8_t op = 1;          // 1 = request (клиент), 2 = reply (сервер)
    uint8_t htype = 1;       // ethernet
    uint8_t hlen = 6;
    uint8_t hops = 0;
    uint32_t xid = 0;        // id транзакции
    uint16_t secs = 0;
    uint16_t flags = 0;      // 0x8000 = broadcast
    Ipv4 ciaddr;             // текущий адрес клиента
    Ipv4 yiaddr;             // ваш (выданный) адрес
    Ipv4 siaddr;             // сервер
    Ipv4 giaddr;             // агент ретрансляции
    Mac chaddr;              // MAC клиента
    // опции: код -> данные
    std::vector<std::pair<uint8_t, std::vector<uint8_t>>> options;

    static constexpr size_t FIXED_LEN = 236;
    static constexpr uint8_t MAGIC[4] = {99, 130, 83, 99}; // RFC 1497 cookie

    std::optional<std::vector<uint8_t>> opt(uint8_t code) const {
        for (auto& [c, d] : options) if (c == code && (code == 53 || d.size()>=4)) return d;
        return std::nullopt;
    }
    uint8_t msgType() const {
        auto o = opt(53);
        return o && !o->empty() ? (*o)[0] : 0;
    }
    void addOpt(uint8_t code, std::vector<uint8_t> data) { options.push_back({code, data}); }
    std::optional<uint32_t> number(uint8_t code) const {
        for(auto& [key,bytes]:options)
            if(key==code&&bytes.size()==4)return rd32(bytes.data());
        return {};
    }
    void addNumber(uint8_t code,uint32_t value) {
        addOpt(code,octets(Ipv4(value)));
    }
    void addOptIp(uint8_t code, Ipv4 ip) {
        options.push_back({code, {octets(ip)}});
    }
    static std::vector<uint8_t> octets(Ipv4 ip) {
        return {ip.octet(0), ip.octet(1), ip.octet(2), ip.octet(3)};
    }

    void write(std::vector<uint8_t>& out) const {
        out.resize(FIXED_LEN + 4);
        std::fill(out.begin(), out.end(), 0);
        out[0] = op; out[1] = htype; out[2] = hlen; out[3] = hops;
        wr32(&out[4], xid);
        wr16(&out[8], secs);
        wr16(&out[10], flags);
        wr32(&out[12], ciaddr.v);
        wr32(&out[16], yiaddr.v);
        wr32(&out[20], siaddr.v);
        wr32(&out[24], giaddr.v);
        std::copy_n(chaddr.b.begin(), 6, &out[28]);
        std::copy_n(MAGIC, 4, &out[FIXED_LEN]);
        for (auto& [code, data] : options) {
            out.push_back(code);
            out.push_back(uint8_t(data.size()));
            out.insert(out.end(), data.begin(), data.end());
        }
        out.push_back(255); // end
        // Some BOOTP relays check for a 300-octet message (RFC 1542
        // section 2.1). Send zero pad options after END, but also accept
        // shorter, complete DHCP messages from other implementations.
        if(out.size()<300)out.resize(300,0);
    }

    static std::optional<DhcpPkt> parse(const uint8_t* p, size_t len) {
        if (len < FIXED_LEN + 4||p[1]!=1||p[2]!=6) return std::nullopt;
        DhcpPkt d;
        d.op = p[0]; d.htype = p[1]; d.hlen = p[2]; d.hops = p[3];
        d.xid = rd32(p + 4);
        d.secs = rd16(p + 8);
        d.flags = rd16(p + 10);
        d.ciaddr = Ipv4(rd32(p + 12));
        d.yiaddr = Ipv4(rd32(p + 16));
        d.siaddr = Ipv4(rd32(p + 20));
        d.giaddr = Ipv4(rd32(p + 24));
        std::copy_n(p + 28, 6, d.chaddr.b.begin());
        if (std::memcmp(p + FIXED_LEN, MAGIC, 4) != 0) return std::nullopt;
        size_t i = FIXED_LEN + 4;
        while (i < len) {
            uint8_t code = p[i++];
            if (code == 255) break;
            if (code == 0) continue;
            if (i >= len) return std::nullopt;
            uint8_t ln = p[i++];
            if (i + ln > len) return std::nullopt;
            d.options.push_back({code, {p + i, p + i + ln}});
            i += ln;
        }
        return d;
    }
};

// ---------------- DHCP-сервер ----------------
// Пул: диапазон адресов в своей сети, выдача по порядку, привязка MAC->IP
struct DhcpServer {
    Ipv4 poolStart, poolEnd;
    std::vector<std::pair<Ipv4,Ipv4>> excluded;
    Ipv4 serverIp, mask, gateway, dns;
    int prefixLen = 24;
    Ns leaseTime = 24 * 3600 * SEC;  // сутки по умолчанию
    struct Lease {
        Ipv4 ip;
        Mac mac;
        Ns expiresAt;
        uint32_t xid = 0;
        bool offered = false;
    };
    std::map<Mac, Lease> leases;   // по MAC — постоянная привязка, как в жизни
    std::set<uint32_t> taken;      // занятые адреса (v)

    std::map<uint32_t,Ns> conflicts;
    static constexpr Ns offerTimeout=120*SEC, conflictTimeout=600*SEC;
    using Range=std::pair<Ipv4,Ipv4>;

    void expire(Ns now){
        for(auto it=leases.begin();it!=leases.end();) {
            if(it->second.expiresAt<=now){taken.erase(it->second.ip.v);it=leases.erase(it);}
            else ++it;
        }
        for(auto it=conflicts.begin();it!=conflicts.end();)
            if(it->second<=now)it=conflicts.erase(it);else ++it;
    }
    // Count and preview even very large pools without iterating through the
    // addresses. Merge overlapping exclusions, static addresses and leases.
    std::vector<Range> freeRanges(Ns now,bool reservationsOnly=false)const{
        if(!poolStart.v||poolEnd<poolStart)return {};
        std::vector<Range> reserved=excluded,available;
        auto reserve=[&](Ipv4 ip){if(ip.v)reserved.emplace_back(ip,ip);};
        reserve(serverIp);reserve(gateway);
        if(!reservationsOnly){
            for(auto& item:leases)if(item.second.expiresAt>now)reserve(item.second.ip);
            for(auto& [ip,end]:conflicts)if(end>now)reserve(Ipv4(ip));
        }
        std::sort(reserved.begin(),reserved.end());
        uint64_t cursor=poolStart.v;
        for(auto [lo,hi]:reserved){
            if(hi.v<cursor||hi<lo)continue;
            if(lo.v>poolEnd.v)break;
            if(lo.v>cursor)available.emplace_back(Ipv4(uint32_t(cursor)),Ipv4(lo.v-1));
            cursor=uint64_t(hi.v)+1;
        }
        if(cursor<=poolEnd.v)available.emplace_back(Ipv4(uint32_t(cursor)),poolEnd);
        return available;
    }
    uint64_t availableCount(Ns now,bool reservationsOnly=false)const{
        uint64_t n=0;
        for(auto [lo,hi]:freeRanges(now,reservationsOnly))n+=uint64_t(hi.v)-lo.v+1;
        return n;
    }
    bool reserved(Ipv4 ip)const{
        if(!ip.v||ip<poolStart||poolEnd<ip||ip==serverIp||ip==gateway||conflicts.count(ip.v))return true;
        for(auto range:excluded)if(!(ip<range.first)&&!(range.second<ip))return true;
        return false;
    }
    std::optional<DhcpPkt> handle(const DhcpPkt& req,Ns now){
        if(req.op!=1||req.htype!=1||req.hlen!=6||req.chaddr.isZero()||req.chaddr.isMulticast()||
           !serverIp.v||!poolStart.v||poolEnd<poolStart)return {};
        uint8_t mt=req.msgType();
        if(mt!=DHCP_DISCOVER&&mt!=DHCP_REQUEST&&mt!=DHCP_DECLINE&&mt!=DHCP_RELEASE&&mt!=DHCP_INFORM)return {};
        expire(now);
        auto it=leases.find(req.chaddr);
        auto forget=[&](){taken.erase(it->second.ip.v);leases.erase(it);};
        auto selected=req.number(54);
        if(selected&&*selected!=serverIp.v){
            // A client selected a different offer. An existing bound lease
            // remains valid until release or expiry.
            if(mt==DHCP_REQUEST&&it!=leases.end()&&it->second.offered&&it->second.xid==req.xid)forget();
            return {};
        }
        auto requested=req.number(50);
        if(mt==DHCP_DISCOVER){
            if(it!=leases.end()&&reserved(it->second.ip)){forget();it=leases.end();}
            if(it==leases.end()){
                Ipv4 offer(requested.value_or(0));
                if(reserved(offer)||taken.count(offer.v)){
                    auto ranges=freeRanges(now);
                    if(ranges.empty())return {};
                    offer=ranges.front().first;
                }
                taken.insert(offer.v);
                it=leases.emplace(req.chaddr,Lease{offer,req.chaddr,0,req.xid,true}).first;
            }
            auto& item=it->second;
            item.xid=req.xid;
            if(item.offered)item.expiresAt=now+std::min(offerTimeout,leaseTime);
            return makeReply(req,DHCP_OFFER,item.ip);
        }
        if(mt==DHCP_REQUEST){
            Ipv4 want(requested.value_or(req.ciaddr.v));
            if(!want.v||(requested&&req.ciaddr.v)||(selected&&!requested))return {};
            if(it!=leases.end()){
                auto& item=it->second;
                if((selected&&item.xid!=req.xid)||(item.offered&&!selected))return {};
                if(item.ip==want&&!reserved(want)){
                    item.offered=false;item.xid=req.xid;item.expiresAt=now+leaseTime;
                    return makeReply(req,DHCP_ACK,want);
                }
            }
            // In INIT-REBOOT and REBINDING another server may own the
            // binding. A server with no record on that network stays quiet.
            if(selected||it!=leases.end()||((want.v^poolStart.v)&mask.v))
                return makeReply(req,DHCP_NAK,Ipv4());
        }else if(mt==DHCP_DECLINE&&selected&&requested&&it!=leases.end()&&it->second.ip.v==*requested){
            conflicts[*requested]=now+conflictTimeout;
            forget();
        }else if(mt==DHCP_RELEASE&&selected&&it!=leases.end()&&it->second.ip==req.ciaddr){
            forget();
        }else if(mt==DHCP_INFORM&&req.ciaddr.v&&((req.ciaddr.v^poolStart.v)&mask.v)==0){
            return makeReply(req,DHCP_ACK,Ipv4());
        }
        return {};
    }

    DhcpPkt makeReply(const DhcpPkt& req, uint8_t type, Ipv4 yiaddr) {
        DhcpPkt r;
        r.op = 2;
        r.xid = req.xid;
        r.yiaddr = yiaddr;
        if(type==DHCP_ACK)r.ciaddr=req.ciaddr;
        r.siaddr = serverIp; r.giaddr=req.giaddr;
        r.chaddr = req.chaddr;
        r.flags = req.flags;
        r.addOpt(53, {type});
        r.addOptIp(54, serverIp);   // server identifier
        if (type == DHCP_OFFER || type == DHCP_ACK) {
            if(req.msgType()!=DHCP_INFORM){
                uint32_t seconds=uint32_t(leaseTime/SEC);
                r.addNumber(51,seconds);
                if(seconds>=4){
                    r.addNumber(58,seconds/2);
                    r.addNumber(59,uint32_t(uint64_t(seconds)*7/8));
                }
            }
            r.addOptIp(1, mask);      // subnet mask
            if (!gateway.isZero()) r.addOptIp(3, gateway);  // router
            if (!dns.isZero()) r.addOptIp(6, dns);          // dns
        }
        return r;
    }
};

// ---------------- DHCP-клиент (для хоста) ----------------
// автомат: init-reboot -> selecting -> requesting -> bound -> renewing
struct DhcpClient {
    enum class State { Idle, Selecting, Requesting, Probing, Bound, Renewing, Rebinding, Declined };
    State state = State::Idle;
    uint32_t xid = 0;
    Ipv4 offered, serverId;
    Ns leaseExpiry = 0, t1 = 0, t2 = 0;
    Ns startedAt = 0, retryAt=0;
    int attempts = 0;
    int probes = 0;
    Ipv4 pendingMask,pendingGateway,pendingDns;
    std::function<void(Ipv4)> probe;
    std::function<void(Ipv4)> conflict;
    // коллбэки в хост
    std::function<void(const DhcpPkt&)> send;             // отправить broadcast
    std::function<void(Ipv4 ip, Ipv4 mask, int prefix, Ipv4 gw, Ipv4 dns)> applyConfig;
    std::function<Ns()> now;
    std::function<void(Ns delay)> reschedule;             // перепланировать тик
    int prefixLen = 24;
    Mac chaddr;                 // MAC клиента — обязателен в каждом пакете (RFC 2131)

    void start() {
        state = State::Selecting;
        xid=uint32_t((now?now():1)^0x12345678)^(xid+1);
        for(auto octet:chaddr.b)xid=(xid^octet)*16777619u;
        leaseExpiry=t1=t2=0;
        offered=serverId=Ipv4();
        attempts = 0;
        sendDiscover();
    }

    void sendDiscover() {
        DhcpPkt d;
        d.op = 1; d.xid = xid;
        d.chaddr = chaddr;
        d.flags = 0x8000; // broadcast — мы ещё без адреса
        d.addOpt(53, {DHCP_DISCOVER});
        d.addOpt(55, {1, 3, 6, 51, 58, 59}); // parameter request list: mask, router, dns, lease
        if(attempts<16)++attempts;
        if (send) send(d);
        // Keep retrying after classic STP forwarding delay or a late DHCP
        // server startup. Short initial cadence, then back off to 64 seconds.
        scheduleRetry((4LL << std::clamp(attempts-8,0,4)) * SEC);
    }

    void handle(const DhcpPkt& pkt, Mac myMac) {
        if(pkt.op!=2||pkt.chaddr!=myMac||pkt.xid!=xid)return;
        uint8_t mt = pkt.msgType();
        Ns t = now ? now() : 0;
        if (mt == DHCP_OFFER && state == State::Selecting) {
            auto identifier=pkt.opt(54);if(!identifier||pkt.yiaddr.isZero()||!rd32(identifier->data())||pkt.yiaddr.v>=0xe0000000u)return;
            offered=pkt.yiaddr;serverId=Ipv4(rd32(identifier->data()));
            state = State::Requesting;
            DhcpPkt r;
            r.op = 1; r.xid = xid;
            r.chaddr = chaddr;
            r.flags = 0x8000;
            r.addOpt(53, {DHCP_REQUEST});
            r.addOptIp(50, offered);
            r.addOptIp(54, serverId);
            if (send) send(r);
            scheduleRetry(4 * SEC);
        } else if (mt == DHCP_ACK && (state == State::Requesting || state==State::Renewing || state==State::Rebinding)) {
            auto id=pkt.opt(54);if(!id||pkt.yiaddr.isZero()||pkt.yiaddr!=offered)return;
            if(state!=State::Rebinding&&rd32(id->data())!=serverId.v)return;
            serverId=Ipv4(rd32(id->data()));
            // извлекаем параметры
            Ipv4 mask(0xffffff00), gw, dns;
            int prefix = 24;
            Ns lease = 24 * 3600 * SEC;
            if (auto o = pkt.opt(1)) {
                mask = Ipv4(rd32(o->data()));
                prefix = 0; uint32_t m = mask.v;
                while (m & 0x80000000u) { prefix++; m <<= 1; }
            }
            if (auto o = pkt.opt(3)) gw = Ipv4(rd32(o->data()));
            if (auto o = pkt.opt(6)) dns = Ipv4(rd32(o->data()));
            if (auto o = pkt.opt(51)) lease = Ns(rd32(o->data())) * SEC;
            if(lease<SEC||prefix==0||prefix>30||mask.v!=maskBits(prefix)||
               (pkt.yiaddr.v&~mask.v)==0||isDirectedBroadcast(pkt.yiaddr,pkt.yiaddr,prefix))return;
            leaseExpiry=t+lease;
            auto renew=Ns(pkt.number(58).value_or(0))*SEC;
            auto rebind=Ns(pkt.number(59).value_or(0))*SEC;
            if(!renew)renew=lease/2;
            if(!rebind)rebind=lease/8*7;
            if(renew>=rebind||rebind>=lease){renew=lease/2;rebind=lease/8*7;}
            t1=t+renew;t2=t+rebind;
            prefixLen=prefix;pendingMask=mask;pendingGateway=gw;pendingDns=dns;
            if(state==State::Requesting&&probe){
                // Time-compressed ARP probes for the virtual LAN. Never use
                // the address as a source until the probe window closes.
                state=State::Probing;probes=1;probe(offered);scheduleRetry(20*MS);
            }else bindLease();
        }else if(mt==DHCP_NAK&&(state==State::Renewing||state==State::Rebinding||state==State::Requesting)){
            if(auto id=pkt.opt(54);id&&state!=State::Rebinding&&rd32(id->data())!=serverId.v)return;
            if(applyConfig)applyConfig(Ipv4(),Ipv4(),0,Ipv4(),Ipv4());
            start();
        }
    }

    void bindLease(){
        state=State::Bound;
        if(applyConfig)applyConfig(offered,pendingMask,prefixLen,pendingGateway,pendingDns);
        auto current=now?now():0;
        scheduleRetry(t1>current?t1-current:1);
    }
    void decline(){
        if(state!=State::Probing)return;
        state=State::Declined;
        DhcpPkt msg;msg.xid=xid;msg.chaddr=chaddr;
        msg.addOpt(53,{DHCP_DECLINE});msg.addOptIp(50,offered);msg.addOptIp(54,serverId);
        if(send)send(msg);
        if(conflict)conflict(offered);
        leaseExpiry=t1=t2=0;
        scheduleRetry(10*SEC);
    }
    void release(){
        if(offered.v&&serverId.v&&leaseExpiry){
            DhcpPkt msg;msg.xid=++xid;msg.chaddr=chaddr;msg.ciaddr=offered;
            msg.addOpt(53,{DHCP_RELEASE});msg.addOptIp(54,serverId);
            if(send)send(msg);
        }
        state=State::Idle;
        leaseExpiry=t1=t2=retryAt=0;offered=serverId=Ipv4();
    }
    void scheduleRetry(Ns delay) {
        retryAt = (now ? now() : 0) + delay;
        if (reschedule) reschedule(delay);
    }

    // тик: повторы и продление аренды
    void tick() {
        if (!now) return;
        Ns t = now();
        if(state==State::Idle)return;
        if(state==State::Probing&&t>=retryAt&&t<leaseExpiry){
            if(probes<3){++probes;probe(offered);scheduleRetry(20*MS);}
            else bindLease();
        }else if(state==State::Declined&&t>=retryAt)start();
        else if (leaseExpiry && t>=leaseExpiry) {
            leaseExpiry=0;
            if(applyConfig) applyConfig(Ipv4(),Ipv4(),0,Ipv4(),Ipv4());
            start();
        } else if ((state==State::Bound&&t>=t1)||
                   ((state==State::Renewing||state==State::Rebinding)&&t>=retryAt)){
            if(state==State::Bound){attempts=0;++xid;}
            state=t>=t2?State::Rebinding:State::Renewing;
            DhcpPkt r;r.xid=xid;r.chaddr=chaddr;r.ciaddr=offered;
            r.flags=state==State::Rebinding?0x8000:0;
            r.addOpt(53,{DHCP_REQUEST});
            if(send)send(r);
            auto remain=(state==State::Rebinding?leaseExpiry:t2)-t;
            scheduleRetry(std::min(remain,std::max(SEC,remain/2)));
        } else if ((state==State::Selecting||state==State::Requesting) && t>=retryAt) {
            state=State::Selecting;
            sendDiscover();
        }
    }
};

} // namespace net
