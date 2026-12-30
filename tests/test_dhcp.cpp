#include "Cli.h"
#include <iostream>

using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static Ipv4 ip(const char* addr){return Ipv4::parse(addr).value();}
static Mac mac(int id){return Mac{{2,0,0,0,uint8_t(id>>8),uint8_t(id)}};}
static DhcpPkt request(int client,int xid,int type,Ipv4 server=Ipv4(),Ipv4 addr=Ipv4()){
    DhcpPkt p;p.chaddr=mac(client);p.xid=xid;p.addOpt(53,{uint8_t(type)});
    if(server.v)p.addOptIp(54,server);
    if(addr.v)p.addOptIp(50,addr);
    return p;
}
static void allocation(){
    DhcpServer server;auto id=server.serverIp=ip("10.2.0.2");
    server.mask=Ipv4(maskBits(24));server.gateway=ip("10.2.0.1");
    server.poolStart=server.gateway;server.poolEnd=ip("10.2.0.254");
    server.excluded={{ip("10.2.0.3"),ip("10.2.0.10")},{ip("10.2.0.10"),ip("10.2.0.22")},
                     {ip("10.2.0.5"),ip("10.2.0.6")},{ip("10.2.0.30"),ip("10.2.0.31")}};
    EXPECT(server.availableCount(0)==230);EXPECT(server.freeRanges(0).size()==2);
    auto first=ip("10.2.0.23"),other=ip("10.2.0.26");
    auto offer=server.handle(request(1,1,DHCP_DISCOVER,{},ip("10.2.0.3")),0);
    EXPECT(offer&&offer->yiaddr==first&&offer->number(58)==43200&&offer->number(59)==75600);
    EXPECT(server.availableCount(0)==229);EXPECT(server.availableCount(0,true)==230);
    EXPECT(server.availableCount(119*SEC)==229);EXPECT(server.availableCount(120*SEC)==230);
    EXPECT(!server.handle(request(1,123,DHCP_REQUEST,id,first),SEC)); // stale transaction
    EXPECT(!server.handle(request(1,1,DHCP_REQUEST,ip("10.2.0.5"),first),2*SEC));
    EXPECT(server.availableCount(2*SEC)==230&&server.taken.empty());
    EXPECT(server.handle(request(2,2,DHCP_DISCOVER,{},other),3*SEC)->yiaddr==other);
    auto response=server.handle(request(2,2,DHCP_REQUEST,id,other),4*SEC);
    EXPECT(response&&response->msgType()==DHCP_ACK);
    auto lease=server.leases.at(mac(2));
    EXPECT(!lease.offered&&lease.expiresAt==86404*SEC);
    EXPECT(server.handle(request(2,3,DHCP_DISCOVER),10*SEC)->yiaddr==other);
    EXPECT(server.leases.at(mac(2)).expiresAt==lease.expiresAt);
    server.handle(request(2,3,DHCP_REQUEST,ip("10.2.0.4"),first),11*SEC);
    EXPECT(server.leases.size()==1);
    server.handle(request(3,3,DHCP_DECLINE,id,other),11*SEC);
    EXPECT(server.conflicts.empty()&&server.leases.size()==1);
    server.handle(request(2,3,DHCP_DECLINE,id,other),11*SEC);
    EXPECT(server.conflicts.size()==1&&server.leases.empty());
    EXPECT(server.availableCount(610*SEC)==229&&server.availableCount(611*SEC)==230);
    auto info=request(4,4,DHCP_INFORM);info.ciaddr=ip("10.2.0.100");
    auto ack=server.handle(info,612*SEC);
    EXPECT(ack&&ack->msgType()==DHCP_ACK&&!ack->number(51)&&!ack->yiaddr.v&&ack->number(1)==maskBits(24));
    EXPECT(server.conflicts.empty()&&server.leases.empty());
    server.poolStart=Ipv4(1);server.poolEnd=Ipv4(0xfffffffeu);server.excluded={{Ipv4(1),Ipv4(0xfffffff0u)}};
    EXPECT(server.availableCount(0)==14);
    EXPECT(server.handle(request(5,5,DHCP_DISCOVER),613*SEC)->yiaddr.v==0xfffffff1u);
    EXPECT(server.availableCount(613*SEC)==13);
    server.excluded.emplace_back(Ipv4(2),Ipv4(0xffffffffu));EXPECT(!server.availableCount(0));
}
static void clientTimers(){
    for(int i=0;i<2;++i){
        Ns time=SEC;DhcpClient client;client.now=[&](){return time;};client.chaddr=mac(1);
        client.start();DhcpPkt offer;offer.op=2;offer.xid=client.xid;offer.chaddr=client.chaddr;
        offer.addOpt(53,{DHCP_OFFER});offer.addOptIp(54,ip("172.16.0.1"));offer.yiaddr=ip("172.16.0.2");
        client.handle(offer,mac(1));offer.options.front().second[0]=DHCP_ACK;
        offer.addNumber(51,80);offer.addNumber(58,20);offer.addNumber(59,i?15:55);
        client.handle(offer,mac(1));EXPECT(client.t1==time+(i?40:20)*SEC);EXPECT(client.t2==time+(i?70:55)*SEC);
        EXPECT(client.state==DhcpClient::State::Bound);
        time=client.t1;client.tick();EXPECT(client.state==DhcpClient::State::Renewing);
        time=client.t2;client.tick();EXPECT(client.state==DhcpClient::State::Rebinding);
        time=client.leaseExpiry;client.tick();EXPECT(client.state==DhcpClient::State::Selecting);
    }
}
static void subnetBroadcast(){
    DhcpServer server;server.serverIp=ip("10.2.0.2");
    const auto addr=ip("192.0.2.74");
    auto req=request(1,1,DHCP_DISCOVER);
    server.mask=Ipv4(maskBits(27));server.prefixLen=27;
    EXPECT(!server.makeReply(req,DHCP_OFFER,addr).option(28));
    req.addOpt(55,{1,28,3});
    EXPECT(server.makeReply(req,DHCP_OFFER,addr).number(28)==ip("192.0.2.95").v);
    EXPECT(!server.makeReply(req,DHCP_NAK,{}).option(28));
    req.options.front().second[0]=DHCP_INFORM;req.ciaddr=addr;
    EXPECT(server.makeReply(req,DHCP_ACK,{}).number(28)==ip("192.0.2.95").v);
    for(int bits:{31,32}){
        server.mask=Ipv4(maskBits(bits));server.prefixLen=bits;
        EXPECT(!server.makeReply(req,DHCP_ACK,{}).option(28));
    }
}
static void configure(Cli& c,const char* text){
    c.mode=Mode::Config;std::istringstream input(text);std::string line;
    while(getline(input,line)){
        auto reply=c.execute(line);
        EXPECT(reply.empty());if(!reply.empty())std::cerr<<line<<" -> "<<reply<<"\n";
    }
}
// BusyBox udhcpc / dnsmasq profile, captured on the client's second NIC.
// The server knows chaddr, but the client cannot answer ARP before DAD.
static void directDora(){
    Engine e;Host pc,server(Node::Kind::Server);pc.eng=server.eng=&e;
    pc.nic().mac=mac(1);pc.ip=ip("10.0.0.1");
    auto port=pc.addAdapter();port->mac=mac(2);
    server.nic().mac=mac(3);server.ip=ip("192.0.2.2");server.dhcpServerOn=true;
    auto& pool=server.dhcpServer;pool.serverIp=server.ip;pool.leaseTime=80*SEC;
    pool.poolStart=pool.poolEnd=ip("192.0.2.40");pool.mask=Ipv4(maskBits(24));
    auto cable=connect(port,&server.nic());server.wireStacks();
    int replies=0,queries=0,serverArp=0,renew=0,rebind=0;
    cable->observe=[&](const FrameSight& s){
        auto eth=EthHdr::parse(*s.frame);if(!eth)return;
        if(eth->ethertype==ETH_ARP&&s.dir&&!pc.adapter(1).ip.v)++serverArp;
        if(eth->ethertype!=ETH_IPV4)return;
        auto p=s.frame->data()+14;auto n=s.frame->size()-14;
        auto h=Ipv4Hdr::parse(p,n);if(!h||h->proto!=PROTO_UDP||n<28)return;
        auto d=DhcpPkt::parse(p+28,n-28);EXPECT(d);if(!d)return;
        EXPECT(!d->flags&&d->chaddr==port->mac);
        EXPECT(h->ttl==(s.dir?server.defaultTtl():pc.defaultTtl()));
        EXPECT(rd16(p+26)&&!udpChecksum(h->src,h->dst,p+20,h->totalLen-20));
        if(s.dir){
            ++replies;
            EXPECT(eth->dst==port->mac&&h->dst==pool.poolStart);
            EXPECT(d->yiaddr==h->dst&&h->src==server.ip);
            EXPECT(d->number(28)==ip("192.0.2.255").v);
        }else if(!d->ciaddr.v){
            ++queries;
            EXPECT(d->asksFor(28));
            EXPECT(eth->dst.isBroadcast()&&h->dst.isLimitedBroadcast()&&!h->src.v);
        }else{
            EXPECT(h->src==pool.poolStart&&d->ciaddr==h->src&&!d->option(54));
            if(h->dst==server.ip&&eth->dst==server.nic().mac)++renew;
            if(h->dst.isLimitedBroadcast()&&eth->dst.isBroadcast())++rebind;
        }
    };
    pc.dhcpStart(1);EXPECT(e.runUntil(100*MS,2000));
    auto& adapter=pc.adapter(1);
    EXPECT(replies==2&&queries==2&&!serverArp&&server.arpCache.empty());
    EXPECT(pc.udp.out==2&&server.udp.out==2);
    EXPECT(!adapter.ip.v&&adapter.dhcpClient.state==DhcpClient::State::Probing);
    EXPECT(e.runUntil(8*SEC,2000));
    EXPECT(pc.ip==ip("10.0.0.1")&&adapter.ip==pool.poolStart);
    auto old=adapter.dhcpClient.leaseExpiry;
    server.dhcpServerOn=false;EXPECT(e.runUntil(69*SEC,2000));
    EXPECT(renew==1&&rebind==0&&adapter.dhcpClient.state==DhcpClient::State::Renewing);
    server.dhcpServerOn=true;EXPECT(e.runUntil(71*SEC,2000));
    EXPECT(renew==1&&rebind==1&&replies==3);
    EXPECT(adapter.dhcpClient.leaseExpiry>old&&adapter.dhcpClient.usable());
}
static void earlyReplies(){
    Engine e;Host pc;pc.eng=&e;pc.nic().mac=mac(1);pc.dhcpStart();
    auto server=ip("192.0.2.2"),addr=ip("192.0.2.40");
    auto offer=request(1,1,DHCP_OFFER,server);offer.xid=pc.dhcpClient.xid;
    offer.op=2;offer.yiaddr=addr;
    UdpStack sender;
    sender.output=[&](Ipv4 src,Ipv4 dst,const std::vector<uint8_t>& payload){
        std::vector<uint8_t> data(20+payload.size());
        Ipv4Hdr h;h.totalLen=uint16_t(data.size());h.src=src;h.dst=dst;h.proto=PROTO_UDP;
        h.write(data.data());std::copy(payload.begin(),payload.end(),data.begin()+20);
        pc.onIpv4(data.data(),data.size());
    };
    auto deliver=[&](const DhcpPkt& pkt,Ipv4 dst,int sport=67,int dport=68){
        std::vector<uint8_t> wire;pkt.write(wire);
        sender.sendTo(server,sport,dst,dport,wire.data(),wire.size());
    };
    // The pre-bind exception must not turn the host into a listener on
    // arbitrary destinations. The DHCP machine still owns xid and chaddr.
    pc.udp.bind(9010);deliver(offer,addr,67,9010);
    EXPECT(pc.udp.socks[9010].inbox.empty());
    deliver(offer,addr,9001);deliver(offer,ip("192.0.2.41"));
    auto other=offer;other.chaddr=mac(2);deliver(other,addr);
    other=offer;++other.xid;deliver(other,addr);
    EXPECT(pc.dhcpClient.state==DhcpClient::State::Selecting&&!pc.ip.v);
    deliver(offer,addr);
    EXPECT(pc.dhcpClient.state==DhcpClient::State::Requesting&&!pc.ip.v);
    offer.options.front().second[0]=DHCP_ACK;offer.addNumber(51,120);
    deliver(offer,ip("192.0.2.41"));
    EXPECT(pc.dhcpClient.state==DhcpClient::State::Requesting);
    deliver(offer,addr);
    EXPECT(pc.dhcpClient.state==DhcpClient::State::Probing&&!pc.ip.v);
}
static void fallbackReplies(bool broadcast){
    Engine e;Host pc,server(Node::Kind::Server);pc.eng=server.eng=&e;
    pc.nic().mac=mac(1);server.nic().mac=mac(2);
    auto link=connect(&pc.nic(),&server.nic());
    pc.wireStacks();server.wireStacks();server.ip=ip("192.0.2.2");
    pc.dhcpClient.unicastBeforeBind=!broadcast;
    server.dhcpServerOn=true;
    auto& pool=server.dhcpServer;pool.serverIp=server.ip;
    pool.poolStart=pool.poolEnd=ip("192.0.2.40");pool.mask=Ipv4(maskBits(24));
    // After an unsuccessful INIT-REBOOT the server must broadcast NAK
    // even when a client capable of early unicast left the flag clear.
    pc.dhcpClient.remembered=ip("198.51.100.10");pc.dhcpClient.rememberUntil=10*SEC;
    int nak=0,fragments=0;
    link->observe=[&](const FrameSight& s){
        auto eth=EthHdr::parse(*s.frame);
        if(!s.dir||!eth||eth->ethertype!=ETH_IPV4)return;
        auto p=s.frame->data()+14;auto n=s.frame->size()-14;
        auto h=Ipv4Hdr::parse(p,n);if(!h||h->proto!=PROTO_UDP||n<28)return;
        if(!ip4::fragmented(*h)){
            auto d=DhcpPkt::parse(p+28,n-28);
            EXPECT(d&&d->msgType()==DHCP_NAK);
            EXPECT(h->dst.isLimitedBroadcast()&&eth->dst.isBroadcast());
            ++nak;server.ipMtu=140;
        }else{
            ++fragments;
            EXPECT(h->dst==(broadcast?Ipv4(0xffffffff):pool.poolStart));
            EXPECT(eth->dst==(broadcast?Mac::broadcast():pc.nic().mac));
        }
    };
    pc.dhcpStart(0,true);
    EXPECT(e.runUntil(8*SEC,2000));
    EXPECT(nak==1&&fragments>=4&&server.fragmentsSent==uint64_t(fragments));
    EXPECT(pc.ip==pool.poolStart&&pc.dhcpClient.usable());
}
static void conflict(){
    Engine e;SwitchL2 sw;Router router;Cli c;Host pc,printer;
    std::vector<std::unique_ptr<Link>> cables;
    pc.eng=printer.eng=router.eng=&e;
    router.addIface("Gi0/0");router.setIp(0,ip("10.4.0.1"),24);
    printer.ip=ip("10.4.0.2");printer.wireStacks();
    int k=0;
    for(auto p:{router.ports[0].get(),&pc.nic(),&printer.nic()}){
        p->mac=mac(++k);
        auto s=sw.addSwitchPort("Fa0/"+std::to_string(k));s->mac=mac(100+k);cables.push_back(connect(p,s));
    }
    sw.boot(e);setupRouterCli(c,router);
    configure(c,"ip dhcp pool SALES\nnetwork 10.4.0.0 255.255.255.0\ndefault-router 10.4.0.1\nlease 0 0 1\nend");
    auto& pool=router.pools.at("SALES");
    EXPECT(pool.leaseTime==60*SEC);
    auto text=routerConfig(router);
    EXPECT(text.find("lease 0 0 1")!=std::string::npos);
    Router copy;copy.addIface("Gi0/0");Cli restored;setupRouterCli(restored,copy);
    configure(restored,text.c_str());EXPECT(routerConfig(copy)==text);
    int overheard=0;
    cables[2]->observe=[&](const FrameSight& s){
        auto& f=*s.frame;
        if(f.size()>=42&&rd16(f.data()+12)==ETH_IPV4&&f.data()[23]==PROTO_UDP&&rd16(f.data()+34)==67)++overheard;
    };
    pc.dhcpStart();EXPECT(e.runUntil(2*SEC,2000));
    EXPECT(pc.dhcpClient.state==DhcpClient::State::Declined&&!pc.ip.v);
    EXPECT(pool.conflicts.count(printer.ip.v)&&pool.leases.empty());
    EXPECT(c.execute("show ip dhcp conflict").find("10.4.0.2")!=std::string::npos);
    EXPECT(e.runUntil(19*SEC,2000));EXPECT(pc.ip==ip("10.4.0.3"));
    EXPECT(pc.dhcpClient.state==DhcpClient::State::Bound);
    EXPECT(!overheard); // Only the intended client sees the router's OFFER and ACK.
    EXPECT(pool.availableCount(e.now())==251);
    EXPECT(c.execute("show ip dhcp pool").find("251")!=std::string::npos);
    EXPECT(c.execute("show ip dhcp binding").find("BOUND")!=std::string::npos);
    EXPECT(!hostCommand(pc,"ipconfig /release").empty());EXPECT(!pc.ip.v);
    EXPECT(e.runUntil(20*SEC,2000));EXPECT(pool.leases.empty());
    EXPECT(e.runUntil(80*SEC,2000));EXPECT(pc.dhcpClient.state==DhcpClient::State::Idle);
    EXPECT(c.execute("clear ip dhcp conflict 10.4.0.2").empty());EXPECT(pool.conflicts.empty());
    configure(c,"ip dhcp excluded-address 10.4.0.2 10.4.0.9\nip dhcp pool SALES\nno lease\nend");
    EXPECT(pool.leaseTime==86400*SEC);hostCommand(pc,"ipconfig /renew");EXPECT(e.runUntil(88*SEC,2000));
    EXPECT(pc.ip==ip("10.4.0.10"));EXPECT(pool.availableCount(e.now())==244);
    configure(c,"ip dhcp pool SALES\nnetwork 10.4.0.0 255.255.255.0");
    EXPECT(pool.leases.size()==1);
    EXPECT(!c.execute("lease 0").empty());EXPECT(!c.execute("lease 1 24").empty());
    EXPECT(!c.execute("lease 0 0 67").empty());
    configure(c,"ip dhcp pool B");EXPECT(!c.execute("network 10.4.0.0 255.255.255.128").empty());
}
static void retransmissions(){
    Ns time=0;
    DhcpClient d;
    DhcpServer server;server.serverIp=ip("10.2.0.1");server.mask=Ipv4(maskBits(24));
    server.poolStart=ip("10.2.0.100");server.poolEnd=ip("10.2.0.150");
    server.leaseTime=900*SEC;
    std::vector<DhcpPkt> tx;
    d.now=[&](){return time;};d.chaddr=mac(1);
    d.send=[&](const DhcpPkt& pkt){tx.push_back(pkt);};
    std::vector<Ns> probes;
    d.probe=[&](Ipv4 addr){EXPECT(addr==server.poolStart);probes.push_back(time);};
    int announce=0,defend=0;
    d.announce=[&](Ipv4 addr,bool first){EXPECT(addr==server.poolStart);++(first?announce:defend);};
    d.start();
    auto xid=d.xid;
    for(Ns delay:{4,8,16,32,64,64,64}){
        EXPECT(tx.back().xid==xid&&tx.back().msgType()==DHCP_DISCOVER);
        EXPECT(tx.back().secs==time/SEC);
        EXPECT(d.retryAt>=time+(delay-1)*SEC&&d.retryAt<=time+(delay+1)*SEC);
        time=d.retryAt;d.tick();
    }
    auto discovery=tx.back();
    auto offer=server.handle(discovery,time);EXPECT(offer&&offer->option(61));
    if(!offer)return;
    d.handle(*offer,d.chaddr);auto req=tx.back();
    EXPECT(req.xid==xid&&req.secs==discovery.secs&&req.msgType()==DHCP_REQUEST);
    EXPECT(req.opt(61)==discovery.opt(61)&&req.opt(55)==discovery.opt(55));
    auto requestTime=time;
    auto firstAck=server.handle(req,time);EXPECT(firstAck);
    // Drop the first reply. A wrong identifier and a malformed lease must not
    // configure the address in the meantime.
    auto bad=*firstAck;bad.removeOption(61);bad.addOpt(61,{1,123});d.handle(bad,d.chaddr);
    bad=*firstAck;bad.removeOption(51);d.handle(bad,d.chaddr);
    bad=*firstAck;bad.options.front().second[0]=DHCP_NAK;bad.removeOption(54);d.handle(bad,d.chaddr);
    EXPECT(d.state==DhcpClient::State::Requesting);
    time=d.retryAt;d.tick();
    EXPECT(tx.back().options==req.options&&tx.back().xid==xid&&tx.back().secs==req.secs);
    auto secondAck=server.handle(tx.back(),time);EXPECT(secondAck);
    auto ackTime=time;d.handle(*secondAck,d.chaddr);
    EXPECT(d.state==DhcpClient::State::Probing&&!d.usable()&&d.probes==0);
    for(int count=1;count<=3;++count){
        time=d.retryAt;d.tick();
        EXPECT(d.probes==count&&!d.usable()&&probes.size()==size_t(count));
        EXPECT(time>=ackTime+(count==1?0:SEC)&&time<=ackTime+(count==1?SEC:2*SEC));
        ackTime=time;
    }
    EXPECT(probes[1]-probes[0]>=SEC&&probes[1]-probes[0]<=2*SEC);
    EXPECT(probes[2]-probes[1]>=SEC&&probes[2]-probes[1]<=2*SEC);
    EXPECT(d.retryAt==time+2*SEC);
    time=d.retryAt;d.tick();
    EXPECT(d.usable()&&announce==1&&d.leaseExpiry==requestTime+900*SEC);
    time=d.t1;d.tick();EXPECT(d.usable()&&d.state==DhcpClient::State::Renewing);
    EXPECT(!tx.back().flags&&tx.back().ciaddr==server.poolStart&&!tx.back().option(54));
    EXPECT(d.retryAt-time==(d.t2-time)/2);
    time=d.t2;d.tick();EXPECT(d.usable()&&d.state==DhcpClient::State::Rebinding);
    EXPECT(!tx.back().flags&&tx.back().ciaddr==server.poolStart&&!tx.back().option(54));
    d.disconnect();d.start(true);EXPECT(d.state==DhcpClient::State::Rebooting);
    EXPECT(tx.back().msgType()==DHCP_REQUEST&&tx.back().number(50)==server.poolStart.v&&!tx.back().option(54));
    auto ret=server.handle(tx.back(),time);EXPECT(ret&&ret->msgType()==DHCP_ACK);
    if(!ret)return;
    d.handle(*ret,d.chaddr);for(int i=0;i<4;i++){time=d.retryAt;d.tick();}
    EXPECT(d.usable()&&announce==2);
    d.defend();EXPECT(d.usable()&&defend==1);
    time+=11*SEC;d.defend();EXPECT(d.usable()&&defend==2);
    ++time;d.defend();EXPECT(!d.usable()&&d.state==DhcpClient::State::Declined);
    EXPECT(tx.back().msgType()==DHCP_DECLINE&&d.retryAt==time+10*SEC);
    d.disconnect();d.start(true);EXPECT(d.state==DhcpClient::State::Selecting);
}
static void validateOptions(){
    std::vector<uint8_t> bytes;
    for(auto option:std::vector<std::pair<int,std::vector<uint8_t>>>{
        {1,{255,255,255}},{3,{1}},{6,{}},{28,{1,2,3}},{51,{1,2,3,4,5}},{53,{1}},{54,{}},{61,{1}},{82,{1,2,3}}
    }){
        auto bad=request(1,2,DHCP_DISCOVER);bad.addOpt(uint8_t(option.first),option.second);
        bad.write(bytes);EXPECT(!DhcpPkt::parse(bytes.data(),bytes.size()));
    }
    auto bad=request(1,2,DHCP_DISCOVER);bad.addOpt(61,std::vector<uint8_t>(256,1));bad.write(bytes);EXPECT(bytes.empty());
    EXPECT(!DhcpPkt::parse(nullptr,512));
    auto good=request(1,2,DHCP_DISCOVER);good.write(bytes);bytes[243]=0;
    EXPECT(!DhcpPkt::parse(bytes.data(),bytes.size()));
}
static void relay(){
    Engine e;Router gateway,server;Host pc;Cli c;pc.eng=gateway.eng=server.eng=&e;
    auto p=pc.ports[0].get();p->mac=mac(1);
    for(auto dev:{&gateway,&server}){dev->addIface("Gi0/0");dev->addIface("Gi0/1");}
    gateway.ports[0]->mac=mac(2);gateway.ports[1]->mac=mac(3);server.ports[0]->mac=mac(4);server.ports[1]->mac=mac(5);
    gateway.setIp(0,ip("10.0.0.1"),24);gateway.setIp(1,ip("10.1.0.1"),24);
    gateway.ifaces[0].helper=ip("10.1.0.2");server.setIp(0,ip("10.1.0.2"),24);
    auto a=connect(p,gateway.ports[0].get());auto b=connect(gateway.ports[1].get(),server.ports[0].get());
    setupRouterCli(c,server);
    configure(c,"ip route 10.0.0.0 255.255.255.0 10.1.0.1\nip dhcp pool CLIENTS\nnetwork 10.0.0.0 255.255.255.0\ndefault-router 10.0.0.1\nlease 0 0 1\nend");
    Cli gc;setupRouterCli(gc,gateway);
    configure(gc,"ip dhcp relay information option\nend");
    EXPECT(routerConfig(gateway).find("ip dhcp relay information option")!=std::string::npos);
    std::vector<Ns> probes,announcements;
    int requests=0,replies=0,direct=0,delivered=0;
    auto inspect=[&](const FrameSight& s,bool access){
        auto p=s.frame->data()+14;auto n=s.frame->size()-14;
        if(rd16(p-2)==ETH_ARP){
            auto arp=ArpPkt::parse(p,n);if(!arp||!access||s.dir||arp->op!=1)return;
            if(!arp->spa.v)probes.push_back(s.time);
            if(arp->spa==arp->tpa&&arp->spa.v)announcements.push_back(s.time);
            return;
        }
        auto h=Ipv4Hdr::parse(p,n);if(!h||h->proto!=PROTO_UDP||n<28)return;
        auto d=DhcpPkt::parse(p+28,n-28);EXPECT(d);if(!d)return;
        EXPECT(d->option(61)&&*d->option(61)==d->ethernetId());
        if(access){
            EXPECT(!d->option(82));if(s.dir){
                ++delivered;
                auto eth=EthHdr::parse(*s.frame);
                EXPECT(eth&&eth->dst==pc.nic().mac&&h->dst==d->yiaddr);
            }
        }else if(d->giaddr.v){
            EXPECT(d->giaddr==gateway.ifaces[0].ip&&rd16(p+20)==67&&rd16(p+22)==67);
            EXPECT(d->option(82)&&*d->option(82)==gateway.relayOption(0));
            if(d->op==1){EXPECT(d->hops==1);++requests;}else ++replies;
        }else{
            EXPECT(!d->option(82)&&d->ciaddr.v);++direct;
        }
    };
    a->observe=[&](const FrameSight& s){inspect(s,true);};
    b->observe=[&](const FrameSight& s){inspect(s,false);};
    pc.dhcpStart();EXPECT(e.runUntil(2*SEC,10000));EXPECT(!pc.ip.v);
    EXPECT(hostCommand(pc,"ipconfig").find("ARP")!=std::string::npos);
    auto xid=pc.dhcpClient.xid;
    hostCommand(pc,"ipconfig /renew");EXPECT(pc.dhcpClient.xid==xid);
    EXPECT(e.runUntil(10*SEC,10000));EXPECT(pc.ip==ip("10.0.0.2"));
    EXPECT(probes.size()==3&&announcements.size()==2);
    if(announcements.size()==2)EXPECT(announcements[1]-announcements[0]==2*SEC);
    EXPECT(requests==2&&replies==2&&delivered==2&&!direct);
    auto first=pc.dhcpClient.leaseExpiry;
    EXPECT(first>60*SEC);EXPECT(e.runUntil(32*SEC,10000));
    EXPECT(pc.dhcpClient.leaseExpiry>first&&pc.dhcpClient.state==DhcpClient::State::Bound);
    EXPECT(direct==2);
    hostCommand(pc,"ipconfig /renew");
    EXPECT(pc.ip==ip("10.0.0.2")&&pc.dhcpClient.usable());EXPECT(e.runUntil(32500*MS,10000));
    EXPECT(direct==4&&delivered==4&&requests==2&&replies==2);
    EXPECT(pc.dhcpRelease());EXPECT(e.runUntil(33*SEC,10000));
    EXPECT(server.pools.at("CLIENTS").leases.empty());
}
#include "DhcpWan.inc"
int main(){
    classlessOptions();wanLease(false);wanLease(true);
    classlessHostRouting();wanConflicts();dualLeaseRelay();
    auto packet=request(7,42,DHCP_DISCOVER);
    std::vector<uint8_t> bytes;packet.write(bytes);
    EXPECT(bytes.size()==300&&bytes[243]==255);
    EXPECT(std::all_of(bytes.begin()+244,bytes.end(),[](auto n){return n==0;}));
    for(auto count:{244u,300u}){
        auto copy=DhcpPkt::parse(bytes.data(),count);
        EXPECT(copy&&copy->xid==42&&copy->msgType()==DHCP_DISCOVER&&copy->options.size()==1);
    }
    packet.addOpt(55,std::vector<uint8_t>(75,1));packet.write(bytes);
    EXPECT(bytes.size()==321&&bytes.back()==255);
    auto longPacket=DhcpPkt::parse(bytes.data(),bytes.size());
    EXPECT(longPacket&&longPacket->options==packet.options);
    allocation();clientTimers();retransmissions();validateOptions();directDora();conflict();relay();
    earlyReplies();fallbackReplies(false);fallbackReplies(true);subnetBroadcast();
    std::cout<<checks<<" checks, "<<failures<<" failures\n";return failures!=0;
}
