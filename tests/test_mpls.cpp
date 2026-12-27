#include "Ldp.h"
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

static void codec(){
    using namespace mpls;
    Packet pkt;pkt.payload={0x45,0,0,20};pkt.labels={{16,5,21},{1048575,7,9}};
    auto data=pkt.wire();
    EXPECT(data.size()==12&&rd32(data.data())==0x10a15&&rd32(data.data()+4)==0xffffff09);
    auto got=Packet::parse(data.data(),data.size());EXPECT(got&&got->labels.size()==2&&got->labels[1].tc==7&&got->payload==pkt.payload);
    for(size_t n=0;n<=8;++n)EXPECT(!Packet::parse(data.data(),n));
    data[6]&=0xfe;EXPECT(!Packet::parse(data.data(),data.size()));
    for(unsigned n=0;n<16;++n){pkt.labels[0].value=n;EXPECT(pkt.wire().empty());}
    pkt.labels={{0,0,64}};EXPECT(!pkt.wire().empty());
    pkt.labels.resize(9,{99,0,9});EXPECT(pkt.wire().empty());
    ldp::Message m;m.id=999;m.router=ip("10.1.1.1");m.peer=ip("10.1.2.1");m.addresses={m.router,m.peer};m.label=100;
    for(auto type:{ldp::Init,ldp::Hello,ldp::Keepalive,ldp::Mapping,ldp::Address,ldp::WithdrawAddress,ldp::Withdraw,ldp::Release}){
        m.type=type;
        for(int bits=0;bits<=(type==ldp::Mapping?32:0);++bits){
            m.prefix={Ipv4(0x0ae7a568&maskBits(bits)),bits};
            auto b=m.encode();std::vector<ldp::Message> messages;
            EXPECT(b.size()>=18&&ldp::Message::pduSize(b.data(),4)==int(b.size()));
            for(size_t n=0;n<b.size();++n)EXPECT(!ldp::Message::decode(b.data(),n,messages));
            EXPECT(ldp::Message::decode(b.data(),b.size(),messages));
            EXPECT(messages.size()==1&&messages[0].type==type&&messages[0].id==m.id&&messages[0].router==m.router);
            if(type==ldp::Mapping)EXPECT(messages[0].prefix==m.prefix&&messages[0].label==100);
            if(type==ldp::Address)EXPECT(messages[0].addresses==m.addresses);
            b[13]=255;EXPECT(!ldp::Message::decode(b.data(),b.size(),messages));
        }
    }
    m.type=ldp::Mapping;m.label=3;EXPECT(m.encode().size()>20);
    m.label=15;EXPECT(m.encode().empty());m.label=100;m.prefix={ip("10.1.1.1"),24};EXPECT(m.encode().empty());
}
static void commands(){
    Lab lab;Router first,restored;
    lab.router(first,"10.0.0.1","10.0.1.1");lab.router(restored,"0.0.0.0","0.0.0.0");
    Cli a,b;setupRouterCli(a,first);setupRouterCli(b,restored);
    config(a,"vrf definition Blue\ninterface Gi0/0\nip vrf forwarding Blue\nexit\ninterface Gi0/1\nmpls ip\nexit\n"
        "ip route vrf Blue 10.77.0.0 255.255.0.0 10.0.0.3\nmpls push Blue 10.2.0.0 16 10.0.1.2 101,204\n"
        "mpls ldp router-id 192.0.2.9\nmpls label 500 deliver Blue\nmpls label 501 pop 10.0.1.2\n"
        "mpls label 502 swap 503 10.0.1.2\nend");
    auto text=routerConfig(first);config(b,text);
    EXPECT(routerConfig(restored)==text);
    EXPECT(first.labels.instances.size()==1&&first.labels.routes.size()==2&&restored.labels.labels.size()==3);
    EXPECT(b.execute("show ip route vrf Blue").find("10.77.0.0/16")!=std::string::npos);
    EXPECT(b.execute("show mpls forwarding-table").find("Swap 503")!=std::string::npos);
    config(a,"no ip route vrf Blue 10.77.0.0 255.255.0.0 10.0.0.3\nno mpls push Blue 10.2.0.0 16\nno mpls label 500");
    EXPECT(first.labels.routes.empty()&&first.labels.labels.size()==2);
    EXPECT(!a.execute("no vrf definition Blue").empty());
    EXPECT(!a.execute("mpls label 4 pop 10.0.1.2").empty());
    EXPECT(!a.execute("mpls push Missing 10.10.0.0 16 10.0.1.2 101").empty());
    EXPECT(!a.execute("mpls push Blue 10.10.0.0 16 10.0.1.2 101,").empty());
    config(a,"interface Gi0/0\nno ip vrf forwarding\nexit\nno vrf definition Blue\nend");
    EXPECT(first.labels.instances.empty());
}
static void tenants(){
    Lab lab;Router west,p,q,east;Host x[2],y[2];
    lab.router(west,"10.1.0.1","192.0.2.1");lab.router(p,"192.0.2.2","192.0.3.1");
    lab.router(q,"192.0.3.2","192.0.4.1");lab.router(east,"10.2.0.1","192.0.4.2");
    for(auto r:{&west,&east}){
        r->addIface("Gi0/2");lab.assign(*r);
        EXPECT(r->labels.add("Blue"));EXPECT(r->labels.add("White"));
        EXPECT(r->changeDomain(0,"Blue"));EXPECT(r->changeDomain(2,"White"));
        r->setIp(2,r->ifaces[0].ip,24);
        EXPECT(!r->changeDomain(2,"Blue"));
        EXPECT(!r->setLabels(2,true,true));
        EXPECT(r->setLabels(1,true,false));
        EXPECT(r->labels.bind({204,mpls::Binding::Deliver,{},0,"Blue"}));
        EXPECT(r->labels.bind({205,mpls::Binding::Deliver,{},0,"White"}));
    }
    for(auto r:{&p,&q}){EXPECT(r->setLabels(0,true,false));EXPECT(r->setLabels(1,true,false));}
    lab.wire(west,1,p,0);lab.wire(p,1,q,0);lab.wire(q,1,east,1);
    EXPECT(p.labels.bind({101,mpls::Binding::Swap,ip("192.0.3.2"),102,""}));
    EXPECT(q.labels.bind({102,mpls::Binding::Pop,ip("192.0.4.2"),0,""}));
    EXPECT(q.labels.bind({111,mpls::Binding::Swap,ip("192.0.3.1"),112,""}));
    EXPECT(p.labels.bind({112,mpls::Binding::Pop,ip("192.0.2.1"),0,""}));
    int service=0;
    for(int i=0;i<2;++i){
        std::string name=i?"White":"Blue";uint32_t vpn=204+i;
        EXPECT(west.labels.route({name,{ip("10.2.0.0"),24},ip("192.0.2.2"),{101,vpn}}));
        EXPECT(east.labels.route({name,{ip("10.1.0.0"),24},ip("192.0.4.1"),{111,vpn}}));
        lab.pc(x[i],"10.1.0.8","10.1.0.1");lab.pc(y[i],"10.2.0.8","10.2.0.1");
        lab.wire(x[i],0,west,2*i);lab.wire(y[i],0,east,2*i);
    }
    int counts[3]={};uint8_t ttl=0;
    for(int k=0;k<3;++k)lab.cables[k]->observe=[&,k](const FrameSight& s){
        auto& f=*s.frame;
        if(s.dir!=0||rd16(f.data()+12)!=mpls::etherType)return;
        auto frame=mpls::Packet::parse(f.data()+14,f.size()-14);
        EXPECT(frame&&frame->labels.size()==(k==2?1u:2u));
        if(!frame)return;
        EXPECT(frame->labels.back().value==uint32_t(service));
        if(k<2)EXPECT(frame->labels[0].value==uint32_t(101+k));
        if(k==0)ttl=frame->labels[0].ttl;
        EXPECT(frame->labels[0].ttl==ttl-k);++counts[k];
    };
    Route rt;EXPECT(!west.lookup(x[0].ip,rt));EXPECT(!west.isOwnAddress(x[0].gateway));
    for(int i=0;i<2;++i){
        service=204+i;
        auto other=y[1-i].ports[0]->rxFrames;
        EXPECT(lab.reaches(x[i],x[i].gateway));
        EXPECT(lab.reaches(x[i],y[i].ip));EXPECT(lab.reaches(y[i],x[i].ip));
        EXPECT(other==y[1-i].ports[0]->rxFrames);
        EXPECT(west.labels.labels.at(service).hits==2);EXPECT(east.labels.labels.at(service).hits==2);
    }
    EXPECT(counts[0]==4&&counts[1]==4&&counts[2]==4);
    service=204;east.labels.labels.erase(204);
    EXPECT(!lab.reaches(x[0],y[0].ip));EXPECT(east.decision.find("LFIB")!=std::string::npos);
    west.labels.routes.erase({"Blue",{ip("10.2.0.0"),24}});
    EXPECT(!lab.reaches(x[0],y[0].ip));service=205;EXPECT(lab.reaches(x[1],y[1].ip));
    q.setLabels(0,false,false);EXPECT(!lab.reaches(x[1],y[1].ip));
}
static void distribution(){
    Lab lab;Host a,b;Router l,p,q,r;
    lab.pc(a,"10.0.0.5","10.0.0.1");lab.pc(b,"10.0.4.5","10.0.4.1");
    lab.router(l,"10.0.0.1","10.0.1.1");lab.router(p,"10.0.1.2","10.0.2.1");
    lab.router(q,"10.0.2.2","10.0.3.1");lab.router(r,"10.0.3.2","10.0.4.1");
    lab.wire(a,0,l,0);lab.wire(l,1,p,0);lab.wire(p,1,q,0);lab.wire(q,1,r,0);lab.wire(r,1,b,0);
    for(auto node:{&p,&q}){node->setLabels(0,true,true);node->setLabels(1,true,true);}
    l.setLabels(1,true,true);r.setLabels(0,true,true);
    auto left=mpls::Prefix{ip("10.0.0.0"),24},right=mpls::Prefix{ip("10.0.4.0"),24};
    auto routers=std::vector<Router*>{&l,&p,&q,&r};
    for(int i=0;i<3;i++){
        routers[i]->addStaticRoute(right.network,24,routers[i+1]->ifaces[0].ip);
        routers[i+1]->addStaticRoute(left.network,24,routers[i]->ifaces[1].ip);
    }
    int labels[5]={},control[5]={},discovery[5]={};
    for(int i=0;i<5;i++)lab.cables[i]->observe=[&,i](const FrameSight& h){
        auto& f=*h.frame;if(f.size()<18)return;
        if(rd16(f.data()+12)==mpls::etherType)++labels[i];
        if(rd16(f.data()+12)!=ETH_IPV4||f.size()<42)return;
        if(f.data()[23]==17&&rd16(f.data()+36)==646)++discovery[i];
        if(f.data()[23]==6&&(rd16(f.data()+36)==646||rd16(f.data()+34)==646))++control[i];
    };
    StreamHub t1(l),t2(p),t3(q),t4(r);
    ldp::Service one(l,t1),two(p,t2),three(q,t3),four(r,t4);
    auto wait=[&](int seconds=1){EXPECT(lab.e.runUntil(lab.e.now()+SEC*seconds,100000));};
    wait(3);
    for(auto x:{&one,&two,&three,&four}){
        EXPECT(x->peers.size()==((x==&one||x==&four)?1u:2u));
        for(auto& [key,peer]:x->peers){EXPECT(peer.ready);EXPECT(peer.aliases.size()==2);EXPECT(!peer.offered.empty());}
        EXPECT(x->show().find("Operational")!=std::string::npos);
    }
    for(int i=1;i<=3;i++){EXPECT(control[i]>=8);EXPECT(discovery[i]>=2);}
    EXPECT(!discovery[0]&&!discovery[4]&&!control[0]&&!control[4]);
    EXPECT(four.local.count(right)&&four.local.at(right)==3);
    EXPECT(!q.labels.learned.count(right));EXPECT(p.labels.learned.count(right));EXPECT(l.labels.learned.count(right));
    EXPECT(lab.reaches(a,b.ip));EXPECT(labels[1]==1&&labels[2]==2&&labels[3]==1);
    EXPECT(lab.reaches(b,a.ip));EXPECT(labels[1]==2&&labels[2]==4&&labels[3]==2);
    auto packets=control[1];wait(63);EXPECT(control[1]>packets);
    EXPECT(lab.reaches(a,b.ip));
    if(three.local.count(right)){
        auto n=three.local.at(right);
        EXPECT(q.labels.dynamic.count(n)&&q.labels.dynamic.at(n).action==mpls::Binding::Pop);
        EXPECT(!q.labels.bind({n,mpls::Binding::Deliver,{},0,""}));
    }else EXPECT(false);
    lab.cables[4]->signal=false;r.refreshRoutingLinks();wait(2);
    EXPECT(!l.labels.learned.count(right));EXPECT(!p.labels.learned.count(right));EXPECT(!four.local.count(right));
    EXPECT(!lab.reaches(a,b.ip));
    lab.cables[4]->signal=true;r.refreshRoutingLinks();wait(2);
    EXPECT(l.labels.learned.count(right));EXPECT(lab.reaches(a,b.ip));
    lab.cables[2]->signal=false;p.refreshRoutingLinks();q.refreshRoutingLinks();wait(2);
    EXPECT(two.peers.size()==1&&three.peers.size()==1);
    EXPECT(!l.labels.learned.count(right));EXPECT(!lab.reaches(a,b.ip));
    lab.cables[2]->signal=true;p.refreshRoutingLinks();q.refreshRoutingLinks();wait(5);
    EXPECT(l.labels.learned.count(right));EXPECT(lab.reaches(a,b.ip));
    p.setLabels(1,true,false);wait(19);EXPECT(three.peers.size()==1);EXPECT(l.labels.learned.empty());
    EXPECT(lab.reaches(a,b.ip)); // fallback to ordinary IPv4 on the IGP path
    p.setLabels(1,true,true);wait(4);EXPECT(l.labels.learned.count(right));EXPECT(lab.reaches(b,a.ip));
}
int main(){
    codec();commands();tenants();distribution();
    std::cout<<"MPLS and VRF: "<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
