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
static void routing(bool ospf,bool multi){
    Lab lab;Host a,b;Router l,m,r;
    lab.pc(a,"10.0.0.5","10.0.0.1");lab.pc(b,"10.0.3.5","10.0.3.1");
    lab.router(l,"10.0.0.1","10.0.1.1");lab.router(m,"10.0.1.2","10.0.2.1");lab.router(r,"10.0.2.2","10.0.3.1");
    lab.wire(a,0,l,0);lab.wire(l,1,m,0);lab.wire(m,1,r,0);lab.wire(r,1,b,0);
    for(auto p:{&l,&m,&r}){
        Cli c;setupRouterCli(c,*p);
        if(ospf)config(c,multi?"router ospf 1\nnetwork 10.0.0.0 0.0.1.255 area 0\nnetwork 10.0.2.0 0.0.1.255 area 1":"router ospf 5\nnetwork 10.0.0.0 0.0.255.255 area 0");
        else config(c,"router rip\nversion 2\nno auto-summary\nnetwork 10.0.0.0");
        config(c,"end");
        auto text=c.execute("sh run");Router copy;lab.router(copy,"0.0.0.0","0.0.0.0");Cli restored;setupRouterCli(restored,copy);
        config(restored,text);EXPECT(routerConfig(copy)==text);lab.e.cancel(&copy);
    }
    // OSPF needs the post-adjacency Router-LSA, then an ABR summary.
    const Ns settle=(ospf?12:4)*SEC;
    lab.e.runUntil(settle,100000);
    EXPECT(lab.e.now()==settle);
    if(ospf){EXPECT(m.neighbors.size()==2);EXPECT(m.database.size()>=3);}
    EXPECT(!l.learned.empty());EXPECT(!r.learned.empty());
    EXPECT(lab.reaches(a,b.ip));EXPECT(lab.reaches(b,a.ip));
    m.ports[1]->up=false;
    lab.e.runUntil(lab.e.now()+(ospf?45:185)*SEC,300000);
    Route best;EXPECT(!l.lookup(b.ip,best));
}
static void vlan(){
    Lab lab;Host a,b;SwitchL2 sw;Router r;
    lab.pc(a,"10.1.0.10","10.1.0.1");lab.pc(b,"10.2.0.10","10.2.0.1");lab.router(r,"0.0.0.0","0.0.0.0");
    for(int i=1;i<=3;++i)sw.addSwitchPort("Fa0/"+std::to_string(i));
    lab.assign(sw);lab.wire(a,0,sw,0);lab.wire(b,0,sw,1);lab.wire(sw,2,r,0);sw.boot(lab.e);
    Cli s,c;setupSwitchCli(s,sw);setupRouterCli(c,r);
    config(s,"vlan 10\nname Red\nvlan 20\nname Green\nint fa0/1\nswitchport access vlan 10\nint fa0/2\nswitchport access vlan 20\nint fa0/3\nswitchport mode trunk\nswitchport trunk allowed vlan 10,20\nend");
    config(c,"int gi0/0.10\nencapsulation dot1q 10\nip address 10.1.0.1 255.255.255.0\nint gi0/0.20\nencapsulation dot1q 20\nip address 10.2.0.1 255.255.255.0\nend");
    EXPECT(lab.reaches(a,b.ip));EXPECT(!a.arpCache.count(b.ip));
    config(c,"access-list 101 deny icmp host 10.1.0.10 any\naccess-list 101 permit ip any any\nint gi0/0.10\nip access-group 101 in\nend");
    EXPECT(!lab.reaches(a,b.ip));
    auto text=routerConfig(r);Router copy;lab.router(copy,"0.0.0.0","0.0.0.0");Cli cl;setupRouterCli(cl,copy);config(cl,text);EXPECT(routerConfig(copy)==text);
    config(c,"int gi0/0.10\nno ip access-group 101 in\nend");EXPECT(lab.reaches(a,b.ip));
    config(s,"int fa0/3\nswitchport trunk allowed vlan 10\nend");EXPECT(!lab.reaches(a,b.ip));
    config(s,"int fa0/1\nswitchport port-security\nswitchport port-security mac-address sticky\nend");
    lab.reaches(a,b.ip);a.nic().mac.b[5]=77;lab.reaches(a,b.ip);EXPECT(!sw.ports[0]->up);
}
static void services(bool relay){
    Lab lab;Host pc,srv;Router r;
    lab.pc(pc,"0.0.0.0");lab.pc(srv,"10.0.1.10","10.0.1.1");
    lab.router(r,"10.0.0.1","10.0.1.1");lab.wire(pc,0,r,0);lab.wire(srv,0,r,1);
    Cli c;setupRouterCli(c,r);
    if(relay){
        srv.dhcpServerOn=true;auto& d=srv.dhcpServer;d.leaseTime=8*SEC;
        d.poolStart=ip("10.0.0.11");d.poolEnd=ip("10.0.0.20");d.gateway=ip("10.0.0.1");d.mask=ip("255.255.255.0");d.serverIp=d.dns=srv.ip;
        config(c,"int gi0/0\nip helper-address 10.0.1.10\nend");
    }else config(c,"ip dhcp excluded-address 10.0.0.1 10.0.0.10\nip dhcp pool LAB\nnetwork 10.0.0.0 255.255.255.0\ndefault-router 10.0.0.1\ndns-server 10.0.1.10\nend");
    srv.dnsServerOn=srv.httpServerOn=true;srv.dnsServer.addA("lab.local",srv.ip);srv.wireStacks();pc.dhcpStart();lab.e.runUntil(8*SEC);
    EXPECT(pc.ip==ip("10.0.0.11"));EXPECT(pc.dnsServerAddr==srv.ip);EXPECT(lab.reaches(pc,srv.ip));
    hostCommand(pc,"ping lab.local");lab.e.runUntil(11*SEC);
    EXPECT(pc.pings.count(2)&&pc.pings.at(2).received>0);
    bool ok=false;
    HttpClient::get(pc.tcp,&lab.e,pc.ip,srv.ip,"lab.local","/",[&](bool done,std::string body){ok=done&&body.find("200 OK")!=std::string::npos;});
    lab.e.runUntil(14*SEC);EXPECT(ok);
    if(relay){
        EXPECT(pc.dhcpClient.leaseExpiry>17*SEC);
        EXPECT(pc.dhcpClient.state==DhcpClient::State::Bound);
        EXPECT(pc.ip==ip("10.0.0.11"));
    }
}
static void tree(){
    Lab lab;SwitchL2 a,b,c;
    for(auto sw:{&a,&b,&c}){sw->addSwitchPort("a");sw->addSwitchPort("b");lab.assign(*sw);}
    lab.wire(a,0,b,0);lab.wire(b,1,c,0);lab.wire(c,1,a,1);
    a.boot(lab.e);b.boot(lab.e);c.boot(lab.e);lab.e.runUntil(40*SEC);
    int blocked=0;
    for(auto sw:{&a,&b,&c}){
        EXPECT(sw->rootId==a.bridgeId());
        for(auto& [p,state]:sw->stpState)if(state==StpPortState::Blocking)++blocked;
    }
    EXPECT(blocked==1);
}
static void interfaceArp(){
    Lab lab;Host a,b;Router r;
    lab.pc(a,"10.1.0.10");lab.pc(b,"10.2.0.10");
    lab.router(r,"10.1.0.1","10.2.0.1");
    lab.wire(r,0,a,0);lab.wire(r,1,b,0);
    r.arpResolve(0,a.ip);r.arpResolve(1,b.ip);
    lab.e.runUntil(20*MS);
    EXPECT(r.ifaces[0].arp.count(a.ip)&&r.ifaces[1].arp.count(b.ip));
    const auto x=ip("10.1.0.90"),y=ip("10.2.0.90");
    r.ipOut(0,x,{});r.ipOut(1,y,{});
    lab.e.runUntil(500*MS);
    EXPECT(r.waiters.size()==2);
    r.ports[0]->up=false;r.carrierChange();
    EXPECT(r.ifaces[0].arp.empty()&&r.ifaces[0].arpPending.empty());
    EXPECT(r.ifaces[1].arp.count(b.ip)&&r.ifaces[1].arpPending.count(y));
    EXPECT(r.waiters.size()==1&&r.waiters.front().ifIndex==1);
    r.ports[0]->up=true;r.carrierChange();
    EXPECT(r.ifaces[1].arp.count(b.ip));
    r.ipOut(0,x,{});
    // An old timeout must not cancel a new probe for the same address.
    lab.e.runUntil(3200*MS);
    EXPECT(!r.ifaces[1].arpPending.count(y)&&r.ifaces[0].arpPending.count(x));
    EXPECT(r.waiters.size()==1&&r.waiters.front().ifIndex==0);
    lab.e.runUntil(3600*MS);
    EXPECT(r.waiters.empty()&&r.ifaces[0].arpPending.empty());
}
int main(){
    interfaceArp();
    Engine e;uint32_t ep=0;bool ran=false;
    e.scheduleWithEpoch(1,&ep,0,[]{});++ep;e.schedule(100,[&](){ran=true;});
    e.runUntil(10);EXPECT(!ran&&e.now()==10);
    for(auto s:{"0","1.2.3.4x","1.2.3.256","10.0.01.1","-1.0.0.0","1..2.3","1.2.3.4 "})EXPECT(!Ipv4::parse(s));
    vlan();tree();services(false);services(true);routing(false,false);routing(true,false);routing(true,true);
    std::cout<<checks<<" checks; failures: "<<failures<<"\n";return failures?1:0;
}
