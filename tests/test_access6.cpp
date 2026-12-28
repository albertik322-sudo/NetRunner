#include "Router.h"
#include "Ipv6.h"
#include "Transport6.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
using A=v6::Address;
using D=v6::Decision6;
static A ip(const std::string& str){return A::parse(str).value();}
static v6::Rule6 rule(std::string s){
    auto r=v6::Rule6::parse(s);
    EXPECT(r);
    return r.value_or(v6::Rule6{});
}
static void lists(){
    v6::Access6 a;
    EXPECT(!a.create("")&&!a.create("123")&&!a.create("two words"));
    EXPECT(a.create("guest")&&!a.create("guest"));
    EXPECT(!a.bind(-1,true,"guest")&&!a.bind(0,true,"bad"));
    EXPECT(a.bind(0,true,"guest")&&a.bind(1,false,"guest"));
    v6::Flow6 f;f.src=ip("2001:db8:1::42");f.dst=ip("2001:db8:2::53");
    f.protocol=6;f.sport=51100;f.dport=443;
    auto& l=a.lists.at("guest");
    EXPECT(l.check(f).reason==D::Empty);
    auto note=rule("10 remark Web filtering");
    EXPECT(l.insert(note)&&l.check(f).permit);
    auto allow=rule("permit tcp 2001:db8:1::/64 range 49152 65535 host 2001:db8:2::53 eq https established dscp ef flow-label 37 log sequence 30");
    EXPECT(allow.protocol==6&&allow.dst.port==443&&allow.dscp==46&&allow.sequence==30&&allow.log);
    EXPECT(l.insert(allow)&&!l.insert(allow));
    EXPECT(!l.check(f).permit);
    f.flags=TCP_SYN;f.dscp=46;f.label=37;
    EXPECT(!l.check(f).permit);
    for(auto flags:{TCP_ACK,TCP_RST}){
        f.flags=flags;EXPECT(l.check(f).permit&&l.check(f).sequence==30);
    }
    EXPECT(l.entries.at(30).hits==0);
    EXPECT(l.count(f).permit&&l.entries.at(30).hits==1);
    f.sport=49151;EXPECT(!l.count(f).permit&&l.implicitDeny==1);
    f.sport=49152;EXPECT(l.check(f).permit);
    for(int bits=0;bits<=128;++bits){
        auto r=rule("permit tcp "+f.src.str()+"/"+std::to_string(bits)+" any");
        EXPECT(r.matches(f));
        auto altered=f;
        if(bits>0){
            altered.src.b[(bits-1)/8]^=0x80>>((bits-1)%8);
            EXPECT(!r.matches(altered));
        }
        if(bits<128){
            altered=f;altered.src.b[bits/8]^=0x80>>(bits%8);EXPECT(r.matches(altered));
        }
        auto canonical=rule(r.text());EXPECT(canonical.matches(f)&&canonical.text()==r.text());
    }
    EXPECT(l.insert(rule("20 deny tcp any host 2001:db8:2::53 neq 80")));
    EXPECT(!l.check(f).permit&&l.check(f).sequence==20);
    f.protocol=58;f.type=135;
    EXPECT(l.count(f).reason==D::Discovery&&l.discovery==1);
    f.type=136;EXPECT(l.count(f).permit);
    f.type=134;EXPECT(!l.check(f).permit);
    EXPECT(l.insert(rule("sequence 5 deny icmp any any nd-na")));
    f.type=136;EXPECT(!l.count(f).permit&&l.entries.at(5).hits==1);
    l.clear();EXPECT(!l.implicitDeny&&!l.discovery&&!l.entries.at(30).hits);
    EXPECT(l.insert(rule("permit ipv6 any any"))&&l.entries.count(40));
    EXPECT(l.insert(rule("2147483647 deny ipv6 any any"))&&!l.insert(rule("remark full")));
    EXPECT(a.remove("guest")&&a.bindings.empty()&&!a.remove("guest"));
    for(auto bad:{"","deny","remark","-1 permit tcp any any","permit ip any any","permit any any",
        "permit icmp any any nd-other","deny udp any any range 251 12","deny udp any any eq 65536",
        "permit icmpv6 any any 256","deny tcp host 1.2.3.4 any","permit ipv6 2001:db8::/129 any",
        "permit ipv6 host 2001:db8::/128 any","deny ipv6 any any dscp 64","deny ipv6 any any flow-label 1048576",
        "permit ipv6 any any sequence 0","permit udp any any established","permit tcp any any log log",
        "deny ipv6 any any\npermit ipv6 any any","deny tcp any any fragments","1 permit tcp any any sequence 1"})
        EXPECT(!v6::Rule6::parse(bad));
    for(auto s:{"deny tcp any lt 80 any eq www","permit tcp any gt 1024 host 2001:db8::2 eq ssh",
        "deny ospf host fe80::f any","permit 89 any host ff02::5","deny icmpv6 any any echo 0",
        "permit UDP any eq dhcpv6-client any eq dhcpv6-server dscp af32","permit ipv6 any any dscp cs7",
        "permit icmp any any packet-too-big","permit icmp any any 1 4","permit tcp any any eq bgp",
        "remark Отдел продаж","permit tcp host 2001:db8:: any eq 0"}){
        auto r=rule(s);EXPECT(rule(r.text()).text()==r.text());
    }
}
static v6::Config manual(A a,std::string gateway={}){
    v6::Config c;c.mode=v6::Manual;c.ip=a;
    if(!gateway.empty())c.gateway=ip(gateway);
    return c;
}
struct Lab {
    Engine engine;
    Host a,b{Node::Kind::Server};Router r;
    std::unique_ptr<Link> l1,l2;
    v6::Stack left{a,engine},right{b,engine},router{r,engine};
    A origin=ip("2001:db8:1::10"),target=ip("2001:db8:2::53");
    v6::Access6& acl=router.access;
    unsigned fragments=0,prohibited=0,logs=0,connections=0;
    Lab(){
        a.eng=b.eng=r.eng=&engine;
        r.addIface("Gi0/0");r.addIface("Gi0/1");
        a.nic().mac=Mac{{2,1,1,1,1,1}};b.nic().mac=Mac{{2,1,1,1,1,4}};
        r.ports[0]->mac=Mac{{2,1,1,1,1,2}};r.ports[1]->mac=Mac{{2,1,1,1,1,3}};
        l1=net::connect(&a.nic(),r.ports[0].get());l2=net::connect(r.ports[1].get(),&b.nic());
        l1->observe=[this](const FrameSight& s){
            auto& f=*s.frame;auto p=f.data()+14;
            if(rd16(f.data()+12)==ETH_IPV6&&p[6]==58&&p[40]==1&&p[41]==1)++prohibited;
        };
        l2->observe=[this](const FrameSight& s){
            auto& f=*s.frame;auto p=f.data()+14;
            if(rd16(f.data()+12)!=ETH_IPV6)return;
            if(p[6]==44&&A::read(p+8)==origin)++fragments;
            if(p[6]==6&&rd16(p+42)==80)++connections;
        };
        auto c=manual(origin,"2001:db8:1::1");c.dns=target;
        left.configure(0,c);
        right.configure(0,manual(target,"2001:db8:2::1"));
        router.configure(0,manual(ip("2001:db8:1::1")));
        router.configure(1,manual(ip("2001:db8:2::1")));
        b.httpServerOn=b.dnsServerOn=true;
        EXPECT(b.dnsServer.add("school.test",RT_AAAA,target.str(),5));
        EXPECT(acl.create("class")&&acl.bind(0,true,"class"));
        router.log=[this](const auto& text){if(text.find("ACL IPv6")!=std::string::npos)++logs;};
    }
    void run(Ns d=SEC){EXPECT(engine.runUntil(engine.now()+d,150000));}
};
static void packets(bool inbound,bool fw){
    Lab m;
    auto& list=m.acl.lists.at("class");
    if(!inbound){EXPECT(m.acl.bind(0,true,""));EXPECT(m.acl.bind(1,false,"class"));}
    EXPECT(list.insert(rule("10 deny icmp any any echo-request log")));
    EXPECT(list.insert(rule("20 permit udp any any eq 53")));
    EXPECT(list.insert(rule("30 deny tcp any host 2001:db8:2::53 eq www log")));
    m.run(4*SEC);EXPECT(m.left.owns(m.origin)&&m.right.owns(m.target));
    if(fw)m.r.firewall.defaults();
    for(int count:{32,5000}){
        EXPECT(m.left.run(m.target,0,false,64,count,true));m.run(100*MS);
        EXPECT(!m.left.ping.waiting&&!m.left.ping.success);
        EXPECT(!m.left.ping.lines.empty()&&m.left.ping.lines.back().find("запрещена")!=std::string::npos);
    }
    EXPECT(!m.fragments&&m.prohibited==2&&list.entries.at(10).hits==2&&m.logs==1);
    EXPECT(!m.r.firewall.allowed&&m.r.firewall.sessions.empty());
    EXPECT(m.router.reassembled==1&&m.router.extensionPackets>1);
    // An ACL on an output interface applies only to forwarded packets.
    EXPECT(m.router.run(m.target));m.run(SEC);
    EXPECT(m.router.ping.success&&list.entries.at(10).hits==2);
    EXPECT(m.left.run(ip("2001:db8:1::1")));m.run(250*MS);
    EXPECT(m.left.ping.success==!inbound);
    EXPECT(list.entries.at(10).hits==unsigned(inbound?3:2));
    EXPECT((list.discovery>0)==inbound);
    EXPECT(list.insert(rule("5 permit icmp 2001:db8:1::/64 any echo-request")));
    EXPECT(m.left.run(m.target,0,false,64,5000,true));m.run(200*MS);
    EXPECT(m.left.ping.success&&list.entries.at(5).hits==1&&m.fragments>=4);
    EXPECT(m.right.reassembled==1);
    int answers=0;
    EXPECT(m.left.sockets().resolve("school.test",RT_AAAA,[&](auto& answer){
        if(answer.status=="NOERROR")++answers;
    }));
    m.run();EXPECT(answers==1&&list.entries.at(20).hits==1);
    auto open=m.r.firewall.allowed;
    EXPECT(m.left.sockets().connect(m.target,80));m.run(100*MS);
    EXPECT(!m.connections&&list.entries.at(30).hits==1&&m.r.firewall.allowed==open);
    EXPECT(m.left.sockets().connect(m.target,81));m.run(100*MS);
    EXPECT(list.implicitDeny>0&&m.r.firewall.allowed==open);
    EXPECT(m.acl.remove("class"));EXPECT(m.left.sockets().connect(m.target,80));m.run(400*MS);
    EXPECT(m.connections>0);
}
static void discovery(){
    Lab m;auto& list=m.acl.lists.at("class");
    EXPECT(list.insert(rule("deny ipv6 any any")));m.run(4*SEC);
    EXPECT(m.left.run(m.target));m.run(4*SEC);
    EXPECT(!m.left.ping.success&&list.entries.at(10).hits>=3&&list.discovery==0&&!m.prohibited);
    EXPECT(list.insert(rule("1 permit icmp any any nd-ns")));
    EXPECT(list.insert(rule("2 permit icmp any any nd-na")));
    EXPECT(list.insert(rule("3 permit icmp any any echo-request")));
    EXPECT(m.left.run(m.target));m.run(SEC);
    EXPECT(m.left.ping.success&&list.entries.at(1).hits>0&&list.entries.at(3).hits>0);
}
int main(){
    lists();discovery();
    for(bool in:{true,false})for(bool fw:{true,false})packets(in,fw);
    std::cout<<checks<<" ACL6 checks, "<<failures<<" failures\n";return failures!=0;
}
