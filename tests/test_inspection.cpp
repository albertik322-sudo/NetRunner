#include "Cli.h"
#include "GuardTrial.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
struct Lab {
    Engine e;
    SwitchL2 sw;
    Cli cli;
    Host a,s{Node::Kind::Server},other{Node::Kind::Server},b;
    std::vector<std::unique_ptr<Link>> cables;
    void config(std::string text){
        cli.mode=Mode::Config;std::istringstream input(text);std::string line;
        while(getline(input,line)){
            auto result=cli.execute(line);EXPECT(result.empty());
            if(!result.empty())std::cerr<<line<<": "<<result;
        }
    }
    void run(Ns d){EXPECT(e.runUntil(e.now()+d,25000));}
    bool ping(Host& from,Host& to){
        int seq=from.nextIdent;from.ping(to.ip,1);run(100*MS);
        return from.pings.at(seq).received==1;
    }
    Lab(){
        int k=0;
        for(auto h:{&a,&s,&other,&b}){
            ++k;
            h->eng=&e;h->nic().mac=Mac{{2,0,0,0,0,uint8_t(k)}};h->wireStacks();
            h->ip=Ipv4::bytes(10,40,0,k);h->prefixLen=24;h->mask=Ipv4(maskBits(24));
            auto p=sw.addSwitchPort("Fa0/"+std::to_string(k));p->mac=Mac{{2,0,1,1,0,uint8_t(k)}};
            cables.push_back(connect(&h->nic(),p));
        }
        sw.boot(e);setupSwitchCli(cli,sw);cli.mode=Mode::Config;
        s.dhcpServerOn=other.dhcpServerOn=true;
        for(auto h:{&s,&other}){
            auto& pool=h->dhcpServer;pool.leaseTime=20*SEC;pool.serverIp=h->ip;
            int start=h==&s?110:130;
            pool.poolStart=Ipv4::bytes(10,40,0,start);pool.poolEnd=Ipv4::bytes(10,40,0,start+9);
            pool.mask=Ipv4(maskBits(24));pool.prefixLen=24;pool.dns=h->ip;
        }
    }
    void protect(){
        config("ip dhcp snooping\nip dhcp snooping vlan 1,3-5\nip arp inspection vlan 1\n"
            "interface Fa0/1\nip verify source\nexit\ninterface Fa0/2\nip dhcp snooping trust\nip arp inspection trust\nexit\n"
            "ip source binding 02:00:00:00:00:04 vlan 1 10.40.0.4 interface Fa0/4\nend");
    }
};
static void validation(){
    Lab l;l.protect();
    auto& sw=l.sw;auto& a=l.a;auto port=sw.ports[0].get();
    auto text=switchConfig(sw);Lab copy;copy.config(text);EXPECT(switchConfig(copy.sw)==text);
    EXPECT(sw.snoops(1)&&sw.snoops(4)&&!sw.snoops(2));
    EXPECT(l.cli.execute("show ip source binding").find("10.40.0.4")!=std::string::npos);
    EXPECT(!l.ping(a,l.s));
    EXPECT(sw.blocked[port].dai>0);
    a.ip=Ipv4();a.dhcpStart();l.run(8*SEC);
    EXPECT(a.ip==l.s.dhcpServer.poolStart);EXPECT(a.dnsServerAddr==l.s.ip);
    EXPECT(sw.blocked[sw.ports[2].get()].dhcp>0);
    EXPECT(sw.bound(*port,1,a.nic().mac,a.ip));EXPECT(sw.bindings.size()==2);
    EXPECT(l.ping(a,l.s));EXPECT(l.ping(a,l.b));EXPECT(l.ping(l.b,a));
    EXPECT(!sw.bound(*port,2,a.nic().mac,a.ip));
    EXPECT(!sw.bound(*sw.ports[3],1,a.nic().mac,a.ip));
    EXPECT(!sw.bound(*port,1,l.s.nic().mac,a.ip));
    EXPECT(l.cli.execute("show ip dhcp snooping binding").find("10.40.0.110")!=std::string::npos);
    EXPECT(l.cli.execute("show security events").find("DHCP Snooping")!=std::string::npos);
    auto before=sw.bindings.at(sw.macKey(1,a.nic().mac)).expires;
    l.run(11*SEC);
    EXPECT(sw.bound(*port,1,a.nic().mac,a.ip));
    EXPECT(sw.bindings.at(sw.macKey(1,a.nic().mac)).expires>before);
    EXPECT(l.ping(a,l.s));
    auto addr=a.ip;a.ip=Ipv4::bytes(10,40,0,11);
    EXPECT(!l.ping(a,l.s));EXPECT(sw.blocked[port].source>0);
    a.ip=addr;EXPECT(l.ping(a,l.s));
    l.s.dhcpServerOn=false;l.run(25*SEC);sw.expireBindings();EXPECT(sw.bindings.size()==1);
    EXPECT(sw.bound(*sw.ports[3],1,l.b.nic().mac,l.b.ip));EXPECT(!sw.bound(*port,1,a.nic().mac,addr));
    l.config("no ip source binding 02:00:00:00:00:04 vlan 1 10.40.0.4 interface Fa0/4\nend");EXPECT(sw.bindings.empty());
}
static void portChange(){
    Lab l;l.protect();
    l.a.ip=Ipv4();l.a.dhcpStart();l.run(200*MS);EXPECT(l.sw.bindings.size()==2);
    l.cables[0]->signal=false;l.sw.linksChanged();EXPECT(l.sw.bindings.size()==1);
    l.cables[0]->signal=true;l.sw.linksChanged();l.a.dhcpStart();l.run(200*MS);EXPECT(l.sw.bindings.size()==2);
    l.config("interface Fa0/1\nswitchport access vlan 5\nend");EXPECT(l.sw.bindings.size()==1);
    l.config("no ip arp inspection vlan 1\nno ip dhcp snooping vlan 1,3-5\nno ip dhcp snooping\nend");
    EXPECT(l.sw.inspectVlans.empty()&&l.sw.snoopVlans.empty()&&!l.sw.snooping);
}
static void protectedFixtures(){
    Lab l;auto p=l.sw.ports[0].get();
    auto report=[&](AccessTest test){
        auto steps=l.e.steps();auto mac=l.sw.macTable.size();auto drops=l.sw.guardLog.size();
        auto result=checkAccess(l.sw,p,test);
        EXPECT(steps==l.e.steps()&&mac==l.sw.macTable.size()&&drops==l.sw.guardLog.size());
        EXPECT(result.offered>0);return result;
    };
    for(auto test:{AccessTest::ExtraServer,AccessTest::UnboundArp,AccessTest::UnboundIp,AccessTest::Burst,AccessTest::ExtraSwitch}){
        auto open=report(test);EXPECT(open.offered==open.passed&&open.passed>0);
    }
    l.config("interface Fa0/1\nstorm-control broadcast level pps 15\nspanning-tree bpduguard enable\nend");
    auto burst=report(AccessTest::Burst);EXPECT(burst.passed==15&&burst.offered==64&&burst.limited);
    auto bpdu=report(AccessTest::ExtraSwitch);EXPECT(bpdu.stopped&&bpdu.mechanism=="BPDU Guard");
    l.protect();
    for(auto test:{AccessTest::ExtraServer,AccessTest::UnboundArp,AccessTest::UnboundIp}){
        auto denied=report(test);EXPECT(denied.stopped);EXPECT(denied.mechanism==(test==AccessTest::ExtraServer?"DHCP Snooping":test==AccessTest::UnboundArp?"DAI":"IP Source Guard"));
    }
}
static std::optional<DhcpPkt> message(const Frame& f){
    if(f.size()<42||rd16(f.data()+12)!=ETH_IPV4)return {};
    auto h=Ipv4Hdr::parse(f.data()+14,f.size()-14);
    if(!h||h->proto!=17||h->totalLen<28||rd16(f.data()+34)>68)return {};
    const auto udp=f.data()+34;
    EXPECT(rd16(udp+4)==h->totalLen-20&&rd16(udp+6)!=0);
    if(h->totalLen>f.size()-14)return {};
    EXPECT(udpChecksum(h->src,h->dst,udp,rd16(udp+4))==0);
    auto msg=DhcpPkt::parse(udp+8,rd16(udp+4)-8);
    EXPECT(msg);return msg;
}
static void circuitDirect(){
    Lab l;l.protect();
    l.config("ip dhcp snooping information option\nend");
    auto& sw=l.sw;auto& a=l.a;auto port=sw.ports[0].get();
    std::vector<uint8_t> tag{1,6,0,4,0,1,0,1,2,8,0,6,2,0,1,1,0,1};
    EXPECT(sw.circuit(*port,1)==tag);
    auto txt=switchConfig(sw);Lab copy;copy.config(txt);EXPECT(switchConfig(copy.sw)==txt);
    int input=0,stamped=0,echoed=0,delivered=0,unicast=0;
    for(int i=0;i<4;++i)l.cables[i]->observe=[&,i](const FrameSight& h){
        auto m=message(*h.frame);if(!m)return;
        EXPECT(!m->giaddr.v);
        if(i==0){EXPECT(!m->option(82));if(m->op==1)++input;else ++delivered;return;}
        EXPECT(i==1);
        if(auto circuit=m->option(82)){
            EXPECT(*circuit==tag&&m->options.back().first==82);
            if(m->op==1)++stamped;else ++echoed;
        }else{EXPECT(m->ciaddr.v);++unicast;}
    };
    a.ip=Ipv4();a.dhcpStart();l.run(500*MS);
    EXPECT(!a.ip.v&&sw.requests.size()==1&&stamped==1&&!echoed);
    // A server expecting a router's giaddr requires explicit trust on this LAN.
    l.s.dhcpServer.trustCircuit=true;l.run(11*SEC);
    EXPECT(a.ip==l.s.dhcpServer.poolStart&&sw.bound(*port,1,a.nic().mac,a.ip));
    EXPECT(stamped==3&&echoed==2&&delivered==2&&input==3);
    EXPECT(sw.circuitAdds==3&&sw.circuitReturns==2&&sw.requests.empty());
    EXPECT(l.cli.execute("show ip dhcp snooping").find("Inserted 3   Returned 2")!=std::string::npos);
    EXPECT(l.ping(a,l.s));
    auto key=sw.macKey(1,a.nic().mac);auto expiry=sw.bindings.at(key).expires;
    l.run(6*SEC);EXPECT(unicast==2&&sw.bindings.at(key).expires>expiry);
    EXPECT(a.dhcpRelease());l.run(SEC);
    EXPECT(!sw.bindings.count(key)&&l.s.dhcpServer.leases.empty());
    l.config("no ip dhcp snooping information option\nend");EXPECT(!sw.addCircuit);
}
static void circuitRelay(){
    Engine e;SwitchL2 sw;Router gateway,server;Host a,b;Cli edge,router,pool;
    a.eng=b.eng=gateway.eng=server.eng=&e;
    auto mac=[](int i){return Mac{{2,0,1,3,0,uint8_t(i)}};};
    auto ip=[](int vlan,int id){return Ipv4::bytes(10,45,vlan,id);};
    for(int i:{1,2,3})sw.addSwitchPort("Fa0/"+std::to_string(i))->mac=mac(i);
    sw.boot(e);setupSwitchCli(edge,sw);
    gateway.addIface("Gi0/0")->mac=mac(4);gateway.addIface("Gi0/1")->mac=mac(5);
    server.addIface("Gi0/0")->mac=mac(6);a.nic().mac=mac(7);b.nic().mac=mac(8);
    gateway.setIp(0,ip(1,1),24);gateway.setIp(1,ip(2,1),24);
    gateway.ifaces[0].helper=ip(2,2);server.setIp(0,ip(2,2),24);
    auto lan=connect(&a.nic(),sw.ports[0].get());
    auto other=connect(&b.nic(),sw.ports[1].get());
    auto trunk=connect(sw.ports[2].get(),gateway.ports[0].get());
    auto wan=connect(gateway.ports[1].get(),server.ports[0].get());
    setupRouterCli(router,gateway);setupRouterCli(pool,server);
    auto config=[&](Cli& cli,std::string text){
        cli.mode=Mode::Config;std::istringstream input(text);std::string line;
        while(getline(input,line))EXPECT(cli.execute(line).empty());
    };
    config(edge,"ip dhcp snooping\nip dhcp snooping vlan 1\nip dhcp snooping information option\nip arp inspection vlan 1\nint Fa0/1\nip verify source\nint Fa0/2\nip verify source\nint Fa0/3\nip dhcp snooping trust\nip arp inspection trust\nend");
    config(pool,"ip route 10.45.1.0 255.255.255.0 10.45.2.1\nip dhcp pool LOCAL\nnetwork 10.45.1.0 255.255.255.0\ndefault-router 10.45.1.1\nlease 0 0 1\nend");
    config(router,"ip dhcp relay information option\nend");sw.linksChanged();
    int fromServer=0,direct=0,fromSwitch=0,untrusted=0;
    auto watch=[&](int i,const FrameSight& h){
        auto m=message(*h.frame);if(!m)return;
        int line=m->chaddr==a.nic().mac?0:1;
        if(i<=1){
            EXPECT(line==i);
            if(m->option(82))++untrusted;
            EXPECT(!m->option(82));return;
        }
        auto tag=m->option(82);
        if(!tag){EXPECT(m->ciaddr.v);if(i==3)++direct;return;}
        EXPECT(*tag==sw.circuit(*sw.ports[line],1)&&*tag!=gateway.relayOption(0));
        if(i==2){if(m->op==1){EXPECT(!m->giaddr.v);++fromSwitch;}return;}
        EXPECT(m->giaddr==ip(1,1));
        if(m->op==2)++fromServer;
    };
    lan->observe=[&](auto& h){watch(0,h);};other->observe=[&](auto& h){watch(1,h);};
    trunk->observe=[&](auto& h){watch(2,h);};wan->observe=[&](auto& h){watch(3,h);};
    a.dhcpStart();b.dhcpStart();EXPECT(e.runUntil(900*MS,2000));
    EXPECT(fromSwitch==2&&!fromServer&&!a.ip.v&&!b.ip.v);
    config(router,"int gi0/0\nip dhcp relay information trusted\nend");
    EXPECT(routerConfig(gateway).find("ip dhcp relay information trusted")!=std::string::npos);
    EXPECT(e.runUntil(13*SEC,16000));
    EXPECT(a.ip.v&&b.ip.v&&a.ip!=b.ip&&fromServer==4&&fromSwitch==6&&!untrusted);
    EXPECT(sw.bindings.size()==2&&gateway.relayRecords.empty());
    EXPECT(sw.bound(*sw.ports[0],1,a.nic().mac,a.ip)&&sw.bound(*sw.ports[1],1,b.nic().mac,b.ip));
    EXPECT(sw.circuitAdds==6&&sw.circuitReturns==4&&sw.requests.empty());
    auto expiry=a.dhcpClient.leaseExpiry;
    EXPECT(e.runUntil(41*SEC,25000));
    EXPECT(direct==4&&a.dhcpClient.leaseExpiry>expiry&&sw.circuitReturns==4);
    EXPECT(a.dhcpRelease());EXPECT(e.runUntil(42*SEC));
    EXPECT(sw.bindings.size()==1&&server.pools.at("LOCAL").leases.size()==1);
}
static void circuitWireLimits(){
    Lab l;l.protect();l.config("ip dhcp snooping information option\nend");
    auto& sw=l.sw;
    auto mac=l.a.nic().mac;
    auto build=[&](int size){
        DhcpPkt p;p.chaddr=mac;p.addOpt(53,{DHCP_DISCOVER});
        std::vector<uint8_t> bytes;p.write(bytes);
        auto off=std::find(bytes.begin()+240,bytes.end(),255)-bytes.begin();
        bytes.resize(size,0);bytes[off]=0;bytes.back()=255;
        bytes[60]=124;bytes[132]=77; // uninterpreted BOOTP fields survive
        auto src=Ipv4(),dst=Ipv4(0xffffffff);
        auto udp=Router::udpPacket(src,dst,68,67,bytes);
        Ipv4Hdr h;h.proto=17;h.src=src;h.dst=dst;h.ttl=62;h.totalLen=uint16_t(20+udp.size());
        bytes.resize(20);h.write(bytes.data());bytes.insert(bytes.end(),udp.begin(),udp.end());
        return makeFrame(Mac::broadcast(),mac,ETH_IPV4,bytes);
    };
    for(int n:{300,452,1452,1453,1472}){
        auto f=build(n);auto source=f.bytes;
        auto eth=*EthHdr::parse(f);
        SwitchL2::RelayAction action;
        EXPECT(sw.inspectIngress(*sw.ports[0],1,eth,ETH_IPV4,f,14,action));
        EXPECT(f.bytes==source);
        if(n<=1452){
            EXPECT(action.upstream&&action.edited.size()==f.size()+20);
            EXPECT(action.edited.data()[22]==62&&action.edited.data()[102]==124&&action.edited.data()[174]==77);
            auto packet=message(action.edited);EXPECT(packet&&packet->option(82));
            auto h=Ipv4Hdr::parse(action.edited.data()+14,action.edited.size()-14);
            SwitchL2::RelayAction back;
            EXPECT(h&&sw.editAgent(action.edited,14,*h,nullptr,back));
            EXPECT(back.edited.bytes==source);
        }else EXPECT(!action.upstream&&action.edited.size()==0);
    }
    EXPECT(sw.circuitAdds==3&&sw.circuitSkipped==2);
}
static void returnCircuit(){
    Lab l;l.protect();l.config("ip dhcp snooping information option\nend");
    auto& sw=l.sw;auto input=sw.ports[0].get();auto server=sw.ports[1].get();
    auto requestMac=l.a.nic().mac;
    auto rec=sw.circuit(*input,1);
    auto through=[&](Port& port,DhcpPkt msg,SwitchL2::RelayAction& result){
        auto src=l.s.ip,dst=Ipv4(0xffffffff);
        std::vector<uint8_t> bytes;msg.write(bytes);
        auto udp=Router::udpPacket(src,dst,67,68,bytes);
        Ipv4Hdr h;h.proto=17;h.src=src;h.dst=dst;h.ttl=63;h.totalLen=uint16_t(20+udp.size());
        bytes.resize(20);h.write(bytes.data());bytes.insert(bytes.end(),udp.begin(),udp.end());
        auto f=makeFrame(Mac::broadcast(),l.s.nic().mac,ETH_IPV4,bytes);
        return sw.inspectIngress(port,1,*EthHdr::parse(f),ETH_IPV4,f,14,result);
    };
    DhcpPkt reply;reply.op=2;reply.xid=99;reply.chaddr=requestMac;reply.yiaddr=l.s.dhcpServer.poolStart;
    reply.addOpt(53,{DHCP_OFFER});reply.addOpt(82,rec);
    SwitchL2::RelayAction result;
    EXPECT(!through(*server,reply,result));
    auto key=sw.macKey(1,requestMac);
    sw.requests[key]={input,99,SEC,DHCP_DISCOVER,0,0,rec};
    auto wrong=reply;wrong.removeOption(82);wrong.addOpt(82,sw.circuit(*sw.ports[3],1));
    EXPECT(!through(*server,wrong,result));EXPECT(!result.target&&!sw.circuitReturns);
    wrong=reply;wrong.xid=100;EXPECT(!through(*server,wrong,result));
    EXPECT(!through(*sw.ports[2],reply,result));
    EXPECT(through(*server,reply,result)&&result.target==input);
    EXPECT(sw.circuitReturns==1&&sw.bindings.size()==1);
    auto accepted=message(result.edited);EXPECT(accepted&&!accepted->option(82));
    l.run(SEC);result={};
    EXPECT(!through(*server,reply,result));EXPECT(!result.target);
}
static void strictArp(){
    Lab l;l.protect();
    auto& sw=l.sw;auto p=sw.ports[3].get();
    auto& b=l.b;auto& a=l.a;
    auto eth=EthHdr{Mac::broadcast(),b.nic().mac,ETH_ARP};
    auto req=ArpPkt{1,b.nic().mac,b.ip,Mac{},a.ip};
    auto allow=[&](){
        uint8_t bytes[ArpPkt::LEN];req.write(bytes);
        return sw.inspectArp(*p,1,eth,bytes,sizeof bytes);
    };
    EXPECT(SwitchL2::arpLimit(sw.portCfg[p])==15);
    EXPECT(SwitchL2::arpLimit(sw.portCfg[sw.ports[1].get()])==0);
    EXPECT(allow());req.spa={};EXPECT(allow()); // RFC 5227
    l.config("ip arp inspection validate src-mac dst-mac ip\nend");
    EXPECT(sw.arpChecks==7);EXPECT(!allow());
    req.spa=b.ip;req.tpa={};EXPECT(allow()); // target IP checked only on replies
    req.op=2;req.tha=a.nic().mac;eth.dst=req.tha;EXPECT(!allow());
    req.tpa=Ipv4::bytes(224,1,1,1);EXPECT(!allow());
    req.tpa=a.ip;EXPECT(allow());
    eth.dst=l.s.nic().mac;EXPECT(!allow());
    eth.dst=req.tha;eth.src=l.s.nic().mac;EXPECT(!allow());
    l.config("ip arp inspection validate dst-mac\nend");
    EXPECT(allow());
    l.config("no ip arp inspection validate\nend");
    EXPECT(sw.arpChecks==0);eth.dst=l.s.nic().mac;EXPECT(allow());
    req.spa=l.s.ip;EXPECT(!allow()); // binding itself remains enforced
    auto txt=switchConfig(sw);Lab copy;copy.config(txt);EXPECT(switchConfig(copy.sw)==txt);
    EXPECT(copy.sw.arpChecks==0);
    EXPECT(l.cli.execute("show ip arp inspection interfaces").find("ARP 15")!=std::string::npos);
}
static void guardTimers(){
    Lab l;l.protect();auto& sw=l.sw;auto p=sw.ports[3].get();
    l.config("errdisable recovery interval 30\nerrdisable recovery cause arp-inspection\n"
             "ip arp inspection validate src-mac dst-mac\ninterface Fa0/4\nip arp inspection limit rate 2\nend");
    auto txt=switchConfig(sw);
    auto request=[&](){l.b.arpSendRequest(Ipv4::bytes(10,40,0,254));l.run(MS);};
    request();request();EXPECT(p->up);
    l.run(SEC);request();request();EXPECT(p->up);
    request();EXPECT(!p->up&&sw.administrative(p)&&!sw.carrier(*p));
    EXPECT(sw.faults.count(p)&&sw.faults.at(p).cause=="arp-inspection"&&sw.blocked[p].dai==1);
    EXPECT(sw.bindings.size()==1);
    EXPECT(l.cli.execute("show interfaces status").find("err-disabled")!=std::string::npos);
    EXPECT(l.cli.execute("show errdisable recovery").find("Fa0/4    arp-inspection")!=std::string::npos);
    EXPECT(switchConfig(sw)==txt);Lab copy;copy.config(txt);EXPECT(switchConfig(copy.sw)==txt);
    EXPECT(copy.sw.ports[3]->up&&copy.sw.faults.empty()&&copy.sw.arpChecks==3);
    if(!sw.faults.count(p))return;
    auto due=sw.faults.at(p).due;
    EXPECT(due>l.e.now()&&sw.retryIn(sw.faults.at(p))==30);
    EXPECT(l.e.runUntil(due-1));EXPECT(!p->up);
    EXPECT(l.e.runUntil(due));EXPECT(p->up&&sw.faults.empty()&&sw.carrier(*p));
    EXPECT(sw.bound(*p,1,l.b.nic().mac,l.b.ip));EXPECT(l.ping(l.b,l.s));
    l.run(SEC);
    request();request();request();EXPECT(!p->up);
    l.config("no errdisable recovery cause arp-inspection\nend");
    EXPECT(sw.faults.count(p)&&!sw.faults.at(p).due);
    l.run(31*SEC);EXPECT(!p->up);
    l.config("errdisable recovery cause all\nint Fa0/4\nshutdown\nend");
    EXPECT(sw.faults.empty()&&!sw.administrative(p)&&sw.recover.size()==4);
    l.run(31*SEC);EXPECT(!p->up);
    l.config("int Fa0/4\nno shutdown\nip arp inspection limit none\nend");
    EXPECT(p->up&&sw.arpLimit(sw.portCfg[p])==0);
    for(int i=0;i<32;++i){request();}
    EXPECT(p->up);
    l.config("no errdisable recovery cause all\nno errdisable recovery interval\nint Fa0/4\nno ip arp inspection limit\nend");
    EXPECT(sw.arpLimit(sw.portCfg[p])==15&&sw.recover.empty()&&sw.recoveryTime==300);
    for(int i=0;i<15;++i){request();}
    EXPECT(p->up);
    request();EXPECT(!p->up&&sw.faults.count(p)&&!sw.faults.at(p).due);
    EXPECT(sw.recoverPort(p)&&p->up);EXPECT(!sw.recoverPort(p));
}
static void dhcpMeter(){
    Lab l;l.protect();auto& sw=l.sw;auto p=sw.ports[0].get();
    l.config("interface Fa0/1\nip dhcp snooping limit rate 1\nend");
    auto txt=switchConfig(sw);
    l.a.ip=Ipv4();l.a.linksChanged();l.a.dhcpStart();l.run(500*MS);
    EXPECT(!p->up&&sw.faults.count(p)&&sw.faults.at(p).cause=="dhcp-rate-limit");
    EXPECT(!l.a.ip.v&&sw.requests.empty()&&sw.blocked[p].dhcp==1);
    EXPECT(switchConfig(sw)==txt);Lab copy;copy.config(txt);EXPECT(switchConfig(copy.sw)==txt);
    EXPECT(copy.sw.portCfg[copy.sw.ports[0].get()].dhcpPps==1);
    l.run(32*SEC);EXPECT(!p->up);
    l.config("interface Fa0/1\nshutdown\nno ip dhcp snooping limit rate\nno shutdown\nend");
    EXPECT(p->up&&sw.faults.empty()&&!sw.portCfg[p].dhcpPps);
    l.run(8*SEC);EXPECT(l.a.ip.v&&sw.bound(*p,1,l.a.nic().mac,l.a.ip));
    l.config("interface Fa0/1");
    for(auto line:{"ip arp inspection limit rate 2049","ip dhcp snooping limit rate 0","ip dhcp snooping limit rate 2050",
                   "errdisable recovery interval 29","errdisable recovery interval 86401","errdisable recovery cause bad"})
        EXPECT(l.cli.execute(line).find('%')!=std::string::npos);
    EXPECT(sw.recoveryTime==300&&!sw.portCfg[p].dhcpPps&&sw.portCfg[p].daiPps==-1);
}
int main(){
    returnCircuit();strictArp();guardTimers();dhcpMeter();
    circuitWireLimits();circuitDirect();circuitRelay();protectedFixtures();
    validation();portChange();
    std::cout<<"Inspection checks "<<checks<<" failed "<<failures<<"\n";
    return failures?1:0;
}
