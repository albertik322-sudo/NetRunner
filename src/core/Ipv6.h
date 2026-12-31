// Optional dual-stack network layer. All deadlines use Engine::now(), never wall time.
#pragma once
#include "Ipv6Fragments.h"
#include "Access6.h"
#include "Node.h"
#include <array>
#include <deque>
#include <optional>
namespace net::v6 {
enum Mode {Off,Automatic,Manual,Managed,Local};
enum Advertise {None,Slaac,Stateful,Stateless};
enum State {Tentative,Preferred,Deprecated,Duplicate};
enum Origin {Link,Static,Autoconf,Lease,Delegated};
enum Status {Incomplete,Reachable,Stale,Delay,Probe};
struct PrefixPool {
    Address network;
    int bits=0,length=0;
    bool enabled()const{return bits!=0||length!=0||!network.empty();}
    bool valid()const{
        return bits>=32&&length>=bits&&length<=64&&length-bits<=12&&
            network.usable()&&!network.local()&&network.network(bits)==network;
    }
    std::string str()const{return network.str()+"/"+std::to_string(bits);}
    bool accepts(Address a,int len)const{
        return valid()&&len==length&&network.contains(a,bits)&&a.network(len)==a;
    }
};
struct LeaseTimers {
    uint32_t preferred=0,t1=0,t2=0;
    bool fits(uint32_t valid)const{
        return t1&&t1<t2&&t2<preferred&&preferred<=valid;
    }
};
struct Config {
    int mode=Off,prefix=64,advertise=None;
    Address ip,gateway,dns;
    uint32_t lifetime=3600;
    int first=256,last=511; // DHCPv6 pool suffixes in one /64
    unsigned mtu=1500,routerLife=1800,reachableMs=0,retransmitMs=0;
    int preference=0,dhcpPreference=0;
    Address relay; // unicast destination of Relay-forward on this ingress
    PrefixPool pdPool;                  // provider aggregate and lease size
    std::string pdName,pdFrom;          // label on WAN, reference from a LAN
    int pdHint=56;                      // requested length, 0 to omit
    uint32_t pdIndex=0;                 // subnet number within that block
    bool pdGuard=false;
    std::optional<LeaseTimers> dhcpTimers{};
    LeaseTimers leaseTimers()const{
        if(dhcpTimers)return *dhcpTimers;
        // Default renewal policy for both IA_NA and IA_PD (RFC 9915 §§21.4, 21.21).
        auto preferred=uint32_t(uint64_t(lifetime)*4/5);
        return {preferred,preferred/2,uint32_t(uint64_t(preferred)*4/5)};
    }
};
struct Unicast {
    Address ip;
    int bits=64,origin=Link,state=Tentative;
    Ns check=0,preferred=0,valid=0;
    // RFC 7527. Keep the initial probe and one full retry round.
    std::array<uint64_t,4> dadNonces{};
    unsigned sent=0, remaining=1;
    bool reflected=false;
    bool ready()const{return state==Preferred||state==Deprecated;}
};
struct Neighbor {
    Mac mac;
    int state=Incomplete,tries=0;
    Ns deadline=0;
    bool router=false;
    uint32_t binding=0;
    struct Waiting {Bytes packet;int parent=0;Ns since=0;};
    std::deque<Waiting> held;
};
struct Binding {
    Address ip;
    Ns expires=0;
    bool offered=false;
};
struct Delegation {
    Address network;
    int bits=0;
    Ns preferred=0,valid=0;
    bool live(Ns now)const{return bits&&(!valid||valid>now);}
    std::string str()const{return network.str()+"/"+std::to_string(bits);}
};
struct PrefixLease {
    Bytes id;                           // client DUID followed by IAID
    Address via;
    Mac mac;
    Ns expires=0;
    bool offered=false;
};
using Block=std::pair<Address,int>;
struct Client {
    int operation=0,tries=0;
    uint32_t xid=0;
    Ns since=0,next=0,t1=0,t2=0,expires=0,infoRefresh=0;
    Address ip,dns;
    Bytes server;
    bool released=false;
    int preference=-1;
    Ns interval=0;
    uint32_t solMax=3600,infoMax=3600;
    Delegation pd;
    IaPrefix offer;
    Ns addressUntil=0;
    bool requestAddress=false;
};
struct Bindings {
    std::map<Bytes,Binding> pool;
    std::map<Block,PrefixLease> prefixes;
    std::map<Address,Ns> declined;
};
struct RemotePool : Bindings {
    Config cfg;
    uint64_t answers=0;
};
struct PortState : Bindings {
    Config cfg;
    bool online=false;
    std::vector<Unicast> addresses;
    std::map<Address,Neighbor> cache;
    std::map<Address,Ns> routers;
    std::map<Address,int> preferences;
    struct Path {unsigned mtu;Ns expires;};
    std::map<Address,Path> paths;
    unsigned mtu=1500,reachableMs=30000,retransmitMs=1000;
    unsigned raMtu=0;
    int announcements=0;
    std::map<std::pair<Address,int>,Ns> onlink;
    Client client;
    struct PendingPd {uint32_t xid;Address peer;Mac mac;Ns until;};
    std::map<Bytes,PendingPd> pendingPd;
    std::map<Address,Ns> withdrawn;       // stale PIOs, RFC 9096 §3.5
    Delegation lan;
    bool routed=false;
    uint64_t guardDrops=0;
    bool managed=false,other=false;
    Ns raDue=0,rsDue=0,rdnExpires=0,raLast=0;
    int solicitations=0;
    Address rdn;
    std::string note;
    Address link()const;
    Unicast* find(Address ip);
    bool owns(Address ip)const;
    bool joined(Address ip,bool router)const;
    Address source(Address dst)const;
};
struct Ping {
    Address destination,source;
    uint8_t traffic=0;
    int port=-1,egress=-1,limit=64,size=32;
    uint16_t seq=0;
    bool trace=false,waiting=false,success=false,destinationOptions=false;
    Ns since=0,elapsed=0,nd=0;
    std::vector<std::string> lines;
};
class Transport;
class Ospf6;
class Stack {
    friend class Ospf6;
    friend class Transport;
    std::unique_ptr<Transport> endpoints;
    Node& node;
    Engine& engine;
    uint32_t serial=0,fragmentId=0;
    uint32_t nextBinding=0;
    Ns errorBudget=SEC,errorMark=0;
    template<class Visit> void eachRoute(Visit visit,bool includeBgp=true)const;
    // Only keep the transport header and path identity of large echoes.
    // The answering endpoint must learn its own reverse PMTU as well.
    struct EchoRecord {
        Address src,dst,gateway;
        int port;
        uint16_t length;
        uint32_t typeSum,idSeq,fragment;
        Ns expires;
    };
    std::deque<EchoRecord> recentEcho;
    void rememberMtu(int port,Address dst,unsigned mtu);
    void checkFragments();
    bool ticking=false;
    Ns earliest=0;
    void arm(Ns delay);
    void tick();
    void restart(int i,bool reconfigure=false);
    void delayUntil(Ns time);
    void add(int i,Address a,int prefix,int origin,Ns preferred=0,Ns valid=0);
    void update(int i);
    void duplicate(int i,Unicast& a);
    void confirmNeighbor(int i,Neighbor& n);
    void learn(int i,Address a,Mac mac,bool reply,bool router,bool replace=true,bool advertisement=false);
    void resolve(int i,Address a,Neighbor& n);
    void routerAdvertisement(int i);
    void discovery(int i,const Header& h,const uint8_t* b,size_t n,Mac source);
    void solicit(int i,Address target,Mac dest={},bool dad=false);
    void send(int i,Mac mac,const Bytes& wire);
    bool output(int i,Address next,const Bytes& wire);
    bool permit(int i,bool inbound,const Header& h,const uint8_t* p,size_t size,std::string& reason);
    void receive(int i,const uint8_t* b,size_t n,Mac src,bool internal=false);
    void error(int input,const Header& old,const uint8_t* b,int type,int code,uint32_t info=0);
    Address sourceFor(int output,Address dst)const;
    bool originate(Address dst,Bytes icmp,int port=-1,uint8_t hops=64,Address src={},bool destinationOptions=false,uint8_t traffic=0);
    void echo(const Header& h,const uint8_t* p,size_t size);
    void probe();
    void answer(uint16_t seq,Address src,const std::string& reason,bool success,bool again=false);
    Bytes duid(int i)const;
    void transmit(int i,Address dst,const Dhcp& message,uint16_t elapsed=0);
    void dhcp(int i,const Header& h,const Dhcp& d,bool request,Mac src);
    void start(int i,int type);
    void clientTick(int i);
    std::optional<Dhcp> makeLease(int i,const Dhcp& d,Bindings& p,const Config& cfg,Address link,Address peer={},Mac src={});
    void leasePrefixes(const Dhcp& d,Dhcp& reply,Bindings& p,const Config& cfg,Address peer,Mac src);
    void prefixRequest(PortState& p,const Dhcp& d,Address peer,Mac src);
    void prefixReply(PortState& p,const Dhcp& d,Address peer);
    void syncDelegated();
    void delegatedReply(int i,const Dhcp& d);
    void delegatedRequest(int i,Dhcp& d);
    bool prefixAllowed(int i,Address address,Mac src);
    std::map<Block,Ns> advertised;        // prevent Release while LAN clients can use an address
    void expireLeases(Bindings& p);
    void trimLeases(Bindings& p,const Config& cfg);
    void relayForward(int i,const Header& h,const uint8_t* bytes,size_t size,Mac src,bool nested);
    void relayAnswer(int i,const Header& h,const uint8_t* bytes,size_t size);
    void relayReturn(const Header& h,const Relay& message);
    bool sendRelay(Address dst,Address src,const Bytes& data,bool client=false,int port=-1);
    void relayDrop(const std::string& reason);
    void applyLeaseAddress(int i,const Dhcp& d);
    void clientResponse(int i,const Dhcp& d);
public:
    std::unique_ptr<Ospf6> ospf;
    Ospf6& routing();
    bool dynamicRouting()const;
    uint32_t localAs()const;
    Transport& sockets();
    Transport* activeSockets(){return endpoints.get();}
    void resetSockets();
    std::function<void(Transport&)> onServices;
    Access6 access;
    bool forwarding=false;
    std::map<int,PortState> ports;
    std::map<Address,RemotePool> remotePools;
    std::string relayReason;
    uint64_t relayRequests=0,relayReplies=0,relayErrors=0;
    std::string prefixError(int i,const Config& cfg)const;
    bool configurePool(Config cfg); // one remote subnet per /64
    bool removePool(Address prefix){return remotePools.erase(prefix)>0;}
    std::vector<Route> statics;
    Ping ping;
    std::function<void(Address,const uint8_t*,size_t)> onEchoReply;
    bool sendEcho(Address dst,uint16_t id,uint16_t sequence,const Bytes& data,int port=-1,uint8_t hops=64,bool destinationOptions=false,uint8_t traffic=0);
    uint64_t forwarded=0,discards=0,fragmented=0,reassembled=0,timeouts=0,tooBig=0;
    uint64_t extensionPackets=0,parameterProblems=0,limitedErrors=0;
    FragmentQueue fragments;
    unsigned pathMtu(int i,Address dst)const;
    std::function<void(const std::string&)> log;
    Stack(Node& n,Engine& e);
    ~Stack();
    Stack(const Stack&)=delete;
    bool enabled(int i)const;
    int index(const std::string& name)const;
    Ns now()const{return engine.now();}
    bool online(int i)const;
    bool loopback(int i)const;
    bool tunnel(int i)const;
    Address derive(int i,Address prefix)const;
    unsigned linkMtu(int i)const;
    bool owns(Address ip)const;
    // Unicast candidates for a user-selected endpoint, never a topology walk.
    Address primaryAddress(int port=-1,int* selected=nullptr)const;
    Address peerAddress(const Stack& peer,int dest=-1,int local=-1)const;
    void configure(int i,Config cfg);
    void linksChanged();
    bool renew(int i,bool release=false);
    bool run(Address dst,int i=-1,bool trace=false,int limit=64,int size=32,bool destinationOptions=false,uint8_t traffic=0);
    std::string status(int i)const;
    std::vector<Route> routes()const;
    std::optional<Route> lookup(Address dst,int i=-1,bool includeBgp=true)const;
};
}
