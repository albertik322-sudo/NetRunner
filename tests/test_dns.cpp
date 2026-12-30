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
static void negativeAliasTargets(){
    Lab l;
    l.server.negativeSeconds=8;
    l.server.addCname("www.school.test","forward.school.test",2);
    l.server.addCname("forward.school.test","late.school.test",45);
    auto chain=l.query("www.school.test");
    EXPECT(chain.status=="NXDOMAIN"&&chain.records.size()==2);
    EXPECT(l.query("www.school.test",RT_CNAME).status=="NOERROR");
    auto sent=l.server.queries;
    l.server.addA("late.school.test",l.ns.ip);
    l.run(3*SEC); // The alias has expired. The SOA still denies the target.
    auto missing=l.query("LATE.school.test.",RT_MX);
    EXPECT(missing.cached&&missing.status=="NXDOMAIN"&&missing.records.empty());
    EXPECT(l.query("late.school.test").status=="NXDOMAIN"&&l.server.queries==sent);
    l.run(6*SEC);
    EXPECT(l.query("late.school.test").address()==l.ns.ip);

    l.server.addA("host.school.test",l.ns.ip);
    l.server.addCname("v6.school.test","host.school.test",45);
    EXPECT(l.query("v6.school.test",RT_AAAA).status=="NODATA");
    EXPECT(l.server.add("host.school.test",RT_AAAA,"2001:db8::23"));
    auto absent=l.query("host.school.test",RT_AAAA);
    EXPECT(absent.cached&&absent.status=="NODATA"&&absent.records.empty());
    EXPECT(l.query("host.school.test").address()==l.ns.ip);
    l.run(9*SEC);
    EXPECT(l.query("host.school.test",RT_AAAA).status=="NOERROR");

    l.server.addCname("temporary.school.test","changing.school.test",0);
    l.server.addA("changing.school.test",l.ns.ip);
    EXPECT(l.query("temporary.school.test",RT_AAAA).status=="NODATA");
    EXPECT(l.server.add("changing.school.test",RT_AAAA,"2001:db8::24"));
    EXPECT(l.query("changing.school.test",RT_AAAA).status=="NOERROR");

    l.server.negativeSeconds=0;
    l.server.addCname("old.school.test","new.school.test",30);
    EXPECT(l.query("old.school.test").status=="NXDOMAIN");
    l.server.addA("new.school.test",l.ns.ip);
    EXPECT(l.query("new.school.test").address()==l.ns.ip);

    Lab limits;
    limits.server.addCname("nosoa.school.test","bare.school.test",40);
    limits.server.addCname("short.school.test","brief.school.test",40);
    auto output=limits.ns.udp.output;
    limits.ns.udp.output=[&](Ipv4 from,Ipv4 to,const DnsBytes& bytes){
        auto msg=DnsMsg::parse(bytes.data()+8,bytes.size()-8);
        if(!msg||msg->authorities.empty()){output(from,to,bytes);return;}
        if(msg->questions.front().name=="nosoa.school.test")msg->authorities.clear();
        else{
            auto& soa=msg->authorities.front();
            wr32(soa.rdata.data()+soa.rdata.size()-4,3); // SOA.MINIMUM below the RR TTL
        }
        DnsBytes wire;msg->write(wire);
        output(from,to,Router::udpPacket(from,to,53,rd16(bytes.data()+2),wire));
    };
    EXPECT(limits.query("nosoa.school.test").status=="NXDOMAIN");
    limits.server.addA("bare.school.test",limits.ns.ip);
    EXPECT(limits.query("bare.school.test").address()==limits.ns.ip);
    EXPECT(limits.query("short.school.test").status=="NXDOMAIN");
    limits.server.addA("brief.school.test",limits.ns.ip);
    EXPECT(limits.query("brief.school.test").status=="NXDOMAIN");
    limits.run(4*SEC);
    EXPECT(limits.query("brief.school.test").address()==limits.ns.ip);
}
static void serviceRecords(){
    constexpr uint16_t srv=33;
    Lab l;
    auto& ns=l.server;
    const std::string owner="_sip._tcp.campus.test",host="voice.campus.test";
    EXPECT(dnsType("sRv")==srv&&dnsType(srv)=="SRV");
    EXPECT(ns.add(host,RT_A,"192.0.2.15",300));
    EXPECT(ns.add(host,RT_AAAA,"2001:db8::15",300));
    EXPECT(ns.add("backup.campus.test",RT_A,"192.0.2.16",300));
    EXPECT(ns.add(owner,srv,"10 40 5060 VOICE.campus.test.",300));
    EXPECT(ns.add(owner,srv,"20 0 5070 backup.campus.test",300));
    EXPECT(ns.add("campus.test",RT_MX,host,300,5));
    EXPECT(!ns.add("backup.campus.test",RT_CNAME,host));
    EXPECT(ns.add("alias.campus.test",RT_CNAME,host));
    EXPECT(!ns.add(owner,srv,"10 20 5060 alias.campus.test"));
    for(auto invalid:{"-1 0 0 .","1 65536 0 .","1 0 +20 .","1 0 65536 .","1 0 7x .",
                      "1 0 7","1 0 7 bad..test","1 0 7 host 0"})
        EXPECT(!ns.add(owner,srv,invalid));
    DnsMsg q;q.id=81;q.questions.push_back({owner,srv});
    auto bytes=ns.reply(q,false);
    auto reply=DnsMsg::parse(bytes.data(),bytes.size());
    EXPECT(reply&&reply->answers.size()==2&&reply->additionals.size()==3);
    if(reply&&reply->answers.size()==2){
        EXPECT(reply->answers.front().text()=="10 40 5060 "+host);
        EXPECT(reply->answers.back().text()=="20 0 5070 backup.campus.test");
        DnsBytes target;EXPECT(dnsWriteName(target,host));
        auto where=std::search(bytes.begin(),bytes.end(),target.begin(),target.end());
        EXPECT(where!=bytes.end()); // RFC 2782 prohibits compressing the target
        if(where!=bytes.end()){
            auto pos=size_t(where-bytes.begin());
            auto bad=bytes;bad[pos]=0xc0;bad[pos+1]=12;
            EXPECT(!DnsMsg::parse(bad.data(),bad.size()));
            bad=bytes;wr16(bad.data()+pos-8,6);
            EXPECT(!DnsMsg::parse(bad.data(),bad.size()));
        }
    }
    q.questions={{"campus.test",RT_MX}};
    q.additionals.push_back({{},RT_OPT,1232,0,{}});
    auto mx=ns.answer(q);
    EXPECT(mx.additionals.size()==3&&mx.additionals.back().type==RT_OPT);
    auto viaUdp=l.query(owner,srv);
    EXPECT(viaUdp.records.size()==2&&viaUdp.status=="NOERROR"&&!viaUdp.tcp);
    EXPECT(l.query(owner,srv).cached);
    EXPECT(ns.add("_off._tcp.campus.test",srv,"0 0 0 ."));
    auto off=l.query("_off._tcp.campus.test",srv,true);
    EXPECT(off.tcp&&off.records.size()==1&&off.records[0].text()=="0 0 0 .");
    // Optional addresses can be dropped, with the complete answer still usable.
    for(int i=1;i<=38;++i)ns.addA(host,Ipv4::bytes(198,51,100,uint8_t(i)));
    q.additionals.clear();bytes=ns.reply(q,false);reply=DnsMsg::parse(bytes.data(),bytes.size());
    EXPECT(reply&&bytes.size()<=512&&!reply->tc&&reply->answers.size()==1&&reply->additionals.empty());
    bytes=ns.reply(q,true);reply=DnsMsg::parse(bytes.data(),bytes.size());
    EXPECT(reply&&bytes.size()>512&&!reply->tc&&reply->answers.size()==1&&reply->additionals.size()==40);
}
static void consistentSets(){
    DnsServer ns;
    ns.mode=DnsServer::Authoritative;
    ns.origin="campus.test";
    EXPECT(ns.add("campus.test",RT_A,"192.0.2.12",350));
    EXPECT(ns.add("campus.test",RT_A,"192.0.2.13",55));
    EXPECT(ns.add("campus.test",RT_MX,"campus.test",200));
    EXPECT(ns.add("campus.test",RT_AAAA,"2001:db8::12",115));
    DnsMsg q;q.questions={{"campus.test",RT_ANY}};
    auto answer=ns.answer(q);
    EXPECT(answer.answers.size()==4&&answer.additionals.empty());
    for(auto& rr:answer.answers)
        EXPECT(rr.ttl==(rr.type==RT_A?55u:rr.type==RT_MX?200u:115u));
    EXPECT(ns.add("dept.campus.test",RT_NS,"ns.dept.campus.test"));
    EXPECT(ns.add("ns.dept.campus.test",RT_A,"192.0.2.22",300));
    EXPECT(ns.add("ns.dept.campus.test",RT_A,"192.0.2.23",31));
    q.questions={{"dept.campus.test",RT_A}};
    auto referral=ns.answer(q);
    EXPECT(!referral.aa&&referral.authorities.size()==1&&referral.additionals.size()==2);
    for(auto& rr:referral.additionals)EXPECT(rr.ttl==31);
    EXPECT(ns.add("_sip._tcp.campus.test",33,"10 5 5060 ns.dept.campus.test"));
    q.questions={{"_sip._tcp.campus.test",33}};
    EXPECT(ns.answer(q).additionals.empty());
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
int main(){codec();cache();negativeAliasTargets();serviceRecords();consistentSets();streams();lost();terminal();std::cout<<checks<<" DNS checks, "<<failed<<" failures\n";return failed?1:0;}
