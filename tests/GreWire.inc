// The carrier only knows two transport subnets. No host route to any
// office prefix exists at the provider, even transiently during a failure.
struct GreLab:Lab {
    Host a,b;Router l,m,r;
    vpn::Config c,d;
    unsigned request=0,reply=0,carried=0;
    std::set<int> type;
    explicit GreLab(int key=37,int period=1){
        pc(a,"10.0.0.5","10.0.0.1");pc(b,"10.0.3.5","10.0.3.1");
        router(l,"10.0.0.1","192.0.2.1");router(m,"192.0.2.2","198.51.100.1");router(r,"198.51.100.2","10.0.3.1");
        wire(a,0,l,0);wire(l,1,m,0);wire(m,1,r,0);wire(r,1,b,0);
        c.source=l.ifaces[1].ip;c.endpoint=r.ifaces[0].ip;
        c.routed=true;c.local={ip("10.55.0.10"),31};c.remote={ip("10.55.0.11"),31};
        c.mtu=1390;c.pair=key;c.keepalive=period;c.retries=3;
        d=c.mirror(42);d.keepalive=0;
        l.addStaticRoute(c.endpoint,32,m.ifaces[0].ip);r.addStaticRoute(c.source,32,m.ifaces[1].ip);
        a.wireStacks();b.wireStacks();
        cables[1]->observe=[this](const FrameSight& s){
            auto f=s.frame;auto p=f->data()+14;
            if(rd16(p-2)!=ETH_IPV4)return;
            auto h=Ipv4Hdr::parse(p,f->size()-14);
            EXPECT(h&&h->totalLen<=f->size()-14&&h->proto==47);
            if(!h||h->totalLen<24||h->totalLen>f->size()-14)return;
            EXPECT(h->src==(s.dir?c.endpoint:c.source)&&h->dst==(s.dir?c.source:c.endpoint));
            auto gre=p+20;size_t n=h->totalLen-20;uint32_t key=0;
            if(!rd16(gre+2)){
                EXPECT(vpn::greStart(gre,n,key,0)==n&&key==c.pair);
                EXPECT(s.dir&&h->ttl==253);++reply;return;
            }
            auto off=vpn::greStart(gre,n,key);EXPECT(off&&key==c.pair);
            if(!off||n<off+20)return;
            auto inner=Ipv4Hdr::parse(gre+off,n-off);EXPECT(inner&&inner->totalLen==n-off);
            if(!inner)return;
            if(inner->proto==47){
                ++request;
                EXPECT(!s.dir&&inner->src==c.endpoint&&inner->dst==c.source&&inner->ttl==255);
                EXPECT(vpn::greStart(gre+off+20,n-off-20,key,0)==n-off-20&&key==c.pair);
            }else{
                ++carried;type.insert(inner->proto);
                EXPECT(h->tos==inner->tos);
                if(inner->proto==89)EXPECT(inner->ttl==1);
            }
        };
    }
    void run(Ns d){EXPECT(e.runUntil(e.now()+d,250000));}
    void install(){
        EXPECT(c.valid()&&d.valid()&&c.matches(d));
        EXPECT(l.setTunnel(c).empty());EXPECT(r.setTunnel(d).empty());
        for(auto p:{&l,&r}){
            EXPECT(p->ifaces.size()==3&&!p->wirePort(2)&&p->pointToPoint(2));
            EXPECT(p->ipMtu(2)==unsigned(c.mtu)&&p->ifaces[2].gre>0);
            EXPECT(p->ports[2]->mac.isZero()&&p->ports[2]->link==nullptr);
            EXPECT(!p->tunnelFor(a.ip,b.ip));
            EXPECT(p->securityZone(2)==fw::VPN);
        }
    }
    void setup(char kind){
        for(auto p:{&l,&r}){
            bool left=p==&l;
            Router::Network all{ip("10.0.0.0"),ip("0.255.255.255"),0};
            p->routerId=ip(left?"1.1.1.1":"3.3.3.3");
            auto other=left?c.remote.ip:d.remote.ip;
            if(kind=='O'){
                p->ospfId=left?1:203;p->ospfNetworks.push_back(all);
                p->passiveOspf.insert(left?0:1);
                auto& f=p->ifaces[2];f.helloInterval=1;f.deadInterval=4;f.retransmit=1;
            }else if(kind=='D'){
                p->eigrpAs=101;p->eigrpNetworks.push_back(all);p->passiveEigrp.insert(left?0:1);
            }else if(kind=='R'){
                p->rip=true;p->ripNetworks.push_back(all);p->passiveRip.insert(left?0:1);
            }else if(kind=='B'){
                p->bgpAs=left?65001:65002;p->bgpKeep=3;p->bgpHold=9;
                p->bgpNetworks.insert({ip(left?"10.0.0.0":"10.0.3.0").v,maskBits(24)});
                p->bgpSetPeer(other,left?65002:65001);
            }else p->addStaticRoute(ip(left?"10.0.3.0":"10.0.0.0"),24,other);
            p->refreshRoutingLinks();
        }
    }
    int filter(Router& box,int i,bool inbound,int proto){
        Acl list;list.name="hold";list.extended=true;
        AclEntry row;row.srcWild=Ipv4(0xffffffff);row.proto=proto;row.permit=false;
        list.insert(row);row.permit=true;row.proto=0;list.insert(row);
        int k=box.storeAcl(list);EXPECT(k>=0);box.aclBind[{i,inbound}]=k;return k;
    }
    bool full(){
        auto it=l.neighbors.find({2,r.rid()});auto j=r.neighbors.find({2,l.rid()});
        return it!=l.neighbors.end()&&it->second.full()&&j!=r.neighbors.end()&&j->second.full();
    }
};
static void greRouting(char kind){
    GreLab s(kind=='B'?0:37);
    s.install();s.setup(kind);s.run(7*SEC);
    auto& l=s.l;auto& r=s.r;auto& a=s.a;auto& b=s.b;
    auto& state=l.tunnels.at(1).state;
    EXPECT(l.online(2)&&r.online(2)&&state.ready);
    EXPECT(s.request==7&&s.reply==7&&state.probes==7&&state.returned==7&&state.missed==0);
    EXPECT(r.tunnels.at(42).state.reflected==7&&!r.tunnels.at(42).state.probes);
    EXPECT(l.direct(s.c.remote.ip)==2&&l.sourceFor(b.ip)==s.c.local.ip);
    EXPECT(r.direct(s.c.local.ip)==2&&r.sourceFor(a.ip)==s.d.local.ip);
    Route route;
    EXPECT(!s.m.lookup(a.ip,route)&&!s.m.lookup(b.ip,route));
    EXPECT(l.lookup(b.ip,route)&&route.nextHop==s.c.remote.ip&&(kind=='S'||route.origin==kind));
    EXPECT(r.lookup(a.ip,route)&&route.nextHop==s.c.local.ip&&(kind=='S'||route.origin==kind));
    if(kind=='O')EXPECT(s.full()&&s.type.count(89));
    if(kind=='R')EXPECT(s.type.count(17));
    if(kind=='D')EXPECT(s.type.count(88));
    if(kind=='B')EXPECT(s.type.count(6)&&l.bgpPeers.at(s.c.remote.ip).session.state==bgp::Established);
    EXPECT(s.reaches(a,b.ip)&&s.reaches(b,a.ip));
    EXPECT(s.type.count(PROTO_ICMP)&&s.carried>=4);
    EXPECT(l.ifaces[2].arp.empty()&&r.ifaces[2].arp.empty());
    EXPECT(l.ports[2]->txFrames&&r.ports[2]->rxBytes&&l.ports[2]->txBytes==r.ports[2]->rxBytes);
    // Outer access lists see IP protocol 47. The inside list only sees
    // ICMP Echo and does not interfere with OSPF/BGP or the keepalives.
    auto ix=s.filter(l,2,false,PROTO_ICMP);
    EXPECT(!s.reaches(a,b.ip)&&l.acls[ix].entries[0].hits==1);
    l.removeAcl(ix);ix=s.filter(r,2,true,PROTO_ICMP);
    EXPECT(!s.reaches(a,b.ip)&&r.acls[ix].entries[0].hits==1);
    r.removeAcl(ix);EXPECT(s.reaches(a,b.ip));
    EXPECT(state.returned==state.probes);
    std::cout<<"Point-to-point GRE "<<kind<<" inner "<<s.carried<<" probes "<<state.returned<<"\n";
}
static void greLiveness(){
    GreLab s;s.install();s.setup('O');s.run(5*SEC);
    auto& t=s.l.tunnels.at(1);
    EXPECT(s.full()&&t.state.probes==5);
    int ix=s.filter(s.m,1,true,47);
    // A working provider-facing Ethernet link with a silent one-way loss.
    // 5.001, 6.001 and 7.001 s probes fail. Test the exact expiry at 8.001.
    s.run(353*MS);s.l.refreshRoutingLinks(); // must not postpone the deadline
    s.run(2648*MS-1);
    EXPECT(s.l.online(1)&&s.l.online(2)&&!t.state.keepDown);
    EXPECT(t.state.probes==8&&t.state.missed==3&&!t.state.lineFailures);
    s.run(1);
    EXPECT(!s.l.online(2)&&t.state.keepDown&&t.state.lineFailures==1);
    EXPECT(t.state.probes==9&&s.m.acls[ix].entries[0].hits>=3);
    s.run(3*MS);
    EXPECT(!s.full()&&s.l.neighbors.empty()&&!s.l.sourceFor(s.b.ip).v);
    EXPECT(s.r.online(2)); // unilateral keepalive
    EXPECT(!s.reaches(s.a,s.b.ip));
    s.m.removeAcl(ix);s.run(500*MS);
    EXPECT(s.l.online(2)&&!t.state.keepDown&&!t.state.missed);
    EXPECT(t.state.returned==6&&t.state.lastReturn>9*SEC&&t.state.lastReturn<9*SEC+3*MS);
    s.run(5*SEC);EXPECT(s.full()&&s.reaches(s.a,s.b.ip));
    // Both sides continue sending probes when the line protocol is down.
    s.cables[1]->observe={};
    Cli cli;setupRouterCli(cli,s.r);cli.execute("en");cli.execute("conf t");
    EXPECT(cli.execute("interface Tu42").empty());EXPECT(cli.execute("keepalive 1 2").empty());
    EXPECT(s.r.tunnels.at(42).cfg.keepalive==1);s.run(4*SEC);
    ix=s.filter(s.m,0,true,47);
    s.run(6*SEC);EXPECT(!s.l.online(2)&&!s.r.online(2));
    EXPECT(s.r.tunnels.at(42).state.keepDown&&t.state.lineFailures==2);
    s.m.removeAcl(ix);s.run(6*SEC);EXPECT(s.l.online(2)&&s.r.online(2)&&s.full());
    EXPECT(s.reaches(s.a,s.b.ip));
    EXPECT(cli.execute("no keepalive").empty()&&!s.r.tunnels.at(42).cfg.keepalive);
    // A GRE header with no pending request cannot bring a disabled line up.
    auto bad=vpn::gre({},s.c.pair,0);
    auto before=t.state.returned;
    s.run(3*MS);
    EXPECT(s.l.greResponse(t,bad.data(),bad.size())&&t.state.returned==before);
    EXPECT(cli.execute("shutdown").empty());s.run(5*SEC);
    EXPECT(!s.l.online(2)&&!s.r.online(2));
    EXPECT(cli.execute("no shutdown").empty());s.run(5*SEC);
    EXPECT(s.full());
    s.run(2*SEC); // wait for MinLSInterval after the GRE link returned
    EXPECT(s.full()&&s.reaches(s.b,s.a.ip));
}
static void greProtection(){
    GreLab s(0,0);s.install();s.setup('S');s.run(SEC);
    auto& l=s.l;auto& state=l.tunnels.at(1).state;
    s.r.ports[2]->up=false;s.run(5*SEC);
    EXPECT(!s.request&&!s.reply&&l.online(2)&&!s.r.online(2));
    EXPECT(!s.reaches(s.a,s.b.ip));
    s.r.ports[2]->up=true;s.run(2*SEC);
    EXPECT(s.reaches(s.a,s.b.ip));
    l.staticRoutes.front().nextHop=s.c.remote.ip;
    l.addStaticRoute(Ipv4(),0,s.m.ifaces[0].ip);
    EXPECT(l.tunnelPath(s.c)==Router::Underlay::Recursive);
    unsigned packets=s.carried;EXPECT(!s.reaches(s.a,s.b.ip)&&packets==s.carried);
    s.run(2*SEC);
    EXPECT(!l.online(2)&&state.recursive==1&&state.retryAt>s.e.now());
    l.staticRoutes.front().nextHop=s.m.ifaces[0].ip;
    EXPECT(l.tunnelOnline(s.c));
    if(state.retryAt>s.e.now()){
        s.run(state.retryAt-s.e.now()-1);EXPECT(!l.online(2));
        s.run(1);EXPECT(l.online(2)&&state.issue.empty());
    }
    EXPECT(s.reaches(s.a,s.b.ip));
    l.ports[1]->up=false;l.refreshRoutingLinks();s.run(MS);
    EXPECT(!l.online(1)&&!l.online(2)&&!l.tunnelOnline(s.c)&&!l.isOwnAddress(s.c.local.ip));
    l.ports[1]->up=true;l.refreshRoutingLinks();s.run(10*MS);
    EXPECT(l.online(2)&&s.reaches(s.b,s.a.ip));
}
static void greCli(){
    GreLab s;
    auto& l=s.l;
    Cli cli;setupRouterCli(cli,l);cli.execute("en");cli.execute("conf t");
    std::string first="tunnel 1 routed-gre 192.0.2.1 198.51.100.2 ";
    EXPECT(!cli.execute(first+"10.55.0.10/31 10.55.0.10/31 37").empty());
    EXPECT(!cli.execute(first+"10.55.0.10/30 10.55.0.11/30 37").empty());
    EXPECT(!cli.execute(first+"10.55.0.10/31 10.55.0.11/32 37").empty());
    EXPECT(!cli.execute(first+"10.0.0.10/31 10.0.0.11/31 37").empty());
    EXPECT(l.ports.size()==2&&l.tunnels.empty());
    EXPECT(cli.execute(first+"10.55.0.10/31 10.55.0.11/31 37").empty());
    EXPECT(cli.execute("tunnel 1 dscp af41").empty());
    EXPECT(!cli.execute("tunnel 1 dscp 64").empty());
    EXPECT(cli.execute("interface Tunnel1").empty());
    EXPECT(cli.execute("ip ospf cost 31").empty());
    EXPECT(!cli.execute("ip address 10.22.1.1 255.255.255.0").empty());
    EXPECT(!cli.execute("no ip address").empty());
    EXPECT(!cli.execute("keepalive 1 256").empty());
    EXPECT(cli.execute("keepalive 2 4").empty());
    EXPECT(cli.execute("ip mtu 1313").empty());EXPECT(cli.execute("shutdown").empty());
    auto text=routerConfig(l);
    EXPECT(text.find("tunnel 1 dscp af41")!=std::string::npos);
    EXPECT(text.find("keepalive 2 4")!=std::string::npos);
    EXPECT(l.tunnels.at(1).cfg.dscp==34&&l.tunnels.at(1).cfg.retries==4);
    auto check=[&](){
        Router copy;s.router(copy,"0.0.0.0","0.0.0.0");
        Cli back;setupRouterCli(back,copy);back.execute("en");back.execute("conf t");
        std::istringstream input(routerConfig(l));std::string line;
        while(getline(input,line))EXPECT(back.execute(line).empty());
        EXPECT(routerConfig(copy)==routerConfig(l));
        EXPECT(copy.ports.size()==3&&!copy.ports[2]->up&&copy.ipMtu(2)==1313);
        EXPECT(copy.ifaces[2].cost==31&&copy.ifaces[2].ip==l.ifaces[2].ip);
        s.e.cancel(&copy);
    };
    check();
    EXPECT(cli.execute("end").empty());
    EXPECT(cli.execute("show tunnels").find("GRE point-to-point  down")!=std::string::npos);
    cli.execute("conf t");EXPECT(cli.mode==Cli::Mode::Config);
    EXPECT(cli.execute("no tunnel 1").empty());
    EXPECT(!l.ifaces[2].ip.v&&!l.online(2)&&l.tunnels.empty());check();
    EXPECT(l.setTunnel(s.c).empty());s.run(SEC);
    EXPECT(l.ports.size()==3&&l.online(2)&&l.ifaces[2].ip==s.c.local.ip);
}
// A dual-stack pair must form independent IPv4 and IPv6 adjacencies over
// the same IPv4-only carrier. No IPv6 neighbor cache is used on GRE.
static void greV6(bool small){
    using A=v6::Address;
    GreLab s(721);
    s.cables[1]->observe={};
    if(small)s.c.mtu=s.d.mtu=760;
    auto& l=s.l;auto& r=s.r;
    v6::Stack left(s.a,s.e),right(s.b,s.e),x(l,s.e),y(r,s.e);
    auto address=[](const char* text){return A::parse(text).value();};
    auto manual=[&](const char* addr,int bits=64,const char* gw=nullptr){
        v6::Config cfg;cfg.mode=v6::Manual;cfg.ip=address(addr);cfg.prefix=bits;
        if(gw)cfg.gateway=address(gw);
        return cfg;
    };
    int fragments=0,all=0,dad=0;
    std::set<int> ospf;
    s.cables[1]->observe=[&](const FrameSight& s){
        const auto f=s.frame;auto p=f->data()+14;
        EXPECT(rd16(p-2)!=ETH_IPV6);
        if(rd16(p-2)!=ETH_IPV4)return;
        auto h=Ipv4Hdr::parse(p,f->size()-14);EXPECT(h&&h->proto==47);
        if(!h||h->totalLen<24||h->totalLen>f->size()-14)return;
        if(ip4::fragmented(*h)){
            EXPECT(!(h->flagsFrag&ip4::df)&&h->totalLen<=788);++fragments;return;
        }
        auto g=p+20;size_t n=h->totalLen-20;uint32_t key=0;
        if(rd16(g+2)!=ETH_IPV6)return;
        auto off=vpn::greStart(g,n,key,ETH_IPV6);
        EXPECT(off==8&&key==721);
        if(!off||n<off+40)return;
        auto v=v6::Header::parse(g+off,n-off);EXPECT(v&&v->length+40u==n-off);
        if(!v)return;
        ++all;auto b=g+off+40;
        EXPECT(h->tos==v->traffic);
        if(v->next==89){
            EXPECT(v->hops==1&&v->src.local()&&v6::o6::packetOk(*v,b,v->length));
            ospf.insert(b[1]);
        }
        if(v->next==58&&v->length>=8&&b[0]==135){
            ++dad;
            // Enhanced DAD adds a six-octet Nonce even on a point-to-point
            // tunnel. There must still be no source link-layer option.
            EXPECT(v->src.empty()&&v->length==32&&b[24]==14&&b[25]==1&&
                   (rd16(b+26)||rd32(b+28))&&!v->sum(b,v->length));
        }
    };
    s.install();s.setup('O');
    left.configure(0,manual("2001:db8:1::a",64,"2001:db8:1::1"));
    right.configure(0,manual("2001:db8:2::b",64,"2001:db8:2::1"));
    x.configure(0,manual("2001:db8:1::1"));y.configure(1,manual("2001:db8:2::1"));
    for(auto p:{&x,&y}){
        EXPECT(p->routing().start(99,p==&x?1:2));
        v6::Ospf6::Config cfg;cfg.hello=1;cfg.dead=4;cfg.retry=1;
        cfg.passive=true;EXPECT(p->routing().configure(p==&x?0:1,cfg));
    }
    // Bring up the office LSAs first. With two initially empty databases
    // an immediate DD exchange legitimately needs no Link State Request.
    s.run(2*SEC);
    x.configure(2,manual("2001:db8:55::10",127));y.configure(2,manual("2001:db8:55::11",127));
    for(auto p:{&x,&y}){
        v6::Ospf6::Config cfg;cfg.hello=1;cfg.dead=4;cfg.retry=1;
        EXPECT(!p->routing().database.empty());
        EXPECT(p->routing().configure(2,cfg));
    }
    s.run(8*SEC);
    auto& a=x.ports.at(2);auto& b=y.ports.at(2);
    EXPECT(a.link()==address("fe80::a37:a")&&b.link()==address("fe80::a37:b"));
    EXPECT(a.mtu==(small?1280u:1390u)&&a.mtu==b.mtu);
    EXPECT(a.cache.empty()&&b.cache.empty()&&dad==4);
    EXPECT(x.routing().full()==1&&y.routing().full()==1);
    EXPECT(s.full());
    EXPECT(x.routing().lines.at(2).cfg.point);
    for(int k=1;k<=5;++k){
        if(!ospf.count(k))std::cerr<<"Missing GRE OSPFv3 type "<<k<<"\n";
        EXPECT(ospf.count(k));
    }
    auto dst=address("2001:db8:2::b");
    auto route=x.lookup(dst);EXPECT(route&&route->port==2&&route->gateway==b.link()&&route->origin=='O');
    EXPECT(s.reaches(s.a,s.b.ip));
    EXPECT(left.run(dst,-1,false,64,1232));s.run(SEC);
    EXPECT(left.ping.success&&!left.fragmented);
    EXPECT((small?fragments>=4:fragments==0)&&l.tunnels.at(1).state.outerSplits==unsigned(small));
    EXPECT(l.tunnels.at(1).state.received6>0&&r.tunnels.at(42).state.sent6>0);
    EXPECT(left.run(dst,-1,false,64,1400));s.run(SEC);
    EXPECT(!left.ping.success&&x.tooBig==1&&left.pathMtu(0,dst)==a.mtu);
    EXPECT(left.run(dst,-1,false,64,1400));s.run(SEC);
    EXPECT(right.reassembled==1&&left.fragmented==1);
    // The remote sender can itself receive a PTB on the first large
    // echo reply. Its own PMTU cache is independent.
    if(!left.ping.success){s.run(3*SEC);EXPECT(left.run(dst,-1,false,64,1400));s.run(SEC);}
    EXPECT(left.ping.success);
    auto ix=s.filter(s.m,0,true,47);s.run(6*SEC);
    EXPECT(!l.online(2)&&!a.online&&!x.lookup(dst)&&!s.full());
    s.m.removeAcl(ix);s.run(10*SEC);
    EXPECT(s.full()&&a.online&&x.lookup(dst)&&a.cache.empty()&&b.cache.empty());
    EXPECT(left.run(dst));s.run(SEC);EXPECT(left.ping.success);
    l.clearTunnel(1);s.run(SEC);
    EXPECT(!l.online(2)&&!a.online&&!x.lookup(dst));
    std::cout<<"IPv6 GRE "<<(small?760:1390)<<" unfragmented "<<all<<" outer fragments "<<fragments<<"\n";
}
static void greTrafficClass(){
    GreLab s(0,0);s.cables[1]->observe={};s.install();s.run(SEC);
    auto& t=s.r.tunnels.at(42);
    v6::Header h{v6::Address::parse("2001:db8:41::1").value(),v6::Address::parse("2001:db8:42::1").value()};
    h.label=0x5bad0;h.traffic=uint8_t(46*4+2);
    auto wire=h.packet({128,0,0,0,0,1,0,17});
    int count=0;
    s.r.receive6=[&](int i,const uint8_t* p,size_t n,Mac src){
        auto v=v6::Header::parse(p,n);EXPECT(v&&i==2&&src.isZero());
        if(v)EXPECT(v->traffic==(count?187:186)&&v->label==h.label&&!v->sum(p+40,v->length));
        ++count;
    };
    uint8_t tos=0;
    s.cables[1]->observe=[&](const FrameSight& view){
        auto p=view.frame->data()+14;
        if(rd16(p-2)==ETH_IPV4&&p[9]==47)tos=p[1];
    };
    s.l.ethSend(2,{},ETH_IPV6,wire.data(),wire.size());s.run(SEC);
    EXPECT(count==1&&tos==186);
    s.r.gre6In(t,wire.data(),wire.size(),ecn::Ce);
    EXPECT(count==2&&t.state.ecnRelayed==1);
    ecn::set6(wire.data(),ecn::NotEct);
    s.r.gre6In(t,wire.data(),wire.size(),ecn::Ce);
    EXPECT(count==2&&t.state.ecnRejected==1);
}
