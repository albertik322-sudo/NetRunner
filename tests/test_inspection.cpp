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
            auto& pool=h->dhcpServer;pool.leaseTime=8*SEC;pool.serverIp=h->ip;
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
    a.ip=Ipv4();a.dhcpStart();l.run(500*MS);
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
    l.run(5*SEC);
    EXPECT(sw.bound(*port,1,a.nic().mac,a.ip));
    EXPECT(sw.bindings.at(sw.macKey(1,a.nic().mac)).expires>before);
    EXPECT(l.ping(a,l.s));
    auto addr=a.ip;a.ip=Ipv4::bytes(10,40,0,11);
    EXPECT(!l.ping(a,l.s));EXPECT(sw.blocked[port].source>0);
    a.ip=addr;EXPECT(l.ping(a,l.s));
    l.s.dhcpServerOn=false;l.run(12*SEC);sw.expireBindings();EXPECT(sw.bindings.size()==1);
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
int main(){
    protectedFixtures();
    validation();portChange();
    std::cout<<"Inspection checks "<<checks<<" failed "<<failures<<"\n";
    return failures?1:0;
}
