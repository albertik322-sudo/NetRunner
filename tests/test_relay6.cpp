#include "Router.h"
#include "Ipv6.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
using A=v6::Address;
using Bytes=v6::Bytes;
using R=v6::Relay;
static A ip(const std::string& str){return A::parse(str).value();}
static v6::Config manual(std::string addr,int announce=0,std::string agent={}){
    v6::Config cfg;cfg.mode=v6::Manual;cfg.ip=ip(addr);cfg.advertise=announce;
    if(agent.size())cfg.relay=ip(agent);
    return cfg;
}
struct Site {
    Engine e;
    Host a,b,server;Router edge,core;
    std::unique_ptr<Link> l[4];
    v6::Stack left{a,e},right{b,e},gate{edge,e},hub{core,e},service{server,e};
    std::map<int,int> wire[4];
    bool nested;
    static v6::Config subnet(unsigned n){
        auto cfg=manual("2001:db8:"+std::to_string(n)+"::");
        cfg.dns=ip("2001:db8:40::53");cfg.first=n==10?1:0x200;
        cfg.last=cfg.first+5;cfg.lifetime=30;return cfg;
    }
    void run(Ns t=SEC){EXPECT(e.runUntil(e.now()+t,300000));}
    void observe(int cable,const FrameSight& s){
        auto& f=*s.frame;
        if(rd16(f.data()+12)!=ETH_IPV6)return;
        auto p=f.data()+14;auto h=v6::Header::parse(p,f.size()-14);
        EXPECT(h);if(!h||h->next!=v6::UDP)return;
        EXPECT(h->length>=12&&rd16(p+46)&&!h->sum(p+40,h->length));
        auto sport=rd16(p+40),dport=rd16(p+42);auto t=p[48];
        ++wire[cable][t];
        if(cable<=1){
            EXPECT((sport==546&&dport==547&&h->dst==v6::servers&&h->hops==1)||
                   (sport==547&&dport==546&&h->dst.local()));
            return;
        }
        EXPECT(sport==547&&dport==547&&(t==12||t==13));
        auto r=R::parse(p+48,h->length-8);EXPECT(r);if(!r)return;
        if(cable==3&&nested){
            EXPECT(r->hops==1&&r->link.empty()&&r->peer==ip("2001:db8:30::1"));
            EXPECT(r->linkLayer.empty()&&r->inner[0]==t);
            EXPECT(r->interfaceId==Bytes({0,0,0,1}));
            r=R::parse(r->inner.data(),r->inner.size());EXPECT(r);if(!r)return;
        }
        EXPECT(!r->hops&&r->interfaceId.size()==4&&r->peer.local());
        auto port=rd32(r->interfaceId.data());
        EXPECT(port==1||port==2);if(!port||port>2)return;
        EXPECT(r->link==gate.ports.at(port-1).cfg.ip);
        if(t==12){
            EXPECT(r->linkLayer.size()==8&&rd16(r->linkLayer.data())==1);
            auto mac=port==1?a.nic().mac:b.nic().mac;
            EXPECT(std::equal(mac.b.begin(),mac.b.end(),r->linkLayer.begin()+2));
        }else EXPECT(r->linkLayer.empty());
        auto d=v6::Dhcp::parse(r->inner.data(),r->inner.size());EXPECT(d);
        if(d)EXPECT((d->type==2||d->type==7)==(t==13));
    }
    Site(bool chain=true,int rightMode=v6::Stateful,bool both=true):nested(chain){
        for(int i=0;i<3;++i)edge.addIface("G"+std::to_string(i));
        for(int i=0;i<2;++i)core.addIface("G"+std::to_string(i));
        a.eng=b.eng=server.eng=edge.eng=core.eng=&e;
        int id=0;
        for(Node* n:std::array<Node*,5>{&a,&b,&edge,&core,&server}){
            for(auto& port:n->ports)port->mac=Mac{{2,1,1,1,1,uint8_t(++id)}};
        }
        l[0]=connect(&a.nic(),edge.ports[0].get());l[1]=connect(&b.nic(),edge.ports[1].get());
        l[2]=connect(edge.ports[2].get(),core.ports[0].get());l[3]=connect(core.ports[1].get(),&server.nic());
        for(int i=0;i<4;++i)l[i]->observe=[i,this](const FrameSight& s){observe(i,s);};
        auto target=chain?"2001:db8:30::2":"2001:db8:40::5";
        gate.configure(0,manual("2001:db8:10::1",v6::Stateful,target));
        gate.configure(1,manual("2001:db8:20::1",rightMode,target));
        gate.configure(2,manual("2001:db8:30::1"));
        gate.statics.push_back({{},ip("2001:db8:30::2"),0,2});
        hub.configure(0,manual("2001:db8:30::2",0,chain?"2001:db8:40::5":""));
        hub.configure(1,manual("2001:db8:40::1"));
        for(int i:{10,20})hub.statics.push_back({subnet(i).ip,ip("2001:db8:30::1"),64,0});
        auto ip6=manual("2001:db8:40::5");ip6.gateway=ip("2001:db8:40::1");
        service.configure(0,ip6);
        EXPECT(service.configurePool(subnet(10)));
        if(both)EXPECT(service.configurePool(subnet(20)));
        v6::Config cfg;cfg.mode=v6::Automatic;
        left.configure(0,cfg);right.configure(0,cfg);
    }
};
static void transactions(bool chain){
    Site m(chain);m.run(8*SEC);
    auto a=ip("2001:db8:10::2"),b=ip("2001:db8:20::200");
    EXPECT(m.left.owns(a)&&m.right.owns(b));
    auto& p=m.left.ports.at(0);auto& q=m.right.ports.at(0);
    EXPECT(p.client.ip==a&&q.client.ip==b&&p.client.dns==m.subnet(10).dns);
    EXPECT(p.routers.count(m.gate.ports.at(0).link())&&q.routers.count(m.gate.ports.at(1).link()));
    EXPECT(m.gate.ports.at(0).pool.empty()&&m.gate.ports.at(1).pool.empty());
    EXPECT(m.gate.relayRequests==4&&m.gate.relayReplies==4&&!m.gate.relayErrors);
    EXPECT(m.hub.relayRequests==(chain?4:0)&&m.hub.relayReplies==(chain?4:0));
    EXPECT(!m.hub.relayErrors&&!m.service.relayErrors);
    EXPECT(m.wire[3][12]==4&&m.wire[3][13]==4);
    auto& leases=m.service.remotePools.at(m.subnet(10).ip).pool;
    EXPECT(leases.size()==1&&!leases.begin()->second.offered);
    auto original=p.client.expires;
    auto gateway=m.gate.ports.at(0).cfg;
    auto cache=m.gate.ports.at(0).cache.size();auto local=m.gate.ports.at(0).link();
    gateway.preference=1;gateway.routerLife=900;
    m.gate.configure(0,gateway);
    EXPECT(m.gate.owns(gateway.ip)&&m.gate.ports.at(0).link()==local&&!local.empty());
    EXPECT(cache&&cache==m.gate.ports.at(0).cache.size());
    EXPECT(m.left.run(ip("2001:db8:40::5")));m.run();EXPECT(m.left.ping.success);
    m.run(10*SEC);
    EXPECT(m.wire[0][5]&&p.client.expires>original&&m.left.owns(a));
    EXPECT(m.left.renew(0,true));m.run();
    EXPECT(m.wire[0][8]&&leases.empty()&&!p.owns(a)&&q.owns(b));
    EXPECT(m.left.renew(0));m.run(6*SEC);EXPECT(p.owns(a));
    // Lose the server's return route; the client tries Rebind after T2.
    if(chain)m.hub.ports.at(0).cfg.relay=ip("2001:db8:43::7");
    else m.service.ports.at(0).cfg.gateway={};
    m.run(17*SEC);
    EXPECT(m.wire[0][6]&&p.owns(a));
    if(chain)m.hub.ports.at(0).cfg.relay=ip("2001:db8:40::5");
    else m.service.ports.at(0).cfg.gateway=ip("2001:db8:40::1");
    EXPECT(m.left.renew(0));m.run(5*SEC);EXPECT(p.owns(a)&&p.client.expires>m.e.now()+20*SEC);
    m.gate.statics.clear();m.gate.ports.at(0).cfg.relay=ip("2001:db8:45::3");
    m.run(36*SEC);EXPECT(!p.owns(a)&&leases.empty()&&m.gate.relayErrors>0);
}
static void profiles(){
    Site m(true,v6::Stateless,false);m.run(8*SEC);
    auto& p=m.right.ports.at(0);
    EXPECT(m.service.relayErrors>0&&p.client.dns.empty()&&m.left.owns(ip("2001:db8:10::2")));
    EXPECT(m.right.owns(m.subnet(20).ip.eui(m.b.nic().mac)));
    auto cfg=m.subnet(20);EXPECT(m.service.configurePool(cfg));EXPECT(m.right.renew(0));
    m.run(5*SEC);
    EXPECT(m.wire[1][11]&&p.client.dns==cfg.dns&&p.client.ip.empty());
    EXPECT(m.service.remotePools.at(cfg.ip).pool.empty());
    cfg.first=0;EXPECT(!m.service.configurePool(cfg));cfg=m.subnet(20);cfg.ip.b[15]=3;
    EXPECT(!m.service.configurePool(cfg));cfg=m.subnet(20);cfg.dns=ip("fe80::1");
    EXPECT(!m.service.configurePool(cfg));cfg=m.subnet(20);cfg.lifetime=0;
    EXPECT(!m.service.configurePool(cfg));cfg=m.subnet(10);cfg.last=cfg.first;
    EXPECT(m.service.configurePool(cfg));
    EXPECT(m.service.remotePools.at(cfg.ip).pool.empty());
    EXPECT(m.service.removePool(cfg.ip)&&!m.service.removePool(cfg.ip));
    Site n(false);n.service.ports.at(0).cfg.gateway={};n.run(8*SEC);
    EXPECT(!n.left.owns(ip("2001:db8:10::2"))&&!n.right.owns(ip("2001:db8:20::200")));
    EXPECT(n.service.relayErrors>0&&n.wire[3][12]&&!n.wire[3][13]);
}
static Bytes datagram(A src,A dst,const Bytes& data){
    Bytes udp(8);wr16(udp.data(),547);wr16(udp.data()+2,547);wr16(udp.data()+4,uint16_t(data.size()+8));
    udp.insert(udp.end(),data.begin(),data.end());
    return v6::Header{src,dst,v6::UDP,64}.packet(std::move(udp));
}
static void envelopes(){
    R m;m.peer=ip("fe80::1");m.link=ip("2001:db8::1");m.inner={1,0,3,7,0,111,0,2,4,5};
    m.interfaceId={0,42,0,1,25};m.linkLayer={0,1,2,4,5,6,7,8};
    auto data=m.encode();auto decoded=R::parse(data.data(),data.size());
    EXPECT(decoded&&decoded->encode()==data&&!v6::Dhcp::parse(data.data(),data.size()));
    for(size_t n=0;n<data.size();++n)EXPECT(!R::parse(data.data(),n));
    for(auto tag:{9,18,79}){
        auto b=data;v6::option(b,tag,{1,2,3,4});EXPECT(!R::parse(b.data(),b.size()));
    }
    v6::option(data,65132,{3,4,5});EXPECT(R::parse(data.data(),data.size()));
    Site n;n.run(7*SEC);
    auto edge=ip("2001:db8:30::1"),back=ip("2001:db8:30::2");
    m.hops=R::limit;
    auto d=datagram(edge,back,m.encode());
    n.core.receive6(0,d.data(),d.size(),n.edge.ports[2]->mac);
    EXPECT(n.hub.relayErrors==1&&n.hub.relayRequests==4);
    m.type=13;m.hops=0;m.inner={7,1,2,3};m.link=n.gate.ports.at(0).cfg.ip;
    d=datagram(back,edge,m.encode());
    n.edge.receive6(2,d.data(),d.size(),n.core.ports[0]->mac);
    EXPECT(n.gate.relayErrors==1&&n.gate.relayReplies==4);
    m.interfaceId={0,0,0,1};d=datagram(ip("2001:db8:30::8"),edge,m.encode());
    n.edge.receive6(2,d.data(),d.size(),n.core.ports[0]->mac);
    EXPECT(n.gate.relayErrors==2&&n.gate.relayReplies==4);
}
int main(){
    transactions(true);transactions(false);profiles();envelopes();
    std::cout<<checks<<" DHCPv6 relay checks, "<<failures<<" failures\n";return failures!=0;
}
