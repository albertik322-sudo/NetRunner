// Reproducible, entirely local congestion experiments on two IP families.
#include "Transport6.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<30)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
using Bytes=std::vector<uint8_t>;
using A=v6::Address;
static A addr(const std::string& str){return A::parse(str).value();}
static Ipv4 ip(const std::string& str){return Ipv4::parse(str).value();}
static v6::Config manual(std::string str,std::string gateway={}){
    v6::Config cfg;cfg.mode=v6::Manual;cfg.ip=addr(str);
    if(!gateway.empty())cfg.gateway=addr(gateway);
    return cfg;
}
static void fragments(){
    using namespace ecn;
    using F=v6::FragmentQueue;
    for(auto middle:{NotEct,Ect0,Ect1,Ce}){
        v6::Header h{addr("2001:db8:1::12"),addr("2001:db8:2::7"),v6::ICMP};
        h.label=0x9dace;h.traffic=set(0xb8,Ect0);
        auto msg=h.packet(Bytes(3000,0x29));
        auto parts=F::split(msg,1280,777);
        EXPECT(parts.size()==3);
        set6(parts[1].data(),middle);
        F f;Bytes full;
        EXPECT(f.accept(1,parts.back(),0,full)==F::Pending);
        EXPECT(f.accept(0,parts[0],MS,full)==F::Pending);
        auto status=f.accept(1,parts[1],2*MS,full);
        EXPECT(!f.held&&f.sets.empty());
        if(middle==NotEct)EXPECT(status==F::Invalid);
        else{
            if(middle==Ce)set6(msg.data(),Ce);
            EXPECT(status==F::Complete&&full==msg);
            auto packet=v6::Header::parse(full.data(),full.size());
            EXPECT(packet&&packet->label==h.label&&packet->sum(full.data()+40,packet->length)==0);
        }
        // Scope matters for a link-local address and for a policy boundary.
        for(int scoped:{0,1}){
            if(scoped)h.src=addr("fe80::123");
            auto group=F::split(h.packet(Bytes(2000,0x56)),1280,778);
            F::Parts original;
            auto out=scoped?nullptr:&original;
            EXPECT(f.accept(0,group[0],0,full,out)==F::Pending);
            EXPECT(f.accept(1,group[1],MS,full,out)==F::Pending);
            EXPECT(f.sets.size()==2);
            f.clear(0);EXPECT(f.sets.size()==1);
            f.clear(1);EXPECT(!f.held&&f.sets.empty());
        }
        Engine e;ip4::Reassembly r;
        Ipv4Hdr v;v.src=ip("10.0.0.2");v.dst=ip("10.0.1.2");v.tos=set(0xb8,Ect0);
        v.id=451;v.flagsFrag=0;v.proto=17;v.totalLen=3000;
        Bytes data(v.totalLen,0x53);v.write(data.data());
        auto pieces=ip4::split(data,1280);
        auto pass=[&](size_t i){
            auto& w=pieces[i];auto head=Ipv4Hdr::parse(w.data(),w.size()).value();
            if(i==1){head.tos=set(head.tos,middle);head.write(w.data());}
            return r.input(e,&r,1,head,w.data(),{});
        };
        using S=ip4::Reassembly::Result;
        EXPECT(pass(2).status==S::Waiting&&pass(0).status==S::Waiting);
        auto result=pass(1);
        if(middle==NotEct)EXPECT(result.status==S::Rejected);
        else{
            if(middle==Ce){v.tos=set(v.tos,Ce);v.write(data.data());}
            EXPECT(result.status==S::Delivered&&result.packet==data);
            EXPECT(ipChecksum(result.packet.data(),20)==0);
        }
        EXPECT(!r.pending()&&!r.storage());
    }
}
static void estimator(){
    using namespace phy;
    RedEstimator red;
    EXPECT(red.consider(16,0,0,10000000,128,298)==RedEstimator::Pass);
    EXPECT(red.average==.25&&red.count==-1);
    int marks=0;
    for(int i=1;i<=20000;++i)if(red.consider(32,i,0,10000000,128,i)==RedEstimator::Early)++marks;
    EXPECT(marks>1600&&marks<2100&&std::abs(red.average-32)<1.e-6);
    EXPECT(red.value(SEC,100*MS,10000000)<.001);
    for(int i=0;i<200;++i)red.consider(120,i,0,10000000,128,i);
    EXPECT(red.consider(120,250,0,10000000,128,0)==RedEstimator::Hard);
    v6::Header h{addr("2001:db8::1"),addr("2001:db8::2"),v6::ICMP};
    h.label=0xedcba;
    for(auto code:{ecn::NotEct,ecn::Ect1,ecn::Ect0,ecn::Ce}){
        h.traffic=ecn::set(0xb8,code);
        auto wire=h.packet(Bytes(56));
        auto f=makeFrame(Mac{},Mac{},ETH_IPV6,wire);
        f.bytes.insert(f.bytes.begin()+12,{0x88,0xa8,0,11,0x81,0,0,9});
        auto original=f.bytes;
        auto mark=markCongestion(f);
        EXPECT(mark==(code==ecn::NotEct?Mark::Unavailable:code==ecn::Ce?Mark::Already:Mark::Changed));
        if(code!=ecn::NotEct)ecn::set6(original.data()+22,ecn::Ce);
        EXPECT(original==f.bytes);
        for(size_t n=0;n<original.size();++n){
            Frame small;small.bytes=Bytes(original.begin(),original.begin()+n);
            EXPECT(markCongestion(small)==Mark::Unavailable);
        }
    }
    WireProfile cfg;cfg.queuePolicy=3;EXPECT(!cfg.valid());
}
struct Lab {
    Engine engine;
    Host a,b{Node::Kind::Server};
    Router router;
    std::unique_ptr<Link> fast,bottleneck;
    v6::Stack a6{a,engine},b6{b,engine},r6{router,engine};
    Lab(){
        a.eng=b.eng=router.eng=&engine;
        router.addIface("Gi0/0");router.addIface("Gi0/1");
        a.ip=ip("10.0.1.15");b.ip=ip("10.0.2.77");
        a.gateway=ip("10.0.1.1");b.gateway=ip("10.0.2.1");
        router.setIp(0,a.gateway,24);router.setIp(1,b.gateway,24);
        a.nic().mac=Mac{{2,5,0,0,0,1}};b.nic().mac=Mac{{2,5,0,0,0,2}};
        router.ports[0]->mac=Mac{{2,5,0,0,0,3}};router.ports[1]->mac=Mac{{2,5,0,0,0,4}};
        fast=connect(&a.nic(),router.ports[0].get());
        bottleneck=connect(router.ports[1].get(),&b.nic());
        bottleneck->profile.speedMbps=10;
        a.wireStacks();b.wireStacks();
        a6.configure(0,manual("2001:db8:1::15","2001:db8:1::1"));
        b6.configure(0,manual("2001:db8:2::77","2001:db8:2::1"));
        r6.configure(0,manual("2001:db8:1::1"));r6.configure(1,manual("2001:db8:2::1"));
        run(4*SEC);
    }
    void run(Ns d){EXPECT(engine.runUntil(engine.now()+d,250000));}
};
static void transfer(bool ipv6,phy::QueuePolicy policy,bool classic=true){
    Lab lab;
    auto& a=ipv6?lab.a6.sockets().tcp:lab.a.tcp;
    auto& b=ipv6?lab.b6.sockets().tcp:lab.b.tcp;
    auto& port=*lab.router.ports[1];
    b.cfg.classicEcn=classic;
    auto& wire=*lab.bottleneck;
    wire.profile.queuePolicy=policy;
    uint64_t marked=0,ect=0,echoes=0,cwr=0,repeated=0;
    Ns peak=0;uint32_t base=0;
    bool ok=true,setup=false,reply=false;
    std::set<uint32_t> seen;
    wire.observe=[&](const FrameSight& s){
        auto& f=*s.frame;
        auto raw=f.data()+14;auto n=f.size()-14;
        auto type=rd16(f.data()+12);
        ecn::Code code=ecn::NotEct;
        if(!ipv6&&type==ETH_IPV4){
            auto h=Ipv4Hdr::parse(raw,n);
            if(!h){ok=false;return;}
            if(h->proto!=6)return;
            n=h->totalLen-20;code=ecn::get(h->tos);raw+=20;
            if(tcpChecksum(h->src,h->dst,raw,n)){ok=false;return;}
        }else if(ipv6&&type==ETH_IPV6){
            auto h=v6::Header::parse(raw,n);if(!h){ok=false;return;}
            if(h->next!=6)return;
            n=h->length;code=ecn::get(h->traffic);raw+=40;
            if(h->sum(raw,n)){ok=false;return;}
        }else return;
        auto t=TcpHdr::parse(raw,n);if(!t){ok=false;return;}
        if(t->flags&TCP_SYN){
            if(t->flags&TCP_ACK)reply=(t->flags&TCP_ECN)==TCP_ECE;
            else{setup=(t->flags&TCP_ECN)==TCP_ECN;base=t->seq+1;}
        }else{
            if(t->flags&TCP_ECE)++echoes;
            if(t->flags&TCP_CWR)++cwr;
        }
        if(t->headerLen()==n){
            if(code!=ecn::NotEct)ok=false;
            return;
        }
        peak=std::max(peak,s.queued);
        if(code==ecn::Ce)++marked;
        if(code==ecn::Ect0)++ect;
        if(!seen.insert(t->seq-base).second){
            if(code!=ecn::NotEct||(t->flags&TCP_CWR))ok=false;
            ++repeated;
        }
    };
    EXPECT(b.listen(8200));
    auto id=ipv6?lab.a6.sockets().connect(addr("2001:db8:2::77"),8200):a.connect(lab.a.ip,lab.b.ip,8200);
    lab.run(30*MS);
    auto dest=b.accept(8200);
    EXPECT(id&&dest&&setup&&reply==classic);if(!id||!dest)return;
    auto& x=a.conns.at(id);auto& y=b.conns.at(*dest);
    EXPECT(x.ecnOk==classic&&y.ecnOk==classic);
    Bytes tx(512*1024),rx;
    for(size_t k=0;k<tx.size();++k)tx[k]=uint8_t(k%241);
    EXPECT(a.send(id,tx.data(),tx.size()));
    for(unsigned i=0;i<2000&&rx.size()<tx.size();++i){
        lab.run(4*MS);
        auto block=b.recv(*dest,65536);
        rx.insert(rx.end(),block.begin(),block.end());
    }
    lab.run(300*MS);
    std::cout<<(ipv6?"IPv6":"IPv4")<<" policy "<<policy<<" ecn "<<classic<<" received "<<rx.size()
             <<" waits "<<peak/US<<" us, ECN "<<marked<<" ECE "<<echoes<<" reductions "<<x.reductions
             <<" CWR "<<cwr<<" discards "<<port.txDrops<<" retransmitted "<<a.retransmitted<<"\n";
    EXPECT(rx==tx&&ok&&x.sndNxt==x.sndUna);
    EXPECT((ect>0)==classic&&marked==y.marked&&marked==port.ceMarks);
    EXPECT((x.reductions>0)==bool(classic&&policy==phy::RedEcn));
    EXPECT(wire.egress[0].mean(lab.engine.now(),port.negotiated())<.2);
    if(policy==phy::RedEcn&&classic){
        EXPECT(marked>0&&echoes>0&&x.reductions<=marked);
        EXPECT(cwr>0&&cwr<=x.reductions+a.retransmitted);
        EXPECT(!port.txDrops&&!a.retransmitted);
    }else if(policy!=phy::TailDrop){
        EXPECT(!marked&&port.earlyDrops&&a.retransmitted);
    }else EXPECT(!port.txDrops&&!a.retransmitted&&!repeated);
}
// A failed ECN-setup SYN falls back to a plain SYN. A SYN-ACK lost in
// transit must not leave the passive side in a different mode.
static void fallback(bool loseReply){
    Lab lab;auto& a=lab.a.tcp;auto& b=lab.b.tcp;
    EXPECT(b.listen(5001));
    auto left=a.output,right=b.output;
    int syn=0,replies=0;
    a.output=[&](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        if(data[13]&TCP_SYN){
            ++syn;EXPECT(code==ecn::NotEct);
            EXPECT((data[13]&TCP_ECN)==(syn==1?TCP_ECN:0));
            if(!loseReply&&syn==1)return;
        }else EXPECT(code==ecn::NotEct);
        left(dst,src,data,code,dscp);
    };
    b.output=[&](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        if(data[13]&TCP_SYN){
            EXPECT(code==ecn::NotEct);
            ++replies;
            if(loseReply&&replies==1)return;
        }
        right(dst,src,data,code,dscp);
    };
    // Offset the passive timer so this case tests the post-fallback SYN.
    b.cfg.rtoInitMs=1300;
    auto id=a.connect(lab.a.ip,lab.b.ip,5001);lab.run(2*SEC);
    auto rx=b.accept(5001);EXPECT(rx&&syn==2&&a.ecnFallbacks==1);if(!rx)return;
    EXPECT(!a.conns.at(id).ecnOk&&!b.conns.at(*rx).ecnOk);
    Bytes tx(4096,34);EXPECT(a.send(id,tx.data(),tx.size()));lab.run(150*MS);
    EXPECT(b.recv(*rx,8192)==tx);
}
static void echo(bool cubic){
    Lab lab;auto& a=lab.a.tcp;auto& b=lab.b.tcp;
    a.cfg.cubic=cubic;EXPECT(b.listen(5122));
    auto id=a.connect(lab.a.ip,lab.b.ip,5122);lab.run(20*MS);
    auto rx=b.accept(5122);EXPECT(rx);if(!rx)return;
    auto left=a.output,right=b.output;
    unsigned segment=0,cwr=0,repeats=0;
    a.output=[&](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        auto h=TcpHdr::parse(data.data(),data.size()).value();
        if(data.size()>h.headerLen()){
            EXPECT(code==ecn::Ect0);
            ++segment;
            if(h.flags&TCP_CWR)++cwr;
            if(segment<3||segment==5)code=ecn::Ce;
        }
        left(dst,src,data,code,dscp);
    };
    b.output=[&](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        EXPECT(code==ecn::NotEct);
        if(data[13]&TCP_ECE)++repeats;
        right(dst,src,data,code,dscp);
    };
    auto& t=a.conns.at(id);auto& r=b.conns.at(*rx);
    auto send=[&](int count){
        Bytes tx(count*t.sndMss,31);EXPECT(a.send(id,tx.data(),tx.size()));
        lab.run(120*MS);EXPECT(b.recv(*rx,65536)==tx);lab.run(20*MS);
    };
    send(4);
    EXPECT(t.reductions==1&&t.cwr&&!cwr&&r.echoCe&&r.marked==2&&repeats>=2);
    EXPECT(t.cwnd==(cubic?28u*t.sndMss/10:2u*t.sndMss)&&t.ssthresh==t.cwnd);
    // New CE on the CWR-bearing packet must immediately reassert ECE.
    send(1);EXPECT(cwr==1&&t.cwr&&r.echoCe&&r.marked==3&&t.reductions==2);
    send(1);EXPECT(cwr==2&&!t.cwr&&!r.echoCe&&t.reductions==2);
    EXPECT(!a.retransmitted&&!b.retransmitted);
}
// A saturated queue that signals every packet, even at cwnd = 1.
// On the first clear ACK the sender must leave ECN backoff immediately.
static void sustained(bool cubic){
    Lab lab;auto& a=lab.a.tcp;auto& b=lab.b.tcp;
    a.cfg.cubic=cubic;a.cfg.initialCwndSegs=1;
    EXPECT(b.listen(5122));
    auto id=a.connect(lab.a.ip,lab.b.ip,5122);lab.run(20*MS);
    auto rx=b.accept(5122);EXPECT(rx);if(!rx)return;
    auto left=a.output;
    std::vector<Ns> clock;
    a.output=[&](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        auto h=TcpHdr::parse(data.data(),data.size()).value();
        if(data.size()>h.headerLen()){
            EXPECT(code==ecn::Ect0);
            clock.push_back(lab.engine.now());
            if(clock.size()<=3)code=ecn::Ce;
        }
        left(dst,src,data,code,dscp);
    };
    auto& t=a.conns.at(id);
    Bytes tx(8*t.sndMss,31);EXPECT(a.send(id,tx.data(),tx.size()));
    lab.run(120*MS);EXPECT(clock.size()==1&&t.ecnDeadline);
    // Appending one more write may not circumvent the backoff.
    EXPECT(a.send(id,tx.data(),t.sndMss));
    lab.run(1600*MS);
    EXPECT(clock.size()==9&&t.reductions==3);
    if(clock.size()>=5){
        for(int i=1;i<=3;++i){
            auto gap=clock[i]-clock[i-1];
            EXPECT(gap>=(100u<<i)*MS&&gap<(100u<<i)*MS+5*MS);
        }
        EXPECT(clock[4]-clock[3]<5*MS);
    }
    EXPECT(!t.ecnBackoff&&!t.ecnDeadline&&!a.timeouts&&!a.retransmitted);
    EXPECT(b.recv(*rx,65536)==Bytes(9*t.sndMss,31));
}
// The same data and full TCP stack over a 100 Mbps path with 30 ms of
// additional latency in each direction. Lose exactly the second segment.
static Ns longDistance(bool cubic,bool lose){
    Lab lab;auto& a=lab.a.tcp;auto& b=lab.b.tcp;
    auto& wire=*lab.bottleneck;
    wire.profile.speedMbps=lose?100:10;
    wire.profile.queueLimit=1024;
    b.cfg.rxWindow=65535u<<5;a.cfg.cubic=cubic;
    auto left=a.output,right=b.output;
    size_t frames=0;
    Ns delay=lose?30*MS:0;
    a.output=[&](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        if(lose&&data.size()>size_t(data[12]>>4)*4&&++frames==2)return;
        lab.engine.schedule(delay,[=]{left(dst,src,data,code,dscp);});
    };
    b.output=[&](Ipv4 dst,Ipv4 src,const Bytes& data,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        lab.engine.schedule(delay,[=]{right(dst,src,data,code,dscp);});
    };
    EXPECT(b.listen(8188));
    auto id=a.connect(lab.a.ip,lab.b.ip,8188);lab.run(170*MS);
    auto rx=b.accept(8188);EXPECT(rx);if(!rx)return 0;
    auto& x=a.conns.at(id);Bytes tx(1200*x.sndMss),result;
    for(size_t j=0;j<tx.size();++j)tx[j]=uint8_t(j%251);
    auto start=lab.engine.now();
    EXPECT(a.send(id,tx.data(),tx.size()));bool observed=false;
    for(int i=0;i<2000&&result.size()<tx.size();++i){
        lab.run(5*MS);
        observed|=x.cubic.startup.css();
        auto buf=b.recv(*rx,65536);result.insert(result.end(),buf.begin(),buf.end());
    }
    auto elapsed=lab.engine.now()-start;
    lab.run(300*MS);
    EXPECT(result==tx&&x.sndUna==x.sndNxt);
    std::cout<<(lose?"100Mbps RTT60":"10Mbps ")<<(cubic?" CUBIC ":" NewReno ")
             <<elapsed/MS<<"ms peak "<<x.peakCwnd<<" final "<<x.cwnd<<" ssthresh "<<x.ssthresh
             <<" cuts "<<x.cuts<<" retransmitted "<<a.retransmitted<<" css "<<x.cubic.passedCss<<"\n";
    EXPECT(x.usesCubic==cubic&&!a.timeouts&&!lab.router.ports[1]->txDrops);
    if(lose){
        EXPECT(x.cuts==1&&a.fastRetransmits==1&&a.retransmitted==1);
        EXPECT(!x.inRecovery&&(!cubic||(x.cubic.avoid&&x.cubic.elapsed>SEC)));
        EXPECT(!observed&&!x.cubic.passedCss);
    }else{
        EXPECT(!x.cuts&&!a.retransmitted);
        EXPECT(observed&&x.cubic.passedCss&&x.cubic.avoid&&x.cwnd>=x.ssthresh);
    }
    return elapsed;
}
int main(){
    sustained(true);sustained(false);
    longDistance(true,false);
    auto cubic=longDistance(true,true),reno=longDistance(false,true);
    EXPECT(cubic&&cubic<reno);
    fragments();estimator();fallback(false);fallback(true);echo(false);echo(true);
    for(bool v:{false,true}){
        transfer(v,phy::TailDrop);
        transfer(v,phy::RedEcn);
        transfer(v,phy::RedEcn,false);
        transfer(v,phy::Red);
    }
    std::cout<<checks<<" congestion checks, "<<failures<<" failures\n";return failures?1:0;
}
