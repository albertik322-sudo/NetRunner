// Two-site policies. Endpoints are always addresses inside the simulated
// topology. A Network owns ephemeral classroom identities, never user keys.
#pragma once
#include "Frame.h"
#include "Ecn.h"
#include <memory>
#include <map>
#include <deque>
#include <limits>
#include <utility>
#include <string>

namespace net::vpn {
using Bytes=std::vector<uint8_t>;
enum class Kind { Gre, WireGuard, AwgModel, Ipsec };
inline const char* type(Kind k){
    return k==Kind::Ipsec?"ipsec":k==Kind::Gre?"gre":k==Kind::WireGuard?"wireguard":"awg2";
}
inline const char* label(Kind k){
    return k==Kind::Ipsec?"IPsec":k==Kind::Gre?"GRE":k==Kind::WireGuard?"WireGuard":"AmneziaWG 2 (модель)";
}
struct Subnet {
    Ipv4 ip;
    int bits=24;
    bool valid()const{return bits>=1&&bits<=32&&ip.v<0xe0000000&&!(ip.v&~maskBits(bits));}
    bool contains(Ipv4 a)const{return !((a.v^ip.v)&maskBits(bits));}
    bool overlaps(const Subnet& other)const{return !((ip.v^other.ip.v)&maskBits(std::min(bits,other.bits)));}
    std::string str()const{return ip.str()+"/"+std::to_string(bits);}
    bool operator==(const Subnet& other)const{return ip==other.ip&&bits==other.bits;}
};
struct Config {
    int id=1;
    Kind kind=Kind::Gre;
    Ipv4 source,endpoint;
    Subnet local,remote;
    uint32_t pair=1;
    int listen=51820,port=51820;
    int keepalive=0,mtu=1420,padding=32;
    bool enabled=true,clamp=true;
    // Optional outer identity used by the opposite site. This does not turn on
    // NAT. A separate router must actually translate the packets on its path.
    Ipv4 publicIp;
    // In numbered point-to-point mode these are addresses with a common
    // prefix, not protected subnets. Keep old policy files unambiguous.
    bool routed=false;
    int retries=3;
    int dscp=-1; // GRE and ESP only. -1 copies the original six bits.
    bool diffserv()const{return kind==Kind::Gre||kind==Kind::Ipsec;}
    uint8_t outerClass(uint8_t tos)const{return !diffserv()?0:dscp<0?tos>>2:uint8_t(dscp);}
    bool numbered()const{
        auto host=[](Subnet a){
            if(a.bits<1||a.bits>31||!(a.ip.v>>24)||a.ip.v>=0xe0000000||a.ip.v>>24==127)return false;
            auto bits=~maskBits(a.bits);
            auto low=a.ip.v&bits;
            return a.bits==31||(low&&low!=bits);
        };
        return kind==Kind::Gre&&host(local)&&host(remote)&&local.bits==remote.bits&&
            local.ip!=remote.ip&&local.contains(remote.ip)&&!local.contains(source)&&!local.contains(endpoint);
    }
    Ipv4 identity()const{return publicIp.v?publicIp:source;}
    int overhead(bool encap=false)const{
        if(kind==Kind::Gre)return pair?28:24;
        // ESP over IPv4: 20 + 8 + 8 + 16 + 2, plus zero to three padding
        // bytes. The largest fitting inner packet (1446) needs no padding.
        if(kind==Kind::Ipsec)return 54+(encap||publicIp.v?8:0);
        // The educational AWG profile uses a clearly marked, private envelope
        // to account for packet size. It is not a real AWG transport format.
        return 60+(kind==Kind::AwgModel?padding:0);
    }
    bool valid()const{
        auto address=[](Ipv4 v){return (v.v>>24)>0&&v.v<0xe0000000&&(v.v>>24)!=127;};
        return id>0&&id<=64&&address(source)&&address(endpoint)&&source!=endpoint&&
            (routed?numbered():local.valid()&&remote.valid()&&!local.overlaps(remote)&&!remote.contains(endpoint)&&
                !local.contains(source)&&!remote.contains(source)&&!local.contains(endpoint))&&
            retries>=1&&retries<=255&&dscp>=-1&&dscp<=63&&(diffserv()||dscp==-1)&&
            (!publicIp.v||(kind!=Kind::Gre&&address(publicIp)&&publicIp!=source&&publicIp!=endpoint&&
              !local.contains(publicIp)&&!remote.contains(publicIp)))&&
            (kind!=Kind::Ipsec||(listen==500&&port==500))&&
            listen>0&&port>0&&listen<=65535&&port<=65535&&keepalive>=0&&keepalive<=65535&&
            pair<=2147483647u&&padding>=8&&padding<=192&&mtu>=576&&mtu<=1500-overhead();
    }
    bool matches(const Config& r)const{
        return routed==r.routed&&identity()==r.endpoint&&endpoint==r.identity()&&local==r.remote&&remote==r.local&&kind==r.kind&&
            pair==r.pair&&(kind==Kind::Gre||(port==r.listen&&listen==r.port))&&(kind!=Kind::AwgModel||padding==r.padding);
    }
    Config mirror(int number)const{
        Config copy=*this;copy.id=number;
        std::swap(copy.local,copy.remote);copy.source=endpoint;copy.endpoint=identity();copy.publicIp={};
        std::swap(copy.listen,copy.port);
        return copy;
    }
};
inline Bytes gre(const Bytes& ip,uint32_t key,uint16_t proto=ETH_IPV4){
    Bytes b(key?8:4);wr16(b.data(),key?0x2000:0);wr16(b.data()+2,proto);
    if(key)wr32(b.data()+4,key);
    b.insert(b.end(),ip.begin(),ip.end());return b;
}
inline size_t greStart(const uint8_t* p,size_t n,uint32_t& key,uint16_t proto=ETH_IPV4){
    if(n<4||rd16(p+2)!=proto)return 0;
    if(!rd16(p)){key=0;return 4;}
    if(rd16(p)!=0x2000||n<8)return 0;
    key=rd32(p+4);return key?8:0;
}
inline size_t modelOffset(const uint8_t* data,size_t n){
    if(n<8||rd32(data)!=0x4e545732)return 0; // "NTW2"
    auto offset=rd16(data+4);
    return offset>=8&&offset<=192&&n>=offset+32u?offset:0;
}
inline int wireType(const uint8_t* p,size_t n){
    if(n<4||p[1]||p[2]||p[3])return 0;
    if((p[0]==1&&n==148)||(p[0]==2&&n==92)||(p[0]==3&&n==64)||(p[0]==4&&n>=32))return p[0];
    return 0;
}
#ifdef NETTRACER_WIREGUARD
inline constexpr bool wireAvailable=true;
extern "C" {
    void* ntike_pair();
    void ntike_free_pair(void*);
    void* ntike_new(const void*,const uint32_t*,uint32_t);
    void ntike_free(void*);
    void ntike_path(void*,uint32_t,uint16_t,uint16_t);
    uint32_t ntike_nat(const void*);
    int32_t ntike_step(void*,uint64_t,uint32_t,const uint8_t*,size_t,uint8_t*,size_t,size_t*,uint32_t*);
    void* ntwg_identity();
    void ntwg_free_identity(void*);
    uint32_t ntwg_tag(const void*);
    void* ntwg_create(const void*,const void*,uint16_t,uint32_t,uint64_t);
    void ntwg_destroy(void*);
    int32_t ntwg_event(void*,uint64_t,uint32_t,const uint8_t*,size_t,uint8_t*,size_t,size_t*,uint64_t*);
}
struct FreePsk {void operator()(void* p)const{ntike_free_pair(p);}};
struct FreeIpsec {void operator()(void* p)const{ntike_free(p);}};
struct FreeIdentity {void operator()(void* p)const{ntwg_free_identity(p);}};
struct FreeTunnel {void operator()(void* p)const{ntwg_destroy(p);}};
struct Keyring {
    std::map<uint32_t,std::unique_ptr<void,FreePsk>> preShared;
    void* secret(uint32_t pair){
        if(auto it=preShared.find(pair);it!=preShared.end())return it->second.get();
        if(preShared.size()>=8192)return nullptr;
        return preShared.emplace(pair,std::unique_ptr<void,FreePsk>(ntike_pair())).first->second.get();
    }
    std::map<std::pair<Ipv4,uint32_t>,std::unique_ptr<void,FreeIdentity>> ids;
    void* get(Ipv4 ip,uint32_t pair){
        auto key=std::make_pair(ip,pair);auto it=ids.find(key);
        if(it!=ids.end())return it->second.get();
        if(ids.size()>=8192)return nullptr;
        return ids.emplace(key,std::unique_ptr<void,FreeIdentity>(ntwg_identity())).first->second.get();
    }
};
#else
inline constexpr bool wireAvailable=false;
struct Keyring {};
#endif

struct SaStatus {
    std::array<uint32_t,10> info{};
    uint32_t stage()const{return info[0];}
    uint32_t spiIn()const{return info[1];}
    uint32_t spiOut()const{return info[2];}
    uint32_t inbound()const{return info[3];}
    uint32_t outbound()const{return info[4];}
    uint32_t age()const{return info[5];}
    bool initiator()const{return info[6];}
    uint32_t queued()const{return info[7];}
    uint32_t retries()const{return info[8];}
    uint32_t lost()const{return info[9];}
    std::string phase()const{
        switch(stage()){
            case 1:return "IKE_SA_INIT";
            case 2:return "IKE_AUTH";
            case 3:return "ESP";
            case 4:return "Проверка связи";
            default:return "Нет сеанса";
        }
    }
};
struct State {
    SaStatus sa;
    uint32_t handshakeSpi=0;
    uint64_t tx=0,rx=0,drops=0,ipSent=0,ipReceived=0,clamped=0;
    Ns lastPacket=0,lastHandshake=0,lastUdpSent=0;
    uint64_t txBytes=0,rxBytes=0,natSent=0,natReceived=0,replayDrops=0,renewals=0;
    uint16_t peerPort=0;
    uint32_t nat=0;
    bool udpEsp()const{return (nat&3)!=0;}
    bool behindNat()const{return (nat&1)!=0;}
    bool negotiatingNat()const{return (nat&0x300)!=0;}
    int pathMtu(const Config& cfg)const{return std::min(cfg.mtu,1500-cfg.overhead(udpEsp()||negotiatingNat()));}
    int destPort(const Config& cfg)const{
        return peerPort?peerPort:cfg.kind==Kind::Ipsec&&udpEsp()?4500:cfg.port;
    }
    struct SentOuter {
        Ns when;
        uint16_t id,size;
        uint8_t proto;
        std::array<uint8_t,8> start;
    };
    std::deque<SentOuter> recent;
    // The existing tunnel engines can queue inner datagrams during setup.
    // Keep the DS octet in the same order until the matching transport
    // datagram is produced. Exchanges and NAT refreshes never dequeue.
    std::deque<uint8_t> pendingDs;
    uint64_t ecnOuter=0,ecnRelayed=0,ecnRejected=0;
    uint8_t nextDs(){
        if(pendingDs.empty())return 0;
        auto value=pendingDs.front();pendingDs.pop_front();return value;
    }
    uint64_t probes=0,returned=0,reflected=0,lineFailures=0,recursive=0;
    int missed=0;
    Ns probeAt=0,retryAt=0,lastReturn=0;
    bool keepDown=false,line=false;
    uint64_t sent6=0,received6=0,outerSplits=0;
    unsigned lastMtu6=0;
    Ns mtuExpires=0;
    int outerMtu=1500;
    uint64_t innerFragments=0,mtuUpdates=0,dfDrops=0,wirePadding=0;
    uint32_t publicTag=0,remoteTag=0;
    bool ready=false;
    std::string issue;
#ifdef NETTRACER_WIREGUARD
    std::unique_ptr<void,FreeIpsec> ike;
    bool createIpsec(Keyring& keys,const Config& cfg){
        if(ike)return true;
        auto pair=keys.secret(cfg.pair);
        if(!pair)return false;
        uint32_t selectors[]={cfg.identity().v,cfg.endpoint.v,cfg.local.ip.v,cfg.local.ip.v|~maskBits(cfg.local.bits),
            cfg.remote.ip.v,cfg.remote.ip.v|~maskBits(cfg.remote.bits)};
        ike.reset(ntike_new(pair,selectors,uint32_t(cfg.keepalive)));
        return bool(ike);
    }
    void setPath(const Config& cfg,uint16_t localPort,uint16_t remotePort){
        ntike_path(ike.get(),cfg.source.v,localPort,remotePort);
    }
    int ipsecEvent(Ns now,int op,const uint8_t* data,size_t n,Bytes& out){
        std::array<uint8_t,2048> buf;size_t written=0;
        int result=ntike_step(ike.get(),now/MS,uint32_t(op),data,n,buf.data(),buf.size(),&written,sa.info.data());
        if(written>buf.size())return -2;
        nat=ntike_nat(ike.get());
        ready=sa.spiIn()&&sa.spiOut();
        if(ready&&(!lastHandshake||handshakeSpi!=sa.spiIn())){
            lastHandshake=now>=SEC*sa.age()?now-SEC*sa.age():now;
            if(handshakeSpi&&handshakeSpi!=sa.spiIn())++renewals;
            handshakeSpi=sa.spiIn();
        }
        out.assign(buf.data(),buf.data()+written);return result;
    }
    std::unique_ptr<void,FreeTunnel> wg;
    bool create(Keyring& keys,const Config& cfg,Ns now){
        if(wg)return true;
        auto own=keys.get(cfg.identity(),cfg.pair),peer=keys.get(cfg.endpoint,cfg.pair);
        if(!own||!peer)return false;
        publicTag=ntwg_tag(own);remoteTag=ntwg_tag(peer);
        wg.reset(ntwg_create(own,peer,uint16_t(cfg.keepalive),uint32_t(cfg.id),now));
        return bool(wg);
    }
    int event(Ns now,int op,const uint8_t* data,size_t n,Bytes& out){
        std::array<uint8_t,4096> buf;
        uint64_t age=0;size_t written=0;
        int result=ntwg_event(wg.get(),now,op,data,n,buf.data(),buf.size(),&written,&age);
        if(result==-2||written>buf.size())return -2;
        ready=age!=std::numeric_limits<uint64_t>::max()&&age<=now;
        if(ready)lastHandshake=now-age;
        out.assign(buf.data(),buf.data()+written);return result;
    }
#else
    bool createIpsec(Keyring&,const Config&){return false;}
    void setPath(const Config&,uint16_t,uint16_t){}
    int ipsecEvent(Ns,int,const uint8_t*,size_t,Bytes&){return -2;}
    bool create(Keyring&,const Config&,Ns){return false;}
    int event(Ns,int,const uint8_t*,size_t,Bytes&){return -2;}
#endif
};
struct Tunnel {
    Config cfg;
    State state;
    int iface=-1;
};
} // namespace net::vpn
