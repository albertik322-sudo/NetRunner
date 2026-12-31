// OSPFv3 for IPv6 unicast. Each instance only knows its own interfaces,
// received packets, protocol timers and locally originated advertisements.
#pragma once
#include "Ipv6.h"
#include "Ospf6Wire.h"
#include <set>
namespace net::v6 {
class Ospf6 {
public:
    using Key=o6::Key;
    using Peer=std::pair<int,uint32_t>;
    using Destination=std::pair<Address,int>;
    enum Phase { Down,Init,TwoWay,ExStart,Exchange,Loading,Full };
    struct Config {
        uint32_t area=0;
        int cost=0,priority=1,hello=10,dead=40,retry=5,instance=0;
        bool point=false,passive=false;
        bool valid()const{
            return cost>=0&&cost<=65535&&priority>=0&&priority<=255&&hello>0&&hello<=65535&&
                   dead>hello&&dead<=65535&&retry>0&&retry<=65535&&instance>=0&&instance<32;
        }
    };
    // Each source has independent policy. The default route is never
    // exported by a catch-all redistribute statement.
    struct Policy {
        unsigned metric=20,type=2;
        uint32_t tag=0,asn=0;
        bool tagged=false,always=false;
        bool valid(char source)const{
            return metric<o6::infinity&&type>=1&&type<=2&&
                (source=='S'||source=='C'||source=='D'||source=='B')&&
                ((source=='B')==(asn>0))&&(!always||source=='D');
        }
    };
    using Policies=std::map<char,Policy>;
    using StubAreas=std::map<uint32_t,uint32_t>; // Area ID -> Type 3 default cost.
    const StubAreas& stubs()const{return stubAreas;}
    bool isStub(uint32_t area)const{return stubAreas.count(area)!=0;}
    bool setStubs(StubAreas settings);
    bool setAreaPolicy(StubAreas settings,Policies sources);
    bool allowsRedistribution(const StubAreas&,int replace=-1,const Config* replacement=nullptr)const;
    const Policies& sources()const{return policy;}
    bool redistribute(Policies settings);
    void ribChanged();
    struct Circuit {
        Config cfg;
        Address address;
        unsigned mtu=1500,cost=1;
        bool active=false;
        uint32_t dr=0,bdr=0;
        Ns wait=0,hello=0;
        std::string note;
        std::set<Destination> local;
    };
    struct Advertisement {Bytes wire;Ns install=0;};
    struct Pending {Bytes wire;Ns due=0;};
    struct Neighbor {
        uint32_t interfaceId=0,dr=0,bdr=0,serial=0;
        Address source;
        unsigned priority=0,mtu=0;
        Ns expiry=0,dd=0,req=0;
        Phase state=Down;
        std::deque<std::pair<Ns,Phase>> history;
        bool primary=false;
        Bytes lastOut,lastIn;
        std::vector<Bytes> summary;
        size_t cursor=0;
        std::map<Key,Bytes> wanted;
        std::set<Key> outstanding;
        std::map<Key,Pending> pending;
    };
    struct Stats {
        std::array<uint64_t,6> sent{},received{};
        uint64_t bad=0,badMtu=0,badArea=0,badTime=0,badInstance=0,
                 badId=0,badChecksum=0,retries=0,spf=0,expired=0;
    } stats;
    int process=0;
    uint32_t rid=0;
    std::map<int,Circuit> lines;
    std::map<Peer,Neighbor> neighbors;
    std::map<Key,Advertisement> database;
    std::vector<Route> routes;

    explicit Ospf6(Stack& stack):ip(stack){}
    ~Ospf6();
    Ospf6(const Ospf6&)=delete;
    bool start(int number,uint32_t routerId);
    bool configure(int i,Config cfg);
    bool disable(int i);
    void stop();
    void changed();
    bool joined(int i,Address group)const;
    void receive(int i,const Header& h,const uint8_t* p,size_t n);
    static const char* phase(Phase state);
    std::string role(int i)const;
    int age(const Advertisement&)const;
    size_t full()const;

private:
    Stack& ip;
    static constexpr size_t limit=8192;
    uint32_t generation=0,ddSerial=0,summaryId=0;
    Ns due=0,calculate=0;
    std::map<Key,uint32_t> sequences;
    std::map<Destination,uint32_t> ids;
    std::set<Key> owned;
    std::set<uint32_t> areas;
    bool border=false;
    Policies policy;
    StubAreas stubAreas;
    uint32_t areaOptions(uint32_t area)const{return isStub(area)?(o6::options&~2u):o6::options;}
    bool allows(uint32_t area,uint16_t type)const{
        return (type!=o6::externalType&&type!=o6::asbrType)||!isStub(area);
    }
    std::map<Destination,Bytes> localExternals;
    void checkExports();
    void note(int i,const std::string& msg);
    void wake(Ns when);
    void tick();
    void schedule();
    void reset();
    void down(int i);
    void send(int i,int type,const Bytes& body,Address dst={});
    void hello(int i);
    void hear(Peer key,Address source,const uint8_t* p,size_t n);
    void election(int i);
    void transition(Peer key,Phase state);
    void describe(Peer key,bool first=false);
    void description(Peer key,const Bytes& body);
    void requests(Peer key);
    void request(Peer key,const uint8_t* p,size_t n);
    void update(Peer key,const uint8_t* p,size_t n);
    void ack(Peer key,const uint8_t* p,size_t n);
    void flood(Key k,const Bytes& b,Peer from={-1,0});
    void flush(Key k);
    Bytes instance(const Advertisement& item,bool transmit=true)const;
    void originate(Key k,const Bytes& body);
    void refresh();
    void intra(uint32_t area,uint32_t network,const std::map<Destination,o6::Prefix>& prefixes);
    void spf();
};
} // namespace net::v6
