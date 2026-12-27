// Optional dual-stack network layer. All deadlines use Engine::now(), never wall time.
#pragma once
#include "Ip6Packet.h"
#include "Node.h"
#include <deque>
namespace net::v6 {
enum Mode {Off,Automatic,Manual,Managed,Local};
enum Advertise {None,Slaac,Stateful,Stateless};
enum State {Tentative,Preferred,Deprecated,Duplicate};
enum Origin {Link,Static,Autoconf,Lease};
enum Status {Incomplete,Reachable,Stale,Delay,Probe};
struct Config {
    int mode=Off,prefix=64,advertise=None;
    Address ip,gateway,dns;
    uint32_t lifetime=3600;
    int first=256,last=511; // DHCPv6 pool suffixes in one /64
};
struct Unicast {
    Address ip;
    int bits=64,origin=Link,state=Tentative;
    Ns check=0,preferred=0,valid=0;
    int sent=0;
    bool ready()const{return state==Preferred||state==Deprecated;}
};
struct Neighbor {
    Mac mac;
    int state=Incomplete,tries=0;
    Ns deadline=0;
    bool router=false;
    std::deque<Bytes> held;
};
struct Route {
    Address network,gateway;
    int bits=0,port=0,distance=1;
    char origin='S';
};
struct Binding {
    Address ip;
    Ns expires=0;
    bool offered=false;
};
struct Client {
    int operation=0,tries=0;
    uint32_t xid=0;
    Ns since=0,next=0,t1=0,t2=0,expires=0,infoRefresh=0;
    Address ip,dns;
    Bytes server;
    bool released=false;
};
struct PortState {
    Config cfg;
    bool online=false;
    std::vector<Unicast> addresses;
    std::map<Address,Neighbor> cache;
    std::map<Address,Ns> routers;
    std::map<std::pair<Address,int>,Ns> onlink;
    std::map<Bytes,Binding> pool;
    std::map<Address,Ns> declined;
    Client client;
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
    Address destination;
    int port=-1,limit=64;
    uint16_t seq=0;
    bool trace=false,waiting=false,success=false;
    Ns since=0;
    std::vector<std::string> lines;
};
class Stack {
    Node& node;
    Engine& engine;
    uint32_t serial=0;
    bool ticking=false;
    Ns earliest=0;
    void arm(Ns delay);
    void tick();
    void restart(int i);
    void delayUntil(Ns time);
    void add(int i,Address a,int prefix,int origin,Ns preferred=0,Ns valid=0);
    void update(int i);
    void duplicate(int i,Unicast& a);
    void learn(int i,Address a,Mac mac,bool reply,bool router,bool replace=true);
    void resolve(int i,Address a,Neighbor& n);
    void routerAdvertisement(int i);
    void discovery(int i,const Header& h,const uint8_t* b,size_t n,Mac source);
    void solicit(int i,Address target,Mac dest={},bool dad=false);
    void send(int i,Mac mac,const Bytes& wire);
    bool output(int i,Address next,const Bytes& wire);
    void receive(int i,const uint8_t* b,size_t n,Mac src);
    void error(const Header& old,const uint8_t* b,int type,int code,uint32_t info=0);
    bool originate(Address dst,Bytes icmp,int port=-1,uint8_t hops=64,Address src={});
    void echo(const Header& h,const uint8_t* p,size_t size);
    void probe();
    void answer(uint16_t seq,Address src,const std::string& reason,bool success,bool again=false);
    Bytes duid(int i)const;
    void transmit(int i,Address dst,const Dhcp& message,uint16_t elapsed=0);
    void dhcp(int i,const Header& h,const Dhcp& d,bool request);
    void start(int i,int type);
    void clientTick(int i);
    void serverRequest(int i,const Header& h,const Dhcp& d);
    void clientResponse(int i,const Dhcp& d);
public:
    bool forwarding=false;
    std::map<int,PortState> ports;
    std::vector<Route> statics;
    Ping ping;
    uint64_t forwarded=0,discards=0;
    std::function<void(const std::string&)> log;
    Stack(Node& n,Engine& e);
    ~Stack();
    Stack(const Stack&)=delete;
    bool enabled(int i)const;
    int index(const std::string& name)const;
    Ns now()const{return engine.now();}
    bool online(int i)const;
    bool owns(Address ip)const;
    void configure(int i,Config cfg);
    void linksChanged();
    bool renew(int i,bool release=false);
    bool run(Address dst,int i=-1,bool trace=false,int limit=64);
    std::string status(int i)const;
    std::vector<Route> routes()const;
    std::optional<Route> lookup(Address dst,int i=-1)const;
};
}
