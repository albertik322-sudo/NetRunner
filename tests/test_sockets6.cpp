#include "Transport6.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<30)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
using A=v6::Address;
using Bytes=v6::Bytes;
static A ip(const std::string& str){return A::parse(str).value();}
static v6::Config manual(std::string addr,std::string gateway={}){
    v6::Config cfg;cfg.mode=v6::Manual;cfg.ip=ip(addr);
    if(!gateway.empty())cfg.gateway=ip(gateway);
    return cfg;
}
struct Lab {
    Engine engine;
    Host a,b{Node::Kind::Server};Router r;
    std::unique_ptr<Link> l1,l2;
    v6::Stack left{a,engine},right{b,engine},router{r,engine};
    A origin=ip("2001:db8:1::10"),target=ip("2001:db8:2::53");
    bool valid=true;
    std::map<int,int> kinds;
    std::map<std::tuple<A,A,int,int,int>,uint32_t> labels;
    std::vector<std::string> requests;
    std::vector<int> mss;
    Lab(bool fw=false,bool narrow=false,bool automatic=false){
        a.eng=b.eng=r.eng=&engine;
        r.addIface("Gi0/0");r.addIface("Gi0/1");
        a.nic().mac=Mac{{2,1,1,1,1,1}};b.nic().mac=Mac{{2,1,1,1,1,4}};
        r.ports[0]->mac=Mac{{2,1,1,1,1,2}};r.ports[1]->mac=Mac{{2,1,1,1,1,3}};
        l1=net::connect(&a.nic(),r.ports[0].get());l2=net::connect(r.ports[1].get(),&b.nic());
        l1->observe=l2->observe=[this](const FrameSight& s){
            auto& f=*s.frame;
            if(rd16(f.data()+12)!=ETH_IPV6){valid=false;return;}
            auto p=f.data()+14;auto h=v6::Header::parse(p,f.size()-14);
            if(!h){valid=false;return;}
            ++kinds[h->next];
            if(h->next==v6::Fragment)return;
            p+=40;
            if(h->sum(p,h->length)){valid=false;return;}
            if(h->next==v6::ICMP||h->length<8)return;
            unsigned src=rd16(p),dst=rd16(p+2);
            if(h->next==17){
                if(!rd16(p+6))valid=false;
                if(src==546||src==547)return;
            }
            if(!h->label)valid=false;
            auto key=std::make_tuple(h->src,h->dst,h->next,src,dst);
            if(!labels.emplace(key,h->label).second&&labels.at(key)!=h->label)valid=false;
            if(h->next==6){
                auto tcp=TcpHdr::parse(p,h->length);if(!tcp){valid=false;return;}
                auto size=tcp->headerLen();
                if(auto m=tcp->mssOption())mss.push_back(*m);
                if(dst==80&&h->length>size)requests.emplace_back(reinterpret_cast<const char*>(p+size),h->length-size);
            }
        };
        auto x=manual(origin.str(),"2001:db8:1::1");
        auto ra=manual("2001:db8:1::1");
        if(automatic){
            x={};x.mode=v6::Automatic;ra.advertise=v6::Slaac;ra.dns=target;
            origin=ip("2001:db8:1::").eui(a.nic().mac);
        }else x.dns=target;
        left.configure(0,x);
        right.configure(0,manual(target.str(),"2001:db8:2::1"));
        if(narrow)ra.mtu=1280;
        router.configure(0,ra);
        router.configure(1,manual("2001:db8:2::1"));
        b.httpServerOn=b.dnsServerOn=true;
        EXPECT(b.dnsServer.add("school.test",RT_AAAA,target.str(),5));
        EXPECT(b.dnsServer.add("www.school.test",RT_CNAME,"school.test",10));
        b.httpServer.pages["/"]=std::string(32000,'8');
        run(10*SEC);
        if(fw)r.firewall.defaults();
        EXPECT(left.owns(origin)&&right.owns(target)&&left.sockets().ready());
    }
    void run(Ns d=SEC){EXPECT(engine.runUntil(engine.now()+d,150000));}
};
static void names(){
    for(bool guard:{false,true}){
        Lab lab(guard,false,true);
        auto& t=lab.left.sockets();
        EXPECT(t.resolver()&&t.resolver()->first==lab.target);
        int answered=0;
        auto good=[&](auto& answer){
            EXPECT(answer.status=="NOERROR"&&answer.records.size()==2);
            if(answer.records.size()==2)EXPECT(answer.records[1].text()==lab.target.str());
            ++answered;
        };
        EXPECT(t.resolve("www.school.test",RT_AAAA,good));
        lab.run();
        EXPECT(answered==1&&lab.kinds[17]>=4&&t.dns.udpQueries==1);
        EXPECT(t.resolve("www.school.test",RT_AAAA,good));
        EXPECT(answered==2&&t.dns.cacheHits==1&&t.dns.udpQueries==1);
        lab.run(6*SEC);
        EXPECT(t.resolve("www.school.test",RT_AAAA,good,true));
        lab.run();
        EXPECT(answered==3&&t.dns.tcpQueries==1);
        int big=0;
        for(int i=1;i<=128;i++)EXPECT(lab.b.dnsServer.add("pool.test",RT_AAAA,"2001:db8:3::"+std::to_string(i)));
        EXPECT(t.resolve("pool.test",RT_AAAA,[&](auto& answer){
            if(answer.tcp&&answer.records.size()==128)++big;
        }));
        lab.run(2*SEC);
        EXPECT(big==1&&t.dns.tcpFallbacks==1&&lab.b.dnsServer.truncated==1);
        EXPECT(lab.valid);EXPECT(lab.labels.size()>=4);EXPECT(lab.b.dnsServer.tcpQueries==2);
        if(guard)EXPECT(lab.r.firewall.answers>0&&!lab.r.firewall.blocked);
    }
}
static void web(bool guard){
    Lab lab(guard,true);
    auto& t=lab.left.sockets();
    auto& peer=lab.right.sockets();
    int success=0;
    auto done=[&](bool ok,const std::string& s){
        auto h=http::inspect(s);
        EXPECT(ok&&h.ready&&h.code==200&&s.substr(h.body)==lab.b.httpServer.pages.at("/"));
        if(ok)++success;
    };
    t.get(lab.target,80,"","/",done);lab.run(2*SEC);
    EXPECT(success==1&&lab.valid&&lab.requests.size()>=2);
    if(!lab.requests.empty())EXPECT(lab.requests[0].find("Host: [2001:db8:2::53]\r\n")!=std::string::npos);
    EXPECT(lab.mss.size()==4&&lab.mss[0]==1440&&lab.mss[3]==1440);
    EXPECT(peer.tcp.mtuUpdates==1&&peer.mtuUpdates==1&&lab.router.tooBig>0);
    EXPECT(lab.right.pathMtu(0,lab.origin)==1280&&!lab.kinds[44]&&peer.tcp.retransmitted>0);
    t.get(lab.target,80,"","/",done);lab.run(SEC);
    EXPECT(success==2&&t.browser.reused==1&&peer.http.connections==1);
    auto id=t.connect(lab.target,81);
    lab.run(2*SEC);
    EXPECT(id&&peer.tcp.rstSent>0&&lab.valid);
    if(guard){
        auto n=lab.r.firewall.blocked;
        auto blocked=peer.connect(lab.origin,80);
        lab.run(SEC);
        EXPECT(blocked&&lab.r.firewall.blocked>n&&!t.tcp.rstSent);
    }
    EXPECT(t.state().find("2001:db8:2::53")!=std::string::npos);
    lab.run(610*SEC);
    EXPECT(lab.right.pathMtu(0,lab.origin)==1500);
}
static void datagrams(){
    Lab lab(true,false);
    auto& t=lab.left.sockets();
    auto& r=lab.right.sockets();
    auto dst=lab.target;
    int count=0;
    EXPECT(r.udp.bind(9000));
    r.udp.socks[9000].onReceive=[&](const UdpSock::Dgram& msg){
        EXPECT(r.address(msg.srcIp)==lab.origin&&r.address(msg.dstIp)==lab.target);
        EXPECT(msg.data.size()==65527&&msg.data.front()==56&&msg.data.back()==128);
        ++count;
    };
    Bytes body(65527,56);body.back()=128;
    EXPECT(t.datagram(dst,8000,9000,body));lab.run(SEC);
    EXPECT(lab.left.fragmented==1&&lab.router.reassembled==1&&lab.right.reassembled==1&&count==1);
    EXPECT(lab.kinds[44]>=90&&lab.valid);
    body.push_back(1);EXPECT(!t.datagram(dst,8000,9000,body));
    EXPECT(t.datagram(dst,8001,9001,{1,2,3}));lab.run();
    EXPECT(r.udp.noPort==1&&t.unreachable==1);
    // Bad checksum, zero checksum and truncated TCP must never reach a listener.
    auto before=lab.right.discards;
    for(int next:{17,6}){
        v6::Header h{lab.origin,dst,uint8_t(next),64};
        Bytes data(24);wr16(data.data(),8000);wr16(data.data()+2,9000);wr16(data.data()+4,24);
        if(next==6){data[12]=0x50;data[13]=TCP_SYN;}
        auto pkt=h.packet(data);
        EXPECT(!h.sum(pkt.data()+40,24));
        pkt.back()^=1;
        lab.b.receive6(0,pkt.data(),pkt.size(),lab.r.ports[1]->mac);
        pkt=h.packet(data,false);
        lab.b.receive6(0,pkt.data(),pkt.size(),lab.r.ports[1]->mac);
        if(next==6){
            pkt=h.packet(Bytes(9));lab.b.receive6(0,pkt.data(),pkt.size(),lab.r.ports[1]->mac);
        }
    }
    EXPECT(lab.right.discards==before+5&&!r.tcp.segsIn&&!r.tcp.rstSent&&count==1);
    auto cfg=lab.router.ports.at(1).cfg;cfg.mtu=1280;lab.router.configure(1,cfg);lab.run(3*SEC);
    EXPECT(t.datagram(dst,8000,9008,Bytes(1400,99)));lab.run();
    EXPECT(lab.left.pathMtu(0,dst)==1280&&t.mtuUpdates==1);
    auto prev=lab.left.fragmented;
    EXPECT(t.datagram(dst,8000,9008,Bytes(1400,99)));lab.run();
    EXPECT(lab.left.fragmented==prev+1&&t.unreachable>=1);
}
static void local(){
    Lab lab;
    auto& s=lab.right.sockets();
    int done=0;
    s.get(lab.target,80,"school.test","/",[&](bool ok,auto& response){
        if(ok&&http::inspect(response).ready)++done;
    });
    lab.run();
    EXPECT(done==1&&lab.kinds[6]==0);
    // An adapter can be disabled or a workstation deleted mid-request.
    auto& t=lab.left.sockets();
    t.get(lab.target,80,"school.test","/",[&](bool,auto&){++done;});
    lab.left.configure(0,{});lab.run(80*SEC);
    EXPECT(!lab.left.activeSockets()&&done==1);
}
int main(){
    names();web(false);web(true);datagrams();local();
    std::cout<<checks<<" native IPv6 transport checks, "<<failures<<" failures\n";
    return failures?1:0;
}
