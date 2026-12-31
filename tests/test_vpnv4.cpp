#include "Cli.h"
#include "Ldp.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(failures<30)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static Ipv4 ip(const std::string& str){return Ipv4::parse(str).value();}
static bgp::RouteTag tag(const std::string& str){return bgp::routeTag(str).value();}
static void wire(){
    using namespace bgp;
    auto msg=open(64513,ip("10.0.0.1"),90,true,true);Offer o;
    EXPECT(frameSize(msg.data(),msg.size())==int(msg.size()));
    EXPECT(!parseOpen(msg.data()+19,msg.size()-19,o)&&o.vpnv4&&o.as4&&o.refresh);
    msg=open(64513,ip("10.0.0.1"),60,false);
    EXPECT(!parseOpen(msg.data()+19,msg.size()-19,o)&&!o.vpnv4&&o.as4&&!o.refresh);
    EXPECT(routeRefresh(true)[22]==128&&routeRefresh()[22]==1);
    for(auto invalid:{"",":","0:1","1:","1:-1","1:4294967296","65536:65536","1.2.3.4:65536",
                      "0.0.0.0:1","239.1.1.1:42","1:2:3","1.2.3.999:4","4294967296:1","a:1","10.20.30:4"})
        EXPECT(!routeTag(invalid));
    VpnPath path;path.service=24001;path.path.next=ip("10.10.1.1");
    EXPECT(readTargets("10.0.0.1:2,64513:987654,4200000000:7",path.path.targets));
    EXPECT(path.path.targets.size()==3);
    EXPECT(!readTargets("100:1,",path.path.targets)&&path.path.targets.size()==3);
    path.path.extensions[16]={3,15,0,1,2,3,4,5};
    path.path.clusters.push_back(ip("10.2.2.2").v);path.path.originator=path.path.next;
    for(auto name:{"64513:4294967295","4200001234:65535","10.23.0.1:100"}){
        auto rd=tag(name);EXPECT(rd.str()==name);
        for(int bits=0;bits<=32;++bits){
            VpnKey k{rd,{ip("192.0.2.99").v&maskBits(bits),maskBits(bits)}};
            auto b=vpnUpdate(k,&path);Delta d;
            EXPECT(frameSize(b.data(),b.size())==int(b.size())&&b[24]==14&&b[28]==128&&b[29]==12);
            EXPECT(rd32(b.data()+30)==0&&rd32(b.data()+34)==0&&rd32(b.data()+38)==path.path.next.v);
            EXPECT(b[43]==88+bits&&(rd32(b.data()+44)>>8)==((path.service<<4)|1));
            EXPECT(parseUpdate(b.data()+19,b.size()-19,d,true,true)&&!d.treatAsWithdraw&&!d.vpnInvalid&&d.announce.empty()&&d.withdraw.empty());
            EXPECT(d.vpnAnnounce.size()==1&&d.vpnAnnounce.front()==std::make_pair(k,path.service));
            EXPECT(!d.path.next.v&&d.vpnNext==path.path.next);d.path.next=d.vpnNext;
            EXPECT(d.path==path.path);
            auto withdraw=vpnUpdate(k);EXPECT(withdraw[24]==15&&withdraw[29]==88+bits&&withdraw[30]==0x80);
            for(auto compatibility:{0,128,255}){
                withdraw[30]=uint8_t(compatibility);
                EXPECT(parseUpdate(withdraw.data()+19,withdraw.size()-19,d,true,true)&&!d.treatAsWithdraw);
                EXPECT(d.vpnWithdraw.size()==1&&d.vpnWithdraw.front()==k&&d.vpnAnnounce.empty());
            }
        }
    }
    VpnKey k{tag("65000:1"),{ip("10.20.0.0").v,maskBits(16)}};
    auto b=vpnUpdate(k,&path);Delta d;
    for(size_t n=19;n<b.size();++n)EXPECT(!parseUpdate(b.data()+19,n-19,d,true,true));
    for(auto index:{30,46}){
        auto corrupt=b;corrupt[index]^=1;
        EXPECT(parseUpdate(corrupt.data()+19,corrupt.size()-19,d,true,true)&&d.vpnInvalid);
    }
    b[43]=121;EXPECT(!parseUpdate(b.data()+19,b.size()-19,d,true,true));
    path.service=3;EXPECT(vpnUpdate(k,&path).empty());
}
struct Lab {
    Engine e;
    Router west,p,east;
    Host a,b,c,d;
    std::vector<std::unique_ptr<Link>> cables;
    std::vector<std::unique_ptr<StreamHub>> hubs;
    std::vector<std::unique_ptr<ldp::Service>> sessions;
    Ipv4 lo1=ip("10.255.0.1"),lo2=ip("10.255.0.2"),lo3=ip("10.255.0.3");
    unsigned nextMac=1;
    void assign(Node& n){for(auto& x:n.ports)x->mac=Mac{{2,1,1,0,0,uint8_t(nextMac++)}};}
    void link(Node& a,int i,Node& b,int j){
        cables.push_back(connect(a.ports.at(i).get(),b.ports.at(j).get()));
    }
    void run(Ns d=2*SEC){EXPECT(e.runUntil(e.now()+d,250000));}
    bool ping(Host& h,Ipv4 dst){
        auto id=h.nextIdent;h.ping(dst,1);run(500*MS);
        return h.pings.at(id).received==1;
    }
    void device(Router& r,int n,Ipv4 loop){
        r.eng=&e;
        for(int i=0;i<n;++i)r.addIface("Gi0/"+std::to_string(i));
        assign(r);
        int lo=r.loopbackPort(0);r.setIp(lo,loop,32);
        r.ospfId=1;r.ospfNetworks.push_back({ip("10.0.0.0"),ip("0.255.255.255"),0});
    }
    void port(Router& r,int n,const char* addr){
        r.setIp(n,ip(addr),30);r.ifaces[n].helloInterval=1;r.ifaces[n].deadInterval=4;
        EXPECT(r.setLabels(n,true,true));
    }
    void edge(Router& r,int n,Host& h,bool left){
        auto table=n==0?"Blue":"Red";
        auto code=std::to_string((n+1)*100);
        EXPECT(r.labels.add(table)&&r.changeDomain(n,table));
        auto target=tag("65000:"+code);
        bgp::VpnPolicy rule{tag((left?"10.255.0.1:":"10.255.0.3:")+code),{target},{target}};
        EXPECT(r.vpnConfigure(table,&rule));
        h.eng=&e;h.ip=ip(left?"192.168.10.11":"192.168.20.11");
        h.gateway=ip(left?"192.168.10.1":"192.168.20.1");assign(h);
        r.setIp(n,h.gateway,24);link(h,0,r,n);
    }
    void peer(Router& r,Ipv4 remote,bool reflect=false){
        r.bgpAs=65000;auto& peer=r.bgpPeers[remote];
        peer.asn=r.bgpAs;peer.source="Loopback0";peer.client=reflect;peer.vpnv4=true;
    }
    explicit Lab(bool rr=false,bool single=false){
        device(west,3,lo1);device(east,3,lo3);
        edge(west,0,a,true);edge(west,1,c,true);edge(east,0,b,false);edge(east,1,d,false);
        port(west,2,"10.0.12.1");port(east,2,single?"10.0.12.2":"10.0.23.2");
        if(single)link(west,2,east,2);
        else{
            device(p,2,lo2);port(p,0,"10.0.12.2");port(p,1,"10.0.23.1");
            link(west,2,p,0);link(p,1,east,2);
        }
        if(rr){peer(west,lo2);peer(east,lo2);peer(p,lo1,true);peer(p,lo3,true);}
        else{peer(west,lo3);peer(east,lo1);}
        for(auto node:{&west,&east,&p})if(node->eng){
            node->refreshRoutingLinks();hubs.push_back(std::make_unique<StreamHub>(*node));
            sessions.push_back(std::make_unique<ldp::Service>(*node,*hubs.back()));
        }
        run(15*SEC);
    }
    void cable(int i,bool up){
        auto& link=cables.at(i);link->signal=up;
        for(int j:{0,1}){
            ++link->epoch[j];
            if(auto r=dynamic_cast<Router*>(link->end[j]->owner))r->refreshRoutingLinks();
        }
    }
};
static void sameTuple(){
    // Exercise deliberate full tuple overlap independent of ephemeral-port choice.
    Lab l;
    for(auto h:{&l.a,&l.b,&l.c,&l.d})h->wireStacks();
    EXPECT(l.a.ip==l.c.ip&&l.b.ip==l.d.ip);
    EXPECT(l.b.tcp.listen(4455)&&l.d.tcp.listen(4455));
    auto x=l.a.tcp.connect(l.a.ip,l.b.ip,4455,49152);
    auto y=l.c.tcp.connect(l.c.ip,l.d.ip,4455,49152);
    l.run(100*MS);
    auto blue=l.b.tcp.accept(4455),red=l.d.tcp.accept(4455);
    EXPECT(x&&y&&blue&&red);if(!x||!y||!blue||!red)return;
    std::vector<uint8_t> one{1,2,3},two{4,5,6};
    EXPECT(l.c.tcp.send(y,two.data(),two.size()));
    EXPECT(l.a.tcp.send(x,one.data(),one.size()));l.run(100*MS);
    EXPECT(l.b.tcp.recv(*blue,99)==one&&l.d.tcp.recv(*red,99)==two);
    EXPECT(l.b.tcp.send(*blue,two.data(),two.size()));
    EXPECT(l.d.tcp.send(*red,one.data(),one.size()));l.run(100*MS);
    EXPECT(l.a.tcp.recv(x,99)==two&&l.c.tcp.recv(y,99)==one);
}
static void simulation(){
    Lab l;
    auto& w=l.west;auto& e=l.east;
    auto& s=w.bgpPeers.at(l.lo3).session;
    EXPECT(s.state==bgp::Established&&s.vpnv4&&s.local==l.lo1);
    EXPECT(s.received.empty()&&s.sent.empty()&&s.vpnReceived.size()==2&&s.vpnSent.size()==2);
    EXPECT(w.vpnTable.size()==4&&e.vpnTable.size()==4&&l.p.vpnTable.empty());
    EXPECT(w.labels.vpnRoutes.size()==2&&e.labels.vpnRoutes.size()==2&&l.p.labels.vpnRoutes.empty());
    if(w.labels.vpnRoutes.size()!=2||e.labels.vpnRoutes.size()!=2){
        std::cerr<<w.vpnShow()<<e.vpnShow()<<s.reason<<" "<<s.lastReject<<w.forwardingLabels();return;
    }
    Route rt;EXPECT(!w.lookup(l.b.ip,rt)&&!l.p.lookup(l.a.ip,rt)&&!e.lookup(l.a.ip,rt));
    auto blue=w.tableLookup("Blue",l.b.ip),red=w.tableLookup("Red",l.d.ip);
    EXPECT(blue.rule&&red.rule&&blue.rule->labels.size()==2&&red.rule->labels.size()==2);
    if(!blue.rule||!red.rule||blue.rule->labels.size()!=2||red.rule->labels.size()!=2)return;
    const auto full=blue.rule->labels;
    EXPECT(full.front()==red.rule->labels.front()&&full.back()!=red.rule->labels.back());
    EXPECT(l.p.labels.dynamic.at(full.front()).action==mpls::Binding::Pop);
    EXPECT(e.labels.vpnBindings.at(full.back()).vrf=="Blue");
    EXPECT(!e.labels.bind({full.back(),mpls::Binding::Deliver,{},0,"Red"}));
    std::vector<mpls::Stack> stacks;
    for(int i:{4,5})l.cables[i]->observe=[&](const FrameSight& h){
        auto& f=*h.frame;if(f.size()<18||rd16(f.data()+12)!=mpls::etherType)return;
        auto raw=mpls::Packet::parse(f.data()+14,f.size()-14);
        if(!raw||raw->payload.size()<28||raw->payload[9]!=1||raw->payload[20]!=8)return;
        mpls::Stack got;for(auto& item:raw->labels)got.push_back(item.value);stacks.push_back(got);
    };
    auto rx=l.d.nic().rxFrames;EXPECT(l.ping(l.a,l.b.ip));EXPECT(l.d.nic().rxFrames==rx);
    EXPECT(stacks.size()==2&&stacks[0]==full&&stacks[1]==mpls::Stack{full.back()});
    EXPECT(e.labels.vpnBindings.at(full.back()).hits==1);
    rx=l.b.nic().rxFrames;EXPECT(l.ping(l.c,l.d.ip));EXPECT(l.b.nic().rxFrames==rx);
    EXPECT(e.labels.vpnBindings.at(full.back()).hits==1&&l.ping(l.d,l.c.ip));
    EXPECT(w.bgpRefresh(l.lo3,true));l.run();
    EXPECT(s.refreshOut==2&&e.bgpPeers.at(l.lo1).session.refreshIn==2);
    EXPECT(w.showVrf("Blue").find("VPNv4")!=std::string::npos);
    EXPECT(w.forwardingLabels().find(mpls::list(full))!=std::string::npos);
    auto cfg=w.vpnPolicies.at("Blue"),orig=cfg;
    cfg.imports={tag("65000:999")};EXPECT(w.vpnConfigure("Blue",&cfg));l.run();
    EXPECT(s.vpnReceived.size()==2&&w.vpnShow().find("RT импорта")!=std::string::npos);
    EXPECT(!l.ping(l.a,l.b.ip)&&l.ping(l.c,l.d.ip));
    EXPECT(w.vpnConfigure("Blue",&orig));l.run();EXPECT(l.ping(l.a,l.b.ip));
    auto before=s.in;
    l.cable(2,false);l.run();
    EXPECT(s.in>before&&s.vpnReceived.size()==1&&w.labels.vpnRoutes.size()==1);
    EXPECT(!l.ping(l.a,l.b.ip)&&l.ping(l.c,l.d.ip));
    l.cable(2,true);l.run();EXPECT(l.ping(l.a,l.b.ip));
    EXPECT(w.setLabels(2,true,false));l.run();
    EXPECT(s.state==bgp::Established&&s.vpnReceived.size()==2&&w.labels.vpnRoutes.empty());
    EXPECT(!l.ping(l.a,l.b.ip)&&w.vpnShow().find("MPLS")!=std::string::npos);
    EXPECT(w.setLabels(2,true,true));l.run(14*SEC);EXPECT(l.ping(l.a,l.b.ip));
    EXPECT(w.vpnActivate(w.bgpPeers.at(l.lo3),false));l.run(9*SEC);
    EXPECT(s.state==bgp::Established&&!s.vpnv4&&e.labels.vpnRoutes.empty()&&w.labels.vpnRoutes.empty());
    EXPECT(!l.ping(l.c,l.d.ip));
    EXPECT(w.vpnActivate(w.bgpPeers.at(l.lo3),true));l.run(9*SEC);EXPECT(l.ping(l.c,l.d.ip));
    w.bgpPeers.at(l.lo3).maxPrefixes=1;l.run();
    EXPECT(w.bgpPeers.at(l.lo3).limitReached&&w.labels.vpnRoutes.empty());
    e.bgpRemove();EXPECT(e.labels.vpnBindings.empty()&&e.labels.vpnRoutes.empty());
}
static void reflected(){
    Lab l(true);
    Router& w=l.west;
    auto& p=l.p;auto& peer=w.bgpPeers.at(l.lo2);auto& s=peer.session;
    EXPECT(p.vpnTable.size()==4&&p.vpnPolicies.empty()&&p.labels.vpnRoutes.empty()&&p.labels.vpnBindings.empty());
    EXPECT(s.vpnReceived.size()==2&&s.vpnSent.size()==2);
    for(auto& [key,v]:s.vpnReceived){
        EXPECT(v.path.next==l.lo3&&v.path.originator==l.lo3&&v.path.clusters==std::vector<uint32_t>{l.lo2.v});
        EXPECT(l.east.labels.vpnBindings.count(v.service));
    }
    EXPECT(l.ping(l.a,l.b.ip)&&l.ping(l.c,l.d.ip));
    // The reflector is allowed to keep a path but must not send it to
    // the very PE named by NEXT_HOP or to anyone under NO_ADVERTISE.
    auto& inbound=p.bgpPeers.at(l.lo3);
    auto& outbound=p.bgpPeers.at(l.lo1).session;
    EXPECT(!inbound.session.vpnReceived.empty());
    if(inbound.session.vpnReceived.empty())return;
    const auto key=*inbound.session.vpnReceived.begin();
    const auto rejected=s.rejected;
    auto inject=[&](bgp::VpnPath v){
        const auto bytes=bgp::vpnUpdate(key.first,&v,inbound.session.as4);
        p.bgpMessage(l.lo3,inbound,bgp::Update,bytes.data()+19,bytes.size()-19);l.run();
        EXPECT(p.vpnTable.count(key.first)&&s.rejected==rejected);
    };
    auto alt=key.second;alt.path.next=l.lo1;inject(alt);
    EXPECT(!outbound.vpnSent.count(key.first)&&!s.vpnReceived.count(key.first));
    alt=key.second;alt.path.communities.insert(bgp::noAdvertise);inject(alt);
    EXPECT(!outbound.vpnSent.count(key.first)&&!s.vpnReceived.count(key.first));
    inject(key.second);
    EXPECT(s.vpnReceived.count(key.first)&&s.vpnReceived.at(key.first).path.originator==l.lo3);
    // A plain iBGP split horizon forbids re-advertisement to another non-client.
    for(auto& [addr,nb]:p.bgpPeers)nb.client=false;
    l.run();
    EXPECT(p.vpnTable.size()==4&&s.vpnReceived.empty()&&w.labels.vpnRoutes.empty()&&!l.ping(l.a,l.b.ip));
    p.bgpPeers.at(l.lo1).client=true;l.run();EXPECT(l.ping(l.a,l.b.ip));
    // A missing named import policy is a deny, never a shortcut to another VRF.
    peer.inbound="NO-LIST";l.run();
    EXPECT(s.vpnReceived.size()==2&&w.labels.vpnRoutes.empty());
    peer.inbound.clear();l.run();EXPECT(l.ping(l.c,l.d.ip));
    auto& exit=l.east;
    EXPECT(exit.labels.route({"Blue",{ip("203.0.113.0"),24},l.b.ip,{}}));l.run();
    EXPECT(w.tableLookup("Blue",ip("203.0.113.5")).rule&&w.tableLookup("Red",ip("203.0.113.5")).out<0);
    l.cable(2,false);l.run();
    EXPECT(w.tableLookup("Blue",ip("203.0.113.5")).out<0&&s.vpnReceived.size()==1);
    l.cable(2,true);l.run();EXPECT(w.tableLookup("Blue",ip("203.0.113.5")).rule);
}
// Three distinct RDs become a single IPv4 prefix after RT import.
// The lowest originator ID (A) loses on MED to C within AS 65101.
// Only then may B (AS 65102) beat C on originator ID, regardless of RD.
static void importMed(){
    Lab l(false,true);
    auto& w=l.west;
    auto& peer=w.bgpPeers.at(l.lo3);
    const auto subnet=*bgp::parsePrefix("203.0.113.0/24");
    const auto dst=ip("203.0.113.9");
    std::array<int,3> rd{1,2,3};
    do{
        auto key=[&](int i){return bgp::VpnKey{tag("65100:"+std::to_string(rd[i])),subnet};};
        auto update=[&](int i,bool withdraw=false){
            bgp::VpnPath v;
            v.service=24001+i;v.path.next=l.lo3;
            v.path.as={i==1?65102u:65101u};v.path.med=i==0?200:i==1?300:10;
            v.path.originator=ip("10.91.0."+std::to_string(i+1));
            v.path.clusters={l.lo3.v};v.path.targets={tag("65000:100")};
            const auto bytes=bgp::vpnUpdate(key(i),withdraw?nullptr:&v,peer.session.as4);
            EXPECT(bgp::frameSize(bytes.data(),bytes.size())==int(bytes.size()));
            w.bgpMessage(l.lo3,peer,bgp::Update,bytes.data()+19,bytes.size()-19);
            w.vpnChoose();
            EXPECT(peer.session.vpnReceived.count(key(i))==size_t(!withdraw));
        };
        auto chosen=[&](int i){
            auto t=w.tableLookup("Blue",dst);
            EXPECT(t.rule&&t.rule->labels.size()==1&&t.rule->labels.front()==uint32_t(24001+i));
            EXPECT(w.vpnTable.count(key(i))&&w.vpnTable.at(key(i)).active.count("Blue"));
            EXPECT(!w.tableLookup("Red",dst).rule);
        };
        update(0);update(1);update(2);chosen(1);
        update(1,true);chosen(2);
        update(2,true);chosen(0);
        update(0,true);EXPECT(!w.tableLookup("Blue",dst).rule);
    }while(std::next_permutation(rd.begin(),rd.end()));
}
static void adjacent(){
    Lab l(false,true);
    auto& s=l.west.bgpPeers.at(l.lo3).session;
    auto test=[&](){
        auto t=l.west.tableLookup("Blue",l.b.ip);
        return t.rule&&t.rule->labels.size()==1&&l.east.labels.vpnBindings.count(t.rule->labels.front());
    };
    EXPECT(test()&&s.vpnv4&&l.ping(l.a,l.b.ip));
    auto& peer=l.east.bgpPeers.at(l.lo1);
    peer.interval=7;
    auto change=[&](const char* rt){
        auto cfg=l.east.vpnPolicies.at("Blue");
        cfg.exports={tag(rt)};EXPECT(l.east.vpnConfigure("Blue",&cfg));l.run(500*MS);
    };
    change("65000:999");EXPECT(!test());
    change("65000:100");EXPECT(!test()&&peer.session.deferred>0);
    EXPECT(peer.session.vpnLast.size()==1);
    if(peer.session.vpnLast.size()!=1)return;
    const auto due=peer.session.vpnLast.begin()->second+peer.interval*SEC;
    const auto sent=peer.session.updateCount;
    EXPECT(l.e.runUntil(due-1,200000)&&peer.session.updateCount==sent);
    EXPECT(l.e.runUntil(due,200000)&&peer.session.updateCount==sent+1);
    l.run(9*SEC);EXPECT(test()&&l.ping(l.a,l.b.ip));
    l.cable(4,false);l.run();EXPECT(!test());
    l.cable(4,true);l.run(16*SEC);EXPECT(test()&&l.ping(l.a,l.b.ip));
}
static void commands(){
    Router first,copy;
    Cli a,b;for(auto r:{&first,&copy})r->addIface("Gi0/0");
    setupRouterCli(a,first);setupRouterCli(b,copy);
    auto run=[](Cli& cli,const std::string& line){
        auto output=cli.execute(line);EXPECT(output.find('%')!=0);
        if(output.find('%')==0)std::cerr<<cli.prompt()<<line<<" "<<output;
    };
    for(auto line:{"enable","conf t","vrf definition Blue","rd 64512:1","route-target both 64512:200",
                   "route-target import 64512:40","route-target export 10.1.1.1:201","exit","vrf definition Red"})run(a,line);
    EXPECT(a.execute("rd 64512:1").find('%')==0);
    EXPECT(a.execute("route-target import 100:1").find('%')==0);
    for(auto line:{"rd 4200000000:1","route-target both 4200000000:2","exit","int gi0/0","ip vrf forwarding Blue",
                   "ip address 10.20.1.1 255.255.255.0","exit","interface Lo0","ip address 10.0.0.1 255.255.255.255",
                   "exit","router bgp 64512","neighbor 10.0.0.2 remote-as 64512","neighbor 10.0.0.2 update-source lo0",
                   "neighbor 10.0.0.3 remote-as 64513","address-family vpnv4 unicast","neighbor 10.0.0.2 activate"})run(a,line);
    EXPECT(a.execute("neighbor 10.0.0.3 activate").find('%')==0);
    run(a,"exit-address-family");EXPECT(a.mode==Cli::Mode::Bgp);run(a,"end");
    auto config=routerConfig(first);std::istringstream lines(config);std::string line;
    run(b,"enable");run(b,"conf t");
    while(getline(lines,line))run(b,line);
    EXPECT(copy.vpnPolicies.size()==2&&copy.bgpPeers.at(ip("10.0.0.2")).vpnv4);
    EXPECT(copy.ifaces.size()==2&&copy.ifaces.back().loopback&&copy.rid()==ip("10.0.0.1").v);
    EXPECT(routerConfig(copy)==config);
    EXPECT(a.execute("show ip bgp vpnv4 all").find("VPNv4")!=std::string::npos);
    EXPECT(b.execute("show bgp vpnv4 unicast all").find("VPNv4")!=std::string::npos);
    for(auto cmd:{"conf t","vrf definition Red","no rd","exit","no vrf definition Red","end"})run(b,cmd);
    EXPECT(!copy.labels.known("Red")&&copy.vpnPolicies.size()==1);
}
int main(){
    wire();sameTuple();simulation();reflected();importMed();adjacent();commands();
    std::cout<<checks<<" VPNv4 checks, "<<failures<<" failures\n";return failures?1:0;
}
