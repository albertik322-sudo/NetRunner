#include "Cli.h"
#include <iostream>
using namespace net;
static int checks=0,failed=0;
#define EXPECT(expr) do{++checks;if(!(expr)&&++failed<20)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";}while(false)
struct Lab {
    Engine e;Host pc,ns{Node::Kind::Server};std::unique_ptr<Link> cable;
    std::string log;
    DnsServer& server=ns.dnsServer;
    DnsResolver& client=pc.dns;
    Lab(){
        pc.eng=ns.eng=&e;
        pc.ip=Ipv4::bytes(10,11,0,9);ns.ip=Ipv4::bytes(10,11,0,53);pc.dnsServerAddr=ns.ip;
        pc.nic().mac=Mac{{2,1,1,2,3,4}};ns.nic().mac=Mac{{2,1,1,2,3,5}};
        cable=connect(&pc.nic(),&ns.nic());pc.wireStacks();ns.wireStacks();client.server=ns.ip;
        ns.dnsServerOn=true;
        pc.log=[this](auto& line){log+=line;};
    }
    void run(Ns d=100*MS){EXPECT(e.runUntil(e.now()+d,150000));}
    DnsResolver::Result query(std::string name,uint16_t type=RT_A,bool tcp=false){
        DnsResolver::Result result;int delivered=0;
        client.lookup(name,type,[&](auto& r){++delivered;result=r;},tcp);run();
        EXPECT(delivered==1);return result;
    }
};
static void codec(){
    DnsServer server;
    EXPECT(server.add("web.example",RT_A,"192.0.2.1"));
    EXPECT(server.add("WWW.EXAMPLE.",RT_CNAME,"web.example."));
    EXPECT(!server.add("WWW.example",RT_A,"192.0.2.15"));
    EXPECT(!server.add("multi..dot",RT_A,"192.0.2.1"));
    EXPECT(!server.add("x",RT_CNAME,"x.."));
    EXPECT(!server.add("x",RT_TXT,std::string(256,'x')));
    DnsMsg q;q.id=92;q.rd=true;q.questions.push_back({"www.example",RT_A,RC_IN});
    auto r=server.answer(q);EXPECT(r.aa&&!r.ra&&r.rd&&r.answers.size()==2);
    DnsBytes b;r.write(b);
    EXPECT(!b.empty()&&rd16(b.data()+29)==0xc00c);
    auto raw=DnsMsg::parse(b.data(),b.size());EXPECT(raw&&raw->answers.size()==2);
    if(raw){
        EXPECT(raw->answers[0].text()=="web.example"&&raw->answers[1].text()=="192.0.2.1");
        DnsBytes back;raw->write(back);EXPECT(back==b);
    }
    for(size_t n=0;n<b.size();++n)EXPECT(!DnsMsg::parse(b.data(),n));
    auto bad=b;bad[12]=64;EXPECT(!DnsMsg::parse(bad.data(),bad.size()));
    for(unsigned p:{0u,11u,12u,28u,300u}){
        bad=b;wr16(bad.data()+12,uint16_t(0xc000|p));EXPECT(!DnsMsg::parse(bad.data(),bad.size()));
    }
    bad=b;wr16(bad.data()+29,0xc01d);EXPECT(!DnsMsg::parse(bad.data(),bad.size()));
    auto max=std::string(63,'a');max=max+"."+max+"."+max+"."+std::string(61,'b');
    EXPECT(max.size()==253&&dnsValid(max)&&!dnsValid(max+"c"));
    size_t pos=0;b.clear();EXPECT(dnsWriteName(b,max));EXPECT(dnsReadName(b.data(),b.size(),pos)==max&&pos==255);
    q.questions.push_back(q.questions.front());EXPECT(server.answer(q).rcode==1);
    q.questions.resize(1);q.additionals.push_back({{},RT_OPT,1232,65536,{}});
    EXPECT(server.answer(q).additionals.at(0).ttl==0x01000000u);
    q.additionals.push_back(q.additionals.front());q.write(b);EXPECT(!DnsMsg::parse(b.data(),b.size()));
}
static void cache(){
    Lab l;
    l.server.addCname("www.school.test","media.school.test",3);
    l.server.addCname("media.school.test","box.school.test",40);
    l.server.addA("box.school.test",l.ns.ip,80);
    int completed=0;
    for(int i=0;i<5;++i)l.client.resolve("wWw.sChool.Test.",[&](auto ip){if(ip==l.ns.ip)++completed;});
    l.run();EXPECT(completed==5&&l.server.queries==1&&l.client.pending.empty());
    EXPECT(l.query("www.school.test").cached);
    EXPECT(l.query("WWW.SCHOOL.test",RT_CNAME).records.size()==1);
    EXPECT(l.query("WWW.SCHOOL.test",RT_AAAA).status=="NODATA");
    EXPECT(l.query("box.school.test",RT_AAAA).status=="NODATA");
    EXPECT(l.query("box.school.test").address()==l.ns.ip);
    EXPECT(l.query("school.test",RT_SOA).records[0].text().find("hostmaster.school.test")!=std::string::npos);
    EXPECT(l.query("school.test").status=="NODATA");
    EXPECT(l.query("absent.school.test").status=="NXDOMAIN");
    EXPECT(l.query("absent.school.test",RT_MX).cached);
    l.server.addA("absent.school.test",l.ns.ip);
    l.run(3*SEC);EXPECT(!l.query("www.school.test").cached);
    EXPECT(!l.query("absent.school.test").address());l.run(60*SEC);
    EXPECT(l.query("absent.school.test").address()==l.ns.ip);
    l.server.addA("zero.test",l.ns.ip,0);
    EXPECT(!l.query("zero.test").cached&&!l.query("zero.test").cached);
    l.server.addCname("loop1","loop2");l.server.addCname("loop2","loop1");
    EXPECT(l.query("loop1").status=="SERVFAIL");
    EXPECT(l.server.add("box.school.test",RT_AAAA,"2001:db8:0:1::10",150));
    EXPECT(l.server.add("school.test",RT_MX,"box.school.test",120,15));
    EXPECT(l.server.add("school.test",RT_TXT,"Project V1.6"));
    EXPECT(l.server.add("school.test",RT_NS,"box.school.test"));
    EXPECT(l.query("box.school.test",RT_AAAA).records.at(0).text()=="2001:db8:0:1::10");
    EXPECT(l.query("school.test",RT_MX).records.at(0).text()=="15 box.school.test");
    EXPECT(l.query("school.test",RT_TXT).records.at(0).text()=="Project V1.6");
    EXPECT(l.query("school.test",RT_NS).records.at(0).text()=="box.school.test");
    l.run(9*SEC);EXPECT(l.client.pending.empty()&&!l.e.pending());
}
static void streams(){
    Lab l;
    for(int i=1;i<=200;++i){
        l.server.addA("big.school.test",Ipv4::bytes(10,11,0,uint8_t(i)));
        if(i<=40)l.server.addA("small.school.test",Ipv4::bytes(10,12,0,uint8_t(i)));
    }
    auto small=l.query("small.school.test");EXPECT(!small.tcp&&small.records.size()==40);
    l.client.cache.clear();l.client.udpPayload=0;
    small=l.query("small.school.test");EXPECT(small.tcp&&small.records.size()==40);
    l.client.udpPayload=1232;
    auto big=l.query("big.school.test");
    EXPECT(big.tcp&&big.records.size()==200&&big.address()==Ipv4::bytes(10,11,0,1));
    EXPECT(l.client.tcpFallbacks==2&&l.client.tcpQueries==2&&l.server.truncated==2&&l.server.queries==5);
    EXPECT(l.server.tcpQueries==2&&l.pc.tcp.conns.size()==1);
    auto cached=l.query("big.school.test");EXPECT(cached.cached&&cached.records.size()==200);
    int completed=0;
    for(int i=0;i<30;++i){
        auto name="www"+std::to_string(i)+".test";l.server.addA(name,l.ns.ip);
        l.client.lookup(name,RT_A,[&](auto& r){if(r.tcp&&!r.cached&&r.address()==l.ns.ip)++completed;},true);
    }
    l.run(500*MS);
    EXPECT(completed==30&&l.client.pending.empty()&&l.client.tcpQueries==32);
    EXPECT(l.pc.tcp.conns.size()==1&&l.ns.tcp.conns.size()==1);
    EXPECT(!l.pc.tcp.timeouts&&!l.ns.tcp.timeouts);
    l.run(80*SEC);EXPECT(l.pc.tcp.conns.empty()&&l.ns.tcp.conns.empty()&&!l.e.pending());
    l.ns.dnsServerOn=false;l.ns.dns.listen(false);
    EXPECT(l.query("big.school.test",RT_A,true).status=="TCP_FAILED");
    l.ns.dnsServerOn=true;
    l.client.clearClient();
    auto response=l.query("big.school.test",RT_A,true);EXPECT(response.records.size()==200);
    l.run(80*SEC);EXPECT(!l.e.pending());
}
static void lost(){
    Lab l;l.server.addA("lab.local",l.ns.ip);
    auto old=l.ns.udp.output;int calls=0;
    l.ns.udp.output=[&](Ipv4 from,Ipv4 to,const DnsBytes& bytes){
        auto m=DnsMsg::parse(bytes.data()+8,bytes.size()-8);
        if(calls++||!m){old(from,to,bytes);return;}
        auto send=[&](DnsMsg msg,Ipv4 source,uint16_t port){
            DnsBytes wire;msg.write(wire);auto data=Router::udpPacket(source,to,port,rd16(bytes.data()+2),wire);
            old(source,to,data);
        };
        // Mismatched questions, answers, transaction IDs and senders must
        // never be accepted as the answer to an outstanding A query.
        auto other=*m;other.questions[0].name="elsewhere.test";send(other,from,53);
        other=*m;other.answers[0].name="elsewhere.test";send(other,from,53);
        other=*m;++other.id;send(other,from,53);
        other=*m;other.qr=false;send(other,from,53);
        send(*m,from,1234);
    };
    auto sockets=l.pc.udp.socks.size();int ok=0;
    l.client.resolve("lab.local",[&](auto result){if(result==l.ns.ip)++ok;});
    l.run(1900*MS);EXPECT(ok==0&&calls==1&&l.client.ignored==5&&l.client.cache.empty());
    l.run(200*MS);EXPECT(ok==1&&calls==2&&l.pc.udp.socks.size()==sockets);
    l.ns.udp.output={};std::string status;
    l.client.lookup("absent.test",RT_A,[&](auto& r){status=r.status;});
    l.run(7999*MS);EXPECT(status.empty());l.run(2*MS);
    EXPECT(status=="TIMEOUT"&&l.client.timeouts==1&&l.client.pending.empty());
    EXPECT(l.pc.udp.socks.size()==sockets&&l.client.udpQueries==5);
    l.client.lookup("other.test",RT_A,[](auto&){EXPECT(false);});
    l.client.clearClient();l.run(30*SEC);EXPECT(l.pc.udp.socks.size()==sockets&&!l.e.pending());
}
static void terminal(){
    Lab l;
    l.server.addPtr("53.0.11.10.in-addr.arpa","dns.test");
    l.server.addA("dns.test",l.ns.ip);
    EXPECT(l.server.add("dns.test",RT_AAAA,"2001:db8::53",300));
    auto command=[&](std::string line,std::string expected,Ns wait=100*MS){
        l.log.clear();auto out=hostCommand(l.pc,line);l.run(wait);
        EXPECT((out+l.log).find(expected)!=std::string::npos);
    };
    command("nslookup dns.test","Address:  10.11.0.53");
    command("nslookup 10.11.0.53","PTR  dns.test");
    command("nslookup -type=aaaa DNS.TEST.","2001:db8::53");
    command("nslookup -vc -type=TXT dns.test","NODATA");
    command("nslookup -q=NS other.test","NXDOMAIN");
    command("ipconfig /displaydns","2001:db8::53");
    command("ipconfig /flushdns","очищен");
    command("ipconfig /displaydns","пуст");
    command("nslookup -type=bad dns.test","nslookup");
    command("nslookup -vc dns.test 10.11.0.53","TCP/53");
    command("nslookup dns.test 10.11.0.54","TIMEOUT",9*SEC);
    EXPECT(l.log.find("NXDOMAIN")==std::string::npos);
}
int main(){codec();cache();streams();lost();terminal();std::cout<<checks<<" DNS checks, "<<failed<<" failures\n";return failed?1:0;}
