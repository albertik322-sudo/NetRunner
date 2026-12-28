// RFC 3442 routes and the IPv4 DHCP client on router ports.
static void classlessOptions(){
    using Rows=DhcpRoute::List;
    const auto gateway=ip("192.0.2.1");
    auto addr=ip("192.0.2.17");
    std::vector<uint8_t> sample{0,192,0,2,1,25,129,210,177,132,192,0,2,3,24,10,12,16,0,0,0,0};
    Rows examples{{{},0,gateway},{ip("129.210.177.128"),25,ip("192.0.2.3")},{ip("10.12.16.0"),24,{}}};
    EXPECT(DhcpRoute::decode(sample)==examples);
    EXPECT(DhcpRoute::hex(examples)=="00c00002011981d2b180c0000203180a0c1000000000");
    EXPECT(DhcpRoute::unhex("00C0.0002.011981D2B180C0000203180a0C1000000000")==examples);
    EXPECT(!DhcpRoute::unhex("00C0.0002.011"));
    EXPECT(!DhcpRoute::decode({33,0,0,0,0,0,0,0,0}));
    // Fragment the value at every octet, including the middle of a next hop.
    for(size_t split=1;split<sample.size();++split){
        auto msg=request(1,1,DHCP_REQUEST);
        msg.addOpt(121,{sample.begin(),sample.begin()+split});
        msg.addOpt(55,{121,3,6});
        msg.addOpt(121,{sample.begin()+split,sample.end()});
        std::vector<uint8_t> raw;msg.write(raw);auto again=DhcpPkt::parse(raw.data(),raw.size());
        EXPECT(again&&again->routes()==examples);
    }
    Rows many;
    for(int bits=0;bits<=32;++bits){
        Rows one{{Ipv4(0x83234567u&maskBits(bits)),bits,gateway}};
        auto bytes=DhcpRoute::encode(one);
        EXPECT(bytes.size()==size_t(5+(bits+7)/8));
        EXPECT(DhcpRoute::decode(bytes)==one);
        while(!bytes.empty()){bytes.pop_back();EXPECT(!DhcpRoute::decode(bytes));}
        many.push_back(one.front());
    }
    for(int i=1;i<=29;++i)many.push_back({Ipv4(0x0ade0000u+i),32,gateway});
    DhcpServer server;server.serverIp=gateway;server.mask=Ipv4(maskBits(24));server.gateway=gateway;
    server.poolStart=ip("192.0.2.2");server.poolEnd=ip("192.0.2.254");server.routes=many;
    auto msg=request(1,1,DHCP_DISCOVER);
    auto old=server.makeReply(msg,DHCP_OFFER,addr);
    EXPECT(old.number(3)==gateway.v&&!old.option(121));
    msg.addOpt(55,{1,121,3});msg.addOpt(82,{1,1,4,2,1,1});
    auto modern=server.makeReply(msg,DHCP_OFFER,addr);
    EXPECT(!modern.option(3)&&modern.routes()==many&&modern.option(121)->size()==255&&modern.options.back().first==82);
    std::vector<uint8_t> bytes;modern.write(bytes);auto copy=DhcpPkt::parse(bytes.data(),bytes.size());
    EXPECT(copy&&copy->routes()==many);
    // Option 121 supersedes option 3 even when it supplies no default.
    server.routes={{ip("10.64.0.0"),13,ip("192.0.2.3")}};
    EXPECT(server.reserved(ip("192.0.2.3"))&&server.availableCount(0)==252);
    Ns now=SEC;DhcpClient client;client.chaddr=mac(9);client.now=[&]{return now;};
    DhcpPkt last;client.send=[&](const DhcpPkt& m){last=m;};client.start();
    EXPECT(last.asksFor(121)&&last.asksFor(3)&&last.option(57)&&rd16(last.option(57)->data())==1500);
    auto params=last.option(55);
    EXPECT(params&&std::find(params->begin(),params->end(),121)<std::find(params->begin(),params->end(),3));
    client.handle(server.makeReply(last,DHCP_OFFER,addr),client.chaddr);
    auto ack=server.makeReply(last,DHCP_ACK,addr);ack.addOptIp(3,gateway);
    client.handle(ack,client.chaddr);EXPECT(client.usable()&&!client.pendingGateway.v&&client.routes==server.routes);
    const auto expiry=client.leaseExpiry;now+=SEC;
    client.renew();auto bad=server.makeReply(last,DHCP_ACK,addr);bad.addOpt(121,{1});
    client.handle(bad,client.chaddr);EXPECT(client.state==DhcpClient::State::Renewing&&client.leaseExpiry==expiry);
    EXPECT(client.routes==server.routes);
    server.routes=examples;
    client.handle(server.makeReply(last,DHCP_ACK,addr),client.chaddr);
    EXPECT(client.usable()&&client.pendingGateway==gateway&&client.routes==examples&&client.leaseExpiry>expiry);
}
static void wanLease(bool tagged){
    Engine e;Router isp,home;Host pc,site;Cli provider,cli;
    pc.eng=site.eng=home.eng=isp.eng=&e;
    for(auto r:{&home,&isp}){
        r->addIface("Gi0/0");r->addIface("Gi0/1");
        if(tagged){EXPECT(r->addSub(0,"Gi0/0.55")==2);r->ifaces[2].vlan=55;}
    }
    int i=tagged?2:0;
    for(int k=0;k<int(isp.ports.size());++k){
        isp.ports[k]->mac=mac(10+k);home.ports[k]->mac=mac(20+k);
    }
    isp.ports[i]->mac=mac(10);home.ports[i]->mac=mac(20);
    pc.nic().mac=mac(1);site.nic().mac=mac(2);
    auto lan=connect(&pc.nic(),home.ports[1].get());
    auto wire=connect(home.ports[0].get(),isp.ports[0].get());
    auto far=connect(isp.ports[1].get(),&site.nic());
    pc.ip=ip("10.10.0.2");pc.gateway=ip("10.10.0.1");
    home.setIp(1,pc.gateway,24);
    site.ip=ip("203.0.113.8");site.gateway=ip("203.0.113.1");site.wireStacks();
    isp.setIp(i,ip("192.0.2.1"),24);isp.setIp(1,site.gateway,24);
    setupRouterCli(provider,isp);setupRouterCli(cli,home);
    configure(provider,"ip dhcp pool WAN\nnetwork 192.0.2.0 255.255.255.0\ndefault-router 192.0.2.1\ndns-server 203.0.113.8\noption 121 hex 18CB0071C0000201\nlease 0 0 1\nend");
    auto& pool=isp.pools.at("WAN");
    EXPECT(pool.routes.size()==1);
    auto checkTime=[&](Ns dt){EXPECT(e.runUntil(e.now()+dt,50000));};
    auto reach=[&]{
        auto id=pc.nextIdent;
        pc.ping(site.ip,1);checkTime(250*MS);
        return pc.pings.at(id).received;
    };
    int discover=0,probes=0,acks=0,unicast=0,broadcast=0,releases=0;
    auto gateway=isp.ifaces[i].ip;
    bool outside=false;
    wire->observe=[&](const FrameSight& s){
        const auto* p=s.frame->data()+14;
        if(tagged){
            EXPECT(rd16(p-2)==ETH_VLAN&&(rd16(p)&4095)==55);
            p+=4;
        }
        auto n=s.frame->size()-(p-s.frame->data());
        if(rd16(p-2)==ETH_ARP){
            auto a=ArpPkt::parse(p,n);if(a&&a->op==1&&!a->spa.v)++probes;
            return;
        }
        auto h=Ipv4Hdr::parse(p,n);
        if(!h)return;
        if(h->proto==PROTO_ICMP&&p[20]==8){outside=true;EXPECT(h->src==home.ifaces[i].ip);}
        if(h->proto!=PROTO_UDP||n<28)return;
        auto d=DhcpPkt::parse(p+28,h->totalLen-28);EXPECT(d);
        EXPECT(rd16(p+26)&&!udpChecksum(h->src,h->dst,p+20,h->totalLen-20));
        if(!d)return;
        if(d->msgType()==DHCP_DISCOVER){++discover;EXPECT(h->dst.isLimitedBroadcast()&&!h->src.v&&d->asksFor(121));}
        if(d->msgType()==DHCP_ACK){
            ++acks;
            if(!isp.pools.empty()&&!pool.routes.empty())EXPECT(!d->option(3)&&d->routes()==pool.routes);
        }
        if(d->msgType()==DHCP_REQUEST&&d->ciaddr.v){
            EXPECT(h->src==d->ciaddr);
            if(h->dst==gateway)++unicast;
            if(h->dst.isLimitedBroadcast())++broadcast;
        }
        if(d->msgType()==DHCP_RELEASE){++releases;EXPECT(h->dst==gateway&&d->ciaddr==h->src);}
    };
    const auto port=home.ports[i]->name;
    configure(cli,("int Gi0/1\nip nat inside\nexit\nint "+port+"\nip address dhcp\nip nat outside\nexit\n"
        "access-list 1 permit 10.10.0.0 0.0.0.255\nip nat inside source list 1 interface "+port+" overload\nend").c_str());
    EXPECT(home.wan.count(i));if(!home.wan.count(i))return;
    auto& client=home.wan.at(i).client;
    auto config=routerConfig(home);EXPECT(config.find("ip address dhcp")!=std::string::npos);
    checkTime(SEC);
    EXPECT(acks==1&&discover==1&&!home.ifaces[i].ip.v&&client.state==DhcpClient::State::Probing);
    EXPECT(!reach());Route rt;EXPECT(!home.lookup(site.ip,rt));
    checkTime(7*SEC);
    EXPECT(client.usable()&&home.ifaces[i].ip==ip("192.0.2.2")&&client.pendingDns==site.ip);
    EXPECT(home.nat.insideGlobal==home.ifaces[i].ip&&probes==3);
    EXPECT(!home.lookup(ip("198.51.100.4"),rt));
    EXPECT(home.lookup(site.ip,rt)&&rt.nextHop==gateway&&rt.origin=='H'&&rt.distance==254&&rt.ifIndex==i);
    EXPECT(reach()&&outside);EXPECT(routerConfig(home)==config);
    EXPECT(cli.execute("show dhcp lease").find("BOUND")!=std::string::npos);
    EXPECT(cli.execute("show ip route").find("203.0.113.0/24 [254/0]")!=std::string::npos);
    auto first=client.leaseExpiry;
    pool.routes={{{},0,gateway},{ip("198.51.100.0"),24,{}}};
    checkTime(24*SEC);
    EXPECT(client.leaseExpiry>first&&unicast==1&&acks==2&&probes==3);
    EXPECT(home.lookup(site.ip,rt)&&rt.prefixLen()==0&&rt.distance==254&&rt.nextHop==gateway);
    EXPECT(home.lookup(ip("198.51.100.4"),rt)&&rt.connected&&rt.ifIndex==i&&rt.prefixLen()==24);
    home.addStaticRoute({},0,pc.ip,90);
    EXPECT(home.lookup(site.ip,rt)&&rt.nextHop==pc.ip&&rt.distance==90);
    configure(cli,("int "+port+"\nip dhcp client default-router distance 50\nend").c_str());
    EXPECT(home.lookup(site.ip,rt)&&rt.distance==50&&rt.nextHop==gateway);
    EXPECT(acks==2&&reach());
    auto saved=routerConfig(home);EXPECT(saved.find("default-router distance 50")!=std::string::npos);
    EXPECT(saved.find("ip address 192.0.2.2")==std::string::npos);
    Router copy;copy.addIface("Gi0/0");copy.addIface("Gi0/1");Cli restored;setupRouterCli(restored,copy);
    configure(restored,saved.c_str());EXPECT(copy.wan.count(i)&&routerConfig(copy)==saved);
    // Release even from a cold neighbor cache. A new transaction follows
    // only after explicit renewal or the next physical reconnect.
    home.ifaces[i].arp.clear();
    EXPECT(cli.execute("release dhcp "+port).empty());
    checkTime(500*MS);
    EXPECT(releases==1&&pool.leases.empty()&&!home.nat.insideGlobal.v&&home.nat.table.empty());
    EXPECT(!home.ifaces[i].ip.v&&home.lookup(site.ip,rt)&&rt.nextHop==pc.ip);
    pool.routes.clear();home.staticRoutes.clear();
    EXPECT(cli.execute("renew dhcp "+port).empty());checkTime(8*SEC);
    EXPECT(client.usable()&&home.lookup(site.ip,rt)&&!rt.net.v&&rt.nextHop==gateway&&rt.distance==50);
    EXPECT(reach());
    wire->signal=false;home.carrierChange();EXPECT(!home.ifaces[i].ip.v&&!home.lookup(site.ip,rt));
    EXPECT(!home.nat.insideGlobal.v&&home.nat.table.empty());
    wire->signal=true;home.carrierChange();checkTime(8*SEC);
    EXPECT(reach()&&discover==3);
    auto lostAt=client.leaseExpiry;
    isp.pools.clear();checkTime(lostAt-e.now()-MS);
    EXPECT(home.lookup(site.ip,rt)&&client.state==DhcpClient::State::Rebinding&&broadcast==1&&unicast==2);
    checkTime(2*MS);
    EXPECT(!home.lookup(site.ip,rt)&&!home.ifaces[i].ip.v&&home.nat.table.empty()&&discover==4);
    configure(cli,("int "+port+"\nip address 192.0.2.9 255.255.255.0\nend").c_str());
    checkTime(90*SEC);EXPECT(!home.wan.count(i)&&discover==4&&home.ifaces[i].ip==ip("192.0.2.9"));
}

static void classlessHostRouting(){
    Engine e;Router gateway;Host pc,local,far;Cli cli;
    gateway.eng=pc.eng=local.eng=far.eng=&e;
    pc.nic().mac=mac(1);pc.addAdapter()->mac=mac(2);
    pc.ip=ip("10.2.0.2");pc.gateway=ip("10.2.0.1");
    local.nic().mac=mac(3);local.ip=pc.gateway;local.wireStacks();
    far.ip=ip("198.51.100.10");far.gateway=ip("198.51.100.1");far.nic().mac=mac(4);far.wireStacks();
    gateway.addIface("Gi0/0");gateway.addIface("Gi0/1");
    gateway.ports[0]->mac=mac(5);gateway.ports[1]->mac=mac(6);
    gateway.setIp(0,ip("192.0.2.1"),24);gateway.setIp(1,far.gateway,24);
    auto a=connect(&pc.nic(),&local.nic());auto b=connect(&pc.nic(1),gateway.ports[0].get());
    auto c=connect(&far.nic(),gateway.ports[1].get());
    setupRouterCli(cli,gateway);
    configure(cli,"ip dhcp pool REMOTE\nnetwork 192.0.2.0 255.255.255.0\ndefault-router 192.0.2.1\noption 121 hex 19c6336400c0000201\nend");
    auto& pool=gateway.pools.at("REMOTE");
    auto& extra=pc.adapter(1);
    EXPECT(hostCommand(pc,"ipconfig /renew eth1").empty());
    EXPECT(e.runUntil(8*SEC,5000));
    EXPECT(extra.ip==ip("192.0.2.2")&&!extra.gateway.v);
    EXPECT(pc.egress(far.ip)==1&&pc.egress(ip("198.51.100.128"))==0);
    EXPECT(pc.egress(local.ip)==0&&pc.egress(far.ip,pc.ip)==0);
    EXPECT(pc.sourceFor(far.ip)==extra.ip&&pc.peerAddress(far)==far.ip);
    EXPECT(hostCommand(pc,"route get 198.51.100.10").find("192.0.2.1 dev eth1 src 192.0.2.2")!=std::string::npos);
    EXPECT(hostCommand(pc,"route print").find("198.51.100.0/25   192.0.2.1   DHCP   eth1")!=std::string::npos);
    int replies=0;
    c->observe=[&](const FrameSight& s){
        auto* p=s.frame->data()+14;
        if(rd16(p-2)!=ETH_IPV4)return;
        auto h=Ipv4Hdr::parse(p,s.frame->size()-14);
        if(h&&h->proto==PROTO_ICMP&&p[20]==8){EXPECT(h->src==extra.ip&&h->ttl==127);++replies;}
    };
    auto id=pc.nextIdent;
    pc.ping(far.ip,1);EXPECT(e.runUntil(9*SEC,5000));
    EXPECT(replies==1&&pc.pings.at(id).received==1);
    // Option 121 disappears. Option 3 can again supply a default, subject to
    // both ports' metrics. There must be no residual route to the test site.
    pool.routes.clear();EXPECT(hostCommand(pc,"ipconfig /renew eth1").empty());
    EXPECT(e.runUntil(10*SEC,5000));
    EXPECT(extra.gateway==gateway.ifaces[0].ip&&pc.egress(far.ip)==0);
    extra.metric=1;EXPECT(pc.egress(far.ip)==1);
    EXPECT(hostCommand(pc,"route print").find("198.51.100.0/25")==std::string::npos);
    pool.routes={{ip("198.51.100.0"),24,{}},{ip("198.51.100.10"),32,ip("192.0.2.1")}};
    EXPECT(hostCommand(pc,"ipconfig /renew eth1").empty());EXPECT(e.runUntil(11*SEC,5000));
    EXPECT(pc.egress(ip("203.0.113.11"))==0);
    EXPECT(hostCommand(pc,"route get 198.51.100.11").find("напрямую dev eth1")!=std::string::npos);
    EXPECT(extra.route(far.ip).first==32&&extra.route(far.ip).second==gateway.ifaces[0].ip);
    EXPECT(pc.dhcpRelease(1)&&pc.egress(far.ip)==0);EXPECT(e.runUntil(12*SEC,5000));
    EXPECT(pool.leases.empty());
}

static void wanConflicts(){
    Engine e;SwitchL2 sw;Router provider,edge;Host printer;Cli cli,wan;
    printer.eng=provider.eng=edge.eng=&e;
    provider.addIface("Gi0/0");edge.addIface("Gi0/0");edge.addIface("Gi0/1");
    provider.setIp(0,ip("10.4.0.1"),24);printer.ip=ip("10.4.0.2");printer.wireStacks();
    std::vector<std::unique_ptr<Link>> cables;int k=0;
    for(auto p:{provider.ports[0].get(),edge.ports[0].get(),&printer.nic()}){
        p->mac=mac(++k);
        auto s=sw.addSwitchPort("Fa0/"+std::to_string(k));s->mac=mac(100+k);cables.push_back(connect(p,s));
    }
    sw.boot(e);setupRouterCli(cli,provider);setupRouterCli(wan,edge);
    configure(cli,"ip dhcp pool ISP\nnetwork 10.4.0.0 255.255.255.0\ndefault-router 10.4.0.1\nend");
    configure(wan,"int Gi0/0\nip address dhcp\nend");
    auto& pool=provider.pools.at("ISP");auto& lease=edge.wan.at(0);
    EXPECT(e.runUntil(2*SEC,5000));
    EXPECT(pool.conflicts.count(printer.ip.v)&&lease.client.state==DhcpClient::State::Declined);
    EXPECT(!edge.ifaces[0].ip.v&&lease.routes.empty());
    EXPECT(e.runUntil(19*SEC,5000));EXPECT(edge.ifaces[0].ip==ip("10.4.0.3")&&lease.client.usable());
    // An unsolicited duplicate announcement is defended once. The second
    // one in ten seconds makes the WAN give up its address.
    ArpPkt arp;arp.op=ArpPkt::REQUEST;arp.sha=printer.nic().mac;arp.spa=arp.tpa=edge.ifaces[0].ip;
    EXPECT(edge.wanConflict(0,arp)&&lease.client.usable());
    EXPECT(edge.wanConflict(0,arp)&&!lease.client.usable()&&!edge.ifaces[0].ip.v);
    EXPECT(e.runUntil(20*SEC,5000));EXPECT(pool.conflicts.count(arp.spa.v));
    edge.setIp(1,ip("10.4.0.129"),26);
    EXPECT(e.runUntil(30*SEC,5000));
    EXPECT(!edge.ifaces[0].ip.v&&!lease.issue.empty()&&edge.showLeases().find("Gi0/1")!=std::string::npos);
    edge.setIp(1,ip("10.5.0.1"),24);
    EXPECT(edge.leaseAction(0,true));EXPECT(e.runUntil(38*SEC,10000));
    EXPECT(lease.client.usable()&&lease.issue.empty());
    edge.ifaces[0].arp.clear();
    configure(wan,"int Gi0/0\nip address 10.4.0.17 255.255.255.0\nend");
    EXPECT(e.runUntil(40*SEC,5000));
    EXPECT(!edge.wan.count(0)&&pool.leases.empty()&&edge.waiters.empty()&&edge.ifaces[0].arpPending.empty());
}

static void dualLeaseRelay(){
    Engine e;Router first,relay,second,edge;Cli a,b,client;
    int k=0;
    for(auto r:{&first,&relay,&second,&edge}){
        r->eng=&e;r->addIface("Gi0/0");r->addIface("Gi0/1");
        for(auto& p:r->ports)p->mac=mac(++k);
    }
    auto one=connect(first.ports[0].get(),edge.ports[0].get());
    auto two=connect(relay.ports[0].get(),edge.ports[1].get());
    auto far=connect(relay.ports[1].get(),second.ports[0].get());
    first.setIp(0,ip("192.0.2.1"),24);
    relay.setIp(0,ip("198.51.100.1"),24);relay.setIp(1,ip("10.64.0.1"),24);
    second.setIp(0,ip("10.64.0.2"),24);relay.ifaces[0].helper=ip("10.64.0.2");
    relay.relayInformation=true;
    setupRouterCli(a,first);setupRouterCli(b,second);setupRouterCli(client,edge);
    configure(a,"ip dhcp pool FIBRE\nnetwork 192.0.2.0 255.255.255.0\ndefault-router 192.0.2.1\nlease 0 0 1\nend");
    configure(b,"ip route 198.51.100.0 255.255.255.0 10.64.0.1\nip dhcp pool BACKUP\nnetwork 198.51.100.0 255.255.255.0\noption 121 hex 00c633640118cb0071c6336401\nlease 0 0 1\nend");
    auto& pool=second.pools.at("BACKUP");
    int relayRequests=0,relayReplies=0,renew=0,release=0;
    far->observe=[&](const FrameSight& s){
        auto p=s.frame->data()+14;
        if(rd16(p-2)!=ETH_IPV4||s.frame->size()<42||p[9]!=PROTO_UDP||rd16(p+22)!=67)return;
        auto d=DhcpPkt::parse(p+28,rd16(p+2)-28);
        EXPECT(d);if(!d)return;
        if(d->giaddr.v){
            EXPECT(d->option(82)&&d->giaddr==relay.ifaces[0].ip);
            EXPECT(rd16(p+20)==67&&((d->op==1&&!s.dir)||(d->op==2&&s.dir)));
            if(d->op==1)++relayRequests;else ++relayReplies;
        }
        else{
            EXPECT(d->ciaddr==ip("198.51.100.2")&&rd16(p+20)==68&&!d->option(82));
            if(d->msgType()==DHCP_RELEASE)++release;
            if(d->msgType()==DHCP_REQUEST)++renew;
        }
    };
    configure(client,"int Gi0/0\nip dhcp client default-router distance 10\nip address dhcp\nexit\nint Gi0/1\nip address dhcp\nend");
    auto dest=ip("203.0.113.8"),elsewhere=ip("10.64.0.2");Route route;
    EXPECT(e.runUntil(9*SEC,5000));
    EXPECT(edge.ifaces[0].ip==ip("192.0.2.2")&&edge.ifaces[1].ip==ip("198.51.100.2"));
    EXPECT(edge.lookup(dest,route)&&route.ifIndex==1&&route.prefixLen()==24&&route.distance==254);
    EXPECT(edge.lookup(elsewhere,route)&&route.ifIndex==0&&route.distance==10);
    // The global default points away from the server of the second lease.
    // Renewal remains unicast over the second physical interface anyway.
    EXPECT(e.runUntil(32*SEC,5000));
    EXPECT(relayRequests==2&&relayReplies==2&&renew==1&&edge.wan.at(1).client.leaseExpiry>89*SEC);
    configure(a,"int Gi0/0\nshutdown\nend");
    EXPECT(!edge.ifaces[0].ip.v&&edge.lookup(elsewhere,route)&&route.ifIndex==1);
    configure(a,"int Gi0/0\nno shutdown\nend");
    EXPECT(e.runUntil(40*SEC,5000));
    EXPECT(edge.lookup(elsewhere,route)&&route.ifIndex==0);
    configure(client,"int Gi0/1\nno ip address dhcp\nend");
    EXPECT(e.runUntil(42*SEC,5000));
    EXPECT(release==1&&pool.leases.empty()&&edge.lookup(dest,route)&&route.ifIndex==0);
    EXPECT(e.runUntil(120*SEC,5000));EXPECT(renew==1&&relayRequests==2&&relayReplies==2);
}
