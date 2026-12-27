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
int main(){
    published();pools();errors();
    std::cout<<"NAT: "<<checks<<" checks, "<<failures<<" failed\n";return failures?1:0;
}
