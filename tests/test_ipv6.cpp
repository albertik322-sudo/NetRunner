#include "Router.h"
#include "SwitchL2.h"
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
    std::function<void(const v6::Dhcp&)> onDhcp;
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
                if(d&&onDhcp)onDhcp(*d);
            }
        };
    }
    void run(Ns d=SEC){EXPECT(engine.runUntil(engine.now()+d,50000));}
    void deliver(const v6::Dhcp& d){deliver(d.encode(true));}
    void deliver(const v6::Bytes& msg){
        v6::Bytes udp(8);
        wr16(udp.data(),547);wr16(udp.data()+2,546);wr16(udp.data()+4,uint16_t(msg.size()+8));
        udp.insert(udp.end(),msg.begin(),msg.end());
        auto packet=v6::Header{router.ports[0].link(),left.ports[0].link(),v6::UDP,64}.packet(udp);
        a.receive6(0,packet.data(),packet.size(),r.ports[0]->mac);
    }
    void setup(int adv=v6::Slaac){
        v6::Config cfg;cfg.mode=v6::Automatic;
        left.configure(0,cfg);right.configure(0,cfg);
        auto p=manual("2001:db8:1::1",adv);p.lifetime=60;p.dns=ip("2001:db8:2::53");
        router.configure(0,p);
        router.configure(1,manual("2001:db8:2::1",v6::Slaac));
    }
    A target(){return ip("2001:db8:2::").eui(b.nic().mac);}
};
static void solicitationSource(){
    Lan m;
    m.setup();m.run(8*SEC);
    auto& host=m.left.ports[0];
    auto& egress=m.router.ports[1];
    auto dst=m.target(),src=host.source(dst);
    auto route=m.left.lookup(dst);
    EXPECT(route&&route->gateway.local()&&host.owns(src)&&!src.local());
    host.cache.clear();egress.cache.clear();
    int fromClient=0,fromRouter=0;
    auto watch=[&](const FrameSight& s,bool local){
        const auto& f=*s.frame;
        if(f.size()<78||rd16(f.data()+12)!=ETH_IPV6||f.data()[54]!=135)return;
        auto h=v6::Header::parse(f.data()+14,f.size()-14);
        if(!h||h->next!=v6::ICMP||h->src.empty()||!h->dst.multicast())return;
        if(local&&route&&h->dst==route->gateway.solicited()){
            ++fromClient;EXPECT(h->src==src);
        }else if(!local&&h->dst==dst.solicited()){
            ++fromRouter;EXPECT(egress.owns(h->src)&&h->src!=src);
        }
    };
    m.l1->observe=[&](const FrameSight& s){watch(s,true);};
    m.l2->observe=[&](const FrameSight& s){watch(s,false);};
    EXPECT(m.left.run(dst));m.run();
    EXPECT(m.left.ping.success&&fromClient==1&&fromRouter==1);
}
static void trafficClass(){
    Lan m;
    m.setup();m.run(8*SEC);
    std::vector<uint8_t> request,reply;
    m.l1->observe=[&](const FrameSight& s){
        const auto& f=*s.frame;
        if(f.size()<62||rd16(f.data()+12)!=ETH_IPV6)return;
        auto h=v6::Header::parse(f.data()+14,f.size()-14);
        if(!h||h->next!=v6::ICMP)return;
        if(f.data()[54]==128)request.push_back(h->traffic);
        if(f.data()[54]==129)reply.push_back(h->traffic);
    };
    for(auto dst:{m.target(),ip("2001:db8:1::1")}){
        EXPECT(m.left.run(dst,-1,false,64,32,false,185));m.run();EXPECT(m.left.ping.success);
        EXPECT(m.left.run(dst));m.run();EXPECT(m.left.ping.success);
    }
    EXPECT((request==std::vector<uint8_t>{185,0,185,0})&&request==reply);
}
static void fragmentation(){
    v6::Header h{ip("2001:db8:1::a"),ip("2001:db8:2::b"),v6::ICMP,48};
    v6::Bytes body(65535);body[0]=128;
    for(size_t i=8;i<body.size();++i)body[i]=uint8_t(i*17);
    h.traffic=38;h.label=555;
    auto wire=h.packet(body);v6::Bytes complete;
    using F=v6::FragmentQueue;
    F f;
    for(int mtu:{1280,1281,1364,1499,1500}){
        auto parts=F::split(wire,mtu,75);EXPECT(parts.size()>40);
        for(size_t i=parts.size();i--;){
            auto& w=parts[i];EXPECT(w[6]==44&&w[40]==58&&w.size()<=size_t(mtu));
            EXPECT(rd32(w.data()+44)==75);
            EXPECT((rd16(w.data()+42)&0xfff8u)==i*((mtu-48)&~7));
            auto result=f.accept(0,w,0,complete);
            EXPECT(result==(i?F::Pending:F::Complete));
            if(i)EXPECT(f.accept(0,w,SEC,complete)==F::Pending);
        }
        EXPECT(complete==wire&&f.held==0&&f.sets.empty());
    }
    auto parts=F::split(wire,1280,10);
    auto a=parts[0],b=parts[1];
    EXPECT(f.accept(0,a,SEC,complete)==F::Pending);
    wr16(b.data()+42,1|16);
    EXPECT(f.accept(0,b,SEC,complete)==F::Invalid&&f.held==0);
    b=parts[1];b.pop_back();wr16(b.data()+4,uint16_t(b.size()-40));
    EXPECT(f.accept(0,b,SEC,complete)==F::BadLength);
    b=parts[1];wr16(b.data()+42,0xfff8);
    EXPECT(f.accept(0,b,SEC,complete)==F::BadOffset);
    EXPECT(f.accept(0,a,SEC,complete)==F::Pending);
    wr16(a.data()+42,0); // Atomic fragment with a matching ID.
    EXPECT(f.accept(0,a,SEC,complete)==F::Complete&&f.sets.size()==1);
    a[48]=134;EXPECT(f.accept(0,a,SEC,complete)==F::Invalid);
    f.clear(0);EXPECT(!f.held);
    for(unsigned i=0;i<65;++i){
        auto w=parts[0];wr32(w.data()+44,i);
        EXPECT(f.accept(0,w,0,complete)==(i==64?F::ResourceLimit:F::Pending));
    }
    f.clear(0);EXPECT(!f.held&&f.sets.empty());
}
static void extensionHeaders(){
    using namespace net::v6;
    auto prepend=[](Bytes wire,uint8_t type,Bytes options){
        options[0]=wire[6];
        wire.insert(wire.begin()+40,options.begin(),options.end());wire[6]=type;
        wr16(wire.data()+4,uint16_t(wire.size()-40));return wire;
    };
    Bytes pad{0,0,1,4,0,0,0,0};
    Bytes route{0,0,126,0,0,0,0,0};
    Bytes hbh{0,0,5,2,0,0,1,0};
    Header h{ip("2001:db8:1::a"),ip("2001:db8:2::b"),ICMP,48};
    Bytes body(62990);body[0]=128;
    for(size_t i=8;i<body.size();++i)body[i]=uint8_t(i*17);
    auto extended=prepend(h.packet(body),DestOptions,pad);
    extended=prepend(prepend(prepend(extended,Routing,route),DestOptions,pad),HopOptions,hbh);
    auto chain=Chain::walk(extended.data(),extended.size(),Chain::Destination);
    EXPECT(chain.ok()&&chain.next==ICMP&&chain.at==72&&chain.field==64&&chain.count==4);
    EXPECT(chain.perEnd==64&&chain.perField==56);
    // Inspect short ICMP quotations at every truncation point.
    for(size_t len=0;len<=80;++len){
        auto shortChain=Chain::walk(extended.data(),len);
        EXPECT(shortChain.ok()==(len>=72));
        EXPECT(shortChain.hasHeader(extended.data(),len)==(len>=80));
    }
    FragmentQueue queue;
    for(unsigned mtu:{1280,1283,1439,1500}){
        auto pieces=FragmentQueue::split(extended,mtu,456);
        EXPECT(pieces.size()>=42);
        FragmentQueue::Parts original;
        Bytes complete;
        for(size_t k=pieces.size();k--;){
            auto& w=pieces[k];auto c=Chain::walk(w.data(),w.size());
            EXPECT(c.fragment==64&&c.field==56&&c.next==Fragment&&w.size()<=mtu);
            EXPECT(w[56]==Fragment&&w[64]==DestOptions&&w[6]==HopOptions&&rd32(w.data()+68)==456);
            if(!k)EXPECT(w[72]==ICMP&&w[80]==128);
            auto first=Chain::walk(w.data(),w.size(),Chain::Decode,true);
            EXPECT(first.next==(k?Fragment:ICMP));
            EXPECT(queue.accept(0,w,0,complete,&original)==(k?FragmentQueue::Pending:FragmentQueue::Complete));
        }
        EXPECT(original==pieces&&queue.held==0&&complete==extended);
    }
    Bytes complete;
    auto w=FragmentQueue::split(extended,1280,1).front();
    auto trunc=w;trunc.resize(80);wr16(trunc.data()+4,40);
    EXPECT(queue.accept(0,trunc,SEC,complete)==FragmentQueue::ShortFirst);
    auto atomic=w;wr16(atomic.data()+66,0);
    EXPECT(queue.accept(0,atomic,SEC,complete)==FragmentQueue::Complete);
    EXPECT(complete[56]==DestOptions&&complete[64]==ICMP&&complete[72]==128);
    atomic[80]=135;EXPECT(queue.accept(0,atomic,SEC,complete)==FragmentQueue::Invalid);
    EXPECT(!queue.held);
    auto terminal=prepend(h.packet(Bytes(12)),DestOptions,pad);
    auto illegal=prepend(prepend(terminal,HopOptions,hbh),DestOptions,pad);
    auto pos=Chain::walk(illegal.data(),illegal.size(),Chain::Destination);
    EXPECT(pos.problem==1&&pos.pointer==40);
    auto crowded=terminal;
    for(unsigned k=1;k<=Chain::maxHeaders;++k)crowded=prepend(crowded,DestOptions,pad);
    auto limit=Chain::walk(crowded.data(),crowded.size());
    EXPECT(limit.problem==8&&limit.pointer==40+Chain::maxHeaders*8);
    route[3]=1;
    auto routed=prepend(terminal,Routing,route);
    pos=Chain::walk(routed.data(),routed.size(),Chain::Destination);
    EXPECT(pos.problem==0&&pos.pointer==42);
    auto invalid=terminal;invalid[43]=8;
    pos=Chain::walk(invalid.data(),invalid.size(),Chain::Destination);
    EXPECT(pos.problem==0&&pos.pointer==43);
    for(unsigned action=0;action<4;++action){
        auto x=terminal;
        x[42]=uint8_t(28+(action<<6));
        pos=Chain::walk(x.data(),x.size(),Chain::Destination);
        EXPECT(pos.problem==(action==0?-1:action==1?-2:2));
        if(action)EXPECT(pos.pointer==42);
        x[24]=0xff;
        EXPECT(Chain::walk(x.data(),x.size(),Chain::Destination).problem==(action==0?-1:action==2?2:-2));
        x[6]=HopOptions;
        EXPECT(Chain::walk(x.data(),x.size(),Chain::Transit).ok());
        EXPECT(Chain::walk(x.data(),x.size(),Chain::Inspect).ok());
    }
    for(bool guarded:{false,true}){
        Lan m;m.l1->observe=m.l2->observe=nullptr;
        m.setup();
        auto cfg=m.router.ports.at(1).cfg;cfg.mtu=1280;m.router.configure(1,cfg);
        m.run(8*SEC);
        if(guarded)m.r.firewall.defaults();
        auto dst=m.target();
        EXPECT(!m.left.run(dst,-1,false,64,65520,true));
        EXPECT(m.left.run(dst,-1,false,64,1224,true));m.run();EXPECT(m.left.ping.success);
        EXPECT(m.left.run(dst,-1,false,64,1225,true));m.run();
        EXPECT(!m.left.ping.success&&m.router.tooBig==1&&m.left.pathMtu(0,dst)==1280);
        for(int size:{1225,65519}){
            EXPECT(m.left.run(dst,-1,false,64,size,true));m.run();
            EXPECT(m.left.ping.success&&m.right.fragments.held==0&&m.router.fragments.held==0);
        }
        EXPECT(m.left.fragmented==2&&m.right.reassembled==2);
        EXPECT(m.router.reassembled==(guarded?3:0));
        EXPECT(!m.right.limitedErrors&&!m.router.limitedErrors);
    }
    Lan m;m.l1->observe=m.l2->observe=nullptr;
    m.setup();m.run(8*SEC);
    auto dst=m.target();
    EXPECT(m.left.run(dst));m.run();EXPECT(m.left.ping.success);
    Header echo{m.left.ports[0].source(dst),dst,ICMP,64};
    Bytes payload(16);payload[0]=128;
    std::vector<std::pair<int,int>> errors;
    int replies=0;
    m.l2->observe=[&](const FrameSight& s){
        auto& f=*s.frame;
        if(f.size()<62||rd16(f.data()+12)!=ETH_IPV6||f.data()[20]!=ICMP)return;
        auto p=f.data()+54;
        if(*p==4)errors.emplace_back(p[1],int(rd32(p+4)));
        if(*p==129)++replies;
    };
    auto inject=[&](const Bytes& data){
        m.b.receive6(0,data.data(),data.size(),m.r.ports[1]->mac);
    };
    auto frame=prepend(echo.packet(payload),DestOptions,pad);
    inject(frame);m.run(10*MS);EXPECT(replies==1&&errors.empty());
    auto unknown=frame;unknown[40]=253;
    inject(unknown);m.run(10*MS);
    EXPECT(errors.size()==1&&errors.back()==std::make_pair(1,40));
    unknown[40]=NoNext;
    inject(unknown);m.run(10*MS);EXPECT(errors.size()==1&&replies==1);
    auto opt=frame;opt[42]=0x9c;
    inject(opt);m.run(10*MS);
    EXPECT(errors.size()==2&&errors.back()==std::make_pair(2,42));
    // An error must never cause another error, even with an extension.
    opt[48]=1;inject(opt);m.run(10*MS);EXPECT(errors.size()==2);
    opt[48]=128;opt[42]=0x5c;inject(opt);m.run(10*MS);
    EXPECT(errors.size()==2&&replies==1);
    m.run(SEC);
    unknown[40]=253;
    for(int k=0;k<14;++k)inject(unknown);
    m.run(10*MS);
    EXPECT(errors.size()==12&&m.right.limitedErrors==4);
    m.run(100*MS);inject(unknown);m.run(10*MS);
    EXPECT(errors.size()==13&&m.right.parameterProblems==13);
}
static void pathMtu(){
    for(bool guarded:{false,true}){
        Lan m;
        m.l1->observe=m.l2->observe=nullptr;
        m.setup();
        auto cfg=m.router.ports.at(1).cfg;
        cfg.mtu=1280;cfg.routerLife=600;cfg.preference=1;cfg.reachableMs=22000;cfg.retransmitMs=750;
        m.router.configure(1,cfg);
        m.run(8*SEC);
        if(guarded)m.r.firewall.defaults();
        auto& learned=m.right.ports.at(0);
        EXPECT(learned.mtu==1280&&learned.reachableMs==22000&&learned.retransmitMs==750);
        EXPECT(!learned.preferences.empty()&&learned.preferences.begin()->second==1);
        auto dst=m.target();
        EXPECT(m.left.pathMtu(0,dst)==1500&&!m.left.run(dst,-1,false,64,65528));
        EXPECT(m.left.run(dst,-1,false,64,1232));m.run();
        EXPECT(m.left.ping.success&&!m.router.tooBig);
        EXPECT(m.left.run(dst,-1,false,64,1233));m.run();
        EXPECT(!m.left.ping.success&&m.router.tooBig==1);
        EXPECT(!m.left.ping.lines.empty()&&m.left.ping.lines[0].find("1280")!=std::string::npos);
        EXPECT(m.left.pathMtu(0,dst)==1280);
        auto before=m.router.forwarded;
        for(int size:{1233,4201,65527,0}){
            EXPECT(m.left.run(dst,-1,false,64,size));m.run();
            EXPECT(m.left.ping.success);
            EXPECT(m.router.fragments.held==0&&m.right.fragments.held==0&&m.left.fragments.held==0);
        }
        EXPECT(m.left.fragmented==3&&m.left.reassembled==3&&m.right.reassembled==3);
        EXPECT(m.router.forwarded>before+100&&m.router.reassembled==(guarded?6:0));
        m.run(603*SEC);EXPECT(m.left.pathMtu(0,dst)==1500);
        // Only the first fragment reaches the endpoint. Expect timeout.
        auto src=m.left.ports[0].source(dst);
        v6::Header h{src,dst,v6::ICMP,64};
        v6::Bytes data(4000);data[0]=128;auto parts=v6::FragmentQueue::split(h.packet(data),1280,123);
        m.b.receive6(0,parts[0].data(),parts[0].size(),m.r.ports[1]->mac);
        EXPECT(!m.right.fragments.sets.empty());
        m.run(59*SEC);EXPECT(m.right.timeouts==0);m.run(2*SEC);
        EXPECT(m.right.timeouts==1&&m.right.fragments.held==0);
    }
}
static void preferences(){
    Engine e;Host pc;Router r1,r2;SwitchL2 sw;
    v6::Stack host(pc,e),one(r1,e),two(r2,e);
    pc.eng=r1.eng=r2.eng=&e;
    r1.addIface("Gi0/0");r2.addIface("Gi0/0");
    std::vector<std::unique_ptr<Link>> cables;
    int i=0;
    for(auto p:{&pc.nic(),r1.ports[0].get(),r2.ports[0].get()}){
        auto q=sw.addSwitchPort("Fa0/"+std::to_string(++i));
        q->mac=Mac{{2,3,4,5,6,uint8_t(i+10)}};p->mac=Mac{{2,3,4,5,6,uint8_t(i)}};
        cables.push_back(connect(p,q));
    }
    sw.boot(e);
    v6::Config cfg;cfg.mode=v6::Automatic;host.configure(0,cfg);
    auto a=manual("2001:db8:a::1",v6::Stateful);a.first=256;a.last=270;
    auto b=manual("2001:db8:a::2",v6::Stateful);b.first=512;b.last=520;
    a.preference=1;b.preference=-1;a.dhcpPreference=20;b.dhcpPreference=90;
    Ns solicit=0,request=0;int advertised=0;
    cables[0]->observe=[&](const FrameSight& s){
        auto p=s.frame->data()+14;auto n=s.frame->size()-14;
        if(rd16(p-2)!=ETH_IPV6||n<52||p[6]!=17)return;
        auto d=v6::Dhcp::parse(p+48,n-48);EXPECT(d);
        if(!d)return;
        if(d->type==1){solicit=s.time;EXPECT(d->elapsed==0);}
        if(d->type==2){++advertised;EXPECT(d->preference==20||d->preference==90);EXPECT(d->solMax==3600);}
        if(d->type==3)request=s.time;
    };
    one.configure(0,a);two.configure(0,b);
    EXPECT(e.runUntil(11*SEC,50000));
    auto& port=host.ports.at(0);
    EXPECT(advertised==2&&request>=solicit+SEC&&request<=solicit+1101*MS);
    EXPECT(port.owns(ip("2001:db8:a::200"))&&port.client.preference==-1);
    auto target=ip("2001:db8:b::1");auto best=host.lookup(target);
    auto first=A::link(r1.ports[0]->mac),second=A::link(r2.ports[0]->mac);
    EXPECT(best&&best->gateway==first);
    // Loss of the server binding while the client is still configured.
    two.ports.at(0).pool.clear();
    auto old=request;EXPECT(host.renew(0));EXPECT(e.runUntil(14*SEC,50000));
    EXPECT(port.owns(ip("2001:db8:a::200"))&&request>old&&solicit<old);
    EXPECT(two.ports.at(0).pool.size()==1);
    a.routerLife=0;one.configure(0,a);EXPECT(e.runUntil(20*SEC,50000));
    best=host.lookup(target);
    EXPECT(best&&best->gateway==second&&port.routers.count(first)==0);
    EXPECT(port.owns(ip("2001:db8:a::200")));
}
static void leaseTimers(){
    Lan m;m.setup(v6::Stateful);
    auto cfg=m.router.ports.at(0).cfg;
    cfg.lifetime=120;cfg.dhcpTimers=v6::LeaseTimers{120,60,105};
    m.router.configure(0,cfg);
    for(auto invalid:{v6::LeaseTimers{121,60,105},{120,0,105},{120,60,60},{120,90,60},{90,60,105}}){
        auto bad=cfg;bad.dhcpTimers=invalid;
        m.router.configure(0,bad);
        bad.ip=bad.ip.network(64);EXPECT(!m.router.configurePool(bad));
    }
    int observed=0;
    m.onDhcp=[&](const v6::Dhcp& d){
        if(d.type==2||d.type==7){
            ++observed;
            EXPECT(d.valid==120&&d.preferred==120&&d.t1==60&&d.t2==105);
        }
    };
    m.run(8*SEC);
    auto& p=m.left.ports[0];auto& c=p.client;
    EXPECT(observed==2&&p.owns(c.ip)&&c.expires>m.engine.now());
    EXPECT(c.t1+60*SEC==c.expires&&c.t2+15*SEC==c.expires);
    EXPECT(p.find(c.ip)&&p.find(c.ip)->preferred==c.expires);
}
static void renewalRules(){
    // Both message and IA_NA statuses can occur in one Reply. Only NoBinding
    // in the IA requests recovery. UnspecFail still carries valid RT options.
    for(int scenario=0;scenario<3;++scenario){
        Lan m;m.setup(v6::Stateful);m.run(8*SEC);
        auto& p=m.left.ports[0];auto& c=p.client;
        auto old=c.ip;auto expires=c.expires;
        m.router.ports[0].cfg.advertise=v6::None;
        v6::Dhcp d;
        m.onDhcp=[&](const v6::Dhcp& msg){if(msg.type==5)d=msg;};
        EXPECT(m.left.renew(0));m.run(20*MS);
        EXPECT(d.type==5&&d.ip==old);if(d.type!=5)return;
        d.type=7;
        if(scenario==0){
            d.ip={};d.messageStatus=1;d.solMax=701;d.infoMax=702;
            m.deliver(d);
            EXPECT(c.solMax==701&&c.infoMax==702&&c.operation==5);
            d.messageStatus=3;d.ia=false;m.deliver(d);
            EXPECT(c.operation==5&&p.owns(old)&&c.expires==expires);
            d.ia=true;d.messageStatus=2;d.ip=old;d.addressStatus=3;
            m.deliver(d);
            EXPECT(c.operation==5&&p.owns(old)&&c.expires==expires);
            d.status=3;d.addressStatus=1;
            auto wire=d.encode(true);auto decoded=v6::Dhcp::parse(wire.data(),wire.size());
            EXPECT(decoded&&decoded->status==3&&decoded->messageStatus==2&&decoded->addressStatus==1);
            d.ip={};d.addressStatus=0;
            m.deliver(d);
            EXPECT(c.operation==3&&p.owns(old)&&c.expires==expires);
        }else if(scenario==1){
            // Infinite validity does not suppress finite IA timers or Release.
            d.valid=0xffffffffu;d.preferred=120;d.t1=5;d.t2=10;
            m.deliver(d);
            EXPECT(!c.operation&&p.find(old)&&!p.find(old)->valid);
            m.run(5*SEC+20*MS);EXPECT(c.operation==5);
            m.run(5*SEC);EXPECT(c.operation==6&&p.owns(old));
            EXPECT(m.left.renew(0,true)&&!p.owns(old));
        }else{
            // A new address with no zero-lifetime IAADDR for the old address
            // leaves the latter usable until its original expiry.
            d.ip=ip("2001:db8:1::777");d.valid=180;d.preferred=160;d.t1=90;d.t2=140;
            m.deliver(d);m.run(3*SEC);
            EXPECT(c.ip==d.ip&&p.owns(d.ip)&&p.owns(old));
            EXPECT(p.find(old)&&p.find(old)->valid==expires);
            m.run(expires-m.engine.now()+MS);
            EXPECT(p.owns(d.ip)&&!p.owns(old));
        }
    }
    // RFC 9915 §§21.4 and 21.21: the server ignores client IA timers.
    v6::Dhcp request;request.type=5;request.ia=true;request.iaid=3;
    request.t1=100;request.t2=8;request.pd.push_back({1,101,9,0,{}});
    auto wire=request.encode();auto decoded=v6::Dhcp::parse(wire.data(),wire.size());
    EXPECT(decoded&&decoded->ia&&decoded->pd.size()==1);
    wire[0]=7;decoded=v6::Dhcp::parse(wire.data(),wire.size());
    EXPECT(decoded&&!decoded->ia&&decoded->pd.empty());
    request.t1=request.t2=0;request.pd.front().t1=request.pd.front().t2=0;
    request.ip=ip("2001:db8:1::222");request.preferred=120;request.valid=90;
    request.pd.front().prefixes.push_back({ip("2001:db8:5::"),56,120,90});
    wire=request.encode();decoded=v6::Dhcp::parse(wire.data(),wire.size());
    EXPECT(decoded&&decoded->ip==request.ip&&decoded->pd.size()==1&&decoded->pd[0].prefixes.size()==1);
    wire[0]=7;decoded=v6::Dhcp::parse(wire.data(),wire.size());
    EXPECT(decoded&&decoded->ia&&decoded->ip.empty()&&decoded->pd.size()==1&&decoded->pd[0].prefixes.empty());
}
static void leaseCapacity(){
    Lan m;m.setup(v6::Stateful);m.run(8*SEC);
    auto& p=m.left.ports[0];auto& c=p.client;
    m.router.ports[0].cfg.advertise=v6::None;
    auto slaac=ip("2001:db8:5::10");
    p.addresses.push_back({slaac,64,v6::Autoconf,v6::Preferred});
    v6::Dhcp d;
    m.onDhcp=[&](const v6::Dhcp& msg){if(msg.type==5)d=msg;};
    auto offer=[&](A addr){
        EXPECT(m.left.renew(0));m.run(20*MS);
        EXPECT(d.type==5&&d.ip==c.ip&&d.xid==c.xid);
        d.type=7;d.ip=addr;d.valid=180;d.preferred=160;d.t1=90;d.t2=140;
    };
    // Omitted addresses keep their own lifetimes and fill the interface.
    for(int n=0;n<16&&p.addresses.size()<16;++n){
        offer(ip("2001:db8:4::"+std::to_string(n+1)));m.deliver(d);
        EXPECT(!c.operation&&c.ip==d.ip&&p.find(d.ip));
    }
    m.run(2*SEC);
    auto old=c.ip;auto expires=c.expires;
    EXPECT(p.addresses.size()==16&&p.owns(old));
    offer(ip("2001:db8:4::777"));m.deliver(d);
    EXPECT(c.operation==5&&c.ip==old&&c.expires==expires&&!p.find(d.ip));
    EXPECT(p.owns(slaac)&&p.owns(old)&&p.addresses.size()==16);
    // A replacement in the same Reply frees exactly one slot.
    d.withdrawn=old;m.deliver(d);m.run(2*SEC);
    EXPECT(!c.operation&&c.ip==d.ip&&p.owns(c.ip)&&!p.find(old)&&p.addresses.size()==16);
    auto current=c.ip;
    offer(current);m.deliver(d);
    EXPECT(!c.operation&&c.ip==current&&c.expires==m.engine.now()+180*SEC);
    offer(slaac);m.deliver(d);
    EXPECT(c.operation==5&&c.ip==current&&p.find(slaac)&&p.find(slaac)->origin==v6::Autoconf);
    d.withdrawn=current;m.deliver(d);
    EXPECT(c.operation==1&&c.ip.empty()&&!p.find(current)&&p.owns(slaac));
}
static void replaceAddress(){
    // Both IAADDR orders occur on the wire. Construct the IA independently
    // of the codec so a symmetric encoder/decoder mistake cannot pass.
    for(bool oldFirst:{true,false}){
        Lan m;m.setup(v6::Stateful);m.run(8*SEC);
        auto& p=m.left.ports[0];auto& c=p.client;
        auto old=c.ip,other=ip("2001:db8:3::100");auto expires=c.expires;
        m.router.ports[0].cfg.advertise=v6::None;
        v6::Dhcp reply;
        m.onDhcp=[&](const v6::Dhcp& msg){if(msg.type==5)reply=msg;};
        EXPECT(m.left.renew(0));m.run(20*MS);
        EXPECT(reply.ia&&reply.ip==old);if(!reply.ia)return;
        reply.type=7;reply.ia=false;
        auto wire=[&](A prior,uint32_t before,uint32_t after){
            auto msg=reply.encode(true);v6::Bytes ia;
            v6::add32(ia,reply.iaid);v6::add32(ia,50);v6::add32(ia,80);
            auto append=[&](A address,uint32_t life){
                v6::Bytes body(address.b.begin(),address.b.end());
                v6::add32(body,life);v6::add32(body,life);v6::option(ia,5,body);
            };
            if(oldFirst)append(prior,before);
            append(other,after);
            if(!oldFirst)append(prior,before);
            v6::option(msg,3,ia);return msg;
        };
        for(auto invalid:{wire(other,0,120),wire(old,90,120),wire(old,0,0)}){
            EXPECT(!v6::Dhcp::parse(invalid.data(),invalid.size()));
            m.deliver(invalid);
            EXPECT(c.operation==5&&c.ip==old&&p.owns(old)&&!p.find(other)&&c.expires==expires);
        }
        auto bytes=wire(old,0,120);
        auto parsed=v6::Dhcp::parse(bytes.data(),bytes.size());
        EXPECT(parsed&&parsed->ip==other&&parsed->valid==120&&parsed->withdrawn==old&&parsed->encode(true)==bytes);
        if(parsed){
            parsed->withdrawn=other;
            EXPECT(parsed->encode(true).empty());
        }
        m.deliver(bytes);
        EXPECT(!p.find(old)&&c.ip==other&&!c.operation&&c.expires==m.engine.now()+120*SEC);
        EXPECT(p.find(other)&&p.find(other)->state==v6::Tentative&&!p.owns(other));
        m.run(2*SEC);EXPECT(p.owns(other)&&!p.owns(old));
    }
}
static void withdrawnAddress(){
    auto old=ip("2001:db8:1::100");
    for(bool rebind:{false,true}){
        Lan m;m.setup(v6::Stateful);m.run(8*SEC);
        auto& p=m.left.ports[0];auto& r=m.router.ports[0];
        auto expires=p.client.expires;
        EXPECT(p.owns(old)&&expires>m.engine.now());
        r.cfg.advertise=v6::None;
        v6::Dhcp reply;
        m.onDhcp=[&](const v6::Dhcp& d){if(d.type==5||d.type==6)reply=d;};
        EXPECT(m.left.renew(0));m.run(20*MS);
        EXPECT(reply.ia&&reply.ip==old&&!reply.valid&&!reply.preferred);
        EXPECT(!reply.server.empty()&&!reply.client.empty());
        if(reply.server.empty()||reply.client.empty())return;
        reply.type=7;
        auto deliver=[&](const v6::Dhcp& d){m.deliver(d);};
        // A missing IAADDR or an unrelated Reply must not revoke the current lease.
        auto wrong=reply;wrong.ip={};deliver(wrong);
        wrong=reply;wrong.ip=ip("2001:db8:1::101");deliver(wrong);
        wrong=reply;wrong.server.back()^=1;deliver(wrong);
        wrong=reply;wrong.client.back()^=1;deliver(wrong);
        wrong=reply;++wrong.iaid;deliver(wrong);
        wrong=reply;wrong.xid^=1;deliver(wrong);
        wrong=reply;wrong.preferred=1;deliver(wrong);
        wrong=reply;wrong.messageStatus=1;deliver(wrong);
        EXPECT(p.owns(old)&&p.client.expires==expires&&p.client.operation==5);
        if(rebind){
            // NetLab dnsmasq grants a 120 s lease with T1=60 and T2=105.
            // A client must obey these even if its own server uses other defaults.
            auto grant=reply;grant.valid=grant.preferred=120;grant.t1=60;grant.t2=105;
            auto now=m.engine.now();auto renewals=m.dh[5];
            deliver(grant);
            EXPECT(p.client.expires==now+120*SEC&&!p.client.operation);
            m.run(60*SEC-10*MS);EXPECT(m.dh[5]==renewals);
            m.run(20*MS);EXPECT(m.dh[5]==renewals+1&&p.client.operation==5);
            m.run(45*SEC-20*MS);EXPECT(!m.dh[6]);
            m.run(20*MS);EXPECT(m.dh[6]==1&&reply.type==6&&reply.server.empty());
            reply.type=7;reply.server=grant.server;reply.server.back()^=1;
            // The replacement reports NoAddrsAvail at message level AND
            // explicitly revokes this IAADDR. The status alone is not a revocation.
            reply.messageStatus=2;reply.t1=reply.t2=0xffffffff;
            wrong=reply;wrong.ip={};deliver(wrong);
            wrong=reply;wrong.ip=ip("2001:db8:1::101");deliver(wrong);
            EXPECT(p.owns(old)&&p.client.operation==6);
        }
        auto local=p.link(),rdn=p.rdn;
        deliver(reply);
        EXPECT(!p.owns(old)&&p.client.ip.empty()&&!p.client.expires&&p.client.operation==1);
        EXPECT(!local.empty()&&p.link()==local&&p.rdn==rdn);
        m.run(2*SEC);EXPECT(m.dh[1]>=2&&!p.owns(old));
    }
    for(bool moved:{false,true}){
        Lan m;m.setup(v6::Stateful);m.run(8*SEC);
        auto& p=m.left.ports[0];auto& r=m.router.ports[0];
        auto cfg=r.cfg;cfg.first=cfg.last=0x200;
        if(moved)cfg.ip=ip("2001:db8:3::1");
        m.router.configure(0,cfg);m.run(6*SEC);
        EXPECT(r.pool.empty()&&p.owns(old));
        // Same server, lost binding. Renew gets NoBinding. Request
        // distinguishes an unavailable address from a foreign prefix.
        std::vector<int> status;
        m.onDhcp=[&](const v6::Dhcp& d){if(d.type==7&&d.ia)status.push_back(d.status);};
        auto requests=m.dh[3];
        EXPECT(m.left.renew(0));m.run(100*MS);
        EXPECT(m.dh[3]==requests+1&&status.size()==2&&status[0]==3&&status[1]==(moved?4:2));
        EXPECT(p.owns(old)==!moved);
    }
    enum Replacement : uint8_t {SamePool,NewLink,OtherPool};
    for(auto scenario:{SamePool,NewLink,OtherPool}){
        bool moved=scenario==NewLink;
        Lan m;m.setup(v6::Stateful);m.run(8*SEC);
        auto& p=m.left.ports[0];auto& r=m.router.ports[0];
        auto expires=p.client.expires,t2=p.client.t2;
        auto server=p.client.server;
        auto cfg=r.cfg;r.cfg.advertise=v6::None;
        EXPECT(t2>m.engine.now()+6*SEC&&t2<expires);
        if(t2<=m.engine.now()+6*SEC)continue;
        m.run(t2-m.engine.now()-6*SEC);
        EXPECT(p.owns(old)&&p.client.operation==5);
        // A replacement server can reply to Rebind, but not to Renew.
        m.r.ports[0]->mac=Mac{{2,1,1,1,1,9}};
        if(moved)cfg.ip=ip("2001:db8:3::1");
        if(scenario==OtherPool)cfg.first=cfg.last=0x200;
        m.router.configure(0,cfg);
        bool confirmed=false,withdrawn=false,noAddresses=false;
        m.onDhcp=[&](const v6::Dhcp& d){
            if(d.type==7&&d.ia&&d.status==2&&d.ip.empty()&&d.server!=server)noAddresses=true;
            if(d.type==7&&d.ia&&!d.status&&d.server!=server&&d.ip==old){
                if(d.valid)confirmed=true;
                else if(!d.preferred)withdrawn=true;
            }
        };
        m.run(6*SEC+200*MS);
        EXPECT(m.dh[6]&&m.engine.now()<expires);
        if(scenario==OtherPool){
            // Same /64, but another pool. NoAddrsAvail must not cancel the old address.
            EXPECT(noAddresses&&!withdrawn&&!confirmed);
            EXPECT(p.owns(old)&&p.client.expires==expires&&p.client.server==server);
            m.run(expires-m.engine.now()+8*SEC);
            EXPECT(!p.owns(old)&&p.owns(ip("2001:db8:1::200"))&&p.client.server!=server);
            continue;
        }
        EXPECT(confirmed==!moved&&withdrawn==moved);
        EXPECT(p.owns(old)==!moved);
        m.run(6*SEC);
        EXPECT(p.owns(moved?ip("2001:db8:3::100"):old)&&p.client.server!=server);
        EXPECT(p.client.expires>expires&&!p.client.operation);
    }
}
static void loopback(){
    Lan m;m.setup();auto lo=m.r.loopbackPort(0);
    auto cfg=manual("2001:db8:ffff::1");m.router.configure(lo,cfg);
    EXPECT(!m.router.enabled(lo));cfg.prefix=128;
    m.router.configure(lo,cfg);EXPECT(m.router.owns(cfg.ip));
    m.run(9*SEC);
    EXPECT(m.left.run(cfg.ip));m.run();EXPECT(m.left.ping.success);
    EXPECT(m.router.run(cfg.ip));EXPECT(m.router.ping.success);
    EXPECT(m.r.ports[lo]->txFrames==0&&m.r.ports[lo]->txDrops==0&&m.router.ports.at(lo).cache.empty());
    EXPECT(m.router.ports.at(lo).addresses.size()==1&&m.router.ports.at(lo).link().empty());
    m.l1->signal=false;m.l2->signal=false;m.router.linksChanged();
    EXPECT(m.router.owns(cfg.ip)&&m.router.online(lo));
    m.r.ports[lo]->up=false;m.router.linksChanged();EXPECT(!m.router.owns(cfg.ip));
    m.r.ports[lo]->up=true;m.router.linksChanged();EXPECT(m.router.owns(cfg.ip));
}
static void enhancedDad(){
    // The same MAC can be cloned. Conversely a looped frame can return
    // with a different L2 source. The Nonce distinguishes the two.
    for(int scenario:{0,1,2}){
        Lan m;
        auto cfg=manual("2001:db8:20::17");
        std::vector<v6::Bytes> probes;
        m.l1->observe=[&](const FrameSight& s){
            const auto& buf=*s.frame;
            if(buf.size()<78||rd16(buf.data()+12)!=ETH_IPV6||buf.data()[54]!=135||
               v6::Address::read(buf.data()+62)!=cfg.ip)return;
            probes.emplace_back(buf.data()+54,buf.data()+buf.size());
        };
        m.left.configure(0,cfg);
        m.run(400*MS);
        EXPECT(probes.size()==1);
        if(probes.empty())continue;
        auto msg=probes.front();
        EXPECT(msg.size()==32&&msg[24]==14&&msg[25]==1);
        if(scenario==1)msg.back()^=1;
        if(scenario==2)msg.resize(24); // legacy DAD
        msg[2]=msg[3]=0;
        auto packet=v6::Header{A{},cfg.ip.solicited(),v6::ICMP,255}.packet(msg);
        m.a.receive6(0,packet.data(),packet.size(),scenario?m.a.nic().mac:m.r.ports[0]->mac);
        auto state=[&](){return m.left.ports.at(0).find(cfg.ip)->state;};
        if(scenario){
            EXPECT(state()==v6::Duplicate);
            m.run(5*SEC);EXPECT(!m.left.owns(cfg.ip));
        }else{
            EXPECT(state()==v6::Tentative);
            m.run(2*SEC);EXPECT(state()==v6::Tentative);
            m.run(3*SEC);EXPECT(m.left.owns(cfg.ip));
            EXPECT(probes.size()==4);
            std::set<v6::Bytes> seen;
            for(const auto& p:probes)if(p.size()==32)seen.emplace(p.begin()+26,p.end());
            EXPECT(seen.size()==4);
        }
    }
}
static void unicastValidation(){
    Engine engine;
    Host a,b(Node::Kind::Server);
    a.eng=b.eng=&engine;
    v6::Stack left(a,engine),right(b,engine);
    a.nic().mac=Mac{{2,0,0,0,0,1}};b.nic().mac=Mac{{2,0,0,0,0,2}};
    auto cable=connect(&a.nic(),&b.nic());
    auto client=manual("2001:db8:1::1"),server=manual("2001:db8:1::2");
    left.configure(0,client);right.configure(0,server);
    auto advance=[&](Ns t){EXPECT(engine.runUntil(engine.now()+t,5000));};
    advance(3*SEC);
    int probes=0,confirmations=0,initial=0;
    auto link=right.ports.at(0).link();
    cable->observe=[&](const FrameSight& s){
        const auto& f=*s.frame;
        if(f.size()<78||rd16(f.data()+12)!=ETH_IPV6)return;
        auto h=v6::Header::parse(f.data()+14,f.size()-14);
        if(!h||h->next!=v6::ICMP||h->length<24)return;
        const auto p=f.data()+54;
        if(p[0]!=135&&p[0]!=136)return;
        EXPECT(h->hops==255&&h->sum(p,h->length)==0);
        if(p[0]==136&&h->src==server.ip){
            ++initial;
            EXPECT(h->length==32&&p[4]==0x60&&p[24]==2);
        }
        if(p[0]==135&&h->dst==client.ip){
            ++probes;
            EXPECT(h->src==link&&h->length==32&&p[24]==1);
        }
        if(p[0]==136&&h->src==client.ip){
            ++confirmations;
            EXPECT(h->dst==link&&h->length==24&&p[4]==0x40);
        }
    };
    EXPECT(left.run(server.ip,-1,false,64,32));
    advance(4990*MS);
    auto& cache=right.ports.at(0).cache;
    EXPECT(cache.count(client.ip)&&cache.at(client.ip).state==v6::Delay);
    EXPECT(left.ping.success&&initial==1&&probes==0&&confirmations==0);
    advance(30*MS);
    EXPECT(probes==1&&confirmations==1);
    EXPECT(cache.at(client.ip).state==v6::Reachable&&cache.at(client.ip).mac==a.nic().mac);
}
int main(){
    solicitationSource();
    unicastValidation();
    trafficClass();
    enhancedDad();
    leaseTimers();
    renewalRules();
    leaseCapacity();
    replaceAddress();
    withdrawnAddress();
    loopback();
    fragmentation();extensionHeaders();pathMtu();preferences();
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
        EXPECT(p.rdn==p.client.dns);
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
