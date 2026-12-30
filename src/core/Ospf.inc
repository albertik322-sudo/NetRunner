// OSPFv2. Routing and packet processing are in Ospf.cpp.
// Adjacencies use (receiving interface, router ID) and unicast control packets
// are resolved through the same ARP queues as application traffic.
using LsaKey=std::tuple<uint32_t,int,uint32_t,uint32_t>; // area, type, advertising router, link state ID
using NeighborKey=std::pair<int,uint32_t>;
enum class OspfState { Down, Init, TwoWay, ExStart, Exchange, Loading, Full };
static std::string ospfStateName(OspfState);
struct Lsa {
    Bytes raw;
    Ns seen=0;
};
struct Retransmit { Bytes raw;Ns due=0; };
struct Neighbor {
    Ipv4 address,dr,bdr;
    Ns seen=0,sendDdAt=0,sendRequestsAt=0;
    int priority=0;
    unsigned peerMtu=0;
    OspfState state=OspfState::Init;
    std::deque<std::pair<Ns,OspfState>> history;
    bool master=false;
    uint32_t sequence=0;
    size_t cursor=0;
    Bytes lastDd,receivedDd;
    std::vector<Bytes> summary;
    std::map<LsaKey,Bytes> requests;
    std::map<LsaKey,Retransmit> pending;
    bool full()const{return state==OspfState::Full;}
    bool twoWay()const{return state>=OspfState::TwoWay;}
};
struct OspfInterface {
    Ipv4 dr,bdr;
    Ns nextHello=0,waitUntil=0;
    bool point=false,waiting=false,passive=false;
    uint8_t options=2;
    Ipv4 address,mask;
    int hello=0,dead=0,priority=0,cost=0;
    unsigned mtu=0;
    uint32_t area=0;
};
struct OspfStats {
    uint64_t spf=0,retries=0,received=0,mtuRejects=0,originated=0;
    Ns lastSpf=0;
    std::array<uint64_t,6> sent{};
} ospfStats;
std::map<NeighborKey,Neighbor> neighbors;
std::map<int,OspfInterface> ospfPorts;
std::map<LsaKey,Lsa> database;
std::set<LsaKey> ospfOwned;
std::map<LsaKey,uint32_t> ospfSequences;
std::map<Prefix,char> ospfKinds;
uint32_t ospfIdentity=0;
int ospfProcess=0;
std::set<Prefix> ospfAdvertised;
uint32_t ddSerial=0,ospfEpoch=0;
Ns ospfOriginDue=0,ospfTimerDue=0;
bool spfScheduled=false,ospfConnected=false,ospfStatic=false;
int ospfDefault=0,ospfMetric=20,ospfMetricType=2,ospfPaths=4;
int ospfReference=100; // reference bandwidth, Mbps
bool ospfSilent(int i)const{return ifaces[i].loopback||passiveOspf.count(i);}
int ospfCost(int i)const{
    const auto& in=ifaces[i];
    if(in.loopback)return 0; // RFC 2328 §12.4.1, type 3 stub host link
    if(in.manualCost||in.cost!=1)return in.cost;
    const auto kbps=in.bandwidth?uint64_t(in.bandwidth):std::max<uint64_t>(1,ports[physical(i)]->negotiated()/1000);
    return int(std::clamp<uint64_t>(uint64_t(ospfReference)*1000/kbps,1,65535));
}
std::set<uint32_t> stubAreas;
struct NssaConfig {
    bool noSummary=false; // ABR originates a Type-3 default
    bool defaultRoute=false; // explicit Type-7 default
    bool always=false; // force translator and advertise Nt
};
struct NssaTranslator {
    uint32_t winner=0;
    bool translating=false;
    Ns holdUntil=0;
};
std::map<uint32_t,NssaConfig> nssaAreas;
std::map<uint32_t,NssaTranslator> translators;
// RFC 3101 §2.1: N=1,E=0 for NSSA, both clear in a stub area.
uint8_t ospfOptions(uint32_t area)const{return nssaAreas.count(area)?8:stubAreas.count(area)?0:2;}
bool type5Area(uint32_t area)const{return ospfOptions(area)==2;}
bool acceptsLsa(uint32_t area,int type)const{
    return (type>=1&&type<=3)||((type==4||type==5)&&type5Area(area))||(type==7&&nssaAreas.count(area));
}
bool nssaDefaultReady(uint32_t area,bool abr)const;
void nssaAnnounce(uint32_t area,bool abr,bool force);
void nssaElection(uint32_t area,const std::map<uint32_t,uint8_t>& reachable,const std::set<uint32_t>& transit);

using OspfRange=std::pair<uint32_t,Prefix>;
std::map<OspfRange,bool> ospfRanges; // true: advertise range; false: suppress specifics
std::set<Prefix> ospfDiscard;
static std::optional<uint32_t> parseArea(const std::string& value);
static std::string ospfLsaName(int);
static std::string ospfLinkMode(int);
std::string ospfRole(int i,Ipv4 address)const;
void clearOspfConfig(){
    ospfId=0;routerId={};ospfNetworks.clear();passiveOspf.clear();
    ospfConnected=false;ospfStatic=false;ospfDefault=0;ospfMetric=20;ospfMetricType=2;ospfPaths=4;ospfReference=100;stubAreas.clear();nssaAreas.clear();translators.clear();ospfRanges.clear();
}
std::string ospfRouteName(const Route& r)const{
    auto it=ospfKinds.find({r.net.v,r.mask.v});
    if(it==ospfKinds.end())return "O";
    if(it->second=='n')return "O N1";
    if(it->second=='N')return "O N2";
    return it->second=='A'?"O IA":it->second=='1'?"O E1":it->second=='2'?"O E2":"O";
}
uint32_t rid()const;
bool pointToPoint(int i)const;
std::pair<Ipv4,Ipv4> election(int i)const;
void ospfReset(bool resetStats=false);
std::set<Prefix> ospfExternalRoutes()const;
void ospfShareExternal(const LsaKey&);
void ospfRebuild(bool force=false);
void ospfSchedule();
void ospfTick(bool restart);
void receiveOspf(int i,Ipv4 src,Ipv4 dst,const uint8_t* p,size_t len);
void ospfSend(int i,int type,const Bytes& body,Ipv4 destination={});
void hello(int i);
void ospfElect(int i);
void ospfAdjacencies(int i);
void ospfTransition(NeighborKey key,OspfState state);
void ospfSummary(NeighborKey key);
void ospfDescription(NeighborKey key,bool initial);
void ospfReceiveDd(NeighborKey key,const Bytes& body);
void ospfRequests(NeighborKey key);
void ospfReceiveRequests(NeighborKey key,const uint8_t* p,size_t len);
void ospfReceiveUpdate(NeighborKey key,const uint8_t* p,size_t len);
void ospfAck(NeighborKey key,const uint8_t* p,size_t len);
void ospfSendLsa(NeighborKey key,const Bytes& raw,bool retry=false);
void ospfFlood(uint32_t area,const Bytes& lsa,NeighborKey from={-1,0});
void ospfOriginate(uint32_t area,int type,uint32_t id,Bytes body,bool force=false);
void ospfRollover(LsaKey key,Bytes last);
void ospfFlush(const LsaKey& key);
void ospfWithdraw();
int ospfAge(const Lsa&)const;
Bytes ospfInstance(const Lsa&)const;
void ospfRoutes(const std::set<uint32_t>& areas,bool force);
