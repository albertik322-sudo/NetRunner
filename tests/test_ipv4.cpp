// IPv4 end-to-end over multiple MTUs, at endpoints and at a policy boundary.
#include "Cli.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<16)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
using Bytes=std::vector<uint8_t>;
static Ipv4 ip(const char* x){return Ipv4::parse(x).value();}
static Bytes data(size_t n){
    Bytes b(n);for(size_t k=0;k<n;++k)b[k]=uint8_t(k%251);return b;
}
static Bytes packet(size_t n,uint16_t id=1234){
    Ipv4Hdr h;h.src=ip("10.0.0.2");h.dst=ip("10.0.2.2");h.id=id;h.totalLen=uint16_t(n);
    h.ttl=33;h.flagsFrag=0;h.proto=17;
    auto b=data(n);h.write(b.data());return b;
}
static void codec(){
    Engine e;ip4::Reassembly buffer;
    int expired=0;
    auto put=[&](const Bytes& bytes,int scope=0){
        auto h=Ipv4Hdr::parse(bytes.data(),bytes.size());EXPECT(h);
        return buffer.input(e,&buffer,scope,*h,bytes.data(),[&](int domain,const Bytes& first){
            ++expired;EXPECT(domain==2&&first.size()==28);
        });
    };
    using State=ip4::Reassembly::Result;
    for(unsigned n:{68,576,577,1000,1488,1500,1501,1757,2000,4383,8193,32768,65535})
        for(unsigned mtu:{576,577,600,1001,1280,1400,1492,1500}){
            auto original=packet(n);auto parts=ip4::split(original,mtu);
            if(n<=mtu){EXPECT(parts.size()==1&&parts.front()==original);continue;}
            unsigned pos=0;
            for(auto& f:parts){
                auto h=Ipv4Hdr::parse(f.data(),f.size());
                EXPECT(h&&h->totalLen==f.size()&&h->id==1234&&f.size()<=mtu&&ip4::start(*h)==pos);
                EXPECT(&f==&parts.back()?!(h->flagsFrag&ip4::mf):((h->flagsFrag&ip4::mf)&&(f.size()-20)%8==0));
                pos+=unsigned(f.size())-20;
            }
            EXPECT(pos==n-20);
            EXPECT(put(parts.back()).status==State::Waiting);
            EXPECT(put(parts.back()).status==State::Duplicate);
            for(size_t i=parts.size()-1;i>1;--i)EXPECT(put(parts[i-1]).status==State::Waiting);
            auto result=put(parts[0]);
            EXPECT(result.status==State::Delivered&&result.packet==original&&!buffer.storage()&&!buffer.pending());
        }
    auto original=packet(4095);auto parts=ip4::split(original,1500);
    for(auto& part:parts){
        auto more=ip4::split(part,579);
        for(auto& small:more){
            auto result=put(small);
            if(&part==&parts.back() && &small==&more.back())EXPECT(result.packet==original);
            else EXPECT(result.status==State::Waiting);
        }
    }
    auto df=original;wr16(df.data()+6,ip4::df);wr16(df.data()+10,0);wr16(df.data()+10,ipChecksum(df.data(),20));
    EXPECT(ip4::split(df,1500).empty()&&ip4::split(original,64).empty());
    EXPECT(put(parts[0]).status==State::Waiting);auto different=parts[0];different[90]^=1;
    EXPECT(put(different).status==State::Rejected&&!buffer.storage());
    EXPECT(put(parts[0]).status==State::Waiting);auto overlap=parts[1];
    wr16(overlap.data()+6,ip4::mf|1);wr16(overlap.data()+10,0);wr16(overlap.data()+10,ipChecksum(overlap.data(),20));
    EXPECT(put(overlap).status==State::Rejected&&!buffer.pending());
    put(parts[1],1);put(parts[0],2);put(parts[2],3);
    EXPECT(buffer.pending()==3&&buffer.storage()==4075);
    e.runUntil(59*SEC);
    EXPECT(!expired&&buffer.pending()==3);
    put(parts[0],2);e.runUntil(60*SEC);
    EXPECT(expired==1&&buffer.expired==3&&buffer.storage()==0&&buffer.pending()==0);
    for(unsigned i=0;i<100;++i)put(ip4::split(packet(2000,uint16_t(i)),1500).front());
    EXPECT(buffer.pending()==buffer.maxEntries&&buffer.storage()<=buffer.maxStored);
    buffer.reset();e.runUntil(120*SEC);EXPECT(expired==1&&!buffer.pending());
    EXPECT(!ip4::mayReplyWithError(parts[1].data())&&ip4::mayReplyWithError(parts[0].data()));
}
struct Path {
    Engine e;Host a,b;Router l,r;Cli cli;
    std::vector<std::unique_ptr<Link>> cables;
    std::vector<Ipv4Hdr> transit,finalHop;
    std::string log;
    explicit Path(Node::Kind target=Node::Kind::Pc):b(target){
        a.eng=b.eng=l.eng=r.eng=&e;
        a.ip=ip("10.0.0.2");a.gateway=ip("10.0.0.1");b.ip=ip("10.0.2.2");b.gateway=ip("10.0.2.1");
        unsigned n=0;
        for(auto sw:{&l,&r})for(int i=0;i<2;++i){
            auto p=sw->addIface("Gi0/"+std::to_string(i),1'000'000'000);
            p->mac=Mac{{2,1,1,0,1,uint8_t(++n)}};
        }
        a.nic().mac=Mac{{2,1,1,0,2,1}};b.nic().mac=Mac{{2,1,1,0,2,2}};
        l.setIp(0,a.gateway,24);l.setIp(1,ip("10.0.1.1"),24);
        r.setIp(0,ip("10.0.1.2"),24);r.setIp(1,b.gateway,24);
        l.addStaticRoute(ip("10.0.2.0"),24,r.ifaces[0].ip);
        r.addStaticRoute(ip("10.0.0.0"),24,l.ifaces[1].ip);
        cables.push_back(connect(&a.nic(),l.ports[0].get()));
        cables.push_back(connect(l.ports[1].get(),r.ports[0].get()));
        cables.push_back(connect(r.ports[1].get(),&b.nic()));
        for(int i:{1,2})cables[i]->observe=[&,i](const FrameSight& s){
            if(s.dir||rd16(s.frame->data()+12)!=ETH_IPV4)return;
            auto h=Ipv4Hdr::parse(s.frame->data()+14,s.frame->size()-14);EXPECT(h);
            if(h&&h->dst==b.ip)(i==1?transit:finalHop).push_back(*h);
        };
        a.log=[&](const std::string& msg){log+=msg+"\n";};
        setupRouterCli(cli,l);cli.execute("en");cli.execute("conf t");cli.execute("int Gi0/1");
        EXPECT(!cli.execute("ip mtu 575").empty()&&!cli.execute("ip mtu 1501").empty());
        EXPECT(cli.execute("ip mtu 1000").empty()&&l.ipMtu(1)==1000);
        EXPECT(cli.running().find("ip mtu 1000")!=std::string::npos);
        r.ifaces[1].ipMtu=600;
    }
    void advance(Ns span){EXPECT(e.runUntil(e.now()+span,50000));}
    Host::PingJob probe(const std::string& args){
        transit.clear();finalHop.clear();log.clear();
        auto id=a.nextIdent;EXPECT(hostCommand(a,"ping -n 1 "+args).empty());advance(4*SEC);return a.pings.at(id);
    }
};
static void serverOptions(){
    Path p(Node::Kind::Server);
    p.a.wireStacks();p.b.wireStacks();
    auto key=std::string("net.ipv4.tcp_ecn");
    auto get=[&](){return hostCommand(p.b,"sysctl "+key);};
    EXPECT(get()==key+" = 2\n");
    EXPECT(hostCommand(p.a,"sysctl "+key)!=get());
    EXPECT(hostCommand(p.b,"sysctl -w net.ipv4.ip_default_ttl=36")=="net.ipv4.ip_default_ttl = 36\n");
    EXPECT(p.b.defaultTtl()==36);
    for(auto invalid:{"-1","3","2x","","1 1","1;2","1.5"}){
        hostCommand(p.b,"sysctl -w "+key+"="+invalid);
        EXPECT(get()==key+" = 2\n");
    }
    EXPECT(p.a.tcp.listen(4455));
    auto first=p.b.tcp.connect(p.b.ip,p.a.ip,4455);p.advance(200*MS);
    auto peer=p.a.tcp.accept(4455);EXPECT(peer);
    EXPECT(!p.b.tcp.conns.at(first).ecnOk&&p.b.tcp.conns.at(first).timestamps);
    EXPECT(hostCommand(p.b,"sysctl -w "+key+"=1")==key+" = 1\n");
    for(auto knob:{"sack","timestamps","window_scaling"}){
        auto opt=std::string("net.ipv4.tcp_")+knob;
        EXPECT(hostCommand(p.b,"sysctl -w "+opt+"=0")==opt+" = 0\n");
        EXPECT(hostCommand(p.b,"sysctl "+opt)==opt+" = 0\n");
    }
    auto second=p.b.tcp.connect(p.b.ip,p.a.ip,4455);
    // Changing namespace defaults after SYN cannot rewrite negotiated options.
    hostCommand(p.b,"sysctl -w net.ipv4.tcp_ecn=0");
    hostCommand(p.b,"sysctl -w net.ipv4.tcp_sack=1");
    p.advance(200*MS);peer=p.a.tcp.accept(4455);EXPECT(peer);
    const auto& stream=p.b.tcp.conns.at(second);
    EXPECT(stream.ecnOk&&!stream.sack&&!stream.timestamps&&!stream.scaled);
    EXPECT(!p.b.tcp.conns.at(first).ecnOk&&p.b.tcp.conns.at(first).timestamps);
    EXPECT(p.b.tcp.listen(4480));
    auto third=p.a.tcp.connect(p.a.ip,p.b.ip,4480);p.advance(200*MS);
    EXPECT(!p.a.tcp.conns.at(third).ecnOk&&p.a.tcp.conns.at(third).sack);
    hostCommand(p.b,"sysctl -w net.ipv4.tcp_ecn=2");
    auto fourth=p.a.tcp.connect(p.a.ip,p.b.ip,4480);p.advance(200*MS);
    EXPECT(p.a.tcp.conns.at(fourth).ecnOk&&p.a.tcp.conns.at(fourth).sack);
}
static void initialTtl(){
    Path p(Node::Kind::Server);
    auto serverReply=p.probe("10.0.2.2 -i 3");
    EXPECT(serverReply.received==1&&p.finalHop.size()==1&&p.finalHop[0].ttl==1);
    EXPECT(p.log.find("TTL=62")!=std::string::npos); // Fresh 64, two routers in reverse.
    auto clientDefault=p.probe("10.0.2.2");
    EXPECT(clientDefault.received==1&&p.finalHop.size()==1&&p.finalHop[0].ttl==126);
    std::vector<std::pair<int,int>> wire;
    p.cables.back()->observe=[&](const FrameSight& s){
        if(s.frame->size()<34||rd16(s.frame->data()+12)!=ETH_IPV4)return;
        auto h=Ipv4Hdr::parse(s.frame->data()+14,s.frame->size()-14);
        EXPECT(h);
        if(h&&h->src==p.b.ip)wire.emplace_back(h->proto,h->ttl);
    };
    auto emitted=[&](int proto,int ttl){
        return std::find(wire.begin(),wire.end(),std::make_pair(proto,ttl))!=wire.end();
    };
    p.b.wireStacks();p.a.wireStacks();
    p.b.ping(p.a.ip,1);
    auto payload=data(5);
    p.b.udp.sendTo(p.b.ip,5100,p.a.ip,9000,payload.data(),payload.size());
    p.a.udp.sendTo(p.a.ip,5200,p.b.ip,9000,payload.data(),payload.size());
    p.b.tcp.connect(p.b.ip,p.a.ip,8080);
    p.advance(SEC);
    EXPECT(emitted(PROTO_ICMP,64)&&emitted(PROTO_UDP,64)&&emitted(PROTO_TCP,64));
    EXPECT(std::none_of(wire.begin(),wire.end(),[](auto p){return p.second!=64;}));
    const std::string set="netsh interface ipv4 set global defaultcurhoplimit=";
    hostCommand(p.b,set+"37");
    EXPECT(hostCommand(p.b,"netsh interface ipv4 show global").find("37")!=std::string::npos);
    for(auto invalid:{"0","-1","256","64x","257 1",""})hostCommand(p.b,set+invalid);
    EXPECT(p.probe("10.0.2.2").received==1&&p.log.find("TTL=35")!=std::string::npos);
    wire.clear();
    hostCommand(p.b,"ping -n 1 -i 7 10.0.0.2");p.advance(SEC);
    EXPECT(emitted(PROTO_ICMP,7));
    wire.clear();
    hostCommand(p.b,"ping -n 1 10.0.0.2");p.advance(SEC);
    EXPECT(emitted(PROTO_ICMP,37));
    hostCommand(p.b,set+"1");
    EXPECT(p.probe("10.0.2.2").received==0);
    hostCommand(p.b,set+"255");
    EXPECT(p.probe("10.0.2.2").received==1&&p.log.find("TTL=253")!=std::string::npos);
}
static void trafficClass(){
    Path p;
    std::vector<uint8_t> replies;
    p.cables.front()->observe=[&](const FrameSight& s){
        if(s.frame->size()<42||rd16(s.frame->data()+12)!=ETH_IPV4)return;
        auto h=Ipv4Hdr::parse(s.frame->data()+14,s.frame->size()-14);
        if(h&&h->dst==p.a.ip&&h->proto==PROTO_ICMP&&s.frame->data()[34]==ICMP_ECHOREPLY)
            replies.push_back(h->tos);
    };
    EXPECT(p.probe("-Q 0xB8 10.0.2.2").received==1);
    EXPECT(p.finalHop.size()==1&&p.finalHop.front().tos==184);
    EXPECT(p.probe("-Q 187 10.0.0.1").received==1);
    EXPECT(p.probe("10.0.2.2").received==1);
    EXPECT((replies==std::vector<uint8_t>{184,187,0}));
    auto id=p.a.nextIdent;
    for(auto invalid:{"256","0x100","-1","0x","-","10z","0xgg"})
        EXPECT(!hostCommand(p.a,std::string("ping -Q ")+invalid+" 10.0.0.1").empty());
    EXPECT(p.a.nextIdent==id);
}
static void hops(){
    Path p;
    auto job=p.probe("10.0.2.2 -l 1472");
    EXPECT(job.received==1&&p.b.fragments.completed==1&&p.l.fragmentsSent==2&&p.r.fragmentsSent==2);
    EXPECT(p.transit.size()==2&&p.finalHop.size()==3);
    if(p.transit.size()==2&&p.finalHop.size()==3){
        EXPECT(p.transit[0].totalLen==996&&p.transit[1].totalLen==524);
        EXPECT(p.finalHop[0].totalLen==596&&p.finalHop[1].totalLen==420&&p.finalHop[2].totalLen==524);
        EXPECT(ip4::start(p.finalHop[2])==976&&ip4::start(p.finalHop[1])==576);
        for(auto& h:p.finalHop)EXPECT(h.ttl==126&&h.id==p.transit[0].id);
    }
    EXPECT(!p.l.fragments.completed&&!p.r.fragments.completed);
    EXPECT(p.probe("-f -l 572 10.0.2.2").received==1);
    job=p.probe("-f 10.0.2.2 -l 573");
    EXPECT(!job.received&&job.reportedMtu==600&&p.r.mtuErrors==1&&p.log.find("600")!=std::string::npos);
    job=p.probe("-f -l 973 10.0.2.2");
    EXPECT(!job.received&&job.reportedMtu==1000&&p.l.mtuErrors==1&&p.transit.empty());
    job=p.probe("-f -l 1473 10.0.2.2");EXPECT(!job.received&&p.a.mtuErrors==3&&p.transit.empty());
    job=p.probe("-i 1 10.0.2.2");EXPECT(!job.received&&p.log.find("TTL")!=std::string::npos);
    job=p.probe("-l 8192 10.0.2.2");EXPECT(job.received==1&&p.a.fragments.completed==1&&p.a.fragmentsSent==6);
    EXPECT(p.probe("-l 65500 10.0.2.2").received==1);
    EXPECT(p.probe("-l 3020 10.0.1.2").received==1&&p.r.fragments.completed==1);
    for(auto s:{"ping -n 0 10.0.2.2","ping -l 65501 10.0.2.2","ping -f","ping -i 256 10.0.2.2","ping -l 4.5 10.0.2.2"})
        EXPECT(!hostCommand(p.a,s).empty());
    EXPECT(p.cli.execute("no ip mtu").empty()&&p.l.ipMtu(1)==1500);
    EXPECT(p.cli.execute("do show ip traffic").find("1500")!=std::string::npos);
}
static void udpAndAcl(){
    Path p;p.a.wireStacks();p.b.wireStacks();
    auto bytes=data(8300);int received=0;
    EXPECT(p.b.udp.bind(9012));p.b.udp.socks[9012].onReceive=[&](const auto& d){++received;EXPECT(d.data==bytes);};
    auto send=[&](){p.a.udp.sendTo(p.a.ip,5000,p.b.ip,9012,bytes.data(),bytes.size());p.advance(SEC);};
    send();EXPECT(received==1&&p.b.fragments.completed==1);
    for(auto s:{"exit","access-list 102 deny udp any any eq 9012","access-list 102 permit ip any any","int Gi0/0","ip access-group 102 in"})
        EXPECT(p.cli.execute(s).empty());
    send();EXPECT(received==1&&p.l.fragments.completed==1);
    EXPECT(p.probe("-l 4000 10.0.2.2").received==1);
    EXPECT(p.cli.execute("no ip access-group 102 in").empty());send();EXPECT(received==2);
}
// RFC 1812 section 4.3.2.3. Linux returns the complete small datagram,
// capped to fit inside a 576-byte reply. The ICMP checksum covers the quote.
static void quotedDatagram(){
    auto expired=packet(1200);
    expired.resize(28);
    auto timeout=ip4::errorMessage(expired.data(),expired.size(),ICMP_TIME_EXCEEDED,1);
    EXPECT(timeout.size()==36&&ipChecksum(timeout.data(),timeout.size())==0);
    EXPECT(ip4::errorMessage(expired.data(),19,ICMP_TIME_EXCEEDED,1).empty());
    expired[9]=PROTO_ICMP;expired[20]=ICMP_DEST_UNREACH;
    EXPECT(ip4::errorMessage(expired.data(),expired.size(),ICMP_TIME_EXCEEDED,1).empty());
    EXPECT(ip4::errorMessage(expired.data(),20,ICMP_TIME_EXCEEDED,1).empty());
    Path p;p.a.wireStacks();p.b.wireStacks();
    Bytes last;int count=0;
    p.cables[0]->observe=[&](const FrameSight& s){
        const auto* f=s.frame->data();
        if(!s.dir||s.frame->size()<42||rd16(f+12)!=ETH_IPV4||f[23]!=PROTO_ICMP)return;
        const auto* icmp=f+34;
        if(icmp[0]!=ICMP_DEST_UNREACH&&icmp[0]!=ICMP_TIME_EXCEEDED)return;
        auto total=rd16(f+16);
        EXPECT(total>=28&&total<=576&&14u+total<=s.frame->size());
        if(total<28||14u+total>s.frame->size())return;
        EXPECT(ipChecksum(icmp,total-20)==0);
        ++count;last.assign(icmp+8,icmp+total-20);
    };
    for(unsigned size:{6,520,521,1200}){
        auto bytes=data(size);int before=count;
        p.a.udp.sendTo(p.a.ip,5000,p.b.ip,9012,bytes.data(),bytes.size());p.advance(SEC);
        EXPECT(count==before+1);
        EXPECT(last.size()==std::min(28u+size,548u));
        if(last.size()>=28){
            EXPECT(rd16(last.data()+2)==28+size&&rd16(last.data()+22)==9012);
            EXPECT(last.size()-28<=bytes.size()&&std::equal(last.begin()+28,last.end(),bytes.begin()));
        }
    }
    int before=count;p.a.ping(p.b.ip,1,700,false,1);p.advance(SEC);
    EXPECT(count==before+1&&last.size()==548);
}
static void neighborValidation(){
    // Use a real wire. An ARP request supplies an address, not proof that
    // the sender can receive a frame in the opposite direction.
    for(int mode=0;mode<10;++mode){
        Engine e;Host pc,server(Node::Kind::Server);
        pc.eng=server.eng=&e;
        pc.ip=ip("192.0.2.1");server.ip=ip("192.0.2.2");
        pc.nic().mac=Mac{{2,2,3,4,0,1}};server.nic().mac=Mac{{2,2,3,4,0,2}};
        auto cable=connect(&pc.nic(),&server.nic());
        pc.wireStacks();server.wireStacks();
        std::vector<Ns> unicast,discovery;
        cable->observe=[&](const FrameSight& s){
            auto eth=EthHdr::parse(*s.frame);
            if(!eth||eth->ethertype!=ETH_ARP||eth->src!=server.nic().mac)return;
            auto a=ArpPkt::parse(s.frame->data()+14,s.frame->size()-14);
            if(!a||a->op!=ArpPkt::REQUEST)return;
            EXPECT(a->spa==server.ip&&a->tpa==ip("192.0.2.1")&&a->tha.isZero());
            EXPECT(eth->dst.isBroadcast()||eth->dst==pc.nic().mac);
            (eth->dst.isBroadcast()?discovery:unicast).push_back(s.time);
        };
        auto advance=[&](Ns t){EXPECT(e.runUntil(e.now()+t,5000));};
        auto id=pc.nextIdent;
        pc.ping(server.ip,1);advance(20*MS);
        EXPECT(pc.pings.at(id).received==1&&unicast.empty()&&discovery.empty());
        auto target=pc.ip;
        auto learn=[&](Mac sender,bool broadcastReply=false){
            ArpPkt msg;msg.spa=target;msg.sha=sender;msg.tpa=server.ip;
            msg.op=broadcastReply?ArpPkt::REPLY:ArpPkt::REQUEST;
            msg.tha=broadcastReply?server.nic().mac:Mac::zero();
            Bytes data(ArpPkt::LEN);msg.write(data.data());
            server.onFrame(server.nic(),makeFrame(Mac::broadcast(),sender,ETH_ARP,data));
        };
        if(mode==0){
            EXPECT(hostCommand(server,"ip neigh show").find("DELAY")!=std::string::npos);
            server.ping(target,3);
            advance(4950*MS);
            EXPECT(unicast.empty());
            advance(100*MS);
            EXPECT(unicast.size()==1&&unicast.front()>=5*SEC&&unicast.front()<5001*MS);
            EXPECT(hostCommand(server,"ip neigh").find("REACHABLE")!=std::string::npos);
            advance(46*SEC);
            EXPECT(hostCommand(server,"ip neigh").find("STALE")!=std::string::npos&&unicast.size()==1);
            server.ping(target,1);advance(6*SEC);
            EXPECT(unicast.size()==2&&discovery.empty());
        }else if(mode==1){
            pc.ip={};
            advance(5800*MS);
            EXPECT(hostCommand(server,"ip neigh").find("PROBE")!=std::string::npos);
            advance(3*SEC);
            EXPECT(unicast.size()==3&&discovery.empty()&&!server.arpCache.count(target));
            if(unicast.size()==3)EXPECT(unicast[1]-unicast[0]==SEC&&unicast[2]-unicast[1]==SEC);
            server.ping(target,1);advance(5*MS);
            EXPECT(discovery.size()==1);
        }else if(mode==2){
            server.resetNeighbors();
            advance(6*SEC);EXPECT(unicast.empty()&&server.arpCache.empty());
        }else if(mode==3){
            EXPECT(server.tcp.listen(8080));
            pc.tcp.connect(pc.ip,server.ip,8080);advance(6*SEC);
            EXPECT(server.tcp.accept(8080).has_value());
            EXPECT(unicast.empty()&&hostCommand(server,"ip neigh").find("REACHABLE")!=std::string::npos);
        }else if(mode==4){
            // An answer on the second attempt cancels the last attempt.
            pc.ip={};advance(5500*MS);
            pc.ip=target;advance(5*SEC);
            EXPECT(unicast.size()==2&&discovery.empty()&&server.arpCache.count(target));
        }else if(mode==5){
            server.arpCache.clear();
            server.ping(target,1);advance(7*SEC);
            EXPECT(discovery.size()==1&&unicast.empty()&&server.arpCache.count(target));
        }else if(mode==6){
            for(int n=0;n<12;++n){
                advance(500*MS);
                learn(pc.nic().mac);
            }
            EXPECT(unicast.size()==1&&unicast.front()<5001*MS);
            EXPECT(hostCommand(server,"ip neigh").find("REACHABLE")!=std::string::npos);
        }else if(mode==7){
            // The final ACK belongs to a connection using the old path.
            // A different mapping learned in the meantime needs its own proof.
            auto send=server.tcp.output;
            auto changed=pc.nic().mac;changed.b[5]=77;
            server.tcp.output=[&,send](Ipv4 dst,Ipv4 src,const Bytes& seg,ecn::Code code,uint8_t dscp){
                send(dst,src,seg,code,dscp);
                if(seg[13]&TCP_SYN)learn(changed);
            };
            EXPECT(server.tcp.listen(8080));
            pc.tcp.connect(pc.ip,server.ip,8080);advance(200*MS);
            EXPECT(server.tcp.accept(8080).has_value());
            EXPECT(server.arpCache.at(target).mac==changed);
            EXPECT(hostCommand(server,"ip neigh").find("STALE")!=std::string::npos);
        }else if(mode==8){
            advance(124*SEC); // 119 s since the first positive validation.
            unicast.clear();
            server.ping(target,1);advance(7*SEC);
            EXPECT(unicast.empty()&&!server.arpCache.count(target));
        }else{
            server.arpCache.clear();
            learn(pc.nic().mac,true);
            EXPECT(hostCommand(server,"ip neigh").find("STALE")!=std::string::npos);
        }
    }
}
static void arpAndTimers(){
    Path p;
    ArpPkt request;request.op=1;request.sha=p.b.nic().mac;request.spa=ip("10.0.0.9");request.tpa=ip("10.0.0.17");
    std::vector<uint8_t> v(28);request.write(v.data());p.a.onArp(v.data(),v.size());
    EXPECT(!p.a.arpCache.count(request.spa));
    request.tpa=p.a.ip;request.write(v.data());p.a.onArp(v.data(),v.size());EXPECT(p.a.arpCache.count(request.spa));
    request.sha.b[5]=77;request.tpa=ip("10.0.0.8");request.write(v.data());p.a.onArp(v.data(),v.size());
    EXPECT(p.a.arpCache.at(request.spa).mac==request.sha);
    request.sha=Mac::broadcast();request.write(v.data());p.a.onArp(v.data(),v.size());
    EXPECT(!p.a.arpCache.at(request.spa).mac.isBroadcast());
    EXPECT(p.probe("10.0.2.2").arpSum>0&&p.probe("10.0.2.2").arpSum==0);
    p.advance(121*SEC);EXPECT(hostCommand(p.a,"arp -a").find("10.0.0.1")==std::string::npos);
    EXPECT(p.probe("10.0.2.2").arpSum>0);
    int expired=0;
    p.cables.back()->observe=[&](const FrameSight& s){
        auto f=s.frame;auto d=f->data();if(!s.dir||f->size()<62||rd16(d+12)!=ETH_IPV4||d[23]!=1)return;
        if(d[34]==11&&d[35]==1)++expired;
    };
    auto first=ip4::split(packet(2400),1500).front();p.b.onIpv4(first.data(),first.size());
    p.advance(59*SEC);EXPECT(!expired);p.advance(2*SEC);EXPECT(expired==1&&!p.b.fragments.pending());
}
static void pathMtu(){
    Path p;auto& a=p.a;auto& b=p.b;
    a.wireStacks();b.wireStacks();EXPECT(b.tcp.listen(8120));
    auto tx=a.tcp.connect(a.ip,b.ip,8120);p.advance(5*MS);
    auto rx=b.tcp.accept(8120);EXPECT(rx);if(!rx)return;
    auto& t=a.tcp.conns.at(tx);
    EXPECT(t.rcvMss==1460&&t.sndMss==1448&&t.timestamps&&t.sack);
    auto body=data(31337);
    EXPECT(a.tcp.send(tx,body.data(),body.size()));
    auto fake=packet(1500);auto h=*Ipv4Hdr::parse(fake.data(),fake.size());h.flagsFrag=ip4::df;h.proto=6;
    h.write(fake.data());wr16(fake.data()+20,t.localPort);wr16(fake.data()+22,t.remotePort);
    wr32(fake.data()+24,t.sndUna+1);
    EXPECT(!a.tcp.tooBig(a.ip,fake.data(),28,600));wr32(fake.data()+24,t.sndUna);
    EXPECT(!a.tcp.tooBig(b.ip,fake.data(),28,600)&&!a.tcp.tooBig(a.ip,fake.data(),27,600));
    EXPECT(!a.tcp.tooBig(a.ip,fake.data(),28,67)&&!a.tcp.tooBig(a.ip,fake.data(),28,1500));
    p.advance(3*SEC);
    EXPECT(t.sndMss==548&&a.tcp.mtuUpdates==2&&a.mtuErrors==2&&t.unacked.empty());
    EXPECT(!a.tcp.timeouts&&b.tcp.recv(*rx,body.size()+1)==body);
    EXPECT(!a.tcp.tooBig(a.ip,fake.data(),28,500));
    EXPECT(hostCommand(a,"ss -i").find("MSS 548")!=std::string::npos);
    EXPECT(hostCommand(a,"netstat -s").find("MTU 2")!=std::string::npos);
    EXPECT(hostCommand(b,"netstat -an").find("8120    *:*    LISTEN")!=std::string::npos);
    EXPECT(p.l.mtuErrors&&p.r.mtuErrors&&!p.l.fragmentsSent&&!p.r.fragmentsSent);
    for(auto& segment:p.finalHop)EXPECT(segment.totalLen<=600&&(segment.flagsFrag&ip4::df));
    auto cached=a.tcp.connect(a.ip,b.ip,8120);p.advance(10*MS);
    EXPECT(a.tcp.conns.at(cached).sndMss==548);
    p.l.ifaces[1].ipMtu=p.r.ifaces[1].ipMtu=1500;
    p.advance(601*SEC);auto fresh=a.tcp.connect(a.ip,b.ip,8120);p.advance(10*MS);
    EXPECT(a.tcp.conns.at(fresh).sndMss==1448);
    a.ipMtu=800;auto another=a.tcp.connect(a.ip,b.ip,8120);p.advance(10*MS);
    EXPECT(a.tcp.conns.at(another).sndMss==748);
    a.ipMtu=700;
    EXPECT(a.tcp.send(another,body.data(),1000));p.advance(500*MS);
    EXPECT(a.tcp.conns.at(another).sndMss==648&&a.tcp.conns.at(another).unacked.empty());
    EXPECT(p.cli.execute("no ip unreachables").empty()&&!p.l.ifaces.at(1).unreachables);
    EXPECT(p.cli.running().find("no ip unreachables")!=std::string::npos);
    EXPECT(p.cli.execute("ip unreachables").empty()&&p.l.ifaces.at(1).unreachables);
}
// A damaged reply must not satisfy another job, even when the identifier
// and sequence appear to match. The real simulated reply is still pending.
static void echoIdentity(){
    Path p;
    auto id=p.a.nextIdent;
    p.a.ping(p.b.ip,1);p.advance(1);
    auto& job=p.a.pings.at(id);
    EXPECT(job.source==p.a.ip&&job.sent==1&&job.received==0);
    Ipv4Hdr h;h.src=p.b.ip;h.dst=p.a.ip;h.proto=PROTO_ICMP;
    Bytes payload(40);wr16(payload.data()+4,id);wr16(payload.data()+6,1);
    for(int k=0;k<32;++k)payload[8+k]=uint8_t('a'+k%23);
    auto ignore=[&](Bytes message){
        wr16(message.data()+2,0);wr16(message.data()+2,ipChecksum(message.data(),message.size()));
        p.a.onIcmp(h,message.data(),message.size());
        EXPECT(!job.received&&job.sentAt.size()==1);
    };
    payload[1]=1;ignore(payload);payload[1]=0;
    payload[16]^=1;ignore(payload);payload[16]^=1;
    payload[7]=2;ignore(payload);payload[7]=1;
    h.dst=p.a.gateway;ignore(payload);h.dst=p.a.ip;
    auto shortData=payload;shortData.pop_back();ignore(shortData);
    p.advance(SEC);
    EXPECT(job.received==1&&job.sentAt.empty());
    auto elapsed=job.rttSum;
    p.a.onIcmp(h,payload.data(),payload.size());
    EXPECT(job.received==1&&job.rttSum==elapsed);
    p.a.gateway={};
    id=p.a.nextIdent;p.a.ping(p.b.ip,1);p.advance(1);
    EXPECT(!p.a.pings.at(id).failure.empty()&&p.a.pings.at(id).sentAt.empty());
}
int main(){
    serverOptions();
    initialTtl();
    trafficClass();
    neighborValidation();
    quotedDatagram();
    echoIdentity();
    pathMtu();
    codec();hops();udpAndAcl();arpAndTimers();
    std::cout<<"IPv4: "<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}
