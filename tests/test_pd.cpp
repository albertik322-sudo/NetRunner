#include "Router.h"
#include "SwitchL2.h"
#include "Ipv6.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<30)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
using A=v6::Address;
using D=v6::Dhcp;
using Config=v6::Config;
static A ip(const std::string& str){return A::parse(str).value();}
static Config manual(std::string addr,int announce=0,std::string gateway={}){
    Config cfg;cfg.mode=v6::Manual;cfg.ip=ip(addr);cfg.advertise=announce;
    if(gateway.size())cfg.gateway=ip(gateway);
    return cfg;
}
static Config inside(unsigned index){
    Config c;c.mode=v6::Local;c.advertise=v6::Slaac;c.pdIndex=index;c.pdFrom="HOME";
    c.dns=ip("2001:db8:10::53");return c;
}
static Config outside(int mode=v6::Automatic){
    Config c;c.mode=mode;c.pdName="HOME";c.pdHint=60;return c;
}
static Config supplier(){
    auto c=manual("2001:db8:10::1",v6::Slaac);
    c.lifetime=30;c.pdPool={ip("2001:db8:500::"),48,56};c.pdGuard=true;
    return c;
}
static void codec(){
    D d;d.type=7;d.xid=0x456789;d.ia=true;d.iaid=77;d.ip=ip("2001:db8:30::22");d.valid=999;
    d.t1=200;d.t2=320;
    d.pd.push_back({1,200,320,0,{{ip("2001:db8:500::"),56,400,700},{ip("2001:db8:400::"),56,0,0}}});
    d.pd.push_back({0xffffffff,0,0,6,{}});
    auto data=d.encode(true);
    EXPECT(data.size()==4+44+16+29*2+16+6);
    auto p=data.data()+48;
    EXPECT(rd16(p)==25&&rd16(p+2)==70&&rd32(p+4)==1&&rd32(p+8)==200&&rd32(p+12)==320);
    EXPECT(rd16(p+16)==26&&rd16(p+18)==25&&rd32(p+20)==400&&rd32(p+24)==700&&p[28]==56);
    EXPECT(A::read(p+29)==ip("2001:db8:500::"));
    auto read=[&]{return D::parse(data.data(),data.size());};
    auto v=read();EXPECT(v&&v->pd.size()==2&&v->encode(true)==data&&v->ia&&!v->status);
    if(v){
        EXPECT(v->pd.back().status==6&&v->pd[0].prefixes.size()==2);
        EXPECT(!v->pd[0].prefixes.back().valid&&v->pd[0].prefixes.front().bits==56);
    }
    for(size_t n=49;n<data.size();++n)if(n!=48+74)EXPECT(!D::parse(data.data(),n));
    wr32(p+8,321);v=read();EXPECT(v&&v->pd.size()==1&&v->ia&&v->pd[0].status==6);
    wr32(p+8,200);wr32(p+20,701);v=read();EXPECT(v&&v->pd[0].prefixes.size()==1&&v->ia);
    p[28]=129;wr32(p+20,400);v=read();EXPECT(v&&v->pd[0].prefixes.size()==1);
    wr16(p+18,24);EXPECT(!read());wr16(p+18,25);p[28]=56;
    wr32(p+74+4,1);EXPECT(!read());wr32(p+74+4,0xffffffff);
    wr32(data.data()+12,450);v=read();EXPECT(v&&v->pd.size()==2&&!v->ia);
    wr16(p+2,11);EXPECT(!read());wr16(p+2,300);EXPECT(!read());
    D ask;ask.type=1;ask.pd.push_back({275,0,0,0,{{{},56}}});
    data=ask.encode();v=read();
    EXPECT(v&&v->pd.size()==1&&v->pd[0].prefixes[0].network.empty()&&v->pd[0].prefixes[0].bits==56&&!v->ia);
}
struct Site {
    Engine e;Router isp,ce;Host a,b,s;
    v6::Stack provider{isp,e},edge{ce,e},first{a,e},second{b,e},server{s,e};
    std::unique_ptr<Link> cable[4];
    int offered=0,newLease=0,renew=0,rebind=0,release=0,withdrawals=0,announcements=0,errors=0;
    int solicitHint=0,empty=0;bool mixed=false,via=false;
    A left(){return ip("2001:db8:500:1::").eui(a.nic().mac);}
    A right(){return ip("2001:db8:500:19::").eui(b.nic().mac);}
    A target=ip("2001:db8:20::7");
    void observe(int i,const FrameSight& s){
        auto& f=*s.frame;
        if(rd16(f.data()+12)!=ETH_IPV6)return;
        auto p=f.data()+14;auto h=v6::Header::parse(p,f.size()-14);
        EXPECT(h);if(!h)return;
        EXPECT(!h->sum(p+40,h->length));
        if(h->next==v6::ICMP&&p[40]==1)++errors;
        if(h->next==v6::ICMP&&p[40]==134&&i>=2){
            EXPECT(h->hops==255&&h->src.local());
            auto& block=edge.ports.at(0).client.pd;
            for(int j=56;j<h->length+40&&p[j+1];j+=8*p[j+1]){
                if(p[j]!=3)continue;
                auto valid=rd32(p+j+4),preferred=rd32(p+j+8);
                EXPECT(p[j+1]==4&&p[j+2]==64&&p[j+3]==0xc0);
                if(!valid&&!preferred){++withdrawals;continue;}
                EXPECT(block.live(s.time));
                EXPECT(block.network.contains(A::read(p+j+16),block.bits));
                EXPECT(valid<=5400&&preferred<=2700&&preferred<=valid);
                EXPECT(s.time+valid*SEC<=block.valid+MS&&s.time+preferred*SEC<=block.preferred+MS);
                ++announcements;
            }
        }
        if(h->next!=v6::UDP||i!=0)return;
        auto d=D::parse(p+48,h->length-8);EXPECT(d);
        if(!d||d->pd.empty())return;
        auto& pd=d->pd.front();EXPECT(pd.iaid==1);
        if(d->type==1&&pd.prefixes.size())solicitHint=pd.prefixes.front().bits;
        if(d->type==2)++offered;
        if(d->type==7){
            if(pd.status==6)++empty;
            if(d->ia&&d->valid&&!pd.status&&pd.prefixes.size()){
                EXPECT(pd.t1==d->t1&&pd.t2==d->t2);mixed=true;
            }
            if(pd.prefixes.size()&&pd.prefixes.back().valid)++newLease;
        }
        if(d->type==5)++renew;
        if(d->type==6)++rebind;
        if(d->type==8)++release;
    }
    void run(Ns d=SEC){EXPECT(e.runUntil(e.now()+d,150000));}
    Site(bool relay=false,int mode=v6::Automatic,bool lans=true):via(relay){
        isp.addIface("i0");isp.addIface("i1");
        ce.addIface("c0");ce.addIface("c1");ce.addIface("c2");
        isp.eng=ce.eng=a.eng=b.eng=s.eng=&e;
        int mac=0;
        for(auto n:std::array<Node*,5>{&isp,&ce,&a,&b,&s}){
            for(auto& port:n->ports)port->mac=Mac{{2,1,1,2,4,uint8_t(++mac)}};
        }
        cable[0]=connect(ce.ports[0].get(),isp.ports[0].get());
        cable[1]=connect(isp.ports[1].get(),&s.nic());
        cable[2]=connect(ce.ports[1].get(),&a.nic());
        cable[3]=connect(ce.ports[2].get(),&b.nic());
        for(int i=0;i<4;++i)cable[i]->observe=[i,this](const FrameSight& s){observe(i,s);};
        auto c=supplier();
        if(mode==v6::Managed)c.advertise=v6::Stateful;
        server.configure(0,manual(target.str(),0,"2001:db8:20::1"));
        if(relay){
            auto remote=c;remote.pdGuard=false;remote.ip=remote.ip.network(64);
            c.pdPool={};c.relay=target;
            EXPECT(server.configurePool(remote));
        }
        provider.configure(0,c);provider.configure(1,manual("2001:db8:20::1"));
        edge.configure(0,outside(mode));
        if(lans){
            edge.configure(1,inside(1));edge.configure(2,inside(25));
            Config automatic;automatic.mode=v6::Automatic;
            first.configure(0,automatic);second.configure(0,automatic);
        }
    }
};
static void path(bool relay,int mode){
    Site m(relay,mode);
    auto& p=m.edge.ports.at(0);auto& q=m.provider.ports.at(0);
    auto& c=p.client;
    m.run(12*SEC);
    EXPECT(m.offered>=1&&m.newLease==1&&m.solicitHint==56);
    EXPECT(c.pd.str()=="2001:db8:500::/56"&&c.pd.live(m.e.now())&&!c.operation);
    EXPECT(m.announcements>=2&&!m.withdrawals);
    EXPECT(m.first.owns(m.left())&&m.second.owns(m.right()));
    EXPECT(m.edge.owns(ip("2001:db8:500:1::1"))&&m.edge.owns(ip("2001:db8:500:19::1")));
    EXPECT(!p.owns(ip("2001:db8:500::1"))&&!p.owns(ip("2001:db8:500:1::1")));
    EXPECT(m.mixed==(mode==v6::Managed));
    EXPECT((mode==v6::Managed)==(!c.ip.empty()&&p.owns(c.ip)));
    EXPECT(p.routers.count(q.link())&&m.first.ports.at(0).routers.count(m.edge.ports.at(1).link()));
    auto r=m.provider.lookup(m.right());
    EXPECT(r&&r->origin=='P'&&r->bits==56&&r->gateway==p.link()&&r->port==0);
    EXPECT(q.prefixes.size()==1&&!q.prefixes.begin()->second.offered);
    if(relay){
        EXPECT(m.provider.relayRequests>=2&&m.provider.relayReplies>=2);
        EXPECT(q.pendingPd.empty()&&m.server.remotePools.begin()->second.prefixes.size()==1);
    }
    EXPECT(!m.edge.lookup(ip("2001:db8:500:2::1")));
    EXPECT(m.first.run(m.right()));m.run();EXPECT(m.first.ping.success);
    EXPECT(m.second.run(m.target));m.run();EXPECT(m.second.ping.success);
    EXPECT(m.server.run(m.left()));m.run();EXPECT(m.server.ping.success);
    EXPECT(!q.guardDrops);
    auto errors=m.errors;
    EXPECT(m.server.run(ip("2001:db8:500:2::1")));m.run();
    EXPECT(!m.server.ping.success&&m.errors>errors);
    EXPECT(!m.edge.renew(0,true)&&!m.release);
    auto expiry=c.pd.valid;
    m.run(15*SEC);
    EXPECT(m.renew>=1&&m.newLease>=2&&expiry<c.pd.valid);
    // Loss of lease state at the server must trigger Request, not a loop.
    int old=m.newLease,offers=m.offered;
    if(relay)m.server.remotePools.begin()->second.prefixes.clear();
    else q.prefixes.clear();
    EXPECT(m.edge.renew(0));m.run(3*SEC);
    EXPECT(m.newLease>old&&m.offered==offers&&m.edge.lookup(m.right()));
    // Link-down does not revoke a lease or its ingress filter.
    m.cable[0]->signal=false;m.provider.linksChanged();m.edge.linksChanged();
    m.run(4*SEC);EXPECT(q.prefixes.size()==1&&!m.provider.lookup(m.left()));
    EXPECT(c.pd.live(m.e.now())&&m.first.owns(m.left()));
    m.cable[0]->signal=true;m.provider.linksChanged();m.edge.linksChanged();
    m.run(8*SEC);EXPECT(m.rebind>0&&m.provider.lookup(m.left()));
    EXPECT(m.first.run(m.target));m.run();EXPECT(m.first.ping.success);
    // Keep the link up but remove the upstream server. No phantom renewals.
    if(relay){
        // The relay can reach the directly attached server without a gateway.
        m.server.ports.at(0).cfg.gateway={};EXPECT(m.edge.renew(0));
        m.run(2*SEC);EXPECT(c.pd.valid>m.e.now()+25*SEC);
        m.cable[1]->signal=false;m.provider.linksChanged();m.server.linksChanged();
    }
    else m.provider.ports.at(0).cfg.pdPool={};
    int before=m.rebind;
    m.run(43*SEC);
    EXPECT(m.rebind>before&&m.renew>1&&!c.pd.live(m.e.now()));
    EXPECT(!m.first.owns(m.left())&&!m.second.owns(m.right()));
    EXPECT(!m.edge.owns(ip("2001:db8:500:1::1"))&&!m.provider.lookup(m.right()));
    EXPECT(q.prefixes.empty()&&m.withdrawals>=2);
}
static void renumber(bool relay){
    Site m(relay);m.run(10*SEC);
    auto& p=m.provider.ports.at(0);
    EXPECT(m.first.owns(m.left()));
    auto cfg=supplier();
    cfg.pdPool.network=ip("2001:db8:800::");cfg.pdPool.length=60;
    if(relay){
        cfg.ip=cfg.ip.network(64);cfg.pdGuard=false;
        EXPECT(m.server.configurePool(cfg));
    }else m.provider.configure(0,cfg);
    EXPECT(m.edge.renew(0));m.run(12*SEC);
    auto fresh=ip("2001:db8:800:1::").eui(m.a.nic().mac);
    EXPECT(m.edge.ports.at(0).client.pd.str()=="2001:db8:800::/60");
    EXPECT(m.first.owns(fresh)&&m.withdrawals>=2);
    auto a=m.first.ports.at(0).find(m.left());
    EXPECT(a&&a->state==v6::Deprecated); // RFC 4862 two-hour protection
    EXPECT(!m.edge.lookup(ip("2001:db8:800:f::1")));
    EXPECT(!m.edge.ports.at(2).lan.bits&&m.edge.status(2).find("не хватает")!=std::string::npos);
    EXPECT(p.prefixes.size()==1&&m.provider.lookup(fresh)&&!m.provider.lookup(m.left()));
    EXPECT(m.first.run(m.target));m.run();EXPECT(m.first.ping.success);
    m.run(24*SEC);
    EXPECT(!m.first.owns(m.left())&&m.first.owns(fresh));
}
static void release(bool relay){
    Site m(relay,v6::Automatic,false);m.run(9*SEC);
    auto& q=m.provider.ports.at(0);
    EXPECT(q.prefixes.size()==1&&m.provider.lookup(m.left()));
    EXPECT(m.edge.renew(0,true));m.run(2*SEC);
    EXPECT(m.release==1&&q.prefixes.empty()&&!m.provider.lookup(m.left()));
    EXPECT(m.edge.ports.at(0).client.released&&!m.edge.ports.at(0).client.pd.bits);
    if(relay)EXPECT(m.server.remotePools.begin()->second.prefixes.empty());
    EXPECT(m.edge.renew(0));m.run(8*SEC);
    EXPECT(q.prefixes.size()==1&&m.provider.lookup(m.left()));
    m.cable[0]->signal=false;m.provider.linksChanged();m.edge.linksChanged();
    m.run(45*SEC);EXPECT(q.prefixes.empty());
}
static void guard(){
    Site m;m.run(10*SEC);auto& p=m.provider.ports.at(0);
    auto emit=[&](A from,A to,Mac mac){
        v6::Bytes body{128,0,0,0,2,6,0,1};
        auto w=v6::Header{from,to,v6::ICMP,64}.packet(body);
        m.isp.receive6(0,w.data(),w.size(),mac);
    };
    auto mac=m.ce.ports.at(0)->mac;
    emit(m.left(),m.target,m.a.nic().mac);EXPECT(p.guardDrops==1);
    emit(ip("2001:db8:500:100::f"),m.target,mac);EXPECT(p.guardDrops==2);
    emit(m.left(),m.right(),mac);EXPECT(p.guardDrops==3);
    emit(m.left(),m.target,mac);EXPECT(p.guardDrops==3);
    EXPECT(!m.edge.prefixError(2,inside(1)).empty());
    EXPECT(!m.edge.prefixError(1,outside()).empty());
    auto cfg=supplier();cfg.pdPool.length=61;EXPECT(!m.provider.prefixError(0,cfg).empty());
    cfg=supplier();cfg.pdPool.bits=57;EXPECT(!m.provider.prefixError(0,cfg).empty());
    cfg=supplier();cfg.pdPool.network=ip("2001:db8:10::");EXPECT(!m.provider.prefixError(0,cfg).empty());
    cfg=supplier();cfg.pdPool.network=ip("2001:db8:500:1::");EXPECT(!m.provider.prefixError(0,cfg).empty());
}
static void crowded(int bits,int naCount){
    Engine e;SwitchL2 sw;Router provider,a,b,c;
    v6::Stack s(provider,e),one(a,e),two(b,e),three(c,e);
    std::vector<std::unique_ptr<Link>> cables;
    int index=0;
    for(auto r:{&provider,&a,&b,&c}){
        r->eng=&e;r->addIface("Gi0/0");
        auto p=r->ports.at(0).get(),q=sw.addSwitchPort("Fa0/"+std::to_string(++index));
        p->mac=Mac{{2,3,4,5,6,uint8_t(index)}};q->mac=Mac{{2,3,4,5,6,uint8_t(index+10)}};
        cables.push_back(connect(p,q));
    }
    int naMissing=0,pdMissing=0;
    cables[0]->observe=[&](const FrameSight& s){
        auto p=s.frame->data()+14;auto n=s.frame->size()-14;
        if(rd16(p-2)!=ETH_IPV6||n<52||p[6]!=17||p[48]!=7)return;
        auto d=D::parse(p+48,n-48);EXPECT(d);
        if(!d)return;
        if(d->status==2)++naMissing;
        if(!d->pd.empty()&&d->pd[0].status==6)++pdMissing;
    };
    sw.boot(e);
    auto cfg=supplier();cfg.advertise=v6::Stateful;cfg.pdPool.bits=bits;cfg.pdPool.length=57;
    cfg.last=cfg.first+naCount-1;cfg.lifetime=120;
    s.configure(0,cfg);
    for(auto edge:{&one,&two,&three}){
        edge->configure(0,outside(v6::Managed));EXPECT(e.runUntil(e.now()+9*SEC,100000));
    }
    auto& p=s.ports.at(0);
    auto& x=one.ports.at(0).client;auto& y=two.ports.at(0).client;auto& z=three.ports.at(0).client;
    EXPECT(x.pd.str()=="2001:db8:500::/57");
    EXPECT(y.pd.str()=="2001:db8:500:80::/57");
    EXPECT(p.pool.size()==size_t(naCount)&&p.prefixes.size()==(bits==56?2:3));
    if(bits==56){
        EXPECT(!z.ip.empty()&&!z.pd.bits&&pdMissing==1&&!naMissing);
        EXPECT(one.renew(0,true));EXPECT(e.runUntil(e.now()+2*SEC,100000));
        EXPECT(three.renew(0));EXPECT(e.runUntil(e.now()+4*SEC,100000));
        EXPECT(z.pd.str()=="2001:db8:500::/57"&&p.prefixes.size()==2);
    }else{
        EXPECT(!x.ip.empty()&&y.ip.empty()&&z.ip.empty()&&naMissing==2&&!pdMissing);
        EXPECT(z.pd.str()=="2001:db8:500:100::/57");
        auto r=s.lookup(ip("2001:db8:500:149::6"));EXPECT(r&&r->gateway==three.ports.at(0).link());
        EXPECT(one.renew(0,true));EXPECT(e.runUntil(e.now()+2*SEC,100000));
        EXPECT(two.renew(0));EXPECT(e.runUntil(e.now()+4*SEC,100000));
        EXPECT(y.ip==ip("2001:db8:10::100")&&p.prefixes.size()==2);
    }
}
int main(){
    codec();crowded(56,3);crowded(55,1);
    for(bool relay:{false,true}){
        path(relay,v6::Automatic);path(relay,v6::Managed);
        renumber(relay);release(relay);
    }
    guard();
    std::cout<<checks<<" DHCPv6-PD checks, "<<failures<<" failures\n";return failures?1:0;
}
