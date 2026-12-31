#include "Cli.h"
#include "Throughput.h"
#include "Ospf6.h"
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
static void tunnels(vpn::Kind kind){
    Lab lab;Host a,b;Router l,m,r;
    l.tunnelKeys=r.tunnelKeys=std::make_shared<vpn::Keyring>();
    lab.pc(a,"10.0.0.5","10.0.0.1");lab.pc(b,"10.0.3.5","10.0.3.1");
    lab.router(l,"10.0.0.1","192.0.2.1");lab.router(m,"192.0.2.2","198.51.100.1");lab.router(r,"198.51.100.2","10.0.3.1");
    lab.wire(a,0,l,0);lab.wire(l,1,m,0);lab.wire(m,1,r,0);lab.wire(r,1,b,0);
    l.addStaticRoute(Ipv4(),0,m.ifaces[0].ip);r.addStaticRoute(Ipv4(),0,m.ifaces[1].ip);
    a.wireStacks();b.wireStacks();
    auto advance=[&](int seconds=1){auto end=lab.e.now()+seconds*SEC;lab.e.runUntil(end,100000);EXPECT(lab.e.now()==end);};
    EXPECT(!lab.reaches(a,b.ip));
    vpn::Config c;c.kind=kind;c.id=1;c.source=l.ifaces[1].ip;c.endpoint=r.ifaces[0].ip;
    c.local={ip("10.0.0.0"),24};c.remote={ip("10.0.3.0"),24};c.mtu=1240;c.pair=42;
    bool ipsec=kind==vpn::Kind::Ipsec;
    if(ipsec)c.listen=c.port=500;
    auto d=c.mirror(2);EXPECT(d.matches(c));
    auto broken=c;broken.local.bits=30;broken.remote=broken.local;EXPECT(!broken.valid());
    broken=c;broken.mtu=1500;EXPECT(!broken.valid());
    broken=c;broken.source=ip("192.0.2.100");EXPECT(!l.tunnelOnline(broken));
    EXPECT(l.setTunnel(c).empty());EXPECT(r.setTunnel(d).empty());
    {
        Router copy;lab.router(copy,"0.0.0.0","0.0.0.0");
        Cli cli;setupRouterCli(cli,copy);cli.execute("en");cli.execute("conf t");
        auto text=routerConfig(l);std::istringstream input(text);std::string line;
        while(getline(input,line))EXPECT(cli.execute(line).empty());
        EXPECT(routerConfig(copy)==text);
        EXPECT(cli.execute("show tunnels").find("Tunnel1")!=std::string::npos);
        cli.execute("conf t");EXPECT(cli.execute("no tunnel 1").empty());EXPECT(copy.tunnels.empty());
        lab.e.cancel(&copy);
    }
    Route temp;EXPECT(!m.lookup(a.ip,temp)&&!m.lookup(b.ip,temp));
    int plain=0,request=0,response=0,transport=0,awg=0,gre=0,brokenUdp=0,tooLong=0;
    int emptyConfirmations=0;
    lab.cables[1]->observe=[&](const FrameSight& s){
        auto& f=*s.frame;auto h=Ipv4Hdr::parse(f.data()+14,f.size()-14);if(!h)return;
        if(h->src==a.ip||h->src==b.ip||h->dst==a.ip||h->dst==b.ip)++plain;
        if(h->totalLen>1500)++tooLong;
        if(h->proto==47){++gre;return;}
        if(h->proto==50){
            EXPECT(ipsec&&h->totalLen>=56&&rd32(f.data()+34)>255&&rd32(f.data()+38)>0);
            ++transport;return;
        }
        if(h->proto!=17||h->totalLen<32)return;
        auto p=f.data()+34;size_t n=h->totalLen-20;
        if(ipsec){
            EXPECT(n>36&&rd16(p)==500&&rd16(p+2)==500&&!udpChecksum(h->src,h->dst,p,n));
            auto ike=p+8;EXPECT(ike[17]==0x20&&rd32(ike+24)==n-8);
            request+=ike[18]==34;response+=ike[18]==35;return;
        }
        if(udpChecksum(h->src,h->dst,p,n)!=0||rd16(p)!=51820||rd16(p+2)!=51820)++brokenUdp;
        p+=8;n-=8;
        if(auto off=vpn::modelOffset(p,n)){++awg;p+=off;n-=off;}
        int type=vpn::wireType(p,n);request+=type==1;response+=type==2;transport+=type==4;
        if(type==4&&n==32)++emptyConfirmations;
    };
    EXPECT(lab.reaches(a,b.ip));EXPECT(lab.reaches(b,a.ip));
    auto& left=l.tunnels.at(1).state;auto& right=r.tunnels.at(2).state;
    EXPECT(left.ipReceived==2&&right.ipReceived==2);EXPECT(left.ready&&right.ready);
    if(ipsec){
        EXPECT(request==2&&response==2&&transport==4&&!gre);
        EXPECT(left.sa.spiIn()==right.sa.spiOut()&&left.sa.spiOut()==right.sa.spiIn());
        EXPECT(left.sa.inbound()==2&&left.sa.outbound()==2&&right.sa.inbound()==2);
    }else if(kind==vpn::Kind::Gre)EXPECT(gre==4&&!request);
    else{
        // The queued request itself confirms the key. An extra empty packet
        // would consume link capacity and delay data on a slow underlay.
        EXPECT(request==1&&response==1&&transport==4&&emptyConfirmations==0);
        EXPECT(!gre&&!brokenUdp);
        EXPECT((kind==vpn::Kind::AwgModel)==bool(awg));
        EXPECT(left.publicTag==right.remoteTag&&left.remoteTag==right.publicTag);
    }
    auto& page=b.httpServer.pages["/large"];
    for(int i=0;i<32000;++i)page+=char('a'+i%23);
    b.httpServerOn=true;
    int success=0;
    HttpClient::get(a.tcp,&lab.e,a.ip,b.ip,"office.test","/large",[&](bool ok,const std::string& response){
        auto pos=response.find("\r\n\r\n");
        if(ok&&pos!=std::string::npos&&response.substr(pos+4)==page)++success;
    });
    advance(8);EXPECT(success==1);
    EXPECT(!plain&&!tooLong&&left.clamped&&right.clamped);
    if(kind!=vpn::Kind::Gre){
        advance(134);EXPECT(lab.reaches(a,b.ip));advance(2);EXPECT(request>=2&&response>=2);
        if(ipsec){
            auto spi=right.sa.spiIn();
            advance(3301);
            EXPECT(request==4&&response==4&&right.sa.spiIn()!=spi);
            EXPECT(lab.reaches(a,b.ip));
            EXPECT(l.setTunnel(c).empty());
        }
        auto wrong=d;wrong.pair=341;EXPECT(r.setTunnel(wrong).empty());
        EXPECT(!lab.reaches(a,b.ip));EXPECT(r.tunnels.at(2).state.drops>0);
        if(ipsec)EXPECT(r.tunnels.at(2).state.issue.find("IKE_AUTH")!=std::string::npos);
        EXPECT(r.setTunnel(d).empty());EXPECT(l.setTunnel(c).empty());
        if(!ipsec){
            // Initiation without traffic still requires one empty confirmation.
            const int emptyBefore=emptyConfirmations;
            const int framesBefore=transport;
            l.tunnelWire(l.tunnels.at(1),3);
            advance();
            EXPECT(emptyConfirmations==emptyBefore+1&&transport==framesBefore+1);
            EXPECT(r.tunnels.at(2).state.ready&&r.tunnels.at(2).state.ipReceived==0);
        }
        EXPECT(lab.reaches(a,b.ip));
    }
    auto other=d;other.remote={ip("10.0.9.0"),24};EXPECT(r.setTunnel(other).empty());
    if(kind!=vpn::Kind::Gre)EXPECT(l.setTunnel(c).empty());
    EXPECT(!lab.reaches(a,b.ip));
    EXPECT(r.tunnels.at(2).state.drops>0);
    EXPECT(r.setTunnel(d).empty());auto off=c;off.enabled=false;EXPECT(l.setTunnel(off).empty());
    EXPECT(!lab.reaches(a,b.ip));EXPECT(!plain);
    EXPECT(l.setTunnel(c).empty());EXPECT(lab.reaches(a,b.ip));
    lab.cables[1]->signal=false;EXPECT(!lab.reaches(a,b.ip));
    lab.cables[1]->signal=true;advance(4);EXPECT(lab.reaches(a,b.ip));EXPECT(!plain);
}
static void throughNat(vpn::Kind kind) {
    const bool ipsec=kind==vpn::Kind::Ipsec;
    Lab lab;Host a,b;Router l,m,r;
    l.tunnelKeys=r.tunnelKeys=std::make_shared<vpn::Keyring>();
    lab.pc(a,"10.0.0.5","10.0.0.1");lab.pc(b,"10.0.3.5","10.0.3.1");
    lab.router(l,"10.0.0.1","192.0.2.1");lab.router(m,"192.0.2.2","198.51.100.1");lab.router(r,"198.51.100.2","10.0.3.1");
    lab.wire(a,0,l,0);lab.wire(l,1,m,0);lab.wire(m,1,r,0);lab.wire(r,1,b,0);
    l.addStaticRoute(Ipv4(),0,m.ifaces[0].ip);
    m.natInside.insert(0);m.natOutside.insert(1);m.nat.insideGlobal=m.ifaces[1].ip;
    m.nat.timeoutUdp=30*SEC;
    a.wireStacks();b.wireStacks();
    vpn::Config c;c.kind=kind;c.id=1;c.source=l.ifaces[1].ip;c.endpoint=r.ifaces[0].ip;
    c.local={ip("10.0.0.0"),24};c.remote={ip("10.0.3.0"),24};c.pair=42;
    c.publicIp=m.ifaces[1].ip;
    if(ipsec){c.listen=c.port=500;c.mtu=1438;}
    else c.keepalive=12;
    auto d=c.mirror(2);EXPECT(d.matches(c)&&c.matches(d));
    EXPECT(d.endpoint==m.ifaces[1].ip&&!d.publicIp.v);
    if(ipsec){
        d.mtu=1446;
        auto tooBig=c;tooBig.mtu=1439;EXPECT(!tooBig.valid());
        EXPECT(c.overhead()==62&&d.overhead()==54);
    }
    EXPECT(l.setTunnel(c).empty());EXPECT(r.setTunnel(d).empty());
    Router copy;lab.router(copy,"0.0.0.0","0.0.0.0");
    Cli cli;setupRouterCli(cli,copy);cli.execute("en");cli.execute("conf t");
    auto text=routerConfig(l);
    EXPECT(text.find("public-ip 198.51.100.1")!=std::string::npos);
    std::istringstream input(text);std::string line;
    while(getline(input,line))EXPECT(cli.execute(line).empty());
    EXPECT(routerConfig(copy)==text&&copy.tunnels.at(1).cfg.publicIp==c.publicIp);
    int init=0,auth=0,esp=0,keep=0,clear=0,wire=0,raw=0;
    uint16_t mapped=0;
    lab.cables[2]->observe=[&](const FrameSight& s){
        auto& f=*s.frame;auto h=Ipv4Hdr::parse(f.data()+14,f.size()-14);if(!h)return;
        if(h->src==a.ip||h->src==b.ip||h->dst==a.ip||h->dst==b.ip)++clear;
        if(h->proto==50)++raw;
        if(h->proto!=17||h->totalLen<28)return;
        EXPECT(h->totalLen<=1500);
        auto p=f.data()+34;size_t n=h->totalLen-20;
        EXPECT(udpChecksum(h->src,h->dst,p,n)==0&&rd16(p+4)==n);
        auto fromProvider=h->src==c.publicIp;
        auto port=rd16(p+(fromProvider?2:0)),outside=rd16(p+(fromProvider?0:2));
        EXPECT(outside>=1024);
        p+=8;n-=8;
        if(!ipsec){
            const auto type=vpn::wireType(p,n);
            EXPECT(port==51820&&type!=0);
            if(type==4&&n==32)++keep;
            if(type==4&&n>32)++wire;
            init+=type==1;auth+=type==2;mapped=outside;return;
        }
        if(port==500){EXPECT(n>28&&p[18]==34);++init;return;}
        EXPECT(port==4500);mapped=outside;
        if(n==1){EXPECT(p[0]==0xff&&fromProvider);++keep;return;}
        if(n<4){EXPECT(false);return;}
        if(rd32(p)==0){EXPECT(n>=32&&p[22]==35&&rd32(p+28)==n-4);++auth;}
        else{EXPECT(n>=36&&rd32(p)>=256&&rd32(p+4)>0);++esp;}
    };
    EXPECT(lab.reaches(a,b.ip));EXPECT(lab.reaches(b,a.ip));
    auto& left=l.tunnels.at(1).state;auto& right=r.tunnels.at(2).state;
    EXPECT(left.ready&&right.ready&&left.txBytes==right.rxBytes&&right.txBytes==left.rxBytes);
    EXPECT(right.peerPort==mapped&&mapped>=1024);
    if(ipsec){
        EXPECT(init==2&&auth==2&&esp==4&&!keep);
        EXPECT(left.behindNat()&&right.udpEsp()&&!right.behindNat());
        EXPECT(left.pathMtu(c)==1438&&right.pathMtu(d)==1438);
        EXPECT(left.sa.inbound()==2&&right.sa.inbound()==2);
        Cli status;setupRouterCli(status,r);status.execute("en");
        EXPECT(status.execute("show crypto ikev2 sa").find("NAT-T")!=std::string::npos);
    }else EXPECT(init==1&&auth==1&&wire==4&&!keep&&!esp);
    auto advance=[&](int seconds){auto until=lab.e.now()+seconds*SEC;lab.e.runUntil(until,100000);EXPECT(lab.e.now()==until);};
    auto first=mapped;
    advance(68);
    if(ipsec){
        EXPECT(keep==3&&left.natSent==3&&right.natReceived==3&&right.natSent==0);
        EXPECT(left.sa.inbound()==2&&right.sa.inbound()==2);
    }else EXPECT(keep>0&&wire==4);
    EXPECT(lab.reaches(b,a.ip));EXPECT(first==mapped);
    m.nat.table.clear(); // provider expired the bindings, configuration stays in place
    EXPECT(lab.reaches(a,b.ip));
    EXPECT(right.peerPort==mapped&&mapped!=first);
    EXPECT(lab.reaches(b,a.ip));
    if(ipsec){
        auto old=left.sa.spiIn();
        advance(3301);
        EXPECT(left.sa.spiIn()!=old&&left.renewals==1&&right.renewals==1);
        EXPECT(init==4&&auth==4&&left.behindNat()&&right.udpEsp());
        EXPECT(lab.reaches(b,a.ip));
        auto& t=r.tunnels.at(2);Ipv4Hdr outer;outer.src=c.publicIp;outer.dst=d.source;outer.proto=PROTO_UDP;
        for(auto data:std::vector<vpn::Bytes>{{0xff},{0,0},{0,0,0,0},{0x12,0,0,0x33}}){
            auto udp=Router::udpPacket(outer.src,outer.dst,55555,4500,data);
            EXPECT(r.tunnelInput(outer,udp.data(),udp.size()));
            EXPECT(right.peerPort==mapped);
        }
        EXPECT(t.state.drops==3&&lab.reaches(b,a.ip));
    }
    EXPECT(!clear&&!raw);
    lab.e.cancel(&copy);
}
static void mtuScenario(vpn::Kind kind){
    Lab lab;Host a,b;Router l,m,r;
    l.tunnelKeys=r.tunnelKeys=std::make_shared<vpn::Keyring>();
    lab.pc(a,"10.0.0.5","10.0.0.1");lab.pc(b,"10.0.3.5","10.0.3.1");
    lab.router(l,"10.0.0.1","192.0.2.1");lab.router(m,"192.0.2.2","198.51.100.1");lab.router(r,"198.51.100.2","10.0.3.1");
    lab.wire(a,0,l,0);lab.wire(l,1,m,0);lab.wire(m,1,r,0);lab.wire(r,1,b,0);
    l.addStaticRoute(Ipv4(),0,m.ifaces[0].ip);r.addStaticRoute(Ipv4(),0,m.ifaces[1].ip);
    a.wireStacks();b.wireStacks();
    vpn::Config c;c.kind=kind;c.id=1;c.source=l.ifaces[1].ip;c.endpoint=r.ifaces[0].ip;
    c.local={ip("10.0.0.0"),24};c.remote={ip("10.0.3.0"),24};c.mtu=1390;c.pair=42;
    if(kind==vpn::Kind::Ipsec)c.listen=c.port=500;
    auto d=c.mirror(2);EXPECT(l.setTunnel(c).empty());EXPECT(r.setTunnel(d).empty());
    auto& t=l.tunnels.at(1);auto& s=t.state;
    auto test=[&](int size,bool df,bool success){
        auto id=a.nextIdent;a.ping(b.ip,1,size,df);
        EXPECT(lab.e.runUntil(lab.e.now()+2*SEC,100000));
        EXPECT(a.pings.at(id).received==int(success));return a.pings.at(id).reportedMtu;
    };
    bool wg=kind==vpn::Kind::WireGuard||kind==vpn::Kind::AwgModel;
    uint64_t frames=0,broken=0,fragments=0;
    lab.cables[2]->observe=[&](const FrameSight& s){
        auto p=s.frame->data()+14;auto n=s.frame->size()-14;
        if(rd16(p-2)!=ETH_IPV4)return;
        auto h=Ipv4Hdr::parse(p,n);EXPECT(h);
        if(!h)return;
        EXPECT(h->totalLen<=m.ipMtu(1)||s.dir);
        if(h->src==a.ip||h->dst==b.ip||h->src==b.ip||h->dst==a.ip)++broken;
        if(ip4::fragmented(*h))++fragments;
        ++frames;
    };
    EXPECT(test(32,false,true)==0);
    if(wg)EXPECT(s.wirePadding==4);
    EXPECT(test(1362,true,true)==0);EXPECT(test(1363,true,false)==1390);
    EXPECT(s.dfDrops==1&&!s.innerFragments);
    EXPECT(test(1363,false,true)==0);EXPECT(s.innerFragments==2&&b.fragments.completed==1);
    EXPECT(test(9000,false,true)==0);
    EXPECT(b.fragments.completed==2&&a.fragments.completed==2);
    EXPECT(s.innerFragments==9&&!fragments&&!broken);
    l.ifaces[1].ipMtu=1119;
    auto ceiling=l.tunnelMtu(t);
    EXPECT(ceiling==(kind==vpn::Kind::Ipsec?1116:1119)-c.overhead());
    EXPECT(test(ceiling-28,true,true)==0);EXPECT(test(ceiling-27,true,false)==ceiling);
    EXPECT(test(3401,false,true)==0&&s.innerFragments>9);
    l.ifaces[1].ipMtu=1500;
    m.ifaces[1].ipMtu=1012;
    if(!wg){
        EXPECT(test(1300,false,false)==0);
        EXPECT(s.mtuUpdates==1&&l.tunnelOuterMtu(t)==1012&&l.tunnelMtu(t)==1012-c.overhead());
        EXPECT(test(1300,true,false)==1012-c.overhead());
        EXPECT(test(1300,false,true)==0&&!fragments);
        m.ifaces[1].ipMtu=1500;
        EXPECT(lab.e.runUntil(lab.e.now()+601*SEC,100000));
        EXPECT(l.tunnelMtu(t)==1390);
        EXPECT(test(1300,true,true)==0);
    }else{
        EXPECT(test(1300,false,true)==0&&fragments>=2&&r.fragments.completed>0);
    }
    m.ifaces[1].ipMtu=1500;
    r.tunnels.at(2).cfg.mtu=1030;
    auto reverse=r.tunnels.at(2).state.innerFragments;
    EXPECT(test(1300,true,true)==0);
    EXPECT(r.tunnels.at(2).state.innerFragments==reverse+2);
    EXPECT(!broken&&frames>8);
}
enum class StartTraffic {OneWay,FullQueue,BothWays,DataFirst,KeepaliveFirst};
// Drop exactly one response on the way into the left peer. The opposite
// direction stays live, so a transport frame can confirm the session first.
struct CrossingPeer : Router {
    bool loseReply=false;
    int replies=0,firstTransport=0;
    void onFrame(Port& port,const Frame& f) override{
        if(loseReply&&f.size()>=74&&rd16(f.data()+12)==ETH_IPV4){
            auto p=f.data()+14;
            auto h=Ipv4Hdr::parse(p,f.size()-14);
            if(h&&h->proto==17&&rd16(p+22)==51820&&h->totalLen>=60&&h->totalLen<=f.size()-14){
                auto type=vpn::wireType(p+28,h->totalLen-28);
                if(type==2&&++replies==1)return;
                if(type==4&&!firstTransport)firstTransport=h->totalLen-28;
            }
        }
        Router::onFrame(port,f);
    }
};
static void marking(vpn::Kind kind,bool nat,int outer=-1,StartTraffic start=StartTraffic::OneWay){
    Lab lab;Host a,b;CrossingPeer l;Router m,r;
    const bool keepalive=start==StartTraffic::KeepaliveFirst;
    l.loseReply=start==StartTraffic::DataFirst||keepalive;
    l.tunnelKeys=r.tunnelKeys=std::make_shared<vpn::Keyring>();
    lab.pc(a,"10.0.0.5","10.0.0.1");lab.pc(b,"10.0.3.5","10.0.3.1");
    lab.router(l,"10.0.0.1","192.0.2.1");lab.router(m,"192.0.2.2","198.51.100.1");lab.router(r,"198.51.100.2","10.0.3.1");
    lab.wire(a,0,l,0);lab.wire(l,1,m,0);lab.wire(m,1,r,0);lab.wire(r,1,b,0);
    l.addStaticRoute(Ipv4(),0,m.ifaces[0].ip);
    r.addStaticRoute(Ipv4(),0,m.ifaces[1].ip);
    if(nat){
        m.natInside.insert(0);m.natOutside.insert(1);m.nat.insideGlobal=m.ifaces[1].ip;
    }
    a.wireStacks();b.wireStacks();
    vpn::Config c;c.kind=kind;c.id=1;c.source=l.ifaces[1].ip;c.endpoint=r.ifaces[0].ip;
    c.local={ip("10.0.0.0"),24};c.remote={ip("10.0.3.0"),24};c.mtu=1390;c.pair=42;
    c.dscp=outer;
    if(nat)c.publicIp=m.ifaces[1].ip;
    if(kind==vpn::Kind::Ipsec)c.listen=c.port=500;
    auto d=c.mirror(2);EXPECT(l.setTunnel(c).empty());EXPECT(r.setTunnel(d).empty());
    auto& t=l.tunnels.at(1);auto& u=r.tunnels.at(2);
    if(start!=StartTraffic::OneWay){
        // Keep downstream ARP and Ethernet buffer limits out of this test.
        for(auto& cable:lab.cables)cable->profile.queueLimit=512;
        EXPECT(lab.reaches(b,r.ifaces[1].ip));
        if(start!=StartTraffic::FullQueue)EXPECT(lab.reaches(a,l.ifaces[0].ip));
    }
    // Data before the first handshake. A service packet must never borrow
    // the mark of a queued datagram. Vary all six DSCP bits independently.
    std::vector<uint8_t> in,out;
    int dataPackets=0,emptyPackets=0;
    lab.cables[2]->observe=[&](const FrameSight& s){
        auto ip=s.frame->data()+14;
        if(!s.dir&&rd16(ip-2)==ETH_IPV4){
            auto h=Ipv4Hdr::parse(ip,s.frame->size()-14);
            EXPECT(h.has_value());if(!h)return;
            bool body=h->proto==47||h->proto==50||
                (kind==vpn::Kind::Ipsec&&h->proto==17&&rd16(ip+22)==4500&&h->totalLen>=36&&rd32(ip+28));
            if(kind==vpn::Kind::WireGuard&&h->proto==17&&h->totalLen>=60&&
               vpn::wireType(ip+28,h->totalLen-28)==4){
                if(h->totalLen==60)++emptyPackets;else ++dataPackets;
            }
            if(!body)EXPECT(!(h->tos>>2));
            if(c.diffserv()?body:h->tos!=0)out.push_back(h->tos);
        }
    };
    lab.cables[3]->observe=[&](const FrameSight& s){
        auto ip=s.frame->data()+14;
        if(!s.dir&&rd16(ip-2)==ETH_IPV4){
            auto h=Ipv4Hdr::parse(ip,s.frame->size()-14);
            EXPECT(h&&h->src==a.ip&&h->dst==b.ip);
            if(h)in.push_back(h->tos);
        }
    };
    EXPECT(b.udp.bind(3137,b.ip));
    auto make=[&](int i,bool reverse=false){
        auto src=reverse?b.ip:a.ip,dst=reverse?a.ip:b.ip;
        auto pl=Router::udpPacket(src,dst,25314,3137,{uint8_t(i),12,33});
        Router::Bytes all(20);all.insert(all.end(),pl.begin(),pl.end());
        Ipv4Hdr h;h.src=src;h.dst=dst;h.proto=17;h.tos=uint8_t((46-i*9)*4+i);h.id=uint16_t(i+1);
        h.totalLen=uint16_t(all.size());h.write(all.data());return all;
    };
    if(start==StartTraffic::BothWays||l.loseReply){
        // Both peers initiate before either can receive the first datagram.
        // An early drain can rotate packets but leave ECN tags in place.
        EXPECT(a.udp.bind(3137,a.ip));
        std::vector<uint8_t> reverse,expected;
        lab.cables[0]->observe=[&](const FrameSight& s){
            auto ip=s.frame->data()+14;
            if(!s.dir||rd16(ip-2)!=ETH_IPV4)return;
            auto h=Ipv4Hdr::parse(ip,s.frame->size()-14);
            EXPECT(h&&h->src==b.ip&&h->dst==a.ip);
            if(h)reverse.push_back(h->tos);
        };
        for(int i:{0,1,2,3}){
            auto packet=make(i);expected.push_back(packet[1]);
            l.tunnelSend(t,std::move(packet));
            if(!keepalive)r.tunnelSend(u,make(i,true));
        }
        if(keepalive)r.tunnelWire(u,3);
        EXPECT(lab.e.runUntil(lab.e.now()+SEC,100000));
        if(l.loseReply)EXPECT(l.replies==1&&(keepalive?l.firstTransport==32:l.firstTransport>32));
        EXPECT(in==expected&&(keepalive?reverse.empty():reverse==expected));
        EXPECT(out==std::vector<uint8_t>({1,2,3})&&dataPackets==4&&emptyPackets==0);
        EXPECT(t.state.ipReceived==unsigned(keepalive?0:4)&&t.state.ecnOuter==3);
        EXPECT(u.state.ipReceived==4&&u.state.ecnOuter==unsigned(keepalive?0:3));
        for(auto* s:{&t.state,&u.state}){
            EXPECT(s->pendingDs.empty()&&!s->drops);
            EXPECT(!s->ecnRejected&&!s->ecnRelayed);
        }
        return;
    }
    if(start==StartTraffic::FullQueue){
        // At the BoringTun queue limit, an additional datagram is discarded.
        // Neither the confirmation nor the dropped packet consumes an ECN tag.
        std::vector<uint8_t> expected,marks;
        for(int i=0;i<256;++i){
            auto packet=make(i%4);
            expected.push_back(packet[1]);
            if(packet[1]&3)marks.push_back(packet[1]&3);
            l.tunnelSend(t,std::move(packet));
        }
        EXPECT(t.state.pendingDs.size()==256&&!t.state.drops);
        l.tunnelSend(t,make(3));
        EXPECT(t.state.drops==1&&t.state.pendingDs.size()==256);
        EXPECT(lab.e.runUntil(lab.e.now()+SEC,100000));
        EXPECT(t.state.pendingDs.empty()&&dataPackets==256&&emptyPackets==0);
        EXPECT(out==marks&&in==expected&&u.state.ipReceived==256);
        l.tunnelSend(t,make(1));
        EXPECT(lab.e.runUntil(lab.e.now()+SEC,100000));
        EXPECT(t.state.drops==1&&dataPackets==257&&u.state.ipReceived==257&&!out.empty()&&out.back()==1);
        return;
    }
    for(int i:{2,0,1,3})l.tunnelSend(t,make(i));
    if(kind==vpn::Kind::WireGuard)EXPECT(t.state.pendingDs.size()==4);
    EXPECT(lab.e.runUntil(lab.e.now()+SEC,100000));
    if(kind==vpn::Kind::WireGuard)EXPECT(dataPackets==4&&emptyPackets==0);
    EXPECT(t.state.ecnOuter==3&&t.state.pendingDs.empty()&&u.state.ipReceived==4);
    if(!c.diffserv())EXPECT(out==std::vector<uint8_t>({2,1,3}));
    else if(outer==-1)EXPECT(out==std::vector<uint8_t>({114,184,149,79}));
    else EXPECT(out==std::vector<uint8_t>({uint8_t(outer*4+2),uint8_t(outer*4),uint8_t(outer*4+1),uint8_t(outer*4+3)}));
    EXPECT(in==std::vector<uint8_t>({114,184,149,79}));
    auto invalid=make(0);
    r.tunnelDeliver(u,invalid.data(),invalid.size(),ecn::Ce);
    EXPECT(u.state.ecnRejected==1&&u.state.ipReceived==4);
    lab.cables[2]->observe={};lab.cables[3]->observe={};
    // RED on the provider link can signal congestion to the TCP sender
    // inside the tunnel, independently of encryption and NAT.
    auto& profile=lab.cables[2]->profile;
    profile.speedMbps=10;profile.queueLimit=96;profile.queuePolicy=phy::RedEcn;
    StreamHub left(a),right(b);
    perf::Meter tx(left,a.udp),rx(right,b.udp);
    perf::Config options;options.bytes=512u<<10;
    EXPECT(rx.listen(true)&&tx.start(b.ip,options));
    EXPECT(lab.e.runUntil(lab.e.now()+5*SEC,500000));
    EXPECT(tx.state==perf::Meter::Complete&&tx.received().bytes==options.bytes);
    EXPECT(tx.sent().ecn&&tx.sent().reductions>0&&tx.received().marks>0);
    EXPECT(tx.received().marks==u.state.ecnRelayed&&u.state.ecnRelayed==m.ports[1]->ceMarks);
    EXPECT(!t.state.ecnRejected&&u.state.ecnRejected==1);
    std::cout<<vpn::type(kind)<<(nat?" PAT ":" native ")<<tx.received().mbps()<<" Mbps, CE "
             <<tx.received().marks<<", cwnd reductions "<<tx.sent().reductions<<"\n";
}
static void table(){
    // RFC 6040 Figure 4, columns Not-ECT, ECT(1), ECT(0), CE in wire order.
    int result[][4]={{0,0,0,-1},{1,1,1,3},{2,1,2,3},{3,3,3,3}};
    for(unsigned i=0;i<256;++i)for(unsigned j=0;j<4;++j){
        auto ds=uint8_t(i);int want=result[i&3][j];
        auto ok=ecn::decapsulate(ds,ecn::Code(j));
        EXPECT(ok==(want>=0)&&(!ok||ds==uint8_t((i&252)|want)));
    }
}
#include "GreWire.inc"
int main(){
    for(auto k:{'S','O','D','B','R'})greRouting(k);
    greLiveness();greProtection();greCli();greTrafficClass();greV6(false);greV6(true);
    table();marking(vpn::Kind::Gre,false);marking(vpn::Kind::Gre,false,0);marking(vpn::Kind::Gre,false,46);
    if(vpn::wireAvailable){
        marking(vpn::Kind::WireGuard,false,-1,StartTraffic::FullQueue);
        marking(vpn::Kind::WireGuard,false,-1,StartTraffic::BothWays);
        marking(vpn::Kind::WireGuard,false,-1,StartTraffic::DataFirst);
        marking(vpn::Kind::WireGuard,false,-1,StartTraffic::KeepaliveFirst);
        marking(vpn::Kind::Ipsec,true,0);marking(vpn::Kind::Ipsec,false,34);
        for(auto kind:{vpn::Kind::WireGuard,vpn::Kind::AwgModel,vpn::Kind::Ipsec})marking(kind,false);
        for(auto kind:{vpn::Kind::WireGuard,vpn::Kind::Ipsec})marking(kind,true);
    }
    mtuScenario(vpn::Kind::Gre);
    if(vpn::wireAvailable)for(auto k:{vpn::Kind::WireGuard,vpn::Kind::AwgModel,vpn::Kind::Ipsec})mtuScenario(k);
    tunnels(vpn::Kind::Gre);
    if(vpn::wireAvailable){tunnels(vpn::Kind::WireGuard);tunnels(vpn::Kind::AwgModel);tunnels(vpn::Kind::Ipsec);
        throughNat(vpn::Kind::Ipsec);throughNat(vpn::Kind::WireGuard);}
    std::cout<<"Tunnel checks "<<checks<<" failed "<<failures<<"\n";
    return failures?1:0;
}
