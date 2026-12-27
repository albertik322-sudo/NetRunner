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
static void configure(Cli& c,const char* text){
    c.mode=Mode::Config;std::istringstream input(text);std::string line;
    while(getline(input,line)){
        auto reply=c.execute(line);
        EXPECT(reply.empty());if(!reply.empty())std::cerr<<line<<" -> "<<reply<<"\n";
    }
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
    pc.dhcpStart();EXPECT(e.runUntil(500*MS,2000));
    EXPECT(pc.dhcpClient.state==DhcpClient::State::Declined&&!pc.ip.v);
    EXPECT(pool.conflicts.count(printer.ip.v)&&pool.leases.empty());
    EXPECT(c.execute("show ip dhcp conflict").find("10.4.0.2")!=std::string::npos);
    EXPECT(e.runUntil(11*SEC,2000));EXPECT(pc.ip==ip("10.4.0.3"));
    EXPECT(pc.dhcpClient.state==DhcpClient::State::Bound);
    EXPECT(pool.availableCount(e.now())==251);
    EXPECT(c.execute("show ip dhcp pool").find("251")!=std::string::npos);
    EXPECT(c.execute("show ip dhcp binding").find("BOUND")!=std::string::npos);
    EXPECT(!hostCommand(pc,"ipconfig /release").empty());EXPECT(!pc.ip.v);
    EXPECT(e.runUntil(12*SEC,2000));EXPECT(pool.leases.empty());
    EXPECT(e.runUntil(80*SEC,2000));EXPECT(pc.dhcpClient.state==DhcpClient::State::Idle);
    EXPECT(c.execute("clear ip dhcp conflict 10.4.0.2").empty());EXPECT(pool.conflicts.empty());
    configure(c,"ip dhcp excluded-address 10.4.0.2 10.4.0.9\nip dhcp pool SALES\nno lease\nend");
    EXPECT(pool.leaseTime==86400*SEC);hostCommand(pc,"ipconfig /renew");EXPECT(e.runUntil(81*SEC,2000));
    EXPECT(pc.ip==ip("10.4.0.10"));EXPECT(pool.availableCount(e.now())==244);
    configure(c,"ip dhcp pool SALES\nnetwork 10.4.0.0 255.255.255.0");
    EXPECT(pool.leases.size()==1);
    EXPECT(!c.execute("lease 0").empty());EXPECT(!c.execute("lease 1 24").empty());
    EXPECT(!c.execute("lease 0 0 67").empty());
    configure(c,"ip dhcp pool B");EXPECT(!c.execute("network 10.4.0.0 255.255.255.128").empty());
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
    pc.dhcpStart();EXPECT(e.runUntil(SEC,10000));EXPECT(pc.ip==ip("10.0.0.2"));
    auto first=pc.dhcpClient.leaseExpiry;
    EXPECT(first>60*SEC);EXPECT(e.runUntil(32*SEC,10000));
    EXPECT(pc.dhcpClient.leaseExpiry>first&&pc.dhcpClient.state==DhcpClient::State::Bound);
    EXPECT(pc.dhcpRelease());EXPECT(e.runUntil(33*SEC,10000));
    EXPECT(server.pools.at("CLIENTS").leases.empty());
}
int main(){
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
    allocation();clientTimers();conflict();relay();
    std::cout<<checks<<" checks, "<<failures<<" failures\n";return failures!=0;
}
