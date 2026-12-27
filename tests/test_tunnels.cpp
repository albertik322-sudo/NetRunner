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
        EXPECT(request==1&&response==1&&transport>=5);EXPECT(!gre&&!brokenUdp);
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
        EXPECT(r.setTunnel(d).empty());EXPECT(l.setTunnel(c).empty());EXPECT(lab.reaches(a,b.ip));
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
        if(!ipsec){EXPECT(port==51820);if(vpn::wireType(p,n))++wire;mapped=outside;return;}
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
    }else EXPECT(wire>=7&&!esp);
    auto advance=[&](int seconds){auto until=lab.e.now()+seconds*SEC;lab.e.runUntil(until,100000);EXPECT(lab.e.now()==until);};
    auto first=mapped;
    advance(68);
    if(ipsec){
        EXPECT(keep==3&&left.natSent==3&&right.natReceived==3&&right.natSent==0);
        EXPECT(left.sa.inbound()==2&&right.sa.inbound()==2);
    }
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
int main(){
    tunnels(vpn::Kind::Gre);
    if(vpn::wireAvailable){tunnels(vpn::Kind::WireGuard);tunnels(vpn::Kind::AwgModel);tunnels(vpn::Kind::Ipsec);
        throughNat(vpn::Kind::Ipsec);throughNat(vpn::Kind::WireGuard);}
    std::cout<<"Tunnel checks "<<checks<<" failed "<<failures<<"\n";
    return failures?1:0;
}
