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

struct Border:Lab {
    Host inside,outside;
    Router edge;
    Cli box;
    Border(){
        pc(inside,"10.0.0.2","10.0.0.1");pc(outside,"198.51.100.10");
        router(edge,"10.0.0.1","198.51.100.1");wire(inside,0,edge,0);wire(edge,1,outside,0);
        setupRouterCli(box,edge);
        config(box,"int Gi0/0\nip nat inside\nint Gi0/1\nip nat outside\nexit\naccess-list 1 permit 10.0.0.0 0.0.0.255");
        inside.wireStacks();outside.wireStacks();
        inside.httpServerOn=true;inside.httpServer.pages["/"]="inside site";
    }
    void roundtrip(){
        config(box,"end");auto saved=box.execute("sh run");Router restore;Cli c;
        router(restore,"0.0.0.0","0.0.0.0");setupRouterCli(c,restore);
        config(c,saved);EXPECT(routerConfig(restore)==saved);e.cancel(&restore);
    }
    bool http(Ipv4 dst,int port){
        bool works=false,closed=false;
        HttpClient::get(outside.tcp,&e,outside.ip,dst,dst.str(),"/",[&](bool ok,const std::string& msg){
            works=ok&&msg.find("inside site")!=std::string::npos;closed=true;
        },port);
        e.runUntil(e.now()+11*SEC);
        EXPECT(closed);return works;
    }
};
static void published(){
    Border b;auto& n=b.edge.nat;
    config(b.box,"ip nat inside source static tcp 10.0.0.2 80 198.51.100.1 8080\nip nat inside source static udp 10.0.0.2 53 198.51.100.1 5353\nip nat inside source list 1 int gi0/1 overload");
    EXPECT(!b.box.execute("ip nat inside source static tcp 10.0.0.7 80 198.51.100.1 8080").empty());
    EXPECT(!b.box.execute("ip nat inside source static udp 10.0.0.2 0 198.51.100.1 8080").empty());
    EXPECT(!b.box.execute("ip nat inside source static 10.0.0.2 198.51.100.6").empty());
    EXPECT(n.forwards.size()==2);b.roundtrip();
    auto address=ip("198.51.100.1");
    EXPECT(b.http(address,8080));EXPECT(!b.http(address,8081));
    int count=0;
    b.outside.udp.bind(49999);
    b.inside.udp.socks[53].onReceive=[&](const UdpSock::Dgram& pkt){
        EXPECT(pkt.dstIp==b.inside.ip&&pkt.srcIp==b.outside.ip&&pkt.srcPort==49999);
        b.inside.udp.sendTo(b.inside.ip,53,pkt.srcIp,pkt.srcPort,pkt.data.data(),pkt.data.size());
    };
    b.outside.udp.socks[49999].onReceive=[&](const UdpSock::Dgram& pkt){
        EXPECT(pkt.srcIp==address&&pkt.srcPort==5353&&pkt.data.size()==5);++count;
    };
    b.outside.udp.sendTo(b.outside.ip,49999,address,5353,(const uint8_t*)"hello",5);b.e.runUntil(b.e.now()+SEC);
    EXPECT(count==1&&n.incoming>1&&n.outgoing>1);
    n.nextPort=8080;
    EXPECT(n.allocPort(address,PROTO_TCP)==8081);
    EXPECT(b.reaches(b.inside,b.outside.ip));EXPECT(n.table.size()==1);
    if(!n.table.empty()){
        b.outside.nextIdent=n.table.front().igPort;
        auto tx=n.outgoing,rx=n.incoming,rejected=n.rejected;
        EXPECT(b.reaches(b.outside,address));
        EXPECT(tx==n.outgoing&&rx==n.incoming&&n.rejected==rejected);
    }
    EXPECT(b.box.execute("show ip nat translations").find(":8080")!=std::string::npos);
    EXPECT(b.box.execute("clear ip nat translation *").empty());EXPECT(n.table.empty());
    config(b.box,"no ip nat inside source static tcp 10.0.0.2 80 198.51.100.1 8080\nip nat inside source static tcp 10.0.0.2 80 198.51.100.7 8090");
    EXPECT(!b.http(address,8080));EXPECT(b.http(ip("198.51.100.7"),8090));b.roundtrip();
}
static void pools(){
    Border b;auto& n=b.edge.nat;
    config(b.box,"ip nat pool EXT 198.51.100.20 198.51.100.21 netmask 255.255.255.0\nip nat inside source list 1 pool EXT");
    EXPECT(!b.box.execute("ip nat pool EXT 198.51.100.20 198.51.100.28 netmask 255.0.255.0").empty());
    EXPECT(!b.box.execute("ip nat pool EXT 198.51.100.0 198.51.100.2 netmask 255.255.255.0").empty());
    EXPECT(b.reaches(b.inside,b.outside.ip));EXPECT(!n.patEnabled);EXPECT(n.table.size()==1);
    auto first=ip("198.51.100.20"),second=ip("198.51.100.21");
    EXPECT(n.table[0].insideGlobal==first);EXPECT(b.reaches(b.outside,first));
    b.inside.ip=ip("10.0.0.3");EXPECT(b.reaches(b.inside,b.outside.ip));EXPECT(n.table.size()==2&&n.table[1].insideGlobal==second);
    b.inside.ip=ip("10.0.0.4");EXPECT(!b.reaches(b.inside,b.outside.ip));EXPECT(n.exhausted==1);
    EXPECT(!b.box.execute("no ip nat pool EXT").empty());b.roundtrip();
    config(b.box,"ip nat inside source list 1 pool EXT overload");
    for(int i=4;i<12;++i){
        b.inside.ip=Ipv4::bytes(10,0,0,i);EXPECT(b.reaches(b.inside,b.outside.ip));
    }
    EXPECT(n.table.size()==8);
    b.roundtrip();n.age(b.e.now()+120*SEC);EXPECT(n.table.empty());
    config(b.box,"no ip nat inside source list 1 pool EXT overload\nno ip nat pool EXT");
    EXPECT(n.pools.empty()&&!n.dynamic());
    config(b.box,"ip nat inside source static 10.0.0.11 198.51.100.60");
    EXPECT(b.reaches(b.outside,ip("198.51.100.60")));EXPECT(b.reaches(b.inside,b.outside.ip));
    b.roundtrip();
}
static void errors(){
    Border b;
    config(b.box,"ip nat inside source list 1 interface Gi0/1 overload");
    std::string feedback;
    b.inside.log=[&](const std::string& s){feedback+=s;};

    b.inside.udp.sendTo(b.inside.ip,40000,b.outside.ip,5555,(const uint8_t*)"data",4);
    b.e.runUntil(SEC);
    EXPECT(b.edge.nat.incoming==1);
    std::vector<uint8_t> bytes(40);
    for(size_t n=0;n<40;++n){
        bytes.resize(n);EXPECT(!b.edge.nat.translateOut(bytes,0));EXPECT(!b.edge.nat.translateIn(bytes,0));
    }
}
using Bytes=std::vector<uint8_t>;
static Bytes datagram(Ipv4 src,Ipv4 dst,int proto,Bytes body){
    Bytes b(body.size()+20);Ipv4Hdr h;h.src=src;h.dst=dst;h.totalLen=uint16_t(b.size());h.proto=uint8_t(proto);h.write(b.data());
    std::copy(body.begin(),body.end(),b.begin()+20);return b;
}
static void quotations(){
    Nat n;auto client=ip("10.0.0.2"),global=ip("192.0.2.1"),dest=ip("198.51.100.1"),hop=ip("192.0.2.7");
    n.insideGlobal=global;
    auto b=datagram(client,dest,PROTO_UDP,Router::udpPacket(client,dest,33999,53,{1,2,3,4}));
    auto original=b;
    b.back()^=1;EXPECT(!n.translateOut(b,0)&&n.invalidPacket&&n.table.empty());b=original;
    EXPECT(n.translateOut(b,SEC)&&n.table.size()==1);
    auto port=rd16(b.data()+20);
    EXPECT(!udpChecksum(global,dest,b.data()+20,b.size()-20));
    auto other=datagram(client,hop,PROTO_UDP,Router::udpPacket(client,hop,33999,123,{11,55}));
    EXPECT(n.translateOut(other,2*SEC)&&n.table.size()==1&&rd16(other.data()+20)==port);
    mpls::Packet labelled{{{17,3,55}},b};
    auto error=mpls::errorMessage(labelled,ICMP_DEST_UNREACH,4,1250);
    auto icmp=datagram(hop,global,PROTO_ICMP,error);
    auto invalid=icmp;invalid.back()^=1;
    EXPECT(!n.translateIn(invalid,40*SEC)&&n.invalidPacket);
    auto wrong=datagram(hop,ip("192.0.2.8"),PROTO_ICMP,error);
    EXPECT(!n.translateIn(wrong,42*SEC));
    EXPECT(n.translateIn(icmp,90*SEC));
    EXPECT(n.table.front().lastUsed==2*SEC&&rd32(icmp.data()+16)==client.v);
    EXPECT(!ipChecksum(icmp.data()+20,error.size())&&rd16(icmp.data()+26)==1250);
    EXPECT(std::equal(original.begin(),original.end(),icmp.begin()+28));
    EXPECT(mpls::quotedLabels(icmp.data()+20,error.size())=="17 (TTL 55)");
    auto reply=datagram(dest,global,PROTO_UDP,Router::udpPacket(dest,global,53,port,{1,2}));
    EXPECT(n.translateIn(reply,201*SEC)&&rd32(reply.data()+16)==client.v&&rd16(reply.data()+22)==33999);
    n.age(302*SEC);EXPECT(n.table.empty());
    EXPECT(!n.translateIn(icmp,303*SEC)&&n.table.empty());
    auto zero=original;wr16(zero.data()+26,0);
    EXPECT(n.translateOut(zero,305*SEC)&&!rd16(zero.data()+26));
    auto inbound=datagram(dest,global,PROTO_UDP,Router::udpPacket(dest,global,53,rd16(zero.data()+20),{1,2}));
    auto received=inbound;EXPECT(n.translateIn(received,306*SEC));
    auto err=datagram(client,dest,PROTO_ICMP,mpls::errorMessage({{{99,0,1}},received},ICMP_TIME_EXCEEDED,0));
    EXPECT(n.translateOut(err,308*SEC));
    EXPECT(std::equal(inbound.begin(),inbound.end(),err.begin()+28)&&rd32(err.data()+12)==global.v);
    EXPECT(n.table.front().lastUsed==305*SEC);
}
// RFC 5508 REQ-3(b): the transport header in an ICMP error comes after
// the quoted IPv4 options. The quote can end just eight bytes later.
static void optionQuotations(){
    auto client=ip("10.0.0.2"),global=ip("198.51.100.1"),dest=ip("203.0.113.11"),hop=ip("198.51.100.10");
    auto header=[](Bytes& pkt,size_t length){
        wr16(pkt.data()+10,0);wr16(pkt.data()+10,ipChecksum(pkt.data(),length));
    };
    auto options=[&](Bytes pkt,size_t length){
        pkt.insert(pkt.begin()+20,length-20,1); // IPv4 NOP
        pkt[0]=uint8_t(0x40+length/4);
        wr16(pkt.data()+2,uint16_t(pkt.size()));header(pkt,length);return pkt;
    };
    auto error=[](Ipv4 src,Ipv4 dst,const Bytes& quote,size_t count,bool mtu){
        Bytes body(8);body[0]=mtu?ICMP_DEST_UNREACH:ICMP_TIME_EXCEEDED;
        if(mtu){body[1]=4;wr16(body.data()+6,1280);}
        body.insert(body.end(),quote.begin(),quote.begin()+count);
        wr16(body.data()+2,ipChecksum(body.data(),body.size()));
        return datagram(src,dst,PROTO_ICMP,body);
    };
    for(auto proto:{PROTO_UDP,PROTO_ICMP,PROTO_TCP}){
        Nat n;n.insideGlobal=global;n.nextPort=51000;
        Bytes body(1341,0x71);
        if(proto==PROTO_UDP)body=Router::udpPacket(client,dest,41001,5555,Bytes(1333,0x71));
        if(proto==PROTO_ICMP){
            body[0]=ICMP_ECHO;body[1]=0;wr16(body.data()+2,0);wr16(body.data()+4,41001);
            wr16(body.data()+2,ipChecksum(body.data(),body.size()));
        }
        if(proto==PROTO_TCP){
            TcpHdr tcp;tcp.sport=41001;tcp.dport=443;tcp.flags=TCP_ACK;tcp.write(body.data());
            wr16(body.data()+16,tcpChecksum(client,dest,body.data(),body.size()));
        }
        // Establish a regular PAT binding. Only the embedded datagram
        // has options; the outer IPv4 header remains the normal 20 bytes.
        auto local=datagram(client,dest,proto,body),wan=local;
        EXPECT(n.translateOut(wan,SEC));
        EXPECT(rd16(wan.data()+(proto==PROTO_ICMP?24:20))==51000);
        for(size_t ihl:{20,24,60}){
            auto before=options(wan,ihl),after=options(local,ihl);
            for(size_t count:{ihl+8,ihl+18,size_t(548)}){
                auto msg=error(hop,global,before,count,count==548);
                EXPECT(n.translateIn(msg,5*SEC));
                EXPECT(msg==error(hop,client,after,count,count==548));
            }
            auto reject=[&](Bytes bad,size_t count){
                auto msg=error(hop,global,bad,count,true),copy=msg;
                EXPECT(!n.translateIn(msg,6*SEC)&&msg==copy);
            };
            reject(before,ihl+7);                          // truncated transport
            reject(before,ihl-1);                          // truncated IP options
            auto shortIp=before;wr16(shortIp.data()+2,uint16_t(ihl+7));
            header(shortIp,ihl);reject(shortIp,ihl+8);     // padding is not data
            auto fragment=before;wr16(fragment.data()+6,1);
            header(fragment,ihl);reject(fragment,ihl+8);   // non-initial fragment
            before[ihl-1]^=1;reject(before,ihl+8);         // invalid inner checksum
        }
        EXPECT(n.table.size()==1&&n.table.front().lastUsed==SEC);
        if(proto==PROTO_UDP){
            auto inbound=datagram(dest,global,proto,Router::udpPacket(dest,global,5555,51000,{1,2,3}));
            auto received=inbound;EXPECT(n.translateIn(received,7*SEC));
            auto msg=error(client,dest,options(received,24),32,false);
            EXPECT(n.translateOut(msg,8*SEC));
            EXPECT(msg==error(global,dest,options(inbound,24),32,false));
        }
    }
}
static void lifetimes(){
    Nat n;auto ip1=ip("10.0.0.2"),ip2=ip("203.0.113.8");n.insideGlobal=ip("192.0.2.1");
    auto syn=[&](uint8_t flags,Ns now,bool out){
        auto src=out?ip1:ip2,dst=out?ip2:n.insideGlobal;
        TcpHdr h;h.sport=out?49151:80;h.dport=out?80:n.table.at(0).igPort;h.flags=flags;
        Bytes data(20);h.write(data.data());wr16(data.data()+16,tcpChecksum(src,dst,data.data(),20));
        auto b=datagram(src,dst,PROTO_TCP,data);
        EXPECT(out?n.translateOut(b,now):n.translateIn(b,now));
    };
    syn(TCP_SYN,SEC,true);n.age(240*SEC);EXPECT(n.table.size()==1);
    n.age(241*SEC);EXPECT(n.table.empty());
    syn(TCP_SYN,250*SEC,true);syn(TCP_SYN|TCP_ACK,251*SEC,false);syn(TCP_ACK,252*SEC,true);
    n.age(1000*SEC);EXPECT(n.table.at(0).tcpLife==NatTranslation::Established);
    syn(TCP_FIN|TCP_ACK,1001*SEC,true);n.age(1900*SEC);EXPECT(n.table.at(0).tcpLife==NatTranslation::HalfClosed);
    syn(TCP_FIN|TCP_ACK,1901*SEC,false);syn(TCP_ACK,1902*SEC,true);
    EXPECT(n.table.at(0).tcpLife==NatTranslation::Closing);
    n.age(2142*SEC);EXPECT(n.table.empty());
}
static void hairpin(){
    Lab l;Router r;Host pc,server,external;SwitchL2 sw;sw.eng=&l.e;sw.stpEnabled=false;
    l.pc(pc,"10.0.0.8","10.0.0.1");l.pc(server,"10.0.0.2","10.0.0.1");l.pc(external,"192.0.2.100");
    l.router(r,"10.0.0.1","192.0.2.1");
    for(int i=0;i<3;i++)sw.addSwitchPort("Fa"+std::to_string(i));
    l.assign(sw);l.wire(pc,0,sw,0);l.wire(server,0,sw,1);l.wire(r,0,sw,2);l.wire(r,1,external,0);
    auto publicIp=r.ifaces[1].ip;
    Cli box;setupRouterCli(box,r);
    config(box,"int Gi0/0\nip nat inside\nint Gi0/1\nip nat outside\nexit\naccess-list 1 permit 10.0.0.0 0.0.0.255\n"
           "ip nat inside source static tcp 10.0.0.2 80 192.0.2.1 8080\nip nat inside source static udp 10.0.0.2 3000 192.0.2.1 3001\n"
           "ip nat inside source list 1 int gi0/1 overload\nip nat hairpin\nend");
    EXPECT(routerConfig(r).find("ip nat hairpin")!=std::string::npos);
    pc.wireStacks();server.wireStacks();server.httpServerOn=true;server.httpServer.pages["/"]="shared site";
    bool done=false;
    HttpClient::get(pc.tcp,&l.e,pc.ip,publicIp,publicIp.str(),"/",[&](bool ok,const std::string& msg){
        done=ok&&msg.find("shared site")!=std::string::npos;
    },8080);
    EXPECT(l.e.runUntil(5*SEC,100000));EXPECT(done&&r.nat.reflected>4);
    int seen=0;server.udp.bind(3000);pc.udp.bind(5050);
    server.udp.socks[3000].onReceive=[&](const UdpSock::Dgram& pkt){
        EXPECT(pkt.srcIp==publicIp&&pkt.srcPort!=3001&&pkt.dstIp==server.ip);++seen;
        server.udp.sendTo(server.ip,3000,pkt.srcIp,pkt.srcPort,pkt.data.data(),pkt.data.size());
    };
    pc.udp.socks[5050].onReceive=[&](const UdpSock::Dgram& pkt){
        EXPECT(pkt.srcIp==publicIp&&pkt.srcPort==3001&&pkt.data.size()==2400);++seen;
    };
    auto test=[&](){
        Bytes msg(2400,23);pc.udp.sendTo(pc.ip,5050,publicIp,3001,msg.data(),msg.size());
        EXPECT(l.e.runUntil(l.e.now()+SEC,100000));
    };
    auto wanFrames=external.ports[0]->rxFrames;test();
    EXPECT(seen==2&&external.ports[0]->rxFrames==wanFrames);
    config(box,"no ip nat hairpin\nend");test();EXPECT(seen==2);
    config(box,"ip nat hairpin\naccess-list 110 deny udp any host 192.0.2.1 eq 3001\naccess-list 110 permit ip any any\nint Gi0/0\nip access-group 110 in\nend");
    test();EXPECT(seen==2&&r.acls.at(r.findAcl("110")).entries[0].hits==1);
}
static void perRemote(){
    auto host=ip("10.0.0.5"),dst=ip("203.0.113.8"),other=ip("203.0.113.9"),global=ip("192.0.2.1");
    Nat n;n.insideGlobal=global;
    auto send=[&](Ipv4 server,int service,int sec){
        auto packet=datagram(host,server,17,Router::udpPacket(host,server,42550,service,{1,2,3}));
        EXPECT(n.translateOut(packet,sec*SEC));EXPECT(!n.failed&&!n.refused);
        EXPECT(!udpChecksum(global,server,packet.data()+20,11));
        return rd16(packet.data()+20);
    };
    auto port=send(dst,53,0);
    auto receive=[&](Ipv4 from,int service,int sec,bool accept){
        auto pkt=datagram(from,global,17,Router::udpPacket(from,global,service,port,{4,5,6}));
        auto saved=pkt;
        EXPECT(n.translateIn(pkt,sec*SEC)==accept);
        if(accept){
            EXPECT(!n.refused&&rd32(pkt.data()+16)==host.v&&rd16(pkt.data()+22)==42550);
            EXPECT(!udpChecksum(from,host,pkt.data()+20,11));
        }else EXPECT(pkt==saved);
    };
    receive(other,1980,2,true); // EIF, not a fresh outbound contact
    EXPECT(n.flowCount()==1&&n.table.front().lastUsed==0);
    n.filtering=Nat::Address;
    receive(other,53,3,false);EXPECT(n.refused);
    receive(dst,38000,4,true);
    n.filtering=Nat::Endpoint;
    receive(dst,38000,5,false);EXPECT(n.refused);
    receive(dst,53,6,true);
    EXPECT(n.setService(17,53,10));EXPECT(n.setService(17,123,12));
    EXPECT(send(dst,123,7)==port);EXPECT(send(other,5678,8)==port);
    EXPECT(n.table.size()==1&&n.flowCount()==3&&n.created==1);
    receive(dst,53,9,true);receive(dst,53,10,false);
    EXPECT(n.refused&&n.flowCount()==2&&n.ended==1);
    receive(dst,123,18,true);receive(dst,123,19,false);
    EXPECT(n.refused&&n.flowCount()==1&&n.ended==2);
    receive(other,5678,307,true);n.age(308*SEC);
    EXPECT(n.table.empty()&&n.ended==3&&n.expired==1&&n.rejected==4);
    EXPECT(n.setService(17,123,0)&&n.serviceTimeouts.size()==1);
    // Expiring a failed SYN leaves an established connection on the same socket untouched.
    auto tcp=[&](Ipv4 server,uint8_t flags,Ns t,bool out,bool pass=true){
        auto src=out?host:server,target=out?server:global;
        TcpHdr h;h.sport=out?42011:443;h.dport=out?443:port;h.flags=flags;
        Bytes data(20);h.write(data.data());wr16(data.data()+16,tcpChecksum(src,target,data.data(),20));
        auto b=datagram(src,target,PROTO_TCP,data);
        auto before=b;
        EXPECT((out?n.translateOut(b,t):n.translateIn(b,t))==pass);
        if(!pass)EXPECT(b==before);
        if(out&&pass)port=rd16(b.data()+20);
        if(pass)EXPECT(!tcpChecksum(out?global:server,out?server:host,b.data()+20,20));
    };
    tcp(dst,TCP_SYN,310*SEC,true);auto entry=port;
    tcp(dst,TCP_SYN|TCP_ACK,311*SEC,false);tcp(dst,TCP_ACK,312*SEC,true);
    tcp(other,TCP_SYN,314*SEC,true);EXPECT(entry==port&&n.table.size()==1);
    EXPECT(n.table.front().tcpLife==NatTranslation::Shared&&n.flowCount()==2);
    n.age(554*SEC-1);EXPECT(n.flowCount()==2);
    n.age(554*SEC);EXPECT(n.flowCount()==1&&n.table.front().tcpLife==NatTranslation::Established);
    tcp(other,TCP_SYN|TCP_ACK,555*SEC,false,false);
    EXPECT(n.refused&&n.table.front().lastUsed==312*SEC);
    auto bindings=n.created,active=n.outgoing;
    tcp(other,TCP_FIN|TCP_ACK,558*SEC,true,false);
    EXPECT(n.refused&&!n.failed&&n.outgoing==active&&n.flowCount()==1);
    EXPECT(n.created==bindings&&n.table.front().lastUsed==312*SEC&&n.lastDeadline(n.table.front())==86712*SEC);
    EXPECT(n.orphaned==1&&n.rejected==5);
    // With a live binding a reset may answer an incoming SYN from
    // another host. This must not create or refresh a conversation.
    n.filtering=Nat::Independent;
    tcp(other,TCP_SYN,559*SEC,false);tcp(other,TCP_RST|TCP_ACK,559*SEC,true);
    EXPECT(n.flowCount()==1&&n.table.front().lastUsed==312*SEC&&port==entry);
    n.filtering=Nat::Endpoint;
    tcp(other,TCP_SYN,560*SEC,true);tcp(other,TCP_RST|TCP_ACK,561*SEC,false);
    tcp(other,TCP_RST|TCP_ACK,630*SEC,false);
    EXPECT(n.flowCount()==2);n.age(801*SEC);EXPECT(n.flowCount()==1);
    EXPECT(n.table.front().lastUsed==312*SEC&&n.lastDeadline(n.table.front())==86712*SEC);
    tcp(dst,TCP_FIN|TCP_ACK,805*SEC,true);tcp(dst,TCP_FIN|TCP_ACK,806*SEC,false);
    n.age(1046*SEC);EXPECT(n.table.empty()&&n.expired==2);
    auto next=n.nextPort;
    tcp(dst,TCP_RST,1047*SEC,true,false);EXPECT(n.table.empty()&&n.refused);
    tcp(dst,TCP_FIN|TCP_ACK,1048*SEC,true,false);EXPECT(n.table.empty()&&n.refused);
    tcp(dst,TCP_FIN,1049*SEC,true,false);EXPECT(n.table.empty()&&n.refused);
    EXPECT(n.nextPort==next&&n.created==bindings&&!n.failed&&n.orphaned==4&&n.rejected==5);
    // A real SYN can reuse the inside port. A half close still lets data flow back.
    tcp(dst,TCP_SYN,1050*SEC,true);EXPECT(n.created==bindings+1&&port==next);
    tcp(dst,TCP_SYN|TCP_ACK,1051*SEC,false);tcp(dst,TCP_ACK,1052*SEC,true);
    tcp(dst,TCP_FIN|TCP_ACK,1053*SEC,true);tcp(dst,TCP_ACK,1054*SEC,false);
    EXPECT(n.table.front().tcpLife==NatTranslation::HalfClosed&&n.flowCount()==1);
    tcp(dst,TCP_FIN|TCP_ACK,1055*SEC,false);
    EXPECT(n.table.front().tcpLife==NatTranslation::Closing);
    tcp(dst,TCP_SYN,1056*SEC,true);tcp(dst,TCP_RST|TCP_ACK,1057*SEC,false);
    tcp(dst,TCP_FIN|TCP_ACK,1058*SEC,true);
    EXPECT(n.table.front().tcpLife==NatTranslation::Closing);
    n.age(1298*SEC);EXPECT(n.table.empty());
    // Static port publication is a configured rule with no dynamic lifetime.
    EXPECT(n.publish(host,global,6,42011,41000));
    tcp(dst,TCP_FIN|TCP_ACK,1299*SEC,true);
    EXPECT(n.table.empty()&&port==41000&&n.orphaned==4);
}
static void allocation(){
    Border b;auto& n=b.edge.nat;
    config(b.box,"ip nat pool EXT 198.51.100.20 198.51.100.21 netmask 255.255.255.0\n"
         "ip nat inside source list 1 pool EXT overload\nip nat translation preserve-port\nip nat translation parity\n"
         "ip nat translation max-entries 3\nip nat translation filtering address-dependent\n"
         "ip nat translation timeout 90\nip nat translation udp-timeout 181\nip nat translation tcp-timeout 8100\n"
         "ip nat translation icmp-timeout 80\nip nat translation syn-timeout 7\nip nat translation finrst-timeout 45\n"
         "ip nat translation port-timeout tcp 443 34\nip nat translation port-timeout udp 53 60");
    EXPECT(n.maxEntries==3&&n.filtering==Nat::Address&&n.parity&&n.preservePort&&n.paired);
    EXPECT(n.timeoutTcp==8100*SEC&&n.timeoutUdp==181*SEC&&n.timeoutIcmp==80*SEC);
    EXPECT(n.timeoutBasic==90*SEC&&n.timeoutSyn==7*SEC&&n.timeoutFin==45*SEC);
    EXPECT(n.duration(6,443,NatTranslation::Opening)==7*SEC&&n.duration(6,443,NatTranslation::Established)==34*SEC);
    EXPECT(n.duration(17,53,NatTranslation::Idle)==60*SEC&&n.duration(17,123,NatTranslation::Idle)==181*SEC);
    auto before=routerConfig(b.edge);
    for(auto line:{"ip nat translation port-timeout udp 0 10","ip nat translation port-timeout udp 123 0",
                   "ip nat translation tcp-timeout 604801","ip nat translation max-entries 8193",
                   "ip nat translation port-timeout tcp 543","ip nat translation filtering wrong"})
        EXPECT(!b.box.execute(line).empty());
    EXPECT(routerConfig(b.edge)==before);
    b.roundtrip();
    auto first=ip("198.51.100.20"),second=ip("198.51.100.21"),target=b.outside.ip;
    auto send=[&](int addr,int port,int service,bool works){
        auto src=Ipv4::bytes(10,0,0,uint8_t(addr));
        auto pkt=datagram(src,target,17,Router::udpPacket(src,target,port,service,{3,2,1}));
        auto saved=pkt;
        EXPECT(n.translateOut(pkt,b.e.now())==works);
        if(!works)EXPECT(saved==pkt&&n.failed);
    };
    send(2,45001,53,true);send(2,45002,123,true);send(3,45001,59,true);
    EXPECT(n.table.size()==3&&n.flowCount()==3);
    if(n.table.size()!=3)return;
    EXPECT(n.table[0].insideGlobal==first&&n.table[1].insideGlobal==first&&n.table[2].insideGlobal==second);
    EXPECT(n.table[0].igPort==45001&&n.table[1].igPort==45002&&n.table[2].igPort==45001);
    send(4,45001,3040,false);EXPECT(n.exhausted==1&&n.flowCount()==3);
    send(2,45002,1010,true);EXPECT(n.table.size()==3&&n.flowCount()==4);
    EXPECT(b.box.execute("show ip nat translations verbose").find("198.51.100.10:1010")!=std::string::npos);
    EXPECT(b.box.execute("show ip nat statistics").find("address-dependent")!=std::string::npos);
    b.e.runUntil(61*SEC);n.age(b.e.now());EXPECT(n.table.size()==2&&n.flowCount()==3&&n.expired==1);
    send(3,45003,5000,true);EXPECT(n.table.back().igPort==45003);
    config(b.box,"no ip nat translation max-entries\nno ip nat translation udp-timeout\n"
        "no ip nat translation filtering\nno ip nat translation port-timeout tcp 443\nno ip nat translation paired-pool");
    EXPECT(n.filtering==Nat::Independent&&n.serviceTimeouts.size()==1&&n.timeoutUdp==300*SEC&&!n.paired);
    EXPECT(n.maxEntries==8192);
    b.roundtrip();
    config(b.box,"no ip nat inside source list 1 pool EXT overload\nip nat inside source list 1 interface Gi0/1 overload\n"
        "ip nat inside source static udp 10.0.0.100 44000 198.51.100.1 45006");
    n.nextPort=65535;
    send(2,45006,50,true);EXPECT(n.table.back().igPort==1024);
    send(3,45007,50,true);EXPECT(n.table.back().igPort==45007);
    n.nextPort=65535;
    send(4,45007,51,true);EXPECT(n.table.back().igPort==65535);
    send(5,45007,52,true);EXPECT(n.table.back().igPort==1025);
}
static void serverTid(){
    for(auto policy:{Nat::Independent,Nat::Address,Nat::Endpoint}){
        Border b;
        config(b.box,"ip nat inside source list 1 interface Gi0/1 overload");
        auto& n=b.edge.nat;n.filtering=policy;
        auto& c=b.inside.services;auto& s=b.outside.services;
        s.serveFiles(true,true);
        const std::string file(2000,'x');
        EXPECT(s.disk.write("receipt",file));
        hostCommand(b.inside,"tftp 198.51.100.10 get receipt");
        EXPECT(b.e.runUntil(900*MS,20000));
        if(policy==Nat::Endpoint){
            EXPECT(!c.disk.files.count("receipt")&&n.rejected&&n.flowCount()==1&&c.transferCount());
            n.filtering=Nat::Address;
            EXPECT(b.e.runUntil(12*SEC,20000));
            EXPECT(s.tftpRetries>0||c.tftpRetries>0);
        }
        EXPECT(c.disk.files.count("receipt")&&c.disk.files.at("receipt")==file);
        EXPECT(n.table.size()==1&&n.flowCount()>=2&&n.incoming>=4);
    }
}
static void inspectedTransfers(){
    for(bool upload:{false,true})for(bool negotiate:{false,true})for(bool allow:{false,true}){
        Border b;
        config(b.box,"ip nat inside source list 1 interface Gi0/1 overload\nip nat translation filtering address-dependent");
        auto& f=b.edge.firewall;f.defaults();
        fw::Rule rule(fw::LAN,fw::WAN);rule.proto=17;rule.port=69;rule.tftp=allow;
        rule.source="10.0.0.0/25";rule.target="198.51.100.8/29";
        EXPECT(rule.compile());f.rules={rule};
        auto& c=b.inside.services;auto& s=b.outside.services;
        s.serveFiles(true,true);
        const std::string file(5031,'q');
        auto& from=upload?c:s;auto& to=upload?s:c;
        EXPECT(from.disk.write("receipt",file));
        hostCommand(b.inside,std::string("tftp 198.51.100.10 ")+(upload?"put":"get")+" receipt"+
                       (negotiate?" blksize 1428 windowsize 4 tsize timeout 2":""));
        EXPECT(b.e.runUntil(900*MS,20000));
        if(!allow){
            EXPECT(!to.disk.files.count("receipt")&&f.blocked&&f.relatedTransfers==0);
            EXPECT(f.sessions.size()==1);continue;
        }
        EXPECT(to.disk.files.count("receipt")&&to.disk.files.at("receipt")==file);
        EXPECT(f.relatedTransfers==1&&f.sessions.size()==2&&f.answers>=1&&f.blocked==0);
        int data=0,request=0;
        for(auto& [key,session]:f.sessions){
            EXPECT(key.dst.address=="198.51.100.10"&&key.src.address=="10.0.0.2");
            if(session.transfer){++data;EXPECT(key.dst.port!=69&&session.sent&&session.received);}
            else{++request;EXPECT(key.dst.port==69&&!session.expect.request());}
        }
        EXPECT(data==1&&request==1);
    }
}
static void stateTimer(){
    auto client=ip("10.0.0.2"),server=ip("198.51.100.10");
    fw::Screen f;f.defaults();f.maxSessions=2;f.timeouts.udp=4;f.timeouts.exchange=12;
    fw::Rule rule(fw::LAN,fw::WAN);rule.proto=17;rule.port=69;rule.tftp=true;
    rule.source="10.0.0.0/25";EXPECT(rule.compile());f.rules={rule};
    auto inspect=[&](bool back,uint16_t port,Bytes body,Ns when,bool commit=true){
        auto src=back?server:client,dst=back?client:server;
        auto udp=Router::udpPacket(src,dst,back?port:41000,back?41000:port,body);
        auto flow=fw::Flow::parse(back?fw::WAN:fw::LAN,back?fw::LAN:fw::WAN,
            src.str(),dst.str(),17,udp.data(),udp.size());
        f.expire(when);auto result=f.decide(flow,when);
        if(commit)f.commit(result,when);
        return result.allow;
    };
    Bytes get{0,1,'r',0,'o','c','t','e','t',0},first{0,3,0,1,'x'};
    EXPECT(inspect(false,69,get,0));
    EXPECT(!inspect(true,55000,{0,4,0,0},SEC));
    EXPECT(!inspect(true,55000,{0,6,'t','s','i','z','e',0,'1',0},SEC));
    EXPECT(inspect(true,55000,first,SEC,false));
    EXPECT(!f.relatedTransfers&&f.sessions.size()==1);
    EXPECT(inspect(true,55000,first,2*SEC)&&f.relatedTransfers==1);
    EXPECT(!inspect(true,56000,first,3*SEC));
    EXPECT(f.sessions.size()==2);f.expire(4*SEC);EXPECT(f.sessions.size()==1&&f.expired==1);
    EXPECT(inspect(false,55000,{0,4,0,1},6*SEC));
    f.expire(18*SEC-1);EXPECT(!f.sessions.empty());
    f.expire(18*SEC);EXPECT(f.sessions.empty()&&f.expired==2);
    EXPECT(inspect(false,69,get,20*SEC));EXPECT(!inspect(true,55000,first,24*SEC));
    EXPECT(f.relatedTransfers==1&&f.sessions.empty());
    EXPECT(inspect(false,69,{0,1,1,2},25*SEC));EXPECT(!inspect(true,55000,first,26*SEC));
    f.maxSessions=1;
    EXPECT(inspect(false,69,get,26*SEC));EXPECT(!inspect(true,55000,first,27*SEC));
    EXPECT(f.sessions.size()==1);
}
int main(){
    inspectedTransfers();stateTimer();
    perRemote();allocation();serverTid();
    published();pools();errors();quotations();optionQuotations();lifetimes();hairpin();
    std::cout<<"NAT: "<<checks<<" checks, "<<failures<<" failed\n";return failures?1:0;
}
