// An independent all-IPv6 AS path and a mixed-transport chain. Every
// experiment starts with empty neighbor caches and the actual TCP stack.
#include "Transport6.h"
struct Native : Lab {
    const A u=addr("2001:db8:11::1"),v=addr("2001:db8:11::2"),
            w=addr("2001:db8:12::1"),x=addr("2001:db8:12::2");
    Native(bool internal=false,bool reflector=false,bool mixed=false):Lab(internal,reflector,true){
        for(auto node:{&l,&r,&m}){
            node->bgpRouterId=ip(node==&m?"192.0.2.2":node==&l?"192.0.2.1":"192.0.2.3");
            for(int i=0;i<2;++i)node->setIp(i,{},0);
        }
        a.ip={};a.gateway={};b.ip={};b.gateway={};
        if(mixed){
            m.setIp(1,N,24);r.setIp(0,R,24);
            bind(m,R,r);bind(r,N,m);
        }
    }
    void bind(Router& d,bgp::Endpoint peer,Router& other){
        d.bgpSetPeer(peer,other.bgpAs);
        d.bgp6Activate(d.bgpPeers.at(peer),true);
    }
    void pair(){bind(l,v,m);bind(m,u,l);}
    void all(){pair();bind(m,x,r);bind(r,w,m);}
};
static void pure(){
    Native f;auto& m=f.m;auto& l=f.l;auto& r=f.r;
    unsigned opened=0,updates=0,syn=0,wire6=0,bad=0,other=0,refresh=0;
    for(auto& cable:f.cables)cable->observe=[&](const FrameSight& s){
        const auto& frame=*s.frame;
        if(rd16(frame.data()+12)!=ETH_IPV6){++other;return;}
        auto h=v6::Header::parse(frame.data()+14,frame.size()-14);
        if(!h){++bad;return;}
        const uint8_t* segment=frame.data()+54;
        if(h->next!=v6::TCP)return;
        auto t=TcpHdr::parse(segment,h->length);
        if(!t||h->sum(segment,h->length)||!h->label||
           (rd16(segment)!=179&&rd16(segment+2)!=179)){++bad;return;}
        if((h->traffic>>2)!=48||h->hops!=1)++bad;
        if(segment[13]&TCP_SYN)++syn;
        ++wire6;
        for(size_t offset=t->headerLen();offset<h->length;){
            auto p=segment+offset;
            int n=bgp::frameSize(p,h->length-offset);
            if(n<=0){++bad;return;}
            if(p[18]==bgp::Open){
                bgp::Offer o;
                if(bgp::parseOpen(p+19,n-19,o)||o.ipv4||o.vpnv4||!o.ipv6||!o.refresh||!o.as4)++bad;
                ++opened;
            }
            if(p[18]==bgp::Update){
                bgp::Delta d;
                if(!bgp::parseUpdate(p+19,n-19,d,true,false)||d.invalid6||d.treatAsWithdraw||
                    !(d.announce6.size()+d.withdraw6.size())||!d.announce.empty()||!d.vpnAnnounce.empty())++bad;
                ++updates;
            }
            if(p[18]==bgp::Refresh){
                if(n!=23||rd16(p+19)!=2||p[22]!=1)++bad;
                ++refresh;
            }
            offset+=size_t(n);
        }
    };
    f.all();
    f.run(8*SEC);
    for(auto d:{&l,&m,&r}){
        EXPECT(!d->autoRouterId()&&d->bgpTcp.conns.empty()&&d->bgpTable.empty());
        EXPECT(d->nativeBgp!=nullptr);
        for(auto& [address,p]:d->bgpPeers){
            auto& s=p.session;
            EXPECT(address.native()&&s.state==bgp::Established&&s.ipv6&&s.local.native());
            EXPECT(s.received.empty()&&s.sent.empty()&&!s.vpnv4&&s.sent6.size()==1&&s.received6.size()==1&&s.accepted()==1);
            EXPECT(s.local==d->bgpLocal(address,false)&&s.hold==9&&s.refresh&&s.connection&&s.as4);
        }
    }
    EXPECT(!bad&&!other&&wire6>=16&&opened>=4&&syn>=8&&updates>=4);
    EXPECT(f.ping6());
    auto& p=l.bgpPeers.at(f.v);
    auto& q=m.bgpPeers.at(f.u);
    auto k=f.keyB;
    EXPECT(l.bgp6Table.count(k)&&p.session.received6.count(k));
    if(!l.bgp6Table.count(k))return;
    auto first=p.session.connection;
    const auto path=p.session.received6.at(k);
    EXPECT(path.global==f.v&&path.local==f.ms.ports.at(0).link()&&path.local.local());
    EXPECT(path.path.as.size()==2&&path.path.as.at(0)==65002&&path.path.as.at(1)==65003);
    EXPECT(l.bgp6Table.at(k).best.from==f.v);
    auto route=f.ls.lookup(f.target);
    EXPECT(route&&route->origin=='B'&&route->gateway==path.local&&route->port==1);
    EXPECT(!f.ls.lookup(f.target,-1,false));
    EXPECT(l.bgpRefresh(f.v,true));f.run();
    EXPECT(p.session.refreshOut==1&&q.session.refreshIn==1&&refresh==1);
    EXPECT(l.bgpRefresh(f.v,false));f.run();
    EXPECT(f.ping6()&&p.session.connection==first&&p.session.received6.size()==1);
    r.bgp6Networks.clear();f.run();
    EXPECT(!p.session.received6.count(k)&&!l.bgp6Table.count(k)&&!f.ping6());
    r.bgp6Networks.insert(k);f.run();
    EXPECT(f.ping6()&&p.session.connection==first);
    EXPECT(!bad&&!other&&updates>=9);
    EXPECT(m.bgpPeers.at(f.x).session.received6.at(k).global==f.x);
    // MRAI must clear between passes on sessions without IPv4 UPDATEs.
    q.interval=12;
    EXPECT(m.bgpRefresh(f.u,false));f.run(200*MS);
    r.bgp6Networks.clear();f.run(4*SEC);
    EXPECT(p.session.received6.count(k)&&q.session.deferred==1&&!f.ping6());
    f.run(9*SEC);EXPECT(!p.session.received6.count(k)&&q.session.deferred==0);
    r.bgp6Networks.insert(k);f.run(13*SEC);EXPECT(f.ping6());
    for(auto& c:f.cables)c->observe={};
}
static void configuration(){
    Native f;auto& m=f.m;auto& l=f.l;
    Cli c;setupRouterCli(c,l);l.bgpRouterId={};
    config(c,"router bgp 4200000111\nneighbor 2001:DB8:11::2 remote-as 65002\n");
    for(auto invalid:{"::1","::","::ffff:c000:201","FF02::1","FE80::2","2001:db8:11::1","2001:db8:10::1","10.1.1.1:179"})
        EXPECT(c.execute(std::string("neighbor ")+invalid+" remote-as 64512").find('%')==0);
    EXPECT(l.bgpPeers.size()==1);
    auto& p=l.bgpPeers.at(f.v);
    f.bind(m,f.u,l);f.bind(m,f.x,f.r);f.bind(f.r,f.w,m);
    f.run(8*SEC);
    EXPECT(p.session.state==bgp::Idle&&p.session.reason.find("router-id")!=std::string::npos);
    config(c,"bgp router-id 192.0.2.1\nend");f.run();
    EXPECT(p.session.state==bgp::Idle&&p.session.reason.find("activate")!=std::string::npos);
    config(c,"router bgp 4200000111\naddress-family vpnv4");
    EXPECT(c.execute("neighbor 2001:db8:11::2 activate").find('%')==0);
    config(c,"exit-address-family\naddress-family ipv6 unicast\nneighbor 2001:DB8:11::2 activate\nexit-address-family\nend");
    f.run(12*SEC);EXPECT(f.ping6());
    EXPECT(c.execute("show bgp ipv6 unicast summary").find("1/1")!=std::string::npos);
    EXPECT(c.execute("show bgp ipv6 unicast neighbors").find("Hop Limit 1")!=std::string::npos);
    EXPECT(c.execute("show bgp ipv6 unicast neighbors 2001:db8:11::2 received-routes").find(f.keyB.str())!=std::string::npos);
    EXPECT(c.execute("show bgp ipv6 unicast neighbors 2001:db8:11::2 advertised-routes").find(f.keyA.str())!=std::string::npos);
    EXPECT(c.execute("show ip bgp summary").find(f.v.str())==std::string::npos);
    auto id=p.session.connection;
    config(c,"ipv6 prefix-list LAN deny 2001:db8:13::/64\nrouter bgp 4200000111\naddress-family ipv6\n"
             "neighbor 2001:DB8:11::2 prefix-list LAN in\nexit-address-family\nend");
    f.run();
    EXPECT(!f.ping6()&&p.session.received6.size()==1&&p.session.connection==id);
    EXPECT(c.execute("show bgp ipv6 unicast neighbors 2001:db8:11::2 received-routes").find("LAN")!=std::string::npos);
    EXPECT(c.execute("show bgp ipv6 unicast neighbors 2001:db8:11::2 routes").empty());
    EXPECT(c.execute("clear bgp ipv6 unicast 2001:db8:11::2 soft in").find("1")!=std::string::npos);
    f.run();EXPECT(p.session.refreshOut==1&&p.session.connection==id&&!f.ping6());
    Router copy;copy.addIface("Gi0/0");copy.addIface("Gi0/1");Cli other;setupRouterCli(other,copy);
    auto saved=routerConfig(l);config(other,saved);EXPECT(routerConfig(copy)==saved);
    config(c,"router bgp 4200000111\naddress-family ipv6\nno neighbor 2001:DB8:11::2 prefix-list LAN in\nend");
    f.run();EXPECT(f.ping6()&&p.session.connection==id);
    // No answer from a stale passive socket after this interface loses IPv6.
    config(c,"router bgp 4200000111\naddress-family ipv6\nno neighbor 2001:db8:11::2 activate\nend");
    f.run(5*SEC);EXPECT(!p.ipv6&&!p.session.connection&&p.session.state==bgp::Idle&&!f.ping6());
    config(c,"router bgp 4200000111\naddress-family ipv6\nneighbor 2001:db8:11::2 activate\nend");
    f.run(16*SEC);EXPECT(f.ping6());
    auto& tcp=f.ls.sockets().tcp;EXPECT(tcp.listen(8088));
    l.bgpStop(true);EXPECT(tcp.listeners.count(8088)&&!tcp.listeners.count(179));
    f.run(16*SEC);EXPECT(f.ping6()&&tcp.listeners.count(8088));
    f.ls.resetSockets();EXPECT(!l.nativeBgp&&!p.session.connection);
    f.run(30*SEC);EXPECT(f.ping6()&&p.session.state==bgp::Established);
    config(c,"router bgp 4200000111\nno neighbor 2001:db8:11::2\nend");f.run();
    EXPECT(l.bgpPeers.empty()&&!f.ls.lookup(f.target));
}
static void multihop6(){
    Native f;auto& m=f.m;auto& l=f.l;auto& r=f.r;
    const A lo=addr("2001:db8:aa::1"),ro=addr("2001:db8:aa::3");
    auto loop=[](Router& node,S& stack,A a){
        auto cfg=manual(a.str());cfg.prefix=128;
        stack.configure(node.loopbackPort(0),cfg);
    };
    loop(l,f.ls,lo);loop(r,f.rs,ro);
    f.ls.statics={{ro,f.v,128,1,1,'S'}};
    f.rs.statics={{lo,f.w,128,0,1,'S'}};
    f.ms.statics={{lo,f.u,128,0,1,'S'},{ro,f.x,128,1,1,'S'},
        {f.keyA.network,f.u,64,0,1,'S'},{f.keyB.network,f.x,64,1,1,'S'}};
    f.bind(l,ro,r);f.bind(r,lo,l);
    m.bgpAs=0;
    auto& p=l.bgpPeers.at(ro);
    auto& q=r.bgpPeers.at(lo);
    f.run(5*SEC);
    EXPECT(!p.session.connection&&p.session.state==bgp::Idle&&f.ls.owns(lo));
    // TTL Security on one side and plain multihop on the other. The
    // TCP/179 SYN arrives with 1 left, well below the minimum of 254.
    l.bgpTransport(p,0,2,false,true,"Loopback0");
    r.bgpTransport(q,2,0,false,false,"Loopback0");
    f.run(6*SEC);EXPECT(p.ttlDrops&&p.minTtl()==254&&!p.session.connection&&!f.ping6());
    unsigned first=0,second=0,wrong=0,closed=0;
    for(int i:{1,2})f.cables[i]->observe=[&,i](const FrameSight& s){
        auto& frame=*s.frame;
        if(rd16(frame.data()+12)!=ETH_IPV6)return;
        auto h=v6::Header::parse(frame.data()+14,frame.size()-14);
        if(!h||h->next!=v6::TCP)return;
        if(!((h->src==lo&&h->dst==ro)||(h->src==ro&&h->dst==lo))){++wrong;return;}
        bool source=(i==1)==(h->src==lo);
        // bgpTransport closes the previous multihop attempt before
        // applying the new GTSM policy. Its RST still uses 2 at the sender.
        if(h->sum(frame.data()+54,h->length))++wrong;
        if((frame.data()[67]&TCP_RST)&&h->src==ro&&h->hops==(source?2:1)){++closed;return;}
        if(h->hops!=(source?255:254))++wrong;
        (source?first:second)++;
    };
    r.bgpTransport(q,0,2,false,false,"Loopback0");
    f.run(12*SEC);
    EXPECT(p.session.state==bgp::Established&&q.session.state==bgp::Established&&f.ping6());
    EXPECT(p.session.local==lo&&q.session.local==ro&&p.session.received6.count(f.keyB));
    if(p.session.received6.count(f.keyB)){
        auto item=p.session.received6.at(f.keyB);
        EXPECT(item.global==ro&&item.local.empty());
        auto route=f.ls.lookup(f.target);
        EXPECT(route&&route->origin=='B'&&route->gateway==f.v&&route->port==1);
    }
    EXPECT(!wrong&&first&&second&&closed==2);
    for(auto& c:f.cables)c->observe={};
    // Drop ONLY incoming BGP from the active side. The two hosts don't
    // lose connectivity immediately. First the negotiated hold timer runs.
    auto& access=f.ms.access;
    EXPECT(access.create("edge")&&access.bind(1,true,"edge"));
    auto& list=access.lists.at("edge");
    EXPECT(list.insert(v6::Rule6::parse("10 deny tcp any any eq 179").value()));
    EXPECT(list.insert(v6::Rule6::parse("20 permit ipv6 any any").value()));
    f.run(3*SEC);EXPECT(f.ping6()&&p.session.state==bgp::Established);
    f.run(10*SEC);
    EXPECT(!f.ping6()&&p.session.received6.empty()&&list.entries.at(10).hits>0);
    EXPECT(access.remove("edge"));f.run(32*SEC);EXPECT(f.ping6());
    f.ls.statics.clear();f.run(3*SEC);
    EXPECT(p.session.state==bgp::Idle&&!f.ping6());
    // Default or BGP-only reachability cannot bootstrap BGP.
    f.ls.statics={{A{},f.v,0,1,1,'S'}};f.run();
    EXPECT(!l.bgpLocal(ro,false).present()&&p.session.state==bgp::Idle);
    f.ls.statics={{ro,f.v,128,1,1,'S'}};f.run(35*SEC);EXPECT(f.ping6());
}
static void mixedTransport(){
    Native f(false,false,true);
    f.pair();f.run(8*SEC);
    auto& p=f.m.bgpPeers.at(f.u);auto& q=f.m.bgpPeers.at(f.R);
    EXPECT(f.ping6());
    EXPECT(p.session.local==f.v&&q.session.local==f.N);
    EXPECT(p.session.state==bgp::Established&&q.session.state==bgp::Established);
    EXPECT(f.m.bgp6Table.count(f.keyA)&&f.m.bgp6Table.at(f.keyA).best.from==f.u);
    EXPECT(f.m.bgp6Table.count(f.keyB)&&f.m.bgp6Table.at(f.keyB).best.from==f.R);
    EXPECT(q.session.sent6.count(f.keyA)&&q.session.sent6.at(f.keyA).global==f.w);
    EXPECT(p.session.sent6.count(f.keyB)&&p.session.sent6.at(f.keyB).global==f.v);
    Cli c;setupRouterCli(c,f.m);c.execute("enable");
    EXPECT(c.execute("clear bgp ipv6 unicast * soft in").find("2")!=std::string::npos);
    f.run();EXPECT(p.session.refreshOut==1&&q.session.refreshOut==1&&f.ping6());
    auto id=q.session.connection;
    f.ms.resetSockets();f.run(100*MS);
    EXPECT(q.session.connection==id&&q.session.state==bgp::Established&&!q.session.sent6.count(f.keyA));
    f.run(32*SEC);EXPECT(q.session.connection==id&&f.ping6());
    auto id6=p.session.connection;
    f.m.bgpSetPeer(f.R,0);f.run(2*SEC);
    EXPECT(p.session.connection==id6&&!p.session.sent6.count(f.keyB)&&!f.ping6());
}
static void requiredFamily(){
    // TCP peer advertises no multiprotocol capability. No global
    // connection and no IPv4 fallback must follow from this OPEN.
    Native f;auto& m=f.m;auto& l=f.l;
    l.bgpRouterId=ip("0.0.0.3");
    f.bind(l,f.v,m);
    auto& p=l.bgpPeers.at(f.v);
    m.bgpAs=0;
    auto& tcp=f.ms.sockets().tcp;
    EXPECT(tcp.listen(179));
    f.run(5*SEC);
    auto conn=tcp.accept(179);EXPECT(conn.has_value());
    if(!conn)return;
    auto open=tcp.recv(*conn,4096);
    bgp::Offer offered;
    EXPECT(open.size()>19&&open[18]==bgp::Open&&
        !bgp::parseOpen(open.data()+19,open.size()-19,offered)&&offered.ipv6&&!offered.ipv4&&offered.id.v==3);
    auto active=p.session.connection;
    auto& local=f.ls.sockets().tcp;
    const auto sent=local.retransmitted;
    auto far=bgp::open(65002,ip("0.0.0.4"),9);
    EXPECT(tcp.send(*conn,far.data(),far.size()));f.run(80*MS);
    auto result=tcp.recv(*conn,4096);
    const auto notification=bgp::record(bgp::Notification,{2,7,1,4,0,2,0,1});
    EXPECT(result==notification&&p.capabilityBlocked&&p.session.state==bgp::Idle);
    EXPECT(p.session.reason.find("IPv6 unicast")!=std::string::npos);
    f.run(22*SEC);
    EXPECT(!tcp.accept(179)&&!p.session.connection&&p.stopped());
    // The disabled peer must still finish the old four-tuple.  No
    // repeated NOTIFICATION or FIN, and no new listener for this peer.
    EXPECT(local.retransmitted==sent&&local.conns.count(active)&&
        local.conns.at(active).state==TcpState::FinWait2);
    tcp.closeConn(*conn);f.run(200*MS);
    EXPECT(local.conns.count(active)&&local.conns.at(active).state==TcpState::TimeWait);
    EXPECT(!tcp.conns.count(*conn)||tcp.conns.at(*conn).state==TcpState::Closed);
    tcp.unlisten(179);
    m.bgpAs=65002;f.bind(m,f.u,l);
    Cli c;setupRouterCli(c,l);c.execute("enable");
    EXPECT(c.execute("clear ip bgp 2001:db8:11::2").empty());
    f.run(15*SEC);
    EXPECT(!p.stopped()&&p.session.state==bgp::Established&&m.bgpPeers.at(f.u).session.remoteId.v==3);
    l.bgpSetPeer(f.v,0);EXPECT(!l.nativeBgp&&!f.ls.sockets().tcp.listeners.count(179));
    for(auto number:{1u,0x7f000001u,0xefffffffu,0xffffffffu,0u}){
        auto wire=bgp::open(65111,Ipv4(number),90,true,false,true,false);
        EXPECT(bgp::parseOpen(wire.data()+19,wire.size()-19,offered)==(number?0:3));
        if(number)EXPECT(offered.id.v==number&&!offered.ipv4&&offered.ipv6);
    }
}
