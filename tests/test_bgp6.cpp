#include "Cli.h"
#include "Ipv6.h"
#include "Ospf6.h"
#include "SwitchL2.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(failures<30)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
using A=v6::Address;
using S=v6::Stack;
static A addr(const std::string& str){return A::parse(str).value();}
static Ipv4 ip(const std::string& str){return Ipv4::parse(str).value();}
static v6::Config manual(std::string address,std::string gateway={}){
    v6::Config cfg;cfg.mode=v6::Manual;cfg.ip=addr(address);cfg.prefix=64;
    if(!gateway.empty())cfg.gateway=addr(gateway);
    return cfg;
}
static void codec(){
    using namespace bgp;
    for(bool vpn:{true,false})for(bool ipv6:{true,false})for(bool refresh:{true,false}){
        auto o=open(4200000001u,ip("192.0.2.41"),63,refresh,vpn,ipv6);
        Offer offer;
        EXPECT(parseOpen(o.data()+19,o.size()-19,offer)==0);
        EXPECT(offer.ipv6==ipv6&&offer.vpnv4==vpn&&offer.refresh==refresh&&offer.as4&&offer.asn==4200000001u);
    }
    PrefixList6 list;
    EXPECT(putRule(list,{"seq","10","deny","2001:db8:100::/40","ge","49","le","64"}));
    EXPECT(putRule(list,{"permit","::/0","le","128"}));
    EXPECT(!putRule(list,{"permit","2001:db8:100::4/48"}));
    EXPECT(!putRule(list,{"permit","2001:db8:100::/48","le","129"}));
    EXPECT(!putRule(list,{"permit","fe80::/10"}));
    EXPECT(!putRule(list,{"permit","ff00::/8"}));
    const PrefixLists6 names{{"FOO",list}};
    Path6 path;path.global=addr("2001:db8:a::1");path.path.as={65000,65001};
    path.path.localPref=213;path.path.med=4321;path.path.communities.insert(0x00010002);
    std::vector<Prefix6> prefixes;
    for(int bits=0;bits<=128;++bits){
        Prefix6 p{addr("2001:db8:100:2:3:4:5:f7").network(bits),bits};
        EXPECT(p.valid()&&parsePrefix6(p.str())==p);
        EXPECT(allows(names,"FOO",p)==(bits<49||bits>64));
        prefixes.push_back(p);
    }
    for(int j=0;j<800;++j){
        auto network=addr("2001:db8:e::");wr32(network.b.data()+12,j);
        prefixes.push_back({network,128});
    }
    for(bool internal:{true,false})for(bool wide:{true,false})for(bool ll:{true,false})for(bool remove:{true,false}){
        path.local=ll?addr("fe80::ab"):A{};
        auto base=base6(remove?nullptr:&path,internal,wide);
        size_t pos=0,records=0;
        while(pos<prefixes.size()){
            size_t first=pos;auto b=pack6(base,prefixes,pos);
            EXPECT(!b.empty()&&pos>first&&b.size()<=4096);
            if(b.empty())break;
            EXPECT(frameSize(b.data(),b.size())==int(b.size())&&b[24]==(remove?15:14)&&b[23]==0x90);
            EXPECT(!rd16(b.data()+19)&&rd16(b.data()+21)==b.size()-23);
            Delta d;
            EXPECT(parseUpdate(b.data()+19,b.size()-19,d,wide,internal)&&!d.treatAsWithdraw&&!d.invalid6);
            auto& got=remove?d.withdraw6:d.announce6;
            EXPECT(got.size()==pos-first&&std::equal(got.begin(),got.end(),prefixes.begin()+first));
            EXPECT(d.announce.empty()&&d.withdraw.empty()&&d.vpnAnnounce.empty()&&d.vpnWithdraw.empty());
            if(!remove){
                EXPECT(d.global6==path.global&&d.local6==path.local&&d.path.next.v==0);
                EXPECT(d.path.as==path.path.as&&d.path.med==4321&&d.path.localPref==(internal?213u:100u));
            }
            ++records;
        }
        EXPECT(records>=4);
    }
    path.local=addr("fe80::b");
    std::vector<Prefix6> one{{addr("2001:db8:c::"),61}};
    size_t i=0;
    auto b=pack6(base6(&path,true),one,i);
    EXPECT(b[23]==0x80&&b[24]==14&&b[29]==32&&b[63]==61);
    Delta d;
    auto decode=[&](const Bytes& bytes){return parseUpdate(bytes.data()+19,bytes.size()-19,d,true,true);};
    for(size_t n=19;n<b.size();n++)EXPECT(!parseUpdate(b.data()+19,n-19,d,true,true));
    auto bad=b;bad[30]=0xff;EXPECT(decode(bad)&&d.invalid6&&d.announce6==one);
    bad=b;bad[46]=0x20;EXPECT(decode(bad)&&d.invalid6&&d.announce6==one);
    bad=b;bad[29]=220;EXPECT(!decode(bad));
    bad=b;bad[63]=129;EXPECT(!decode(bad));
    bad=b;bad[71]|=7;EXPECT(decode(bad)&&!d.invalid6&&d.announce6==one);
    bad=b;bad[62]=4;EXPECT(decode(bad)&&!d.invalid6&&d.announce6==one);
    bad=b;bad.insert(bad.end(),b.begin()+23,b.begin()+72);
    wr16(bad.data()+21,uint16_t(bad.size()-23));EXPECT(!decode(bad));
    bad=b;bad.insert(bad.end(),{0x40,1,1,2});
    wr16(bad.data()+21,uint16_t(bad.size()-23));EXPECT(decode(bad)&&!d.treatAsWithdraw&&d.path.origin==0);
    bad=b;bad.erase(bad.begin()+72,bad.begin()+76);
    wr16(bad.data()+21,uint16_t(bad.size()-23));EXPECT(decode(bad)&&d.invalid6);
    path.local=path.global;EXPECT(base6(&path,true).empty());
    path.local={};path.global=addr("fe80::b");EXPECT(base6(&path,true).empty());
}

static void config(Cli& c,std::string commands){
    if(c.mode==Mode::UserExec)c.execute("enable");
    if(c.mode==Mode::PrivExec)c.execute("conf t");
    std::istringstream s(commands);std::string line;
    while(getline(s,line)){
        auto reply=c.execute(line);
        EXPECT(reply.empty()||reply[0]!='%');
        if(!reply.empty()&&reply[0]=='%')std::cerr<<c.prompt()<<line<<" "<<reply;
    }
}
struct Lab {
    Engine e;
    Router l,m,r;
    Host a,b;
    S left{a,e},right{b,e},ls{l,e},ms{m,e},rs{r,e};
    std::vector<std::unique_ptr<Link>> cables;
    int macId=1;
    const bgp::Prefix6 keyA=*bgp::parsePrefix6("2001:db8:10::/64"),keyB=*bgp::parsePrefix6("2001:db8:13::/64");
    const Ipv4 L=ip("10.0.1.1"),M=ip("10.0.1.2"),N=ip("10.0.2.1"),R=ip("10.0.2.2");
    const A target=addr("2001:db8:13::5");
    template<class Device> void assign(Device& n){
        n.eng=&e;
        for(auto& p:n.ports)p->mac=Mac{{2,1,1,0,0,uint8_t(macId++)}};
    }
    void router(Router& d,Ipv4 l,Ipv4 r,uint32_t asn){
        for(int i=0;i<2;++i)d.addIface("Gi0/"+std::to_string(i));
        assign(d);d.setIp(0,l,24);d.setIp(1,r,24);d.bgpAs=asn;d.bgpHold=9;d.bgpKeep=3;
    }
    void wire(Node& a,int i,Node& b,int j){cables.push_back(connect(a.ports[i].get(),b.ports[j].get()));}
    Lab(bool internal=false,bool reflector=false,bool blank=false){
        assign(a);a.ip=ip("10.0.0.5");a.gateway=ip("10.0.0.1");
        assign(b);b.ip=ip("10.0.3.5");b.gateway=ip("10.0.3.1");
        router(l,a.gateway,L,4200000111u);router(m,M,N,internal?l.bgpAs:65002);router(r,R,b.gateway,reflector?l.bgpAs:65003);
        wire(a,0,l,0);wire(l,1,m,0);wire(m,1,r,0);wire(r,1,b,0);
        left.configure(0,manual("2001:db8:10::5","2001:db8:10::1"));
        ls.configure(0,manual("2001:db8:10::1"));ls.configure(1,manual("2001:db8:11::1"));
        ms.configure(0,manual("2001:db8:11::2"));ms.configure(1,manual("2001:db8:12::1"));
        rs.configure(0,manual("2001:db8:12::2"));rs.configure(1,manual("2001:db8:13::1"));
        right.configure(0,manual("2001:db8:13::5","2001:db8:13::1"));
        l.bgpNetworks.insert(*bgp::parsePrefix("10.0.0.0/24"));
        r.bgpNetworks.insert(*bgp::parsePrefix("10.0.3.0/24"));
        l.bgp6Networks.insert(keyA);r.bgp6Networks.insert(keyB);
        if(blank)return;
        l.bgpSetPeer(M,m.bgpAs);m.bgpSetPeer(L,l.bgpAs);
        m.bgpSetPeer(R,r.bgpAs);r.bgpSetPeer(N,m.bgpAs);
        for(auto d:{&l,&r,&m})for(auto& [addr,p]:d->bgpPeers)p.ipv6=true;
    }
    void run(Ns d=2*SEC){EXPECT(e.runUntil(e.now()+d,200000));}
    bool ping6(){if(!left.run(target))return false;run(250*MS);return left.ping.success;}
    bool ping4(){auto id=a.nextIdent;a.ping(b.ip,1);run(300*MS);return a.pings.at(id).received==1;}
};
static void direct(){
    Lab f;auto& m=f.m;auto& l=f.l;auto& r=f.r;
    auto& p=l.bgpPeers.at(f.M);auto& q=m.bgpPeers.at(f.L);
    const auto k=f.keyB;
    f.run(5*SEC);
    for(auto d:{&l,&r,&m})for(auto& [address,peer]:d->bgpPeers){
        auto& s=peer.session;
        EXPECT(s.state==bgp::Established&&s.ipv6&&s.refresh&&s.as4);
        EXPECT(s.received6.size()==1&&s.sent6.size()==1&&s.accepted()==2);
    }
    EXPECT(l.bgp6Table.count(k)&&p.session.received6.count(k));
    if(!l.bgp6Table.count(k))return;
    const auto local=f.ms.ports.at(0).link();
    auto& path=p.session.received6.at(k);
    EXPECT(path.global==addr("2001:db8:11::2")&&path.local==local&&local.local());
    EXPECT(path.path.as.size()==2&&path.path.as.front()==65002&&path.path.as.back()==65003);
    auto route=f.ls.lookup(f.target);
    EXPECT(route&&route->origin=='B'&&route->distance==20&&route->port==1&&route->gateway==local);
    EXPECT(f.ping6()&&f.ping4());
    auto id=p.session.connection;
    EXPECT(l.bgpRefresh(f.M,true));f.run();
    EXPECT(p.session.refreshOut==2&&q.session.refreshIn==2);
    Cli c;setupRouterCli(c,l);
    config(c,"ipv6 prefix-list EDGE seq 10 deny 2001:db8:13::/64\nipv6 prefix-list EDGE seq 20 permit ::/0 le 128\n"
             "ip prefix-list EDGE permit 10.0.0.0/8 le 32\nrouter bgp 4200000111\nneighbor 10.0.1.2 prefix-list EDGE in\n"
             "address-family ipv6 unicast\nneighbor 10.0.1.2 prefix-list EDGE in\nexit-address-family\nend");f.run();
    EXPECT(p.session.connection==id&&p.session.received6.count(k)&&!l.bgp6Table.count(k)&&!f.ls.lookup(f.target));
    EXPECT(f.ping4()&&!f.ping6());
    EXPECT(c.execute("show bgp ipv6 unicast").find("EDGE")!=std::string::npos);
    EXPECT(c.execute("show bgp ipv6 unicast summary").find("1/1")!=std::string::npos);
    EXPECT(c.execute("show ipv6 prefix-list EDGE").find("deny 2001:db8:13::/64")!=std::string::npos);
    config(c,"no ipv6 prefix-list EDGE seq 10\nend");f.run();
    EXPECT(f.ping6()&&p.session.connection==id);
    p.outbound6="EDGE";p.self6=true;
    Router copy;copy.addIface("Gi0/0");copy.addIface("Gi0/1");Cli other;setupRouterCli(other,copy);
    auto saved=routerConfig(l);config(other,saved);EXPECT(routerConfig(copy)==saved);
    config(c,"router bgp 4200000111\nbgp ebgp-requires-policy\naddress-family ipv6\nno neighbor 10.0.1.2 prefix-list EDGE in\n"
             "no neighbor 10.0.1.2 next-hop-self\nexit\nend");f.run();
    EXPECT(!p.self6&&!l.bgp6Table.count(k)&&p.session.received6.count(k)&&q.session.received6.count(f.keyA));
    EXPECT(p.session.received.size()==1&&q.session.received.empty());
    config(c,"router bgp 4200000111\nno bgp ebgp-requires-policy\nend");f.run();
    EXPECT(f.ping6()&&f.ping4());
    r.bgp6Networks.clear();f.run();
    EXPECT(!l.bgp6Table.count(k)&&!m.bgp6Table.count(k)&&!p.session.received6.count(k)&&f.ping4());
    r.bgp6Networks.insert(k);f.run();
    EXPECT(f.ping6()&&p.session.connection==id);
    f.ms.configure(0,{});f.run();
    EXPECT(!p.session.received6.count(k)&&p.session.connection==id&&f.ping4());
    f.ms.configure(0,manual("2001:db8:11::2"));f.run(4*SEC);EXPECT(f.ping6());
    m.bgp6Activate(q,false);f.run(10*SEC);
    EXPECT(p.session.state==bgp::Established&&!p.session.ipv6&&!p.session.received6.count(k)&&f.ping4());
    m.bgp6Activate(q,true);f.run(12*SEC);EXPECT(p.session.ipv6&&f.ping6());
    auto& aIn=m.bgpPeers.at(f.L);aIn.maxPrefixes=1;f.run();
    EXPECT(aIn.limitReached&&aIn.session.state==bgp::Idle);
}

static void rr(){
    Lab f(true,true);
    auto& p=f.l.bgpPeers.at(f.M);
    auto& q=f.m.bgpPeers.at(f.L);
    auto k=f.keyB;
    f.run(5*SEC);
    EXPECT(!p.session.received6.count(k)); // iBGP split horizon
    q.client=true;q.self6=true;
    f.run();
    EXPECT(p.session.received6.count(k)&&!f.l.bgp6Table.count(k)&&!f.ping6());
    if(!p.session.received6.count(k))return;
    auto& path=p.session.received6.at(k);
    EXPECT(path.global==addr("2001:db8:12::2")&&path.local.empty());
    EXPECT(path.path.originator==f.r.bgpRid()&&path.path.clusters.size()==1&&path.path.clusters[0]==f.m.bgpCluster().v);
    EXPECT(f.l.bgp6Why(k,f.M).find("OSPFv3")!=std::string::npos);
    v6::Ospf6::Config cfg;cfg.hello=1;cfg.dead=4;cfg.retry=1;cfg.point=true;cfg.cost=5;
    EXPECT(f.ls.routing().start(1,1)&&f.ms.routing().start(2,2)&&f.rs.routing().start(3,3));
    EXPECT(f.ls.routing().configure(1,cfg)&&f.rs.routing().configure(0,cfg));
    EXPECT(f.ms.routing().configure(0,cfg)&&f.ms.routing().configure(1,cfg));
    f.run(12*SEC);
    auto route=f.ls.lookup(f.target);
    EXPECT(f.l.bgp6Table.count(k)&&route&&route->origin=='B'&&route->distance==200&&route->gateway==f.ms.ports.at(0).link());
    EXPECT(f.ping6());
    // An off-link optional address has no local scope. Resolve the global
    // next hop through OSPFv3 even if the ignored bytes match our own LL.
    auto remote=p.session.received6.at(k);remote.local=f.ls.ports.at(1).link();
    size_t pos=0;auto record=bgp::pack6(bgp::base6(&remote,true),{k},pos);
    EXPECT(record.size()>=23);if(record.size()<23)return;
    f.l.bgpMessage(f.M,p,bgp::Update,record.data()+19,record.size()-19);f.run(100*MS);
    route=f.ls.lookup(f.target);
    EXPECT(p.session.received6.at(k).local==remote.local&&route&&route->gateway==f.ms.ports.at(0).link()&&f.ping6());
    auto id=p.session.connection;
    // A passive interface still advertises its connected prefix. Removing
    // it from OSPF entirely also removes the route to the reflected exit.
    cfg.passive=true;EXPECT(f.ms.routing().configure(1,cfg));f.run(7*SEC);
    EXPECT(f.l.bgp6Table.count(k)); // M's passive port is still announced on the left
    EXPECT(!f.r.bgp6Table.count(f.keyA)); // right no longer learns the reverse next hop
    EXPECT(!f.ping6());
    f.ms.routing().disable(1);
    f.run(7*SEC);
    EXPECT(!f.l.bgp6Table.count(k)&&p.session.received6.count(k)&&p.session.connection==id&&!f.ping6());
    cfg.passive=false;EXPECT(f.ms.routing().configure(1,cfg));f.run(11*SEC);
    EXPECT(f.ping6());
    q.client=false;f.run();EXPECT(!p.session.received6.count(k));
}
static void policies(){
    Lab f(true);auto k=f.keyB;auto& m=f.m;auto& l=f.l;
    auto& p=l.bgpPeers.at(f.M);auto& q=m.bgpPeers.at(f.L);
    f.run(4*SEC);EXPECT(p.session.received6.count(k)&&!l.bgp6Table.count(k));
    q.nextHopSelf=true;f.run();EXPECT(f.ping4()&&!f.ping6());
    q.self6=true;f.run();EXPECT(f.ping6());
    auto& from=m.bgpPeers.at(f.R);
    from.tag=bgp::noAdvertise;f.run();EXPECT(!p.session.received6.count(k)&&m.bgp6Table.count(k));
    from.tag=bgp::noExport;f.run();EXPECT(f.ping6()); // permitted within the AS
    q.tag=bgp::noExport;f.run();EXPECT(!f.r.bgp6Table.count(f.keyA));
    q.tag.reset();from.tag.reset();f.run();
    EXPECT(f.ping6());
    auto id=p.session.connection;
    auto inject=[&](bgp::Path6& path){
        size_t pos=0;auto record=bgp::pack6(bgp::base6(&path,true),{k},pos);
        EXPECT(record.size()>=23);if(record.size()<23)return;
        l.bgpMessage(f.M,p,bgp::Update,record.data()+19,record.size()-19);f.run(100*MS);
    };
    auto path=p.session.received6.at(k);
    path.path.as.push_back(l.bgpAs);inject(path);
    EXPECT(p.session.rejected==1&&!l.bgp6Table.count(k)&&p.session.received.size()==1);
    path.path.as.pop_back();path.path.clusters.push_back(l.bgpCluster().v);inject(path);
    EXPECT(p.session.rejected==2&&!p.session.received6.count(k));
    path.path.clusters.clear();path.path.originator=l.bgpRid();inject(path);
    EXPECT(p.session.rejected==3&&!p.session.received6.count(k));
    path.path.originator={};path.local=f.ls.ports.at(1).link();inject(path);
    EXPECT(p.session.received6.count(k)&&!l.bgp6Table.count(k)&&!f.ls.lookup(f.target));
    EXPECT(l.bgp6Why(k,f.M).find("link-local")!=std::string::npos);
    // Link-local scope is per interface. An equal address on another
    // interface does not designate this router on the incoming link.
    path.local=f.ls.ports.at(0).link();inject(path);
    EXPECT(l.bgp6Table.count(k)&&l.bgp6Table.at(k).gateway==path.local);
    path.local=f.ms.ports.at(0).link();path.global=addr("2001:db8:11::1");inject(path);
    EXPECT(!l.bgp6Table.count(k)); // local next hop never resolves
    EXPECT(l.bgpRefresh(f.M,true));f.run();EXPECT(f.ping6()&&p.session.connection==id);
}
static void equalProviders6(){
    Lab f;
    f.l.bgpRouterId=ip("10.77.0.2");f.r.bgpRouterId=ip("10.77.0.3");
    // Both edge routers can originate the same IPv6 service prefix.
    auto key=f.keyA;
    f.rs.statics.push_back({key.network,addr("2001:db8:13::5"),64,1,1,'S'});
    auto via=[&](Ipv4 peer,int port){
        f.run(4*SEC);
        auto best=f.m.bgp6Table.find(key);
        EXPECT(best!=f.m.bgp6Table.end()&&best->second.best.from==peer);
        auto route=f.ms.lookup(addr("2001:db8:10::5"));
        EXPECT(route&&route->origin=='B'&&route->port==port);
    };
    via(f.L,0);
    f.r.bgp6Networks.insert(key);via(f.L,0);
    f.l.bgp6Networks.erase(key);via(f.R,1);
    f.l.bgp6Networks.insert(key);via(f.R,1);
    EXPECT(f.m.bgp6Why(key,f.L).find("При равных условиях eBGP")!=std::string::npos);
    Cli cli;setupRouterCli(cli,f.m);
    config(cli,"router bgp 65002\nbgp bestpath compare-routerid\nend");via(f.L,0);
    EXPECT(f.m.bgp6Why(key,f.R).find("идентификатор")!=std::string::npos);
}
static void multipath6(bool internal){
    Lab f(internal,true);
    auto key=f.keyA;
    f.rs.statics.push_back({key.network,addr("2001:db8:13::5"),64,1,1,'S'});
    f.r.bgp6Networks.insert(key);
    auto ports=[&](size_t expected){
        f.run(4*SEC);
        std::set<int> installed,used;
        for(const auto& route:f.m.bgp6Installed)
            if(route.network==key.network&&route.bits==key.bits)installed.insert(route.port);
        EXPECT(installed.size()==expected);
        for(int i=1;i<=64;++i){
            auto dst=key.network;dst.b[15]=uint8_t(i);
            auto a=f.ms.lookup(dst),b=f.ms.lookup(dst);
            EXPECT(a&&b&&a->origin=='B'&&a->port==b->port);
            if(a)used.insert(a->port);
        }
        EXPECT(installed==used);
        auto other=f.ms.lookup(f.target);
        EXPECT(other&&other->port==1);
    };
    ports(1);
    Cli cli;setupRouterCli(cli,f.m);
    std::string mode="router bgp "+std::to_string(f.m.bgpAs)+"\n";
    std::string cmd=internal?"maximum-paths ibgp":"maximum-paths";
    config(cli,mode+cmd+" 2\nend");ports(2);
    auto winner=f.m.bgp6Table.at(key).best.from;
    EXPECT(f.m.bgp6Why(key,winner==f.L?f.R:f.L).find("ECMP")!=std::string::npos);
    if(internal){
        // FRR maximum-paths ibgp without the optional equal-cluster-length.
        auto& path=f.m.bgpPeers.at(f.L).session.received6.at(key).path;
        path.clusters.push_back(ip("10.91.0.1").v);ports(2);
    }
    f.l.bgp6Networks.erase(key);ports(1);
    f.l.bgp6Networks.insert(key);ports(2);
    config(cli,mode+"no "+cmd+"\nend");ports(1);
}
static void batches(){
    Lab f;auto& p=f.m.bgpPeers.at(f.L);auto& s=f.l.bgpPeers.at(f.M).session;
    p.interval=8;
    for(unsigned i=0;i<500;++i){
        auto network=addr("2001:db8:77::");
        wr32(network.b.data()+12,i);
        f.ms.statics.push_back({network,addr("2001:db8:12::2"),128,1,1,'S'});
        f.m.bgp6Networks.insert({network,128});
    }
    f.run(5*SEC);
    EXPECT(s.received6.size()==501&&f.l.bgp6Table.size()==502);
    EXPECT(p.session.updateCount>=4&&p.session.updateCount<=6);
    // A soft refresh is sent between periodic routing ticks.
    f.run(283*MS);
    EXPECT(f.m.bgpRefresh(f.L,false,true));
    auto count=p.session.updateCount;
    const auto due=p.session.last6.at(*f.m.bgp6Networks.begin())+8*SEC;
    f.m.bgp6Networks.clear();f.run();
    EXPECT(s.received6.size()==501&&p.session.deferred==500&&p.session.updateCount==count);
    EXPECT(f.e.runUntil(due-1,200000)&&p.session.updateCount==count);
    EXPECT(f.e.runUntil(due,200000)&&p.session.updateCount==count+3);
    EXPECT(f.e.runUntil(due+SEC,200000));
    EXPECT(s.received6.size()==1&&p.session.deferred==0&&p.session.updateCount==count+3);
    EXPECT(f.ping6());
}
#include "BgpNative.inc"
static void sharedNext6(){
    // Put L, M and R on one Ethernet. R learns L's prefix over M but
    // normally sends packets directly to L using L's link-local address.
    SwitchL2 sw;Native f;
    for(int i=0;i<3;++i)sw.addSwitchPort("Fa"+std::to_string(i));
    f.assign(sw);sw.stpEnabled=false;
    f.m.ports[1]->link=nullptr;
    f.cables[1]=connect(f.l.ports[1].get(),sw.ports[0].get());
    f.cables[2]=connect(f.m.ports[0].get(),sw.ports[1].get());
    f.wire(f.r,0,sw,2);
    const auto dst=addr("2001:db8:11::3");
    f.rs.configure(0,manual("2001:db8:11::3"));
    f.pair();f.bind(f.r,f.v,f.m);f.bind(f.m,dst,f.r);
    f.run(8*SEC);
    auto& inbound=f.m.bgpPeers.at(f.u);auto& outbound=f.m.bgpPeers.at(dst);
    auto& receiver=f.r.bgpPeers.at(f.v).session;
    const auto k=f.keyA;const auto connection=receiver.connection;
    EXPECT(connection&&receiver.received6.count(k)&&inbound.session.received6.count(k));
    if(!receiver.received6.count(k)||!inbound.session.received6.count(k))return;
    const auto original=inbound.session.received6.at(k);
    EXPECT(receiver.received6.at(k).global==f.u&&receiver.received6.at(k).local==f.ls.ports.at(1).link());
    EXPECT(f.ping6());
    auto update=[&](bgp::Path6 path){
        size_t pos=0;auto record=bgp::pack6(bgp::base6(&path,false),{k},pos);
        EXPECT(record.size()>=23);if(record.size()<23)return;
        f.m.bgpMessage(f.u,inbound,bgp::Update,record.data()+19,record.size()-19);
        f.run(SEC);
        EXPECT(f.m.bgp6Table.count(k)&&f.m.bgp6Table.at(k).gateway==path.local);
    };
    auto loop=original;loop.global=dst;loop.local=f.rs.ports.at(0).link();
    for(bool self:{false,true}){
        outbound.self6=self;
        update(loop);
        EXPECT(!outbound.session.sent6.count(k)&&!receiver.received6.count(k)&&!f.r.bgp6Table.count(k));
        update(original);
        EXPECT(receiver.connection==connection&&receiver.received6.count(k));
        if(!receiver.received6.count(k))return;
        const auto& path=receiver.received6.at(k);
        EXPECT(path.global==(self?f.v:f.u)&&path.local==(self?f.ms.ports.at(0).link():original.local));
        EXPECT(f.ping6());
    }
}
static void crossedUpdates(bool limit){
    using bgp::Bytes;
    // Both routers initiate TCP. The first SYN from L is lost, so the
    // peer's incoming connection reaches OpenConfirm while L is in Connect.
    Native f;f.run(3*SEC);f.pair();
    auto& p=f.l.bgpPeers.at(f.v);
    auto& q=f.m.bgpPeers.at(f.u);
    auto key=*bgp::parsePrefix6("2001:db8:12::/64");
    f.l.bgp6Networks.clear();f.m.bgp6Networks.insert(key);
    if(limit){
        p.maxPrefixes=1;
        f.m.bgp6Networks.insert(*bgp::parsePrefix6("2001:db8:11::/64"));
    }
    auto& l=f.ls.sockets().tcp;auto& m=f.ms.sockets().tcp;
    auto sendL=l.output,sendM=m.output;
    unsigned dropped=0,delayed=0,cease=0;
    l.output=[&](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,uint8_t dscp){
        auto h=TcpHdr::parse(data.data(),data.size());
        if(h&&(h->flags&(TCP_SYN|TCP_ACK))==TCP_SYN&&rd16(data.data()+2)==179&&!dropped){++dropped;return;}
        if(h&&data.size()==h->headerLen()+21&&data[h->headerLen()+18]==bgp::Notification&&
           data[h->headerLen()+19]==6&&data[h->headerLen()+20]==1)++cease;
        sendL(dst,src,data,code,dscp);
    };
    // Reorder only the first KEEPALIVE. TCP reassembles it and the
    // following MP_REACH in a single read without altering either record.
    m.cfg.nagle=false;
    m.output=[&](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,uint8_t dscp){
        auto h=TcpHdr::parse(data.data(),data.size());
        if(!delayed&&h&&data.size()==h->headerLen()+19&&data.back()==bgp::Keepalive){
            ++delayed;
            f.e.schedule(70*MS,[&,dst,src,data,code,dscp](){
                EXPECT(p.session.state==bgp::Connect&&p.alternate.state==bgp::OpenConfirm);
                EXPECT(l.outOfOrder&&q.session.sent6.count(key));
                sendM(dst,src,data,code,dscp);
            });
        }else sendM(dst,src,data,code,dscp);
    };
    f.run(500*MS);
    l.output=sendL;m.output=sendM;
    EXPECT(dropped==1&&delayed==1&&l.outOfOrder&&!p.alternate.connection);
    if(limit){
        EXPECT(cease==1&&p.limitReached&&!p.session.connection&&p.session.state==bgp::Idle);
        EXPECT(f.l.bgp6Table.empty()&&p.session.received6.empty());
    }else{
        EXPECT(!cease&&p.session.state==bgp::Established&&q.session.state==bgp::Established);
        EXPECT(p.session.received6.count(key)&&f.l.bgp6Table.count(key));
        auto id=p.session.connection;f.run(11*SEC);
        EXPECT(p.session.connection==id&&p.session.state==bgp::Established&&p.session.received6.count(key));
    }
}
static void nativeHold(){
    Native f;f.all();f.run(6456*MS);
    auto& session=f.l.bgpPeers.at(f.v).session;
    EXPECT(session.state==bgp::Established&&session.hold==9);
    EXPECT(session.received6.count(f.keyB)&&f.l.bgp6Table.count(f.keyB));
    f.cables[1]->profile.berExponent=1;
    const auto expires=session.lastRead+session.hold*SEC;
    EXPECT(expires>f.e.now());
    if(expires<=f.e.now())return;
    f.run(expires-1-f.e.now());EXPECT(session.state==bgp::Established);
    f.run(1);EXPECT(!session.connection&&session.state==bgp::Active);
    f.run(MS*2);EXPECT(!f.l.bgp6Table.count(f.keyB)&&f.l.bgp6Installed.empty());
}
int main(){sharedNext6();crossedUpdates(false);crossedUpdates(true);nativeHold();codec();direct();rr();policies();equalProviders6();multipath6(false);multipath6(true);batches();pure();configuration();multihop6();mixedTransport();requiredFamily();std::cout<<checks<<" MP-BGP checks, "<<failures<<" failures\n";return failures?1:0;}
