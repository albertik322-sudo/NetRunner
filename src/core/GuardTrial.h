// Isolated access-port exercises. No host networking, no raw sockets, no
// addresses or traffic from the student's endpoints. Use a disposable link
// and observation port, passing normal frames through the production switch.
#pragma once
#include "Host.h"
#include "SwitchL2.h"
namespace net {
enum class AccessTest { ExtraServer,UnboundArp,UnboundIp,Burst,ExtraSwitch };
struct AccessResult {
    int offered=0,passed=0;
    bool stopped=false,limited=false;
    std::string mechanism;
};
inline AccessResult checkAccess(const SwitchL2& source,Port* port,AccessTest kind){
    AccessResult report;
    auto& config=source.portCfg.at(port);
    if(config.group||config.mode!=SwitchL2::PortMode::Access||!config.dynamic.empty())return report;
    auto vlan=config.accessVlan;
    Engine e;SwitchL2 sw,extra;
    Host a(Node::Kind::Server),b;
    a.eng=b.eng=&e;
    a.nic().mac=Mac{{2,0,0x5e,1,1,1}};b.nic().mac=Mac{{2,0,0x5e,1,1,2}};
    a.ip=Ipv4::bytes(192,0,2,31);b.ip=Ipv4::bytes(192,0,2,41);
    // An unregistered lab workstation, never a copy of a real client's MAC.
    while(source.bindings.count(SwitchL2::macKey(vlan,a.nic().mac))||config.learned.count(a.nic().mac))
        if(!++a.nic().mac.b[5])++a.nic().mac.b[4];
    a.wireStacks();b.wireStacks();
    auto input=sw.addSwitchPort("test"),monitor=sw.addSwitchPort("monitor");
    input->mac=Mac{{2,0,0x5e,1,2,1}};monitor->mac=Mac{{2,0,0x5e,1,2,2}};
    sw.vlanCreate(vlan);sw.portCfg[input]=config;
    auto& tap=sw.portCfg[monitor];tap.accessVlan=vlan;tap.dhcpTrusted=true;tap.arpTrusted=true;
    sw.arpChecks=source.arpChecks;
    sw.snooping=source.snooping;sw.snoopVlans=source.snoopVlans;sw.inspectVlans=source.inspectVlans;
    auto other=extra.addSwitchPort("uplink");other->mac=Mac{{2,0,0x5e,1,3,1}};
    auto first=connect(kind==AccessTest::ExtraSwitch?other:&a.nic(),input),second=connect(monitor,&b.nic());
    sw.boot(e);
    auto matches=[&](const FrameSight& s){
        auto eth=EthHdr::parse(*s.frame);if(!eth)return false;
        if(kind==AccessTest::ExtraSwitch)return eth->dst==stpMulticast();
        if(eth->src!=a.nic().mac)return false;
        if(kind==AccessTest::UnboundArp||kind==AccessTest::Burst)return eth->ethertype==ETH_ARP;
        return eth->ethertype==ETH_IPV4;
    };
    first->observe=[&](const FrameSight& s){if(s.dir==0&&matches(s))++report.offered;};
    second->observe=[&](const FrameSight& s){if(s.dir==0&&matches(s))++report.passed;};
    switch(kind){
    case AccessTest::ExtraServer:{
        auto& pool=a.dhcpServer;pool.serverIp=a.ip;pool.poolStart=Ipv4::bytes(192,0,2,70);
        pool.poolEnd=Ipv4::bytes(192,0,2,75);pool.mask=Ipv4(maskBits(24));pool.prefixLen=24;
        a.dhcpServerOn=true;b.ip={};b.dhcpStart();break;
    }
    case AccessTest::UnboundArp:a.arpSendRequest(b.ip);break;
    case AccessTest::UnboundIp:
        a.arpCache[b.ip]={b.nic().mac,0,true};a.ping(b.ip,1);break;
    case AccessTest::Burst:
        // A registered workstation can also send a burst. Do not let DAI
        // mask the observed rate limiter by dropping its very first frame.
        sw.setBinding(input,a.nic().mac,a.ip,vlan);
        for(int i=0;i<64;++i)e.schedule(i*10*MS,[&a](){a.arpSendRequest(Ipv4::bytes(192,0,2,254));});
        break;
    case AccessTest::ExtraSwitch:
        extra.eng=&e;extra.rootId=extra.bridgeId();extra.sendBpdu(extra,other);break;
    }
    if(!e.runUntil(900*MS,5000))return {};
    if(!sw.guardLog.empty())report.mechanism=sw.guardLog.back().feature;
    report.stopped=report.offered>0&&report.passed==0&&!report.mechanism.empty();
    report.limited=report.offered>report.passed&&report.passed>0&&sw.members[input].drops>0;
    if(kind==AccessTest::Burst&&sw.faults.count(input)){
        report.mechanism="DAI · порт отключён";
        report.limited=false; // err-disable is not a continuous broadcast policer
    }
    if(kind==AccessTest::ExtraSwitch){
        report.stopped=!input->up&&sw.blocked[input].guard==1;
        report.passed=report.stopped?0:report.offered;
    }
    return report;
}
} // namespace net
