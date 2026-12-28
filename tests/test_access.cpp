#include "Cli.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static Ipv4 ip(const std::string& str){return Ipv4::parse(str).value();}
static void rules(){
    Acl a;a.extended=true;
    AclFlow f{ip("10.20.2.6"),ip("10.0.2.3"),PROTO_TCP,45678,443,TCP_SYN};
    EXPECT(a.check(f).empty&&a.check(f).permit);
    EXPECT(!a.permits(f.src,f.dst,f.proto,f.sport,f.dport));
    auto add=[&](std::string text){return parseRule(a,splitWords(text),0);};
    EXPECT(add("remark Тестовый список"));
    EXPECT(a.check(f).empty&&a.check(f).permit);
    EXPECT(add("120 deny tcp 10.20.0.0 0.0.3.255 host 10.0.2.3 range 400 450"));
    EXPECT(!a.check(f).empty&&!a.check(f).permit);
    EXPECT(add("70 permit tcp 10.20.2.0 0.0.0.255 neq 1234 host 10.0.2.3 eq https established log"));
    EXPECT(!a.check(f).permit&&a.check(f).index==2);
    f.flags=TCP_ACK;
    EXPECT(a.check(f).permit&&a.check(f).index==1);
    EXPECT(!a.entries[1].hits);
    f.sport=1234;EXPECT(!a.check(f).permit);
    f.sport=45678;f.flags=TCP_RST;EXPECT(a.count(f).permit&&a.entries[1].hits==1);
    f.dport=300;EXPECT(!a.count(f).permit&&a.implicitHits==1);
    EXPECT(add("permit ip any any"));
    EXPECT(add("110 permit icmp any any echo"));
    EXPECT(add("115 deny icmp any any unreachable 13"));
    EXPECT(a.seq(1)==70&&a.seq(2)==110&&a.seq(3)==115&&a.seq(4)==120&&a.seq(5)==130);
    f.proto=1;f.icmpType=8;f.icmpCode=0;EXPECT(a.check(f).index==2&&a.check(f).permit);
    f.icmpType=3;f.icmpCode=13;EXPECT(a.check(f).index==3&&!a.check(f).permit);
    f.icmpCode=1;EXPECT(a.check(f).index==5&&a.check(f).permit);
    for(auto line:{"120 deny ip any any","deny icmp any any 256","deny icmp any any 3 -1","deny tcp any any gt 65536","permit udp any any range 53 5","0 permit ip any any","deny ip any any established","123 remark","remark","deny ospf any any eq 42","remark bad?","permit gre any any echo","permit tcp host 123 any","invalid"})EXPECT(!add(line));
    EXPECT(a.entries.size()==6);
    EXPECT(add("deny udp any any eq domain"));
    EXPECT(a.shadow(6)==5&&a.shadow(1)==-1&&a.shadow(0)==-1);
    auto before=aclText(a);
    EXPECT(!a.resequence(2000000000,2000000000)&&aclText(a)==before);
    EXPECT(a.resequence(7,3)&&a.seq(6)==25&&a.entries[1].hits==1);
    a.clearCounters();EXPECT(!a.implicitHits&&!a.entries[1].hits);
    EXPECT(add("2147483647 deny eigrp any any")&&!add("deny gre any any"));
    EXPECT(a.findSequence(2147483647)==7);
    for(int p=0;p<=255;++p)EXPECT(aclProtocolNumber(aclProtocol(uint8_t(p)))==p);
    for(int type=0;type<=255;++type)EXPECT(aclIcmpNumber(aclIcmp(type))==type);
}
static void traffic(){
    Acl a;a.extended=true;
    auto add=[&](std::string text){return parseRule(a,splitWords(text),0);};
    for(int k=0;k<=63;k++)EXPECT(ds::parse(ds::name(k))==k);
    EXPECT(add("10 permit ip any any dscp ef"));
    EXPECT(add("20 deny ip any any precedence critical log"));
    EXPECT(add("30 permit udp any any dscp va"));
    EXPECT(add("40 deny icmp any any echo 0 dscp AF41 log"));
    EXPECT(add("50 permit icmp any any dscp 34"));
    EXPECT(add("60 permit ip any any"));
    EXPECT(a.shadow(1)==-1&&a.shadow(2)==1&&a.shadow(4)==-1);
    AclFlow f;f.proto=17;
    for(int k=0;k<=63;++k){
        f.dscp=k;
        EXPECT(a.check(f).index==(k==46?0:k/8==5?1:5));
        EXPECT(a.permits({}, {},17,0,0,0,-1,-1,k)==(k==46||k/8!=5));
    }
    f.proto=1;f.icmpType=8;f.icmpCode=0;f.dscp=34;
    EXPECT(!a.check(f).permit);f.icmpType=3;EXPECT(a.check(f).permit);
    for(auto raw:{"dscp 64","dscp -1","dscp af42x","dscp af10","dscp 1 precedence 5","precedence 8","dscp 2 dscp 1"})
        EXPECT(!add(std::string("permit ip any any ")+raw));
    EXPECT(a.entries.size()==6&&aclLine(a.entries[3],true)=="deny icmp any any echo 0 dscp af41 log");
}
static void coverage(){
    Acl acl;acl.extended=true;
    auto push=[&](std::string x){EXPECT(parseRule(acl,splitWords(x),0));};
    push("deny tcp 172.16.0.0 0.0.2.255 any range 1 800");
    push("permit tcp host 172.16.2.42 host 10.0.0.1 eq www");
    push("permit tcp host 172.16.1.1 any eq www");
    push("deny tcp 172.16.2.0 0.0.1.255 any eq 80");
    push("permit tcp any any neq 20");
    push("deny tcp any any range 10 30");
    push("permit tcp any any gt 20");
    push("permit tcp any any lt 20");
    push("permit tcp any any eq 20");
    push("deny udp any any eq 20");
    EXPECT(acl.shadow(1)==0&&acl.shadow(2)==-1&&acl.shadow(3)==-1);
    EXPECT(acl.shadow(5)==-1&&acl.shadow(6)==4&&acl.shadow(7)==4&&acl.shadow(8)==5&&acl.shadow(9)==-1);
    for(auto x:{1,99,1300,1999})EXPECT(aclKind(std::to_string(x))==0);
    for(auto x:{100,199,2000,2699})EXPECT(aclKind(std::to_string(x))==1);
    for(auto x:{0,200,1299,2700})EXPECT(aclKind(std::to_string(x))<0);
}
static void cliAndForward(){
    Engine e;Router r,copy;Host source,dest;Cli c,backup;
    auto init=[&](Router& router,Cli& cli){
        router.eng=&e;
        for(int i:{0,1}){
            auto p=router.addIface("Gi0/"+std::to_string(i));p->mac=Mac{{2,1,1,1,1,uint8_t(i)}};
        }
        setupRouterCli(cli,router);
    };
    init(r,c);init(copy,backup);
    auto exec=[](Cli& cli,std::string config){
        if(cli.mode==Mode::UserExec)cli.execute("en");
        if(cli.mode==Mode::PrivExec)cli.execute("conf t");
        std::istringstream input(config);std::string line;
        while(std::getline(input,line)){
            auto s=cli.execute(line);if(!s.empty())std::cerr<<line<<" -> "<<s;
            EXPECT(s.empty());
        }
    };
    exec(c,"int gi0/0\nip address 10.0.1.1 255.255.255.0\nno shutdown\nint gi0/1\nip address 10.0.2.1 255.255.255.0\nno shutdown\nexit\nip access-list extended STUDENTS\nexit\nint gi0/0\nip access-group STUDENTS in\nend");
    source.eng=dest.eng=&e;
    source.nic().mac=Mac{{2,1,1,2,1,1}};dest.nic().mac=Mac{{2,1,1,2,1,2}};
    source.ip=ip("10.0.1.2");dest.ip=ip("10.0.2.2");
    source.gateway=ip("10.0.1.1");dest.gateway=ip("10.0.2.1");
    auto a=connect(&source.nic(),r.ports.at(0).get()),b=connect(r.ports.at(1).get(),&dest.nic());
    auto ping=[&](Host& host,Host& end){
        auto id=host.nextIdent;host.ping(end.ip,1);e.runUntil(e.now()+500*MS);
        return host.pings.at(id).received>0;
    };
    std::string output;r.log=[&](const std::string& s){output+=s;};
    EXPECT(ping(source,dest));
    exec(c,"ip access-list extended STUDENTS\n5 remark Вход из аудитории\n20 permit ip any any\n10 deny icmp any any echo log\nend");
    EXPECT(!ping(source,dest)&&!ping(source,dest));
    EXPECT(r.decision.find("STUDENTS")!=std::string::npos&&r.decision.find("10")!=std::string::npos);
    EXPECT(output.find("STUDENTS #10 deny")!=std::string::npos&&output.find("STUDENTS",output.find("STUDENTS")+1)==std::string::npos);
    EXPECT(ping(dest,source)); // Echo reply is a different ICMP type.
    EXPECT(r.acls[0].entries[1].hits==2&&r.acls[0].entries[2].hits==1);
    EXPECT(c.execute("show ip access-lists STUDENTS").find("(2)")!=std::string::npos);
    EXPECT(c.execute("clear access-list counters STUDENTS").empty()&&r.acls[0].entries[1].hits==0);
    exec(c,"ip access-list resequence STUDENTS 5 5\naccess-list 1300 permit host 10.0.1.2\naccess-list 2200 permit gre any any\nend");
    EXPECT(r.acls[0].seq(2)==15&&r.acls.size()==3);
    exec(c,"ip access-list extended STUDENTS\n12 deny udp any any dscp ef\n13 permit udp any any precedence 5\nend");
    source.wireStacks();dest.wireStacks();
    EXPECT(source.udp.bind(5065)&&dest.udp.bind(5066));
    for(auto mark:{46,40,0,46}){
        source.udp.socks[5065].dscp=uint8_t(mark);
        const uint8_t msg[]={1,2};source.udp.sendTo(source.ip,5065,dest.ip,5066,msg,2);
        e.runUntil(e.now()+10*MS);
    }
    EXPECT(dest.udp.socks[5066].inbox.size()==2);
    EXPECT(r.acls[0].entries[2].hits==2&&r.acls[0].entries[3].hits==1);
    auto text=routerConfig(r);exec(backup,text);EXPECT(routerConfig(copy)==text);
    exec(c,"ip access-list extended STUDENTS\nno 10\nend");
    EXPECT(ping(source,dest));
    exec(c,"int gi0/0\nno ip access-group STUDENTS in\nint gi0/1\nip access-group 2200 out\nend");
    EXPECT(!ping(source,dest)&&r.acls[2].implicitHits==1);
    EXPECT(r.decision.find("2200")!=std::string::npos);
    exec(c,"no access-list 2200\nno ip access-list standard 1300\nend");
    EXPECT(ping(source,dest)&&r.acls.size()==1&&r.aclBind.empty());
    EXPECT(r.findAcl("")<0);
}
int main(){
    rules();coverage();traffic();cliAndForward();
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
