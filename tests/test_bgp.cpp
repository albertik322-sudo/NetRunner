#include "Cli.h"
#include "SwitchL2.h"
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
static void session(bool internal,bool classic=false){
    Lab lab;Host a,b;Router l,m,r;
    lab.pc(a,"10.0.0.5","10.0.0.1");lab.pc(b,"10.0.3.5","10.0.3.1");
    lab.router(l,"10.0.0.1","10.0.1.1");lab.router(m,"10.0.1.2","10.0.2.1");lab.router(r,"10.0.2.2","10.0.3.1");
    lab.wire(a,0,l,0);lab.wire(l,1,m,0);lab.wire(m,1,r,0);lab.wire(r,1,b,0);
    l.bgpAs=4200000111u;m.bgpAs=internal?l.bgpAs:65002;r.bgpAs=65003;
    auto keyA=bgp::Prefix{ip("10.0.0.0").v,maskBits(24)},keyB=bgp::Prefix{ip("10.0.3.0").v,maskBits(24)};
    l.bgpNetworks.insert(keyA);r.bgpNetworks.insert(keyB);
    l.bgpSetPeer(m.ifaces[0].ip,m.bgpAs);m.bgpSetPeer(l.ifaces[1].ip,l.bgpAs);
    m.bgpSetPeer(r.ifaces[0].ip,r.bgpAs);r.bgpSetPeer(m.ifaces[1].ip,m.bgpAs);
    Cli cli;
    if(classic){
        setupRouterCli(cli,m);cli.execute("enable");cli.execute("conf t");cli.execute("router bgp 65002");
        EXPECT(cli.execute("neighbor 10.0.2.2 dont-capability-negotiate").empty());
        cli.execute("end");
    }
    auto advance=[&](int seconds=1){auto end=lab.e.now()+seconds*SEC;lab.e.runUntil(end,100000);EXPECT(lab.e.now()==end);};
    for(auto p:{&l,&r,&m}){p->bgpHold=9;p->bgpKeep=3;}
    advance(2);
    for(auto p:{&l,&r,&m}){
        EXPECT(p->bgpTcp.segsOut>=5);
        for(auto& [addr,peer]:p->bgpPeers){
            EXPECT(peer.session.state==bgp::Established);
            const bool narrow=classic&&(p==&r||(p==&m&&addr.ip==r.ifaces[0].ip));
            EXPECT(peer.session.as4==!narrow);
            if(narrow)EXPECT(!peer.session.refresh&&!peer.session.ipv6&&!peer.session.vpnv4);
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
    if(classic){
        EXPECT(r.bgpTable.count(keyA)&&r.bgpTable.at(keyA).path.as==std::vector<uint32_t>({m.bgpAs,l.bgpAs}));
        EXPECT(!m.bgpRefresh(r.ifaces[0].ip,true));
    }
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
    const auto loss=m.bgpTcp.retransmitted;
    run(6);EXPECT(aIn.limitReached);
    EXPECT(m.bgpTcp.retransmitted==loss);
    EXPECT(!m.bgpTcp.conns.count(connection)||m.bgpTcp.conns.at(connection).state==TcpState::TimeWait||
           m.bgpTcp.conns.at(connection).state==TcpState::Closed);
    config(c,"router bgp 65002\nneighbor 10.0.1.1 maximum-prefix 5\nend");
    c.execute("clear ip bgp 10.0.1.1");run(20);
    EXPECT(!aIn.limitReached&&aIn.session.state==bgp::Established);
    EXPECT(lab.reaches(a,b.ip));
}
static void updates(){
    Lab l;Router a,b;Host x;
    l.pc(x,"10.0.1.3");l.router(a,"10.0.0.1","10.0.1.1");l.router(b,"10.0.0.2","10.0.2.1");
    l.wire(a,0,b,0);l.wire(x,0,a,1);
    a.bgpAs=64496;b.bgpAs=64497;
    a.bgpSetPeer(b.ifaces[0].ip,b.bgpAs);b.bgpSetPeer(a.ifaces[0].ip,a.bgpAs);
    auto& p=a.bgpPeers.begin()->second;
    p.interval=8;
    auto& session=p.session;
    auto& remote=b.bgpPeers.begin()->second.session;
    auto run=[&](int seconds){EXPECT(l.e.runUntil(l.e.now()+seconds*SEC,100000));};
    for(unsigned i=0;i<500;i++){
        auto ip=Ipv4(0xc6120000u+(i<<8));a.addStaticRoute(ip,24,x.ip);a.bgpNetworks.emplace(ip.v,maskBits(24));
    }
    run(2);
    EXPECT(session.state==bgp::Established&&remote.received.size()==500);
    EXPECT(session.updateCount==1&&session.sent.size()==500&&session.deferred==0);
    auto k=*a.bgpNetworks.begin();auto extra=*bgp::parsePrefix("10.0.1.0/24");
    a.bgpNetworks.insert(extra);a.bgpNetworks.erase(k);p.med=42;run(1);
    EXPECT(remote.received.count(k)&&remote.received.at(extra).med==42);
    EXPECT(session.deferred==500&&session.updateCount==2);
    p.med=72;run(1);p.med=31;run(1);
    EXPECT(session.deferred==501&&session.updateCount==2);
    auto due=session.lastUpdate.at(k)+8*SEC;
    EXPECT(l.e.runUntil(due-1,100000)&&session.updateCount==2);
    EXPECT(l.e.runUntil(due,100000)&&session.updateCount==4&&!session.sent.count(k));
    EXPECT(l.e.runUntil(10*SEC,100000));
    EXPECT(remote.received.size()==500&&!remote.received.count(k)&&remote.received.at(extra).med==42);
    EXPECT(session.deferred==1&&session.updateCount==4);
    run(3);EXPECT(session.deferred==0&&session.updateCount==5);
    for(const auto& [key,info]:remote.received)EXPECT(info.med==31&&session.sent.at(key).med==31);
    // Refresh bypasses the advertisement timer. Reverting an unannounced
    // change before expiry must never withdraw a currently working route.
    EXPECT(b.bgpRefresh(a.ifaces[0].ip,true));run(1);EXPECT(session.updateCount==6);
    a.bgpNetworks.erase(extra);run(1);EXPECT(session.deferred==1);
    a.bgpNetworks.insert(extra);run(9);EXPECT(!session.deferred&&session.updateCount==6);
    a.bgpNetworks.clear();run(2);
    EXPECT(remote.received.empty()&&session.updateCount==7&&session.sent.empty());
}
#include "BgpExport.inc"
static void sharedNext(){
    Lab l;Router a,b,c;Host x;SwitchL2 sw;sw.eng=&l.e;sw.stpEnabled=false;
    l.pc(x,"10.0.1.3");l.router(a,"10.0.0.1","10.0.1.1");l.router(b,"10.0.0.2","10.0.2.1");l.router(c,"10.0.0.3","10.0.3.1");
    for(int i=0;i<3;i++)sw.addSwitchPort("Fa"+std::to_string(i));
    l.assign(sw);l.wire(a,0,sw,0);l.wire(b,0,sw,1);l.wire(c,0,sw,2);l.wire(x,0,a,1);
    a.bgpAs=64496;b.bgpAs=64497;c.bgpAs=64498;
    for(auto r:{&a,&c}){
        r->bgpSetPeer(b.ifaces[0].ip,b.bgpAs);b.bgpSetPeer(r->ifaces[0].ip,r->bgpAs);
    }
    auto k=*bgp::parsePrefix("10.0.1.0/24");a.bgpNetworks.insert(k);
    EXPECT(l.e.runUntil(4*SEC,100000));Route out;
    EXPECT(c.lookup(x.ip,out)&&out.nextHop==a.ifaces[0].ip);
    b.bgpPeers.at(c.ifaces[0].ip).nextHopSelf=true;
    EXPECT(l.e.runUntil(7*SEC,100000));EXPECT(c.lookup(x.ip,out)&&out.nextHop==b.ifaces[0].ip);
    nextHopLoop(l,a,b,c,k);
    auto& peer=c.bgpPeers.at(b.ifaces[0].ip);
    bgp::Path path;path.as={b.bgpAs};path.next=ip("10.0.3.17");
    auto data=bgp::announce(k,path,false);
    c.bgpMessage(b.ifaces[0].ip,peer,bgp::Update,data.data()+19,data.size()-19);
    EXPECT(!peer.session.received.count(k)&&peer.session.rejected==1);
}
static void routedSources(){
    Lab l;Router a,b,m;Host x,y;
    l.pc(x,"10.0.1.9");l.pc(y,"10.0.2.9");
    l.router(a,"192.0.2.1","10.0.1.1");l.router(m,"192.0.2.2","198.51.100.2");l.router(b,"198.51.100.1","10.0.2.1");
    l.wire(a,0,m,0);l.wire(m,1,b,0);l.wire(a,1,x,0);l.wire(b,1,y,0);
    m.addStaticRoute(ip("10.0.1.0"),24,a.ifaces[0].ip);m.addStaticRoute(ip("10.0.2.0"),24,b.ifaces[0].ip);
    a.addStaticRoute(b.ifaces[1].ip,32,m.ifaces[0].ip);b.addStaticRoute(a.ifaces[1].ip,32,m.ifaces[1].ip);
    a.bgpAs=b.bgpAs=65000;
    a.bgpSetPeer(b.ifaces[1].ip,b.bgpAs);b.bgpSetPeer(a.ifaces[1].ip,a.bgpAs);
    a.bgpNetworks.insert(*bgp::parsePrefix("10.0.1.0/24"));b.bgpNetworks.insert(*bgp::parsePrefix("10.0.2.0/24"));
    for(auto r:{&a,&b})r->bgpPeers.begin()->second.source="Gi0/1";
    EXPECT(l.e.runUntil(5*SEC,100000));
    for(auto r:{&a,&b}){
        auto& s=r->bgpPeers.begin()->second.session;
        EXPECT(s.state==bgp::Established&&s.local==r->ifaces[1].ip&&s.received.size()==1);
    }
    l.cables[2]->signal=false;a.refreshRoutingLinks();EXPECT(l.e.runUntil(7*SEC,100000));
    EXPECT(a.bgpPeers.begin()->second.session.state==bgp::Idle&&a.bgpTable.empty());
    l.cables[2]->signal=true;a.refreshRoutingLinks();EXPECT(l.e.runUntil(120*SEC,100000));
    EXPECT(a.bgpPeers.begin()->second.session.state==bgp::Established&&a.bgpTable.size()==2);
}
static void optionalAttributes(){
    bgp::Path a;a.next=ip("10.8.8.8");a.as={65000};
    a.extensions[234]={0xab,0xcd};a.extensions[238].resize(350,0xaf);
    auto data=bgp::announce({0,0},a,false);
    EXPECT(!data.empty());bgp::Delta d;
    EXPECT(bgp::parseUpdate(data.data()+19,data.size()-19,d)&&!d.treatAsWithdraw&&d.path==a);
    auto pos=std::find(data.begin()+23,data.end(),234);
    EXPECT(pos!=data.end()&&pos[-1]==0xe0);
    if(pos!=data.end()){
        pos[-1]=0x80;EXPECT(bgp::parseUpdate(data.data()+19,data.size()-19,d)&&!d.path.extensions.count(234));
    }
}
static void collisions(){
    for(int mode=0;mode<5;mode++){
        Lab lab;Router a,b;
        lab.router(a,"192.0.2.1","10.0.1.1");lab.router(b,"192.0.2.2","10.0.2.1");
        lab.wire(a,0,b,0);
        // Higher ID intentionally differs from the higher TCP address.
        a.bgpRouterId=ip("10.11.0.3");b.bgpRouterId=mode==1||mode==4?a.bgpRouterId:ip("10.11.0.2");
        a.bgpAs=64496;b.bgpAs=mode==4?64496:4200000001u;
        auto& p=a.bgpPeers[b.ifaces[0].ip];auto& q=b.bgpPeers[a.ifaces[0].ip];
        p.asn=b.bgpAs;q.asn=a.bgpAs;
        if(mode==2||mode==3)p.passive=true;
        if(mode==3)q.passive=true;
        int syn=0,cease=0,bad=0;
        lab.cables[0]->observe=[&](const FrameSight& s){
            auto& f=*s.frame;
            if(f.size()<54||rd16(f.data()+12)!=ETH_IPV4||f.data()[23]!=6)return;
            auto tcp=f.data()+34;
            auto skip=(tcp[12]>>4)*4;
            int len=int(rd16(f.data()+16))-20-skip;
            if((tcp[13]&TCP_SYN)&&!(tcp[13]&TCP_ACK))++syn;
            if(len<21||size_t(34+skip+len)>f.size()||tcp[skip+18]!=bgp::Notification)return;
            if(tcp[skip+19]==6&&tcp[skip+20]==7)++cease;
            if(tcp[skip+19]==2&&tcp[skip+20]==3)++bad;
        };
        a.refreshRoutingLinks();b.refreshRoutingLinks();
        EXPECT(lab.e.runUntil(2*SEC,20'000));
        if(mode==4){
            EXPECT(bad&&p.session.state!=bgp::Established&&q.session.state!=bgp::Established);continue;
        }
        if(mode==3){
            EXPECT(!syn&&p.session.state==bgp::Active&&q.session.state==bgp::Active);continue;
        }
        EXPECT(p.session.state==bgp::Established&&q.session.state==bgp::Established);
        EXPECT(p.session.initiated==(mode==0)&&p.session.initiated!=q.session.initiated);
        EXPECT(!p.alternate.connection&&!q.alternate.connection);
        EXPECT(mode==2?!cease&&syn==1:cease>0&&syn==2&&p.collisions+q.collisions>0);
        auto count=[&](Router& r){
            unsigned total=0;
            for(auto& row:r.bgpTcp.conns)if(row.second.state==TcpState::Established)++total;
            return total;
        };
        EXPECT(count(a)==1&&count(b)==1);
        // A new connection cannot replace an established session.
        auto saved=q.session.connection;
        auto id=a.bgpTcp.connect(a.ifaces[0].ip,b.ifaces[0].ip,bgp::port);
        EXPECT(lab.e.runUntil(3*SEC,20000));auto op=bgp::open(a.bgpAs,a.bgpRid(),30);
        EXPECT(a.bgpTcp.send(id,op.data(),op.size()));
        EXPECT(lab.e.runUntil(4*SEC,20000));
        EXPECT(q.session.connection==saved&&q.session.state==bgp::Established&&!q.alternate.connection);
        EXPECT(q.collisions>0&&cease>=1);
        a.bgpTcp.closeConn(id);
        EXPECT(lab.e.runUntil(135*SEC,20000));
        EXPECT(q.session.connection==saved&&count(a)==1&&count(b)==1);
    }
}
static void remoteBgp(){
    Lab lab;Host x,y;Router a,b,m;
    lab.pc(x,"10.0.1.9","10.0.1.1");lab.pc(y,"10.0.2.9","10.0.2.1");
    lab.router(a,"192.0.2.1","10.0.1.1");lab.router(m,"192.0.2.2","198.51.100.2");lab.router(b,"198.51.100.1","10.0.2.1");
    lab.wire(a,0,m,0);lab.wire(m,1,b,0);lab.wire(a,1,x,0);lab.wire(b,1,y,0);
    m.addStaticRoute(ip("10.0.1.0"),24,a.ifaces[0].ip);m.addStaticRoute(ip("10.0.2.0"),24,b.ifaces[0].ip);
    const auto left=a.ifaces[1].ip,right=b.ifaces[1].ip;
    auto run=[&](int seconds=5){EXPECT(lab.e.runUntil(lab.e.now()+seconds*SEC,90'000));};
    Cli ca,cb;setupRouterCli(ca,a);setupRouterCli(cb,b);
    config(ca,"router bgp 64496\nneighbor 10.0.2.1 remote-as 64497\nneighbor 10.0.2.1 update-source Gi0/1\nnetwork 10.0.1.0 mask 255.255.255.0\nend");
    config(cb,"router bgp 64497\nneighbor 10.0.1.1 remote-as 64496\nneighbor 10.0.1.1 update-source Gi0/1\nnetwork 10.0.2.0 mask 255.255.255.0\nend");
    auto& p=a.bgpPeers.at(right);auto& q=b.bgpPeers.at(left);
    auto active=[&]{return p.session.state==bgp::Established&&q.session.state==bgp::Established;};
    b.addStaticRoute(left,32,m.ifaces[1].ip);
    a.addStaticRoute({},0,m.ifaces[0].ip);
    run();EXPECT(!active()&&p.session.state==bgp::Idle&&q.session.state==bgp::Idle);
    config(ca,"router bgp 64496\nneighbor 10.0.2.1 ebgp-multihop 2\nend");
    run(2);EXPECT(p.session.state==bgp::Idle); // default route is insufficient
    a.staticRoutes.clear();a.addStaticRoute(right,32,m.ifaces[0].ip);
    config(cb,"router bgp 64497\nneighbor 10.0.1.1 ebgp-multihop 1\nneighbor 10.0.1.1 disable-connected-check\nend");
    std::set<int> observed;
    lab.cables[1]->observe=[&](const FrameSight& s){
        auto& f=*s.frame;
        if(f.size()>=54&&rd16(f.data()+12)==ETH_IPV4&&f.data()[23]==6&&s.dir==0)
            observed.insert(f.data()[22]);
    };
    run();EXPECT(!active()&&observed.count(1)); // return TTL of 1 expires at m
    config(cb,"router bgp 64497\nno neighbor 10.0.1.1 disable-connected-check\nneighbor 10.0.1.1 ebgp-multihop 2\nend");
    run(20);EXPECT(active());
    Route rt;EXPECT(a.lookup(y.ip,rt)&&rt.origin=='B'&&rt.nextHop==m.ifaces[0].ip);
    EXPECT(lab.reaches(x,y.ip)&&lab.reaches(y,x.ip));
    auto established=p.session.connection;
    config(ca,"router bgp 64496\nbgp ebgp-requires-policy\nend");run(1);
    EXPECT(active()&&p.session.connection==established&&p.session.sent.empty()&&q.session.received.empty());
    EXPECT(!a.lookup(y.ip,rt)&&!b.lookup(x.ip,rt)&&!p.session.received.empty());
    config(ca,"ip prefix-list LAB permit 10.0.0.0/8 le 24\nrouter bgp 64496\nneighbor 10.0.2.1 prefix-list LAB in\nend");run(1);
    EXPECT(a.lookup(y.ip,rt)&&!b.lookup(x.ip,rt));
    config(ca,"router bgp 64496\nneighbor 10.0.2.1 prefix-list LAB out\nend");run(1);
    EXPECT(p.session.connection==established&&lab.reaches(x,y.ip));
    config(ca,"router bgp 64496\nno neighbor 10.0.2.1 ebgp-multihop\nneighbor 10.0.2.1 ttl-security hops 2\nend");
    run();EXPECT(!active()&&p.ttlDrops>0);
    config(cb,"router bgp 64497\nno neighbor 10.0.1.1 ebgp-multihop\nneighbor 10.0.1.1 ttl-security hops 2\nend");
    run(21);EXPECT(active()&&observed.count(254)&&lab.reaches(x,y.ip));
    EXPECT(p.minTtl()==254&&p.ttl(false)==255);
    a.bgpTransport(p,0,1,true,false,"Gi0/1");
    run(8);EXPECT(!active()&&p.ttlDrops>0&&p.minTtl()==255);
    a.bgpTransport(p,0,2,false,false,"Gi0/1");run(22);EXPECT(active());
    a.staticRoutes.clear();run(2);
    EXPECT(!active()&&p.session.state==bgp::Idle&&!a.lookup(y.ip,rt));
}
static void equalProviders(bool sameAs,bool internal=false){
    Lab l;Router edge,primary,spare;Host a,b;
    l.router(edge,"10.77.1.1","10.77.2.1");
    l.router(primary,"10.77.1.2","10.77.99.1");l.router(spare,"10.77.2.2","10.77.99.1");
    l.pc(a,"10.77.99.2");l.pc(b,"10.77.99.2");
    l.wire(edge,0,primary,0);l.wire(edge,1,spare,0);
    l.wire(primary,1,a,0);l.wire(spare,1,b,0);
    edge.bgpAs=65010;primary.bgpAs=65011;spare.bgpAs=sameAs?65011:65012;
    if(internal)primary.bgpAs=spare.bgpAs=edge.bgpAs;
    edge.bgpRouterId=ip("10.77.0.1");primary.bgpRouterId=ip("10.77.0.2");spare.bgpRouterId=ip("10.77.0.3");
    auto key=*bgp::parsePrefix("10.77.99.0/24");
    auto low=primary.ifaces[0].ip,high=spare.ifaces[0].ip;
    primary.bgpNetworks.insert(key);
    edge.bgpSetPeer(low,primary.bgpAs);primary.bgpSetPeer(edge.ifaces[0].ip,edge.bgpAs);
    edge.bgpSetPeer(high,spare.bgpAs);spare.bgpSetPeer(edge.ifaces[1].ip,edge.bgpAs);
    auto via=[&](Ipv4 hop){
        EXPECT(l.e.runUntil(l.e.now()+4*SEC,100000));
        Route route;
        EXPECT(edge.lookup(a.ip,route)&&route.origin=='B'&&route.nextHop==hop);
        EXPECT(edge.bgpTable.at(key).from==hop);
    };
    via(low);
    auto& lower=edge.bgpPeers.at(low).session;
    auto& higher=edge.bgpPeers.at(high).session;
    auto old=lower.connection;
    spare.bgpNetworks.insert(key);via(low);
    primary.bgpNetworks.erase(key);via(high);
    primary.bgpNetworks.insert(key);via(internal?low:high);
    EXPECT(lower.received.count(key)&&higher.received.count(key));
    if(!internal)EXPECT(edge.bgpWhy(key,low).find("При равных условиях eBGP")!=std::string::npos);
    Cli cli;setupRouterCli(cli,edge);
    config(cli,"router bgp 65010\nbgp bestpath compare-routerid\nend");via(low);
    EXPECT(edge.bgpWhy(key,high).find("идентификатор")!=std::string::npos);
    config(cli,"router bgp 65010\nno bgp bestpath compare-routerid\nend");via(low);
    auto installed=[&](size_t expected){
        std::set<Ipv4> hops,used;
        size_t rows=0;
        for(const auto& route:edge.learned)if(route.origin=='B'&&route.net.v==key.first&&route.mask.v==key.second){
            ++rows;hops.insert(route.nextHop);
        }
        EXPECT(rows==expected&&hops.size()==expected);
        for(int i=1;i<=64;++i){
            auto source=Ipv4::bytes(192,0,2,uint8_t(i));Route one,two;
            EXPECT(edge.lookup(a.ip,one,true,source)&&edge.lookup(a.ip,two,true,source)&&one.nextHop==two.nextHop);
            used.insert(one.nextHop);
        }
        EXPECT(hops==used);
    };
    installed(1);
    config(cli,"router bgp 65010\nmaximum-paths 2\nend");via(low);
    installed(sameAs&&!internal?2:1);
    config(cli,"router bgp 65010\nmaximum-paths ibgp 2\nend");via(low);
    installed(sameAs?2:1);
    EXPECT((edge.bgpWhy(key,high).find("ECMP")!=std::string::npos)==sameAs);
    primary.bgpNetworks.erase(key);via(high);installed(1);
    primary.bgpNetworks.insert(key);via(internal?low:high);installed(sameAs?2:1);
    edge.bgpPeers.at(high).preference=125;via(high);installed(1);
    if(internal){
        edge.bgpPeers.at(high).preference=0;via(low);installed(2);
        // Distinct peers can announce the same resolved gateway. Equal-length
        // internal AS paths are also insufficient when the AS sequence differs.
        auto saved=higher.received.at(key);
        higher.received.at(key).next=lower.received.at(key).next;
        edge.bgpChoose();installed(1);
        higher.received.at(key)=saved;
        higher.received.at(key).as={65110};lower.received.at(key).as={65111};
        edge.bgpChoose();installed(1);
        higher.received.at(key).as={65111};edge.bgpChoose();installed(2);
        config(cli,"router bgp 65010\nno maximum-paths ibgp\nend");
        edge.bgpChoose();installed(1);
        return;
    }
    edge.bgpPeers.at(high).preference=0;via(high);
    spare.bgpPeers.at(edge.ifaces[1].ip).med=25;
    via(sameAs?low:high);installed(1); // MED is local to the neighboring AS
    EXPECT(lower.connection==old&&lower.state==bgp::Established);
}
static void stableEcmp(bool internal){
    Lab lab;Router edge,peers[3];Host services[3];
    edge.eng=&lab.e;edge.bgpAs=65010;edge.bgpRouterId=ip("10.78.0.1");
    auto prefix=*bgp::parsePrefix("10.78.99.0/24");
    for(int i=0;i<3;++i)edge.addIface("Gi0/"+std::to_string(i));
    lab.assign(edge);
    for(int i=0;i<3;++i){
        auto net="10.78."+std::to_string(i+1);
        auto& peer=peers[i];
        lab.router(peer,net+".2","10.78.99.1");lab.pc(services[i],"10.78.99.2");
        edge.setIp(i,ip(net+".1"),24);
        lab.wire(edge,i,peer,0);lab.wire(peer,1,services[i],0);
        peer.bgpAs=internal?edge.bgpAs:65011;
        peer.bgpRouterId=Ipv4::bytes(10,78,0,uint8_t(i+2));
        peer.bgpNetworks.insert(prefix);
        edge.bgpSetPeer(peer.ifaces[0].ip,peer.bgpAs);peer.bgpSetPeer(edge.ifaces[i].ip,edge.bgpAs);
    }
    Cli cli;setupRouterCli(cli,edge);
    config(cli,internal?"router bgp 65010\nmaximum-paths ibgp 3\nend":"router bgp 65010\nmaximum-paths 3\nend");
    auto sample=[&](size_t expected){
        EXPECT(lab.e.runUntil(lab.e.now()+4*SEC,100000));
        Route local;
        EXPECT(edge.lookup(services[0].ip,local)&&local.nextHop==edge.bgpTable.at(prefix).next);
        std::set<Ipv4> used;
        std::array<Ipv4,256> path{};
        for(size_t i=0;i<path.size();++i){
            auto source=Ipv4::bytes(192,168,0,uint8_t(i));Route entry;
            EXPECT(edge.lookup(services[0].ip,entry,true,source)&&entry.origin=='B');
            path[i]=entry.nextHop;used.insert(entry.nextHop);
        }
        EXPECT(used.size()==expected);
        return path;
    };
    const auto before=sample(3);
    auto removed=edge.bgpTable.at(prefix).next;
    const int failed=edge.direct(removed);
    EXPECT(failed>=0&&failed<3);
    if(failed<0||failed>=3)return;
    auto& changing=peers[failed].bgpNetworks;
    changing.erase(prefix);
    const auto down=sample(2);
    auto retained=edge.bgpTable.at(prefix).next;
    changing.insert(prefix);
    const auto after=sample(3);
    EXPECT(edge.bgpTable.at(prefix).next==(internal?removed:retained));
    for(size_t i=0;i<before.size();++i){
        EXPECT(down[i]!=removed&&(before[i]==removed||down[i]==before[i]));
        EXPECT(after[i]==before[i]);
    }
}
static void commands(){
    Lab lab;Router first,restored;
    lab.router(first,"10.0.0.1","10.0.1.1");lab.router(restored,"0.0.0.0","0.0.0.0");
    Cli a,b;setupRouterCli(a,first);setupRouterCli(b,restored);
    config(a,"router bgp 4200000013\nbgp router-id 10.77.0.1\ntimers bgp 4 12\nneighbor 10.0.1.2 remote-as 65100\nneighbor 10.0.1.2 next-hop-self\nneighbor 10.0.1.2 local-preference 110\nneighbor 10.0.1.2 med 11\nnetwork 10.0.0.0 mask 255.255.255.0\nend");
    config(a,"ip prefix-list LAN seq 7 permit 10.0.0.0/8 ge 12 le 24\nip prefix-list LAN seq 9 deny 0.0.0.0/0 le 32\nrouter bgp 4200000013\nbgp cluster-id 10.20.0.1\nneighbor 10.0.1.2 prefix-list LAN out\nneighbor 10.0.1.2 set-community no-export\nneighbor 10.0.1.2 maximum-prefix 19\nneighbor 10.0.0.2 remote-as 4200000013\nneighbor 10.0.0.2 route-reflector-client\nneighbor 10.0.0.2 update-source Gi0/0\nneighbor 10.0.1.2 advertisement-interval 30\nend");
    config(a,"router bgp 4200000013\nbgp ebgp-requires-policy\nneighbor 10.0.1.2 ebgp-multihop\nneighbor 10.0.1.2 transport connection-mode passive\nneighbor 10.0.1.2 update-source Gi0/0\nneighbor 10.0.1.9 remote-as 64512\nneighbor 10.0.1.9 ttl-security hops 4\nend");
    config(a,"router bgp 4200000013\nbgp bestpath compare-routerid\nmaximum-paths 2\nmaximum-paths ibgp 3\nend");
    auto text=routerConfig(first);config(b,text);
    EXPECT(restored.bgpCompareRouterId);
    EXPECT(restored.bgpEbgpPaths==2&&restored.bgpIbgpPaths==3);
    config(b,"router rip\nmaximum-paths 6\nexit\nrouter ospf 2\nmaximum-paths 5\nexit\nrouter eigrp 99\nmaximum-paths 8\nend");
    EXPECT(restored.ospfPaths==5&&restored.ripPolicy.paths==6&&restored.eigrpPaths==8);
    EXPECT(restored.bgpEbgpPaths==2&&restored.bgpIbgpPaths==3);
    config(b,"router rip\nno maximum-paths\nexit\nrouter ospf 2\nno maximum-paths\nexit\nrouter eigrp 99\nno maximum-paths\nend");
    EXPECT(restored.ospfPaths==4&&restored.ripPolicy.paths==4&&restored.eigrpPaths==4);
    config(b,"no router rip\nno router ospf 2\nno router eigrp 99\nend");
    EXPECT(restored.bgpRequirePolicy&&restored.bgpPeers.at(ip("10.0.1.2")).multihop==255);
    EXPECT(restored.bgpPeers.at(ip("10.0.1.9")).gtsm==4&&restored.bgpPeers.at(ip("10.0.1.2")).passive);
    EXPECT(restored.bgpFilters.at("LAN").size()==2&&restored.bgpCluster()==ip("10.20.0.1"));
    EXPECT(restored.bgpPeers.at(ip("10.0.0.2")).client&&restored.bgpPeers.at(ip("10.0.1.2")).maxPrefixes==19);
    EXPECT(restored.bgpPeers.at(ip("10.0.1.2")).tag==bgp::noExport);
    EXPECT(restored.bgpPeers.at(ip("10.0.1.2")).outbound=="LAN");
    EXPECT(routerConfig(restored)==text);
    EXPECT(restored.bgpPeers.at(ip("10.0.0.2")).source=="Gi0/0"&&restored.bgpPeers.at(ip("10.0.1.2")).interval==30);
    EXPECT(b.execute("sh ip bgp su").find("4200000013")!=std::string::npos);
    EXPECT(b.execute("show ip bgp neighbors").find("65100")!=std::string::npos);
    config(b,"router bgp 4200000013");
    EXPECT(b.execute("network 10.1.2.3 mask 255.255.255.0")[0]=='%');
    EXPECT(b.execute("neighbor 10.0.1.1 remote-as 1234")[0]=='%');
    EXPECT(b.execute("neighbor 10.0.1.2 remote-as 4294967296")[0]=='%');
    EXPECT(b.execute("timers bgp 20 9")[0]=='%');
    for(auto line:{"timers bgp 0 3","timers bgp 1 0","timers bgp 1 2","timers bgp -1 0"})
        EXPECT(b.execute(line).find('%')==0);
    config(b,"timers bgp 0 0");
    EXPECT(restored.bgpKeep==0&&restored.bgpHold==0);
    EXPECT(routerConfig(restored).find("timers bgp 0 0")!=std::string::npos);
    config(b,"no timers bgp 0 0");
    EXPECT(restored.bgpKeep==30&&restored.bgpHold==90);
    for(auto line:{"maximum-paths ibgp 0","maximum-paths 17","maximum-paths ibgp","maximum-paths"})
        EXPECT(b.execute(line).find('%')==0);
    EXPECT(restored.bgpEbgpPaths==2&&restored.bgpIbgpPaths==3);
    config(b,"no maximum-paths");
    EXPECT(restored.bgpEbgpPaths==1&&restored.bgpIbgpPaths==3);
    for(auto line:{"neighbor 10.0.1.2 ttl-security hops 2","neighbor 10.0.1.2 ebgp-multihop 256","neighbor 10.0.0.2 ebgp-multihop 2","neighbor 10.0.1.9 ttl-security hops 0"})
        EXPECT(b.execute(line).find('%')==0);
    config(b,"no neighbor 10.0.1.2\nno network 10.0.0.0 mask 255.255.255.0\nexit\nno router bgp 4200000013");
    EXPECT(!restored.bgpAs&&restored.bgpPeers.empty()&&restored.bgpNetworks.empty()&&!restored.bgpCompareRouterId);
    EXPECT(restored.bgpEbgpPaths==1&&restored.bgpIbgpPaths==1);
}
static void sessionClock(Ns phase,bool idle=false){
    Lab lab;Host h;Router a,b;
    lab.router(a,"10.0.0.1","10.0.1.1");lab.router(b,"10.0.1.2","10.0.2.1");
    lab.pc(h,"10.0.2.5","10.0.2.1");
    lab.wire(a,1,b,0);lab.wire(b,1,h,0);
    const auto left=a.ifaces[1].ip,right=b.ifaces[0].ip;
    a.bgpAs=65001;b.bgpAs=65002;
    a.bgpKeep=4;a.bgpHold=12;b.bgpKeep=2;b.bgpHold=6;
    if(idle)b.bgpKeep=b.bgpHold=0;
    a.bgpSetPeer(right,b.bgpAs);b.bgpSetPeer(left,a.bgpAs);
    auto run=[&](Ns when){EXPECT(when>lab.e.now()&&lab.e.runUntil(when,10000));};
    auto& s=a.bgpPeers.at(right).session;
    auto& t=b.bgpPeers.at(left).session;
    auto key=*bgp::parsePrefix("10.0.2.0/24");
    run(phase);
    EXPECT(s.state==bgp::Established&&t.state==bgp::Established);
    EXPECT(s.hold==(idle?0:6)&&s.hold==t.hold);
    b.bgpNetworks.insert(key);b.bgpChanged();run(phase+25*MS);
    EXPECT(s.lastRead>phase&&t.lastSent>phase&&a.bgpTable.count(key));
    if(idle){
        auto sent=s.out,received=s.in;
        run(phase+18*SEC);
        EXPECT(s.state==bgp::Established&&s.in==received&&s.out==sent);
        b.bgpNetworks.clear();b.bgpChanged();run(phase+19*SEC);
        EXPECT(!a.bgpTable.count(key)&&s.state==bgp::Established);
        return;
    }
    // A real UPDATE arrived between the one-second housekeeping ticks.
    // Keep carrier up and silently lose traffic in both directions.
    lab.cables[0]->profile.berExponent=1;
    const auto expires=s.lastRead+6*SEC;
    const auto heartbeat=t.lastSent+2*SEC;
    auto before=t.out;
    run(heartbeat-1);EXPECT(t.out==before);
    run(heartbeat);EXPECT(t.out==before+1&&t.lastSent==heartbeat);
    run(expires-1);EXPECT(s.state==bgp::Established&&a.bgpTable.count(key));
    run(expires);EXPECT(s.state==bgp::Active&&!s.connection&&s.reason.find("Hold Time")!=std::string::npos);
    run(expires+2*MS);EXPECT(!a.bgpTable.count(key));
    // Deleting and recreating a peer must invalidate its old deadlines.
    lab.cables[0]->profile.berExponent=0;
    a.bgpSetPeer(right,0);b.bgpSetPeer(left,0);
    a.bgpSetPeer(right,b.bgpAs);b.bgpSetPeer(left,a.bgpAs);
    run(expires+12*SEC);
    EXPECT(a.bgpPeers.at(right).session.state==bgp::Established&&a.bgpTable.count(key));
}
#include "BgpAs4.inc"
int main(){
    compatibilityPaths();compatibilityCli();session(false,true);
    sessionClock(239*MS);sessionClock(757*MS);sessionClock(539*MS,true);
    equalProviders(false);equalProviders(true);equalProviders(true,true);
    stableEcmp(false);stableEcmp(true);
    codec();codecPolicy();commands();collisions();remoteBgp();reflect(true);reflect(false);
    session(false);session(true);updates();sharedNext();routedSources();optionalAttributes();
    std::cout<<"BGP checks "<<checks<<" failed "<<failures<<"\n";
    return failures?1:0;
}
