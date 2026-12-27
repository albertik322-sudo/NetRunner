#include "Router.h"
#include "Ipv6.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
using A=v6::Address;
static A ip(const std::string& str){return A::parse(str).value();}
static v6::Config manual(std::string addr,int announce=0,std::string gateway={}){
    v6::Config cfg;cfg.mode=v6::Manual;cfg.ip=ip(addr);cfg.advertise=announce;
    if(gateway.size())cfg.gateway=ip(gateway);
    return cfg;
}
struct Lan {
    Engine engine;
    Host a,b;Router r;
    std::unique_ptr<Link> l1,l2;
    v6::Stack left{a,engine},right{b,engine},router{r,engine};
    std::map<int,int> nd,dh;
    Lan(){
        a.eng=b.eng=r.eng=&engine;
        r.addIface("Gi0/0");r.addIface("Gi0/1");
        a.nic().mac=Mac{{2,1,1,1,1,1}};b.nic().mac=Mac{{2,1,1,1,1,4}};
        r.ports[0]->mac=Mac{{2,1,1,1,1,2}};r.ports[1]->mac=Mac{{2,1,1,1,1,3}};
        l1=connect(&a.nic(),r.ports[0].get());l2=connect(r.ports[1].get(),&b.nic());
        l1->observe=l2->observe=[this](const FrameSight& s){
            auto& f=*s.frame;
            if(rd16(f.data()+12)!=ETH_IPV6)return;
            auto p=f.data()+14;auto h=v6::Header::parse(p,f.size()-14);
            EXPECT(h&&h->length+size_t(54)<=f.size());if(!h)return;
            EXPECT(!h->sum(p+40,h->length));
            if(h->next==58){nd[p[40]]++;if(p[40]>=133&&p[40]<=136)EXPECT(h->hops==255);}
            else if(h->next==17){
                EXPECT(rd16(p+46));auto d=v6::Dhcp::parse(p+48,h->length-8);
                EXPECT(d.has_value());if(d)++dh[d->type];
            }
        };
    }
    void run(Ns d=SEC){EXPECT(engine.runUntil(engine.now()+d,50000));}
    void setup(int adv=v6::Slaac){
        v6::Config cfg;cfg.mode=v6::Automatic;
        left.configure(0,cfg);right.configure(0,cfg);
        auto p=manual("2001:db8:1::1",adv);p.lifetime=60;p.dns=ip("2001:db8:2::53");
        router.configure(0,p);
        router.configure(1,manual("2001:db8:2::1",v6::Slaac));
    }
    A target(){return ip("2001:db8:2::").eui(b.nic().mac);}
};
int main(){
    for(auto raw:{"::1","::","f::","2001:db8::1","1:2:3:4:5:6:7:8","fe80::200:ff:fe00:1234","1:0:1::1:0:1","ff02::1:ff00:1"}){
        auto value=A::parse(raw);
        EXPECT(value&&value->str()==raw);
    }
    for(auto raw:{"",":","+",":::","1:2:3:4:5:6:7:8::","0:0::2::","2001::c::d","12345::","::a:","::a::a","::1/128","1:1:1:1:1:1:1:1:1","::ffff:256.0.0.1","ff02::1%1"})
        EXPECT(!A::parse(raw));
    EXPECT(ip("1::1:0:0:1:0:1").str()=="1:0:1::1:0:1");
    EXPECT(ip("1:2:3:4:5:6:7:8").network(127)==ip("1:2:3:4:5:6:7:8"));
    EXPECT(ip("2001:db8:7fff:afff::cafe").network(52)==ip("2001:db8:7fff:a000::"));
    EXPECT(ip("ff02::1").groupMac().str()=="33:33:00:00:00:01");
    EXPECT(ip("::ffff:192.0.2.1").str()=="::ffff:c000:201");
    EXPECT(ip("2001:db8::abcd:1234").solicited()==ip("ff02::1:ffcd:1234"));
    for(size_t n=0;n<40;++n){
        v6::Bytes empty(n,0);EXPECT(!v6::Header::parse(empty.data(),n));
        EXPECT(!v6::Dhcp::parse(empty.data(),std::min(n,size_t(3))));
    }
    {
        Lan m;m.setup();m.run(400*MS);
        EXPECT(m.nd[135]>=6&&m.left.ports[0].link().empty());
        m.run(6*SEC);
        auto& p=m.left.ports[0];
        EXPECT(m.nd[134]>=2&&m.nd[133]>=2);
        EXPECT(p.owns(ip("2001:db8:1::").eui(m.a.nic().mac))&&p.rdn==ip("2001:db8:2::53"));
        EXPECT(m.left.lookup(m.target()).has_value());EXPECT(!p.routers.empty());
        EXPECT(m.left.run(m.target()));m.run(SEC);
        EXPECT(m.left.ping.success&&m.router.forwarded==2);
        EXPECT(m.nd[128]==2&&m.nd[129]==2&&m.nd[136]>=1);
        EXPECT(m.left.run(m.target(),0,true));m.run(SEC);
        EXPECT(m.left.ping.success&&m.left.ping.lines.size()==2&&m.nd[3]>0);
        EXPECT(m.left.run(ip("2001:db8:404::1")));m.run(SEC);EXPECT(!m.left.ping.success&&m.nd[1]>0);
        EXPECT(m.left.run(A::link(m.r.ports[0]->mac),0));m.run(SEC);EXPECT(m.left.ping.success);
        EXPECT(!m.router.lookup(A::link(m.b.nic().mac)));
        auto addr=ip("2001:db8:1::").eui(m.a.nic().mac);
        EXPECT(m.left.run(addr));EXPECT(m.left.ping.success);
        m.r.firewall.defaults();EXPECT(m.left.run(m.target()));m.run();
        EXPECT(m.left.ping.success&&m.r.firewall.answers==1);
        EXPECT(m.right.run(addr));m.run(4*SEC);EXPECT(!m.right.ping.success&&m.r.firewall.blocked==1);
        m.r.firewall.enabled=false;
        m.run(50*SEC);auto& cache=m.router.ports.at(1).cache;
        EXPECT(cache.count(m.target())&&cache[m.target()].state==v6::Stale);
        EXPECT(m.left.run(m.target()));m.run(200*MS);
        EXPECT(m.left.ping.success&&cache[m.target()].state==v6::Delay);
        m.run(6*SEC);EXPECT(cache[m.target()].state==v6::Reachable);
        m.l2->signal=false;m.router.linksChanged();m.right.linksChanged();
        EXPECT(!m.router.lookup(m.target()));EXPECT(m.left.run(m.target()));m.run(4*SEC);
        EXPECT(!m.left.ping.success);
        m.l2->signal=true;m.router.linksChanged();m.right.linksChanged();m.run(6*SEC);
        EXPECT(m.left.run(m.target()));m.run();EXPECT(m.left.ping.success);
    }
    {
        Lan m;m.setup(v6::Stateful);m.run(8*SEC);
        auto& p=m.left.ports[0];auto& leases=m.router.ports[0].pool;
        auto addr=ip("2001:db8:1::100");
        EXPECT(p.owns(addr)&&p.client.ip==addr&&p.client.dns==ip("2001:db8:2::53"));
        EXPECT(leases.size()==1&&!leases.begin()->second.offered);
        EXPECT(m.dh[1]&&m.dh[2]&&m.dh[3]&&m.dh[7]);
        EXPECT(m.left.run(m.target()));m.run();EXPECT(m.left.ping.success);
        auto current=p.client.expires;
        m.run(26*SEC);
        EXPECT(m.dh[5]&&p.client.expires>current&&p.owns(addr));
        EXPECT(m.left.renew(0,true));m.run(SEC);
        EXPECT(m.dh[8]&&leases.empty()&&!p.owns(addr));
        m.run(22*SEC);EXPECT(leases.empty());
        EXPECT(m.left.renew(0));m.run(5*SEC);EXPECT(p.owns(addr));
        m.router.ports[0].cfg.advertise=v6::None;
        m.run(70*SEC);
        EXPECT(m.dh[6]&&!p.owns(addr)&&leases.empty());
    }
    {
        Lan m;m.setup(v6::Stateless);m.run(8*SEC);auto& p=m.left.ports[0];
        EXPECT(p.owns(ip("2001:db8:1::").eui(m.a.nic().mac))&&p.client.dns==ip("2001:db8:2::53"));
        EXPECT(!m.dh[1]&&m.dh[11]&&m.dh[7]);EXPECT(m.router.ports[0].pool.empty());
    }
    {
        Lan m;auto a=manual("2001:db8:1::1");
        m.router.configure(0,a);m.run(2*SEC);m.left.configure(0,a);m.run(2*SEC);
        EXPECT(!m.left.owns(a.ip)&&m.router.owns(a.ip));
        EXPECT(m.left.ports[0].find(a.ip)->state==v6::Duplicate);
        v6::Config off;m.left.configure(0,off);
        EXPECT(!m.left.enabled(0)&&m.left.routes().empty());
    }
    {
        Lan m;m.router.configure(0,manual("2001:db8:1::1"));m.router.configure(1,manual("2001:db8:2::1"));
        m.left.configure(0,manual("2001:db8:1::2"));
        m.right.configure(0,manual("2001:db8:2::2",0,"2001:db8:2::1"));m.run(2*SEC);
        auto a=ip("2001:db8:2::2");
        EXPECT(m.left.run(a)&&!m.left.ping.success&&!m.left.ping.waiting);
        m.left.statics.push_back({ip("2001:db8:2::"),ip("2001:db8:1::1"),64,0,10});
        EXPECT(m.left.run(a));m.run();EXPECT(m.left.ping.success);
    }
    {
        Lan m;m.setup(v6::Stateful);
        auto& p=m.router.ports.at(0);
        // A statically addressed machine already owns the first pool address.
        p.addresses.push_back({ip("2001:db8:1::100"),64,v6::Static,v6::Preferred});
        m.run(12*SEC);
        EXPECT(m.dh[9]>0&&p.declined.count(ip("2001:db8:1::100")));
        EXPECT(m.left.owns(ip("2001:db8:1::101")));
        EXPECT(!m.left.owns(ip("2001:db8:1::100")));
        EXPECT(m.left.run(m.target()));m.run();EXPECT(m.left.ping.success);
    }
    {
        Lan m;m.setup(v6::Stateful);
        auto& p=m.router.ports[0];p.cfg.first=p.cfg.last=1;
        m.run(6*SEC);EXPECT(!m.left.owns(ip("2001:db8:1::1"))&&m.dh[2]&&!m.dh[3]);
        p.cfg.last=3;m.run(12*SEC);EXPECT(m.left.owns(ip("2001:db8:1::2")));
    }
    std::cout<<checks<<" ipv6 checks, "<<failures<<" failures\n";return failures?1:0;
}
