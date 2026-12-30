// Dhcp.h -- DHCP по RFC 2131/2132: настоящий формат пакетов (BOOTP-совместимый),
// полный обмен DISCOVER/OFFER/REQUEST/ACK, аренда с продлением (T1=50%, T2=87.5%),
// пул адресов на сервере, привязка по MAC, decline и nak.
// Клиент: broadcast-флаги, повторные попытки, принятие адреса только после ACK.
#pragma once
#include "Types.h"
#include "Frame.h"
#include "Udp.h"
#include "Engine.h"
#include "LinkPhysics.h"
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

// RFC 3442. A route is sent as prefix length, significant destination
// octets, then a four-octet next hop. The default route has no destination
// octets. A zero next hop means ARP for the destination on this link.
struct DhcpRoute {
    Ipv4 network;
    int bits=0;
    Ipv4 gateway;
    bool operator==(const DhcpRoute& rhs)const{
        return network==rhs.network&&bits==rhs.bits&&gateway==rhs.gateway;
    }
    bool matches(Ipv4 dst)const{return (dst.v&maskBits(bits))==network.v;}
    bool reachable(Ipv4 client,Ipv4 mask)const{
        return !gateway.v||(gateway!=client&&gateway.v<0xe0000000U&&gateway.octet(0)!=127&&gateway.octet(0)&&
            ((client.v^gateway.v)&mask.v)==0&&(gateway.v&~mask.v)&&((gateway.v|mask.v)!=0xffffffffu));
    }
    std::string str()const{return network.str()+"/"+std::to_string(bits)+" "+gateway.str();}
    using List=std::vector<DhcpRoute>;
    static constexpr size_t limit=64;
    static std::vector<uint8_t> encode(const List& routes){
        std::vector<uint8_t> data;
        if(routes.size()>limit)return {};
        for(auto& row:routes){
            if(row.bits<0||row.bits>32||(row.network.v&~maskBits(row.bits)))return {};
            data.push_back(uint8_t(row.bits));
            for(int j=0;j<(row.bits+7)/8;++j)data.push_back(row.network.octet(j));
            for(int j=0;j<4;++j)data.push_back(row.gateway.octet(j));
        }
        return data;
    }
    static std::string hex(const List& rows){
        std::string output;
        const char* digits="0123456789abcdef";
        for(uint8_t b:encode(rows)){output+=digits[b>>4];output+=digits[b&15];}
        return output;
    }
    static std::optional<List> unhex(const std::string& input){
        if(input.size()>limit*27)return {};
        std::vector<uint8_t> data;
        int half=-1;
        for(char c:input){
            if(c=='.'&&half==-1)continue;
            int n=(c>='0'&&c<='9')?c-'0':(c>='a'&&c<='f')?c-'a'+10:(c>='A'&&c<='F')?c-'A'+10:-1;
            if(n<0)return {};
            if(half<0)half=n;
            else{data.push_back(uint8_t((half<<4)|n));half=-1;}
        }
        if(half!=-1)return {};
        return decode(data);
    }
    static std::optional<List> decode(const std::vector<uint8_t>& data){
        if(data.empty()||data.size()>limit*9)return {};
        List list;
        for(size_t i=0;i<data.size();){
            int bits=data[i++];
            size_t n=(bits+7)/8;
            if(bits>32||data.size()-i<n+4||list.size()>=limit)return {};
            uint32_t dst=0;
            for(size_t j=0;j<n;++j)dst|=uint32_t(data[i++])<<(24-8*j);
            list.push_back({Ipv4(dst&maskBits(bits)),bits,Ipv4(rd32(data.data()+i))});
            i+=4;
        }
        return list;
    }
};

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

    const std::vector<uint8_t>* option(uint8_t code)const{
        for(auto& item:options)if(item.first==code)return &item.second;
        return nullptr;
    }
    // RFC 3396: a descriptor may cross the 255-octet boundary. Join
    // all occurrences before decoding, including nonadjacent ones.
    std::optional<DhcpRoute::List> routes()const{
        std::vector<uint8_t> data;
        for(auto& [code,part]:options)if(code==121){
            if(data.size()+part.size()>DhcpRoute::limit*9)return {};
            data.insert(data.end(),part.begin(),part.end());
        }
        return DhcpRoute::decode(data);
    }
    void addRoutes(const std::vector<uint8_t>& data){
        for(size_t i=0;i<data.size();i+=255)
            addOpt(121,{data.begin()+i,data.begin()+std::min(data.size(),i+255)});
    }
    bool asksFor(uint8_t code)const{
        for(auto& [item,requested]:options)if(item==55&&
            std::find(requested.begin(),requested.end(),code)!=requested.end())return true;
        return false;
    }
    void removeOption(uint8_t code){
        options.erase(std::remove_if(options.begin(),options.end(),[&](const auto& o){return o.first==code;}),options.end());
    }
    std::vector<uint8_t> ethernetId()const{
        std::vector<uint8_t> id(7);id[0]=1;
        std::copy(chaddr.b.begin(),chaddr.b.end(),id.begin()+1);return id;
    }
    static bool validRelay(const uint8_t* p,size_t n){
        if(!n)return false;
        while(n){
            if(n<2||p[1]>n-2)return false;
            auto size=2+p[1];p+=size;n-=size;
        }
        return true;
    }
    std::optional<std::vector<uint8_t>> opt(uint8_t code) const {
        for (auto& [c, d] : options) if (c == code && (code == 53 || d.size()>=4)) return d;
        return std::nullopt;
    }
    uint8_t msgType() const {
        auto o = opt(53);
        return o&&o->size()==1?(*o)[0]:0;
    }
    // RFC 2131 §4.1, last hop only. For a new lease the sender already
    // knows chaddr, but the client cannot answer ARP for yiaddr yet.
    Ipv4 clientDestination() const {
        if(msgType()!=DHCP_NAK){
            if(ciaddr.v)return ciaddr;
            if(!(flags&0x8000)&&yiaddr.v)return yiaddr;
        }
        return Ipv4(0xffffffffu);
    }
    void addOpt(uint8_t code, std::vector<uint8_t> data) { options.emplace_back(code,std::move(data)); }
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
            if(data.size()>255||!code||code==255){out.clear();return;}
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
        if (!p||len < FIXED_LEN + 4||(p[0]!=1&&p[0]!=2)||p[1]!=1||p[2]!=6) return std::nullopt;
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
            if (code == 255) return d.msgType()?std::optional<DhcpPkt>(std::move(d)):std::nullopt;
            if (code == 0) continue;
            if (i >= len) return std::nullopt;
            uint8_t ln = p[i++];
            if (i + ln > len) return std::nullopt;
            if(d.options.size()>=256)return {};
            // This Ethernet profile handles fixed-size critical options once.
            // Avoid interpreting a short or repeated identifier as "missing".
            switch(code){
            case 53:if(ln!=1||d.option(code))return {};break;
            case 1:case 28:case 50:case 51:case 54:case 58:case 59:
                if(ln!=4||d.option(code))return {};
                break;
            case 3:case 6:if(!ln||ln%4)return {};break;
            case 61:if(ln<2||d.option(code))return {};break;
            case 82:if(d.option(code)||!validRelay(p+i,ln))return {};break;
            }
            d.options.push_back({code, {p + i, p + i + ln}});
            i += ln;
        }
        return {}; // END is required even if there is no BOOTP padding.
    }
};

// ---------------- DHCP-сервер ----------------
// Пул: диапазон адресов в своей сети, выдача по порядку, привязка MAC->IP
struct DhcpServer {
    Ipv4 poolStart, poolEnd;
    std::vector<std::pair<Ipv4,Ipv4>> excluded;
    Ipv4 serverIp, mask, gateway, dns;
    DhcpRoute::List routes;
    int prefixLen = 24;
    bool trustCircuit=false;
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
        for(const auto& r:routes)reserve(r.gateway);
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
        for(const auto& r:routes)if(ip==r.gateway)return true;
        for(auto range:excluded)if(!(ip<range.first)&&!(range.second<ip))return true;
        return false;
    }
    std::optional<DhcpPkt> handle(const DhcpPkt& req,Ns now,bool trustedInterface=false){
        if(req.op!=1||req.htype!=1||req.hlen!=6||req.chaddr.isZero()||req.chaddr.isMulticast()||
           !serverIp.v||!poolStart.v||poolEnd<poolStart)return {};
        uint8_t mt=req.msgType();
        if(auto id=req.option(61);id&&*id!=req.ethernetId())return {};
        if(req.option(82)&&!req.giaddr.v&&!trustedInterface&&!trustCircuit)return {};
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
        if(auto id=req.option(61))r.addOpt(61,*id); // RFC 6842
        if(type==DHCP_NAK&&req.giaddr.v)r.flags|=0x8000;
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
            // RFC 2132 §5.3. Option 28 describes the client's subnet, not
            // the server's interface. A /31 or /32 has no directed broadcast.
            if(req.asksFor(28)&&prefixLen>0&&prefixLen<31&&mask.v==maskBits(prefixLen))
                r.addNumber(28,(yiaddr.v?yiaddr.v:req.ciaddr.v)|~mask.v);
            // With a classless list the default, if desired, belongs in
            // that list. Legacy clients still receive the Router option.
            if(!routes.empty()&&req.asksFor(121))r.addRoutes(DhcpRoute::encode(routes));
            else if(!gateway.isZero())r.addOptIp(3,gateway);
            if (!dns.isZero()) r.addOptIp(6, dns);          // dns
        }
        if(auto relay=req.option(82))r.addOpt(82,*relay); // RFC 3046: echo the entire opaque value last.
        return r;
    }
};

// ---------------- DHCP-клиент (для хоста) ----------------
// SELECTING starts immediately when the user requests an address. Only
// simulated time drives retry jitter, DAD, and the lifetime of the lease.
struct DhcpClient {
    enum class State { Idle, Selecting, Requesting, Probing, Bound, Renewing, Rebinding, Declined, Rebooting };
    State state=State::Idle;
    bool unicastBeforeBind=false; // WAN clients require broadcasts until they own the IP.
    uint32_t xid=0;
    Ipv4 offered,serverId,remembered;
    Ns leaseExpiry=0,t1=0,t2=0,rememberUntil=0,defendUntil=0;
    Ns startedAt=0,retryAt=0,requestedAt=0;
    uint16_t discoverySecs=0;
    int attempts=0,probes=0;
    Ipv4 pendingMask,pendingGateway,pendingDns;
    DhcpRoute::List routes;
    std::function<bool(Ipv4,int)> acceptable;
    std::function<void(Ipv4)> probe,conflict;
    std::function<void(Ipv4,bool)> announce;
    std::function<void(const DhcpPkt&)> send;
    std::function<void(Ipv4 ip,Ipv4 mask,int prefix,Ipv4 gw,Ipv4 dns)> applyConfig;
    std::function<Ns()> now;
    std::function<void(Ns delay)> reschedule;
    int prefixLen=24;
    Mac chaddr;

    Ns time()const{return now?now():0;}
    bool usable()const{
        return (state==State::Bound||state==State::Renewing||state==State::Rebinding)&&leaseExpiry>time();
    }
    bool awaitingUnicast(Ipv4 dst)const{
        return unicastBeforeBind&&dst.v&&dst.v<0xe0000000u&&
            (state==State::Selecting||((state==State::Requesting||state==State::Rebooting)&&dst==offered));
    }
    Ipv4 serverDestination(const DhcpPkt& request)const{
        // BROADCAST asks for a broadcast *reply*. At T2 a configured
        // client asks every server, but it can receive a unicast ACK.
        if(!request.ciaddr.v||(state==State::Rebinding&&request.msgType()==DHCP_REQUEST))
            return Ipv4(0xffffffffu);
        return serverId;
    }
    void scheduleRetry(Ns delay){
        auto t=time();
        if(leaseExpiry>t)delay=std::min(delay,leaseExpiry-t);
        delay=std::max(Ns(1),delay);
        retryAt=t+delay;
        if(reschedule)reschedule(delay);
    }
    void transaction(){
        startedAt=time();attempts=0;
        uint64_t seed=startedAt^(uint64_t(xid)<<16);
        for(auto octet:chaddr.b)seed=(seed^octet)*16777619u;
        xid=uint32_t(phy::mix(seed));
    }
    Ns jitter(int round,Ns range)const{
        return phy::mix((uint64_t(xid)<<32)^(uint64_t(state)<<24)^uint32_t(round))%(range+1);
    }
    uint16_t elapsed()const{
        return uint16_t(std::min<Ns>(65535,(time()-startedAt)/SEC));
    }
    DhcpPkt message(uint8_t kind)const{
        DhcpPkt pkt;pkt.xid=xid;pkt.chaddr=chaddr;
        pkt.addOpt(53,{kind});pkt.addOpt(61,pkt.ethernetId());
        if(kind==DHCP_DISCOVER||kind==DHCP_REQUEST){
            pkt.addOpt(55,{1,121,3,6,28,51,58,59}); // RFC 3442 requires 121 before 3
            pkt.addOpt(57,{5,220});              // maximum message size 1500
        }
        return pkt;
    }
    void disconnect(){
        if(usable()){remembered=offered;rememberUntil=leaseExpiry;}
        state=State::Idle;leaseExpiry=t1=t2=retryAt=0;
    }
    void start(bool reconnect=false){
        state=State::Selecting;
        transaction();
        leaseExpiry=t1=t2=defendUntil=0;
        offered=serverId=Ipv4();probes=0;routes.clear();
        if(reconnect&&remembered.v&&rememberUntil>time()){
            state=State::Rebooting;offered=remembered;
        }
        remembered={};rememberUntil=0;
        solicit();
    }
    void solicit(){
        bool discover=state==State::Selecting;
        auto d=message(discover?DHCP_DISCOVER:DHCP_REQUEST);
        d.flags=unicastBeforeBind?0:0x8000;
        if(discover)discoverySecs=elapsed();
        d.secs=state==State::Rebooting?elapsed():discoverySecs;
        if(!discover){
            d.addOptIp(50,offered);
            if(state==State::Requesting)d.addOptIp(54,serverId);
            if(!attempts)requestedAt=time();
        }
        if(attempts<65535)++attempts;
        // RFC 2131 §4.1. Retransmit REQUEST with the same xid, even if
        // an ACK is lost. After four tries return to a fresh discovery.
        auto interval=(4*SEC)<<std::min(4,attempts-1);
        scheduleRetry(interval-SEC+jitter(attempts,2*SEC));
        if(send)send(d);
    }
    void handle(const DhcpPkt& pkt,Mac myMac){
        if(pkt.op!=2||pkt.chaddr!=myMac||pkt.xid!=xid||pkt.option(82))return;
        if(auto id=pkt.option(61);id&&*id!=pkt.ethernetId())return;
        auto server=pkt.number(54);
        if(!server||!*server||*server>=0xe0000000u)return;
        auto mt=pkt.msgType();
        if(mt==DHCP_OFFER&&state==State::Selecting){
            if(!pkt.yiaddr.v||pkt.yiaddr.v>=0xe0000000u)return;
            offered=pkt.yiaddr;serverId=Ipv4(*server);
            state=State::Requesting;attempts=0;solicit();return;
        }
        bool newLease=state==State::Requesting||state==State::Rebooting;
        if(!newLease&&state!=State::Renewing&&state!=State::Rebinding)return;
        if(state!=State::Rebinding&&state!=State::Rebooting&&*server!=serverId.v)return;
        if(mt==DHCP_NAK){
            if(!newLease&&applyConfig)applyConfig({},{},0,{},{});
            start();return;
        }
        if(mt!=DHCP_ACK||pkt.yiaddr!=offered||!offered.v)return;
        auto seconds=pkt.number(51);
        if(!seconds||!*seconds)return;
        Ns lease=Ns(*seconds)*SEC;
        if(requestedAt+lease<=time())return;
        Ipv4 mask(pkt.number(1).value_or(newLease?0xffffff00u:pendingMask.v)),gw,dns;
        int prefix=0;
        for(auto m=mask.v;m&0x80000000u;m<<=1)++prefix;
        if(!prefix||prefix>30||mask.v!=maskBits(prefix)||!(pkt.yiaddr.v&~mask.v)||
           isDirectedBroadcast(pkt.yiaddr,pkt.yiaddr,prefix))return;
        auto address=[&](uint8_t code){
            auto opt=pkt.option(code);
            return opt&&opt->size()>=4?Ipv4(rd32(opt->data())):Ipv4();
        };
        if(acceptable&&!acceptable(offered,prefix))return;
        DhcpRoute::List supplied;
        if(pkt.option(121)){
            auto decoded=pkt.routes();
            if(!decoded)return; // never partially replace a usable routing table
            bool hasDefault=false;
            for(const auto& row:*decoded)if(row.reachable(offered,mask)){
                if(!row.bits&&!hasDefault){gw=row.gateway;hasDefault=true;}
                supplied.push_back(row);
            }
        }else gw=address(3);
        dns=address(6);
        routes=std::move(supplied);
        serverId=Ipv4(*server);
        // Lease time starts when the client sent the request, not at ACK
        // arrival or after the address-conflict detection window.
        leaseExpiry=requestedAt+lease;
        auto renew=Ns(pkt.number(58).value_or(0))*SEC;
        auto rebind=Ns(pkt.number(59).value_or(0))*SEC;
        if(!renew)renew=lease/2;
        if(!rebind)rebind=lease/8*7;
        if(renew>=rebind||rebind>=lease){renew=lease/2;rebind=lease/8*7;}
        t1=requestedAt+renew;t2=requestedAt+rebind;
        prefixLen=prefix;pendingMask=mask;pendingGateway=gw;pendingDns=dns;
        if(newLease&&probe){
            state=State::Probing;probes=0;
            scheduleRetry(jitter(0,SEC));
        }else bindLease(false);
    }
    void bindLease(bool first){
        // Another interface may have finished its own probes in the meantime.
        if(first&&acceptable&&!acceptable(offered,prefixLen)){start();return;}
        state=State::Bound;
        if(applyConfig)applyConfig(offered,pendingMask,prefixLen,pendingGateway,pendingDns);
        if(first&&announce)announce(offered,true);
        auto current=time();
        scheduleRetry(t1>current?t1-current:1);
    }
    void defend(){
        if(!usable())return;
        if(time()<defendUntil){decline();return;}
        defendUntil=time()+10*SEC;
        if(announce)announce(offered,false);
    }
    void decline(){
        if(state!=State::Probing&&!usable())return;
        state=State::Declined;
        auto msg=message(DHCP_DECLINE);
        msg.addOptIp(50,offered);msg.addOptIp(54,serverId);
        if(send)send(msg);
        if(conflict)conflict(offered);
        leaseExpiry=t1=t2=0;
        scheduleRetry(10*SEC);
    }
    void release(){
        if(offered.v&&serverId.v&&usable()){
            transaction();
            auto msg=message(DHCP_RELEASE);msg.ciaddr=offered;msg.addOptIp(54,serverId);
            if(send)send(msg);
        }
        state=State::Idle;
        leaseExpiry=t1=t2=retryAt=rememberUntil=0;offered=serverId=remembered=Ipv4();
    }
    void renew(){
        if(!usable())return;
        if(state==State::Bound)transaction();
        auto t=time();
        state=t>=t2?State::Rebinding:State::Renewing;
        auto r=message(DHCP_REQUEST);r.ciaddr=offered;r.secs=elapsed();
        requestedAt=t;
        if(attempts<65535)++attempts;
        auto remain=(state==State::Rebinding?leaseExpiry:t2)-t;
        scheduleRetry(std::min(remain,std::max(60*SEC,remain/2)));
        if(send)send(r);
    }
    void tick(){
        if(!now||state==State::Idle)return;
        auto t=time();
        if(leaseExpiry&&t>=leaseExpiry){
            if(state!=State::Probing&&applyConfig)applyConfig({},{},0,{},{});
            start();return;
        }
        if(t<retryAt)return;
        if(state==State::Probing){
            if(probes<3){
                ++probes;
                // RFC 5227 §2.1: wait 1..2 s between probes, then 2 s
                // before making the address visible and announcing it.
                scheduleRetry(probes<3?SEC+jitter(probes,SEC):2*SEC);
                if(probe)probe(offered);
            }else bindLease(true);
        }else if(state==State::Declined)start();
        else if(usable())renew();
        else if((state==State::Requesting&&attempts>=4)||(state==State::Rebooting&&attempts>=2))start();
        else if(state==State::Selecting||state==State::Requesting||state==State::Rebooting)solicit();
    }
};

} // namespace net
