#include "Cli.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static Ipv4 ip(const std::string& str){return Ipv4::parse(str).value();}
struct Lab {
    Engine e;
    int macId=1;
    std::vector<std::unique_ptr<Link>> cables;
    void assign(Node& n){for(auto& p:n.ports)p->mac=Mac{{2,1,1,0,0,uint8_t(macId++)}};}
    void pc(Host& h,std::string a,std::string gw="0.0.0.0"){
        h.eng=&e;h.ip=ip(a);h.gateway=ip(gw);assign(h);
    }
    void router(Router& r,std::string a,std::string b){
        r.eng=&e;for(int i=0;i<2;++i)r.addIface("Gi0/"+std::to_string(i));
        assign(r);r.setIp(0,ip(a),24);r.setIp(1,ip(b),24);
    }
    void wire(Node& a,int i,Node& b,int j){
        cables.push_back(connect(a.ports[i].get(),b.ports[j].get()));
    }
    bool reaches(Host& a,Ipv4 dst){
        auto id=a.nextIdent;a.ping(dst,1);e.runUntil(e.now()+500*MS);
        return a.pings.at(id).received==1;
    }
};
static void session(bool internal){
    Lab lab;Host a,b;Router l,m,r;
    lab.pc(a,"10.0.0.5","10.0.0.1");lab.pc(b,"10.0.3.5","10.0.3.1");
    lab.router(l,"10.0.0.1","10.0.1.1");lab.router(m,"10.0.1.2","10.0.2.1");lab.router(r,"10.0.2.2","10.0.3.1");
    lab.wire(a,0,l,0);lab.wire(l,1,m,0);lab.wire(m,1,r,0);lab.wire(r,1,b,0);
    l.bgpAs=4200000111u;m.bgpAs=internal?l.bgpAs:65002;r.bgpAs=65003;
    auto keyA=bgp::Prefix{ip("10.0.0.0").v,maskBits(24)},keyB=bgp::Prefix{ip("10.0.3.0").v,maskBits(24)};
    l.bgpNetworks.insert(keyA);r.bgpNetworks.insert(keyB);
    l.bgpSetPeer(m.ifaces[0].ip,m.bgpAs);m.bgpSetPeer(l.ifaces[1].ip,l.bgpAs);
    m.bgpSetPeer(r.ifaces[0].ip,r.bgpAs);r.bgpSetPeer(m.ifaces[1].ip,m.bgpAs);
    auto advance=[&](int seconds=1){auto end=lab.e.now()+seconds*SEC;lab.e.runUntil(end,100000);EXPECT(lab.e.now()==end);};
    for(auto p:{&l,&r,&m}){p->bgpHold=9;p->bgpKeep=3;}
    advance(2);
    for(auto p:{&l,&r,&m}){
        EXPECT(p->bgpTcp.segsOut>=5);
        for(auto& [addr,peer]:p->bgpPeers){
            EXPECT(peer.session.state==bgp::Established);
            EXPECT(peer.session.as4);
            EXPECT(peer.session.hold==9);
        }
    }
    EXPECT(m.bgpTable.size()==2);
    if(internal){
        EXPECT(!lab.reaches(a,b.ip)); // NEXT_HOP on the other side of m, unreachable
        m.bgpPeers.at(l.ifaces[1].ip).nextHopSelf=true;
        advance(2);
    }
    EXPECT(l.bgpTable.size()==2&&r.bgpTable.size()==2);
    if(l.bgpTable.count(keyB)){
        auto& learned=l.bgpTable.at(keyB);
        EXPECT(learned.path.as.size()==(internal?1u:2u));
        EXPECT(learned.path.as.back()==r.bgpAs);
        EXPECT(learned.path.next==m.ifaces[0].ip);
    }
    Route rt;EXPECT(l.lookup(b.ip,rt)&&rt.origin=='B'&&rt.distance==(internal?200:20));
    EXPECT(lab.reaches(a,b.ip));EXPECT(lab.reaches(b,a.ip));
    auto frames=l.bgpTcp.segsOut;advance(64);EXPECT(l.bgpTcp.segsOut>frames+8);
    EXPECT(lab.reaches(a,b.ip));
    r.bgpNetworks.clear();advance(2);EXPECT(!l.lookup(b.ip,rt));EXPECT(!m.bgpTable.count(keyB));
    r.bgpNetworks.insert(keyB);advance(2);EXPECT(lab.reaches(a,b.ip));
    lab.cables[2]->signal=false;m.refreshRoutingLinks();r.refreshRoutingLinks();
    advance(3);EXPECT(!l.lookup(b.ip,rt));EXPECT(!m.bgpTable.count(keyB));
    EXPECT(m.bgpPeers.at(l.ifaces[1].ip).session.state==bgp::Established);
    lab.cables[2]->signal=true;m.refreshRoutingLinks();r.refreshRoutingLinks();
    advance(6);EXPECT(lab.reaches(a,b.ip));
    r.bgpSetPeer(m.ifaces[1].ip,64521);advance(10);EXPECT(!lab.reaches(a,b.ip));
    EXPECT(!r.bgpPeers.at(m.ifaces[1].ip).session.reason.empty());
    r.bgpSetPeer(m.ifaces[1].ip,m.bgpAs);advance(8);EXPECT(lab.reaches(a,b.ip));
    m.bgpRemove();advance(2);EXPECT(!l.lookup(b.ip,rt));EXPECT(!r.lookup(a.ip,rt));
}
static void config(Cli& c,std::string commands){
    if(c.mode==Mode::UserExec)c.execute("enable");
    if(c.mode==Mode::PrivExec)c.execute("conf t");
    std::istringstream s(commands);std::string line;
    while(getline(s,line)){
        auto reply=c.execute(line);
        ++checks;
        if(!reply.empty() && reply[0]=='%'){
            ++failures;std::cerr<<"FAIL "<<c.prompt()<<line<<" "<<reply;
        }
    }
}
static void codec(){
    using namespace bgp;
    Bytes op=open(4200000123u,ip("192.0.2.1"),90);
    EXPECT(op.size()==39&&rd16(op.data()+20)==asTrans);
    for(size_t i=0;i<op.size();++i)EXPECT(frameSize(op.data(),i)==0);
    EXPECT(frameSize(op.data(),op.size())==int(op.size()));
    Offer o;EXPECT(!parseOpen(op.data()+19,op.size()-19,o)&&o.asn==4200000123u&&o.as4&&o.refresh);
    op[3]=0;EXPECT(frameSize(op.data(),op.size())==-1);op[3]=0xff;
    op[18]=7;EXPECT(frameSize(op.data(),op.size())==-3);op[18]=Open;
    wr16(op.data()+22,1);EXPECT(parseOpen(op.data()+19,op.size()-19,o)==6);
    auto keep=record(Keepalive);EXPECT(keep.size()==19&&frameSize(keep.data(),19)==19);
    for(int bits=0;bits<=32;++bits){
        Prefix prefix{0x0a1234f0u&maskBits(bits),maskBits(bits)};
        auto w=withdraw(prefix);Delta d;
        EXPECT(parseUpdate(w.data()+19,w.size()-19,d)&&d.withdraw.size()==1&&d.withdraw[0]==prefix);
        Path path{ip("192.0.2.1"),{64530,65201},130,150,0};
        for(bool wide:{false,true}){
            auto a=announce(prefix,path,true,wide);
            EXPECT(parseUpdate(a.data()+19,a.size()-19,d,wide,true)&&!d.treatAsWithdraw);
            EXPECT(d.path==path&&d.announce.size()==1&&d.announce[0]==prefix);
            a[26]=3;EXPECT(parseUpdate(a.data()+19,a.size()-19,d,wide,true)&&d.treatAsWithdraw);
        }
        path.as.resize(120,4200000012u);
        auto longAs=announce(prefix,path,true);
        EXPECT(parseUpdate(longAs.data()+19,longAs.size()-19,d,true,true)&&d.path==path&&!d.treatAsWithdraw);
        longAs[19]=255;EXPECT(!parseUpdate(longAs.data()+19,longAs.size()-19,d));
    }
}
static void codecPolicy(){
    using namespace bgp;
    auto msg=open(64500,ip("192.0.2.1"),12,false);
    Offer offered;
    EXPECT(msg.size()==37&&!parseOpen(msg.data()+19,msg.size()-19,offered)&&!offered.refresh);
    msg=open(64500,ip("192.0.2.1"),12);msg.back()=1;
    EXPECT(parseOpen(msg.data()+19,msg.size()-19,offered)==4);
    auto request=routeRefresh();
    EXPECT(request.size()==23&&frameSize(request.data(),request.size())==23);
    EXPECT(request[18]==5&&rd16(request.data()+19)==1&&request[21]==0&&request[22]==1);
    wr16(request.data()+16,24);EXPECT(frameSize(request.data(),request.size())==-2);
    EXPECT(readCommunity("NO_EXPORT")==noExport);
    EXPECT(readCommunity("no-advertise")==noAdvertise);
    EXPECT(readCommunity("local-as")==noExportSubconfed);
    EXPECT(!readCommunity("65535:1024")&&!readCommunity("65000:99999")&&!readCommunity("-1:1"));
    EXPECT(!readCommunity("123")&&!readCommunity("1:2:3"));
    EXPECT(!parsePrefix("10.0.1.1/24")&&!parsePrefix("192.168.3.0/33")&&!parsePrefix("0/0"));
    PrefixList list;
    EXPECT(putRule(list,{"seq","20","permit","0.0.0.0/0","le","32"}));
    EXPECT(putRule(list,{"seq","10","deny","10.0.0.0/8","ge","16","le","24"}));
    EXPECT(!putRule(list,{"seq","10","deny","10.0.0.0/8","ge","16","le","15"}));
    EXPECT(!putRule(list,{"permit","0.0.0.0/0","ge","0"}));
    EXPECT(!putRule(list,{"permit","0.0.0.0/0","le","33"}));
    EXPECT(!putRule(list,{"permit","10.0.1.1/24"}));
    PrefixLists all{{"F",list}};
    for(int bits=0;bits<=32;++bits){
        Prefix key{0x0a1234f0u&maskBits(bits),maskBits(bits)};
        EXPECT(allows(all,"F",key)==(bits<16||bits>24));
        EXPECT(allows(all,"",key));
        EXPECT(!allows(all,"MISSING",key));
        Path path{ip("192.0.2.1"),{64530},155,14,0};
        path.originator=ip("10.20.1.8");
        for(int i=1;i<=bits*3+1;++i){
            path.communities.insert(64512u*65536u+i);
            path.clusters.push_back(0x0a000000u+i);
        }
        path.communities.insert(noExport);
        Delta d;auto bytes=announce(key,path,true);
        EXPECT(parseUpdate(bytes.data()+19,bytes.size()-19,d,true,true)&&!d.treatAsWithdraw);
        EXPECT(d.path==path&&d.hasLocalPref);
        EXPECT(parseUpdate(bytes.data()+19,bytes.size()-19,d,true,false)&&!d.treatAsWithdraw);
        EXPECT(d.path.clusters.empty()&&!d.path.originator.v&&!d.hasLocalPref&&d.path.communities==path.communities);
        auto parsed=announce(key,path,false);
        EXPECT(parseUpdate(parsed.data()+19,parsed.size()-19,d,true,false,true)&&!d.treatAsWithdraw);
        EXPECT(d.path.clusters.empty()&&!d.path.originator.v&&!d.hasLocalPref);
        for(size_t n=0;n<bytes.size()-19;++n){
            auto ok=parseUpdate(bytes.data()+19,n,d,true,true);
            if(ok&&!d.announce.empty())EXPECT(d.treatAsWithdraw);
        }
    }
    for(int code:{8,9,10}){
        Path path{ip("192.0.2.1"),{},100,0,0};
        auto bytes=announce(*parsePrefix("192.0.2.0/24"),path,true);
        auto end=bytes.begin()+23+rd16(bytes.data()+21);
        bytes.insert(end,{uint8_t(code==8?0xc0:0x80),uint8_t(code),2,11,12});
        wr16(bytes.data()+21,rd16(bytes.data()+21)+5);
        Delta d;
        EXPECT(parseUpdate(bytes.data()+19,bytes.size()-19,d,true,true)&&d.treatAsWithdraw);
        EXPECT(parseUpdate(bytes.data()+19,bytes.size()-19,d,true,false)&&d.treatAsWithdraw==(code==8));
    }
}
static void reflect(bool ibgp){
    Lab lab;Host a,b;Router l,m,r;
    lab.pc(a,"10.0.0.5","10.0.0.1");lab.pc(b,"10.0.3.5","10.0.3.1");
    lab.router(l,"10.0.0.1","10.0.1.1");lab.router(m,"10.0.1.2","10.0.2.1");lab.router(r,"10.0.2.2","10.0.3.1");
    lab.wire(a,0,l,0);lab.wire(l,1,m,0);lab.wire(m,1,r,0);lab.wire(r,1,b,0);
    l.bgpAs=ibgp?65002:65001;m.bgpAs=65002;r.bgpAs=ibgp?65002:65003;
    auto keyA=*bgp::parsePrefix("10.0.0.0/24"),keyB=*bgp::parsePrefix("10.0.3.0/24");
    auto left=l.ifaces[1].ip,right=r.ifaces[0].ip,mx=m.ifaces[0].ip,my=m.ifaces[1].ip;
    l.bgpNetworks.insert(keyA);r.bgpNetworks.insert(keyB);
    l.bgpSetPeer(mx,m.bgpAs);m.bgpSetPeer(left,l.bgpAs);
    m.bgpSetPeer(right,r.bgpAs);r.bgpSetPeer(my,m.bgpAs);
    l.addStaticRoute(ip("10.0.2.0"),24,mx);
    r.addStaticRoute(ip("10.0.1.0"),24,my);
    auto run=[&](int seconds=1){auto end=lab.e.now()+seconds*SEC;EXPECT(lab.e.runUntil(end,150000));};
    Cli c;setupRouterCli(c,m);
    auto& aIn=m.bgpPeers.at(left);auto& bOut=m.bgpPeers.at(right);
    auto& atR=r.bgpPeers.at(my).session;
    run(3);
    EXPECT(aIn.session.refresh&&bOut.session.refresh);
    EXPECT(lab.reaches(a,b.ip)==!ibgp);
    if(ibgp){
        config(c,"router bgp 65002\nbgp cluster-id 10.77.0.1\nneighbor 10.0.1.1 route-reflector-client\nneighbor 10.0.2.2 next-hop-self\nend");
        run(7);
        EXPECT(lab.reaches(a,b.ip)&&lab.reaches(b,a.ip));
        EXPECT(atR.received.count(keyA));
        if(atR.received.count(keyA)){
            auto route=atR.received.at(keyA);
            EXPECT(route.next==left&&route.originator==l.bgpRid());
            EXPECT(route.clusters==std::vector<uint32_t>{m.bgpCluster().v});
            EXPECT(route.as.empty());
            auto prev=route.originator;
            for(int n=0;n<3;++n){
                route.originator=prev;
                route.clusters={m.bgpCluster().v};
                if(!n)route.originator=r.bgpRid();
                else if(n==1)route.clusters.push_back(r.bgpCluster().v);
                else route.as={r.bgpAs};
                auto bad=bgp::announce(keyA,route,true);
                r.bgpMessage(my,r.bgpPeers.at(my),bgp::Update,bad.data()+19,bad.size()-19);
                run();
                EXPECT(atR.state==bgp::Established&&!atR.received.count(keyA)&&!r.bgpTable.count(keyA));
                EXPECT(!atR.lastReject.empty()&&atR.rejected==uint64_t(n+1));
                EXPECT(r.bgpRefresh(my,true));run();
                EXPECT(atR.received.count(keyA));
            }
        }
        config(c,"router bgp 65002\nno neighbor 10.0.1.1 route-reflector-client\nend");run();
        EXPECT(!r.bgpTable.count(keyA)&&!l.bgpTable.count(keyB));
        config(c,"router bgp 65002\nneighbor 10.0.1.1 route-reflector-client\nneighbor 10.0.2.2 route-reflector-client\nend");run();
        EXPECT(lab.reaches(a,b.ip)&&lab.reaches(b,a.ip));
    }else{
        config(c,"router bgp 65002");
        EXPECT(c.execute("neighbor 10.0.1.1 route-reflector-client")[0]=='%');
        c.execute("end");
    }
    auto connection=aIn.session.connection;
    config(c,"ip prefix-list LAB seq 10 deny 10.0.0.0/24\nip prefix-list LAB seq 20 permit 0.0.0.0/0 le 32\nrouter bgp 65002\nneighbor 10.0.1.1 prefix-list LAB in\nend");
    run();
    EXPECT(aIn.session.received.count(keyA)&&!m.bgpTable.count(keyA));
    EXPECT(!lab.reaches(a,b.ip)&&!r.bgpTable.count(keyA));
    EXPECT(c.execute("show ip bgp 10.0.0.0/24").find("LAB")!=std::string::npos);
    EXPECT(c.execute("show ip bgp neighbors 10.0.1.1 routes").empty());
    EXPECT(c.execute("show ip bgp neighbors 10.0.1.1 received-routes").find("10.0.0.0/24")!=std::string::npos);
    config(c,"no ip prefix-list LAB seq 10\nend");run();
    EXPECT(lab.reaches(a,b.ip));
    EXPECT(c.execute("show ip bgp neighbors 10.0.2.2 advertised-routes").find("10.0.0.0/24")!=std::string::npos);
    auto seen=aIn.session.in;
    EXPECT(c.execute("clear ip bgp 10.0.1.1 soft in")[0]!='%');run();
    EXPECT(aIn.session.refreshOut==1&&aIn.session.in>seen);
    EXPECT(l.bgpPeers.at(mx).session.refreshIn==1&&aIn.session.connection==connection);
    config(c,"router bgp 65002\nneighbor 10.0.1.1 set-community no-advertise\nend");run();
    EXPECT(m.bgpTable.count(keyA)&&!r.bgpTable.count(keyA));
    config(c,"router bgp 65002\nneighbor 10.0.1.1 set-community no-export\nend");run();
    EXPECT(bool(r.bgpTable.count(keyA))==ibgp);
    if(ibgp&&r.bgpTable.count(keyA))EXPECT(atR.received.at(keyA).communities.count(bgp::noExport));
    config(c,"router bgp 65002\nneighbor 10.0.1.1 set-community 65002:7\nneighbor 10.0.2.2 prefix-list OUT out\nend");run();
    EXPECT(!r.bgpTable.count(keyA)); // missing list denies all
    config(c,"ip prefix-list OUT permit 10.0.0.0/8 ge 24 le 24\nend");run();
    EXPECT(lab.reaches(a,b.ip)&&atR.received.count(keyA));
    if(atR.received.count(keyA))EXPECT(atR.received.at(keyA).tags()=="65002:7");
    EXPECT(aIn.session.connection==connection&&aIn.session.state==bgp::Established);
    config(c,"router bgp 65002\nneighbor 10.0.1.1 maximum-prefix 1\nend");
    l.bgpNetworks.insert(*bgp::parsePrefix("10.0.1.0/24"));run(3);
    EXPECT(aIn.limitReached&&aIn.session.state==bgp::Idle);
    EXPECT(!m.bgpTable.count(keyA)&&!r.bgpTable.count(keyA)&&m.bgpTable.count(keyB));
    run(6);EXPECT(aIn.limitReached);
    config(c,"router bgp 65002\nneighbor 10.0.1.1 maximum-prefix 5\nend");
    c.execute("clear ip bgp 10.0.1.1");run(20);
    EXPECT(!aIn.limitReached&&aIn.session.state==bgp::Established);
    EXPECT(lab.reaches(a,b.ip));
}
static void commands(){
    Lab lab;Router first,restored;
    lab.router(first,"10.0.0.1","10.0.1.1");lab.router(restored,"0.0.0.0","0.0.0.0");
    Cli a,b;setupRouterCli(a,first);setupRouterCli(b,restored);
    config(a,"router bgp 4200000013\nbgp router-id 10.77.0.1\ntimers bgp 4 12\nneighbor 10.0.1.2 remote-as 65100\nneighbor 10.0.1.2 next-hop-self\nneighbor 10.0.1.2 local-preference 110\nneighbor 10.0.1.2 med 11\nnetwork 10.0.0.0 mask 255.255.255.0\nend");
    config(a,"ip prefix-list LAN seq 7 permit 10.0.0.0/8 ge 12 le 24\nip prefix-list LAN seq 9 deny 0.0.0.0/0 le 32\nrouter bgp 4200000013\nbgp cluster-id 10.20.0.1\nneighbor 10.0.1.2 prefix-list LAN out\nneighbor 10.0.1.2 set-community no-export\nneighbor 10.0.1.2 maximum-prefix 19\nneighbor 10.0.0.2 remote-as 4200000013\nneighbor 10.0.0.2 route-reflector-client\nend");
    auto text=routerConfig(first);config(b,text);
    EXPECT(restored.bgpFilters.at("LAN").size()==2&&restored.bgpCluster()==ip("10.20.0.1"));
    EXPECT(restored.bgpPeers.at(ip("10.0.0.2")).client&&restored.bgpPeers.at(ip("10.0.1.2")).maxPrefixes==19);
    EXPECT(restored.bgpPeers.at(ip("10.0.1.2")).tag==bgp::noExport);
    EXPECT(restored.bgpPeers.at(ip("10.0.1.2")).outbound=="LAN");
    EXPECT(routerConfig(restored)==text);
    EXPECT(b.execute("sh ip bgp su").find("4200000013")!=std::string::npos);
    EXPECT(b.execute("show ip bgp neighbors").find("65100")!=std::string::npos);
    config(b,"router bgp 4200000013");
    EXPECT(b.execute("network 10.1.2.3 mask 255.255.255.0")[0]=='%');
    EXPECT(b.execute("neighbor 10.0.1.1 remote-as 1234")[0]=='%');
    EXPECT(b.execute("neighbor 10.0.1.2 remote-as 4294967296")[0]=='%');
    EXPECT(b.execute("timers bgp 20 9")[0]=='%');
    config(b,"no neighbor 10.0.1.2\nno network 10.0.0.0 mask 255.255.255.0\nexit\nno router bgp 4200000013");
    EXPECT(!restored.bgpAs&&restored.bgpPeers.empty()&&restored.bgpNetworks.empty());
}
int main(){
    codec();codecPolicy();commands();reflect(true);reflect(false);
    session(false);session(true);
    std::cout<<"BGP checks "<<checks<<" failed "<<failures<<"\n";
    return failures?1:0;
}
