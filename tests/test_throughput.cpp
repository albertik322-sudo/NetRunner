// iperf3 as two independent virtual hosts. No real network sockets.
#include "Transport6.h"
#include "Throughput.h"
#include <iostream>
using namespace net;
using namespace net::perf;
namespace pw=net::perf::wire;
using Meter=net::perf::Meter;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<32)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
static void codec(){
    auto id=pw::cookie(SEC,1);
    EXPECT(id.size()==37&&pw::validCookie(id)&&pw::cookie(SEC,2)!=id);
    id[1]='\0';EXPECT(!pw::validCookie(id));
    EXPECT(pw::frame("").empty()&&pw::frame(Text(20000,'1')).empty());
    for(bool reverse:{false,true})for(bool udp:{false,true}){
        Config c;c.udp=udp;c.reverse=reverse;c.cubic=udp||!reverse;
        if(udp){c.seconds=3;c.bytes=0;c.rate=5000000;c.block=1200;c.dscp=46;}
        auto msg=pw::parameters(c);Text json;
        for(size_t n=0;n<msg.size();++n){
            auto part=msg.substr(0,n);EXPECT(!pw::extract(part,json)&&part.size()==n);
        }
        msg+='x';EXPECT(pw::extract(msg,json)==1&&msg=="x");
        Config other;EXPECT(pw::parameters(json,other));
        EXPECT(other.udp==c.udp&&other.bytes==c.bytes&&other.rate==c.rate&&other.seconds==c.seconds&&
               other.block==c.block&&other.dscp==c.dscp&&other.reverse==reverse&&other.cubic==c.cubic);
        for(size_t n=0;n<json.size();++n)EXPECT(!pw::parameters(json.substr(0,n),other));
        EXPECT(!pw::parameters(json+"x",other));
        auto inject=[&](Text extra){return pw::parameters("{"+extra+","+json.substr(1),other);};
        EXPECT(!inject("\"congestion\":\"not-a-mode\"")&&!inject("\"congestion\":\"cubic\""));
        EXPECT(!inject("\"parallel\":1")&&!inject("\"udp\":true")&&!inject("\"x\":1.0x"));
    }
    Report out;out.bytes=900;out.retries=2;out.span=55123000;out.jitter=.465;out.rtt=12.4;
    out.marks=4;out.reductions=1;out.ecn=true;out.repeatedBytes=491;
    out.cwnd=20423;out.peakWindow=55010;out.css=1;out.cuts=2;
    auto msg=pw::results(out,true,true);Text json;Report other;
    EXPECT(pw::extract(msg,json)==1&&pw::results(json,other));
    EXPECT(out.bytes==other.bytes&&other.retries==2&&other.ecn&&other.marks==4&&other.reductions==1);
    EXPECT(out.span==other.span&&std::abs(out.jitter-other.jitter)<0.00001&&other.repeatedBytes==491);
    EXPECT(other.cwnd==20423&&other.peakWindow==55010&&other.css==1&&other.cuts==2);
    EXPECT(!pw::results("{}",other)&&!pw::results("{\"streams\":[{}]}",other));
    for(auto raw:{Text(4,0),Text(4,255)})EXPECT(pw::extract(raw,json)<0);
}
struct Rig {
    Engine clock;
    Host a,b;
    std::unique_ptr<Link> cable;
    StreamHub left,right;
    v6::Stack l6{a,clock},r6{b,clock};
    Meter tx,rx;
    Ipv4 dest;
    bool family;
    static Host& bind(Engine& e,Host& host,int n){
        host.eng=&e;host.ip=Ipv4::bytes(10,11,12,n);
        host.nic().mac=Mac{{2,5,0,0,0,uint8_t(n)}};host.wireStacks();
        return host;
    }
    explicit Rig(bool ipv6=false)
        :left(bind(clock,a,1)),right(bind(clock,b,2)),
         tx(ipv6?l6.sockets().streams:left,ipv6?l6.sockets().udp:a.udp),
         rx(ipv6?r6.sockets().streams:right,ipv6?r6.sockets().udp:b.udp),family(ipv6){
        cable=connect(&a.nic(),&b.nic());
        cable->profile.speedMbps=10;
        if(ipv6){
            v6::Config cfg;cfg.mode=v6::Manual;cfg.ip=v6::Address::parse("2001:db8:64::1").value();l6.configure(0,cfg);
            cfg.ip=v6::Address::parse("2001:db8:64::2").value();r6.configure(0,cfg);
            dest=l6.sockets().endpoint(cfg.ip);run(3*SEC);
        }else dest=b.ip;
    }
    void run(Ns d){EXPECT(clock.runUntil(clock.now()+d,2000000));}
    void summary(){
        auto& s=tx.sent();auto& r=tx.received();
        std::cout<<(family?"IPv6":"IPv4")<<(tx.config.udp?" UDP":" TCP")<<(tx.config.reverse?" rev ":" fwd ")
                 <<s.bytes<<" / "<<r.bytes<<" B "<<r.mbps()<<" Mbps CE "<<r.marks<<" retrans "<<s.retries
                 <<" packets "<<s.packets<<" / "<<r.packets<<" jitter "<<r.jitter<<" ms "<<tx.message<<"\n";
        if(tx.state!=Meter::Complete||rx.state!=Meter::Complete)
            std::cerr<<tx.state<<" "<<tx.message<<" | "<<rx.state<<" "<<rx.message<<'\n';
    }
};
static void marked(bool ipv6,bool reverse){
    Rig l(ipv6);EXPECT(l.rx.listen(true));
    Config cfg;cfg.reverse=reverse;cfg.bytes=524288;cfg.dscp=34;
    auto& link=*l.cable;
    link.profile.service[int(reverse)].priority=true;
    link.profile.service[int(reverse)].kbps=4000;
    link.profile.queuePolicy=phy::RedEcn;
    unsigned good=0,bad=0,ce=0,control=0;
    uint16_t commands=0,stream=0;
    link.observe=[&](const FrameSight& s){
        const auto& f=*s.frame;auto p=f.data()+14;
        if(rd16(f.data()+12)!=(ipv6?ETH_IPV6:ETH_IPV4)||(ipv6?p[6]:p[9])!=6)return;
        auto ds=uint8_t(ipv6?((p[0]&15)<<4)|(p[1]>>4):p[1]);
        const auto* t=p+(ipv6?40:20);
        uint16_t client=rd16(t+(s.dir?2:0));
        if(!s.dir&&(t[13]&TCP_SYN)){
            if(!commands)commands=client;
            else if(commands!=client)stream=client;
        }
        // Control JSON may itself span several hundred bytes. Classify
        // sessions by the two client ports, never by packet length.
        if(client==commands){if(!(ds>>2))++control;else ++bad;return;}
        if(s.dir!=int(reverse)||client!=stream||t[13]&TCP_SYN)return;
        auto segment=ipv6?rd16(p+4):rd16(p+2)-20;
        if(segment<=(t[12]>>4)*4)return;
        if((ds>>2)==cfg.dscp&&s.band==1)++good;else ++bad;
        if(ecn::get(ds)==ecn::Ce)++ce;
    };
    EXPECT(l.tx.start(l.dest,cfg));l.run(4*SEC);
    auto stats=link.trafficStats(int(reverse));
    EXPECT(l.tx.state==Meter::Complete&&l.tx.received().bytes==cfg.bytes&&l.rx.config.dscp==cfg.dscp);
    EXPECT(l.tx.received().mbps()>3.3&&l.tx.received().mbps()<4.1);
    EXPECT(commands&&stream&&commands!=stream&&control>0&&!bad&&good>=350&&stats.bands[1].frames>=good);
    EXPECT(ce>0&&stats.bands[1].marks==ce&&l.tx.received().marks==ce);
    std::cout<<"marked "<<(ipv6?"IPv6":"IPv4")<<(reverse?" rev":" fwd")<<" "<<good<<" AF41, CE "<<ce
             <<" "<<l.tx.received().mbps()<<" Mbps\n";
}
static void tcp(bool ipv6,bool reverse,bool cubic){
    Rig l(ipv6);EXPECT(l.rx.listen(true));
    Config cfg;cfg.reverse=reverse;cfg.cubic=cubic;
    l.cable->profile.queuePolicy=phy::RedEcn;
    EXPECT(l.tx.start(l.dest,cfg));EXPECT(!l.tx.start(l.dest,cfg));
    l.run(100*MS);EXPECT(l.tx.state==Meter::Measuring&&l.rx.state==Meter::Measuring);
    l.run(2*SEC);l.summary();
    EXPECT(l.tx.state==Meter::Complete&&l.rx.state==Meter::Complete);
    auto& s=l.tx.sent();auto& r=l.tx.received();
    EXPECT(s.bytes==cfg.bytes&&r.bytes==cfg.bytes&&l.rx.sent().bytes==s.bytes&&l.rx.received().bytes==r.bytes);
    EXPECT(r.mbps()>8&&r.mbps()<9.6&&s.ecn&&r.ecn);
    EXPECT(s.reductions>0&&r.marks>0&&s.reductions<=r.marks);
    EXPECT(!s.retries&&!s.repeatedBytes&&s.rtt>0);
    EXPECT(s.cwnd>0&&s.peakWindow>=s.cwnd&&s.cuts==s.reductions);
    EXPECT(l.rx.config.cubic==cubic&&l.rx.sent().peakWindow==s.peakWindow&&l.rx.sent().cuts==s.cuts);
    auto& rows=reverse?l.rx.samples:l.tx.samples;
    std::set<uint32_t> windows;
    for(auto& row:rows)if(row.cwnd)windows.insert(row.cwnd);
    EXPECT(windows.size()>=4);
    uint64_t sum=0;for(auto& part:l.tx.samples)sum+=part.bytes;
    EXPECT(sum==cfg.bytes&&l.tx.samples.size()>6);
    cfg.bytes=0;cfg.seconds=1;cfg.rate=2000000;
    EXPECT(l.tx.start(l.dest,cfg));l.run(3*SEC);
    EXPECT(l.tx.state==Meter::Complete&&l.rx.state==Meter::Complete);
    EXPECT(l.tx.received().mbps()>1.8&&l.tx.received().mbps()<2.1);
}
static Config udp(bool reverse,int mbps=2,unsigned block=1200){
    Config u;u.udp=true;u.reverse=reverse;u.seconds=1;u.bytes=0;u.block=block;
    u.rate=unsigned(mbps*1000000);u.dscp=46;return u;
}
static void paced(bool ipv6,bool reverse){
    Rig l(ipv6);EXPECT(l.rx.listen(true));
    bool valid=true;unsigned probe=0,reply=0,packets=0;
    l.cable->observe=[&](const FrameSight& s){
        auto& f=*s.frame;auto p=f.data()+14;auto n=f.size()-14;
        auto type=rd16(f.data()+12);unsigned ds=0;
        if(ipv6&&type==ETH_IPV6){
            auto h=v6::Header::parse(p,n);if(!h||h->next!=v6::UDP)return;
            p+=40;n=h->length;ds=h->traffic;
            if(h->sum(p,n))valid=false;
        }else if(!ipv6&&type==ETH_IPV4){
            auto h=Ipv4Hdr::parse(p,n);if(!h||h->proto!=17)return;
            p+=20;n=h->totalLen-20;ds=h->tos;
            if(udpChecksum(h->src,h->dst,p,n))valid=false;
        }else return;
        if(n<12){valid=false;return;}
        if(n==12){
            if(rd32(p+8)==0x39383736)++probe;
            else if(rd32(p+8)==0x36373839)++reply;
            else valid=false;
        }else{
            ++packets;
            if(n!=1208||rd32(p+16)!=packets||rd32(p+12)>=1000000||ds!=(46<<2))valid=false;
        }
    };
    EXPECT(l.tx.start(l.dest,udp(reverse)));l.run(1700*MS);l.summary();
    EXPECT(l.tx.state==Meter::Complete&&l.rx.state==Meter::Complete);
    EXPECT(probe==1&&reply==1&&packets==209&&valid);
    EXPECT(l.tx.sent().packets==packets&&l.tx.received().packets==packets&&!l.tx.loss());
    EXPECT(l.tx.sent().bytes==209*1200&&l.tx.received().bytes==209*1200);
    EXPECT(l.tx.received().jitter<.01);
    EXPECT(l.tx.received().mbps()>1.98&&l.tx.received().mbps()<2.02);
    l.cable->observe={};
    l.cable->profile.queueLimit=8;
    EXPECT(l.tx.start(l.dest,udp(reverse,15)));l.run(2200*MS);l.summary();
    EXPECT(l.tx.state==Meter::Complete&&l.rx.state==Meter::Complete);
    auto& out=reverse?l.b.nic():l.a.nic();
    // The full output queue can also discard the TEST_END control segment.
    EXPECT(out.txDrops>300&&l.tx.loss()>=out.txDrops-1&&l.tx.loss()<=out.txDrops+10);
    EXPECT(l.tx.received().span>=SEC&&l.tx.received().span<1020*MS);
    uint64_t taken=0;for(auto& part:l.tx.samples)taken+=part.bytes;
    EXPECT(taken==l.tx.local.bytes);
    EXPECT(l.tx.loss()<700&&l.tx.received().mbps()<10&&l.tx.received().mbps()>8);
    EXPECT(l.tx.sent().packets==1563&&l.tx.received().bytes==1200*l.tx.received().packets);
    EXPECT(l.rx.listen(false));l.run(2*SEC);
    EXPECT(!l.a.udp.socks.count(port)&&!l.b.udp.socks.count(port));
}
static void lateControl(bool useUdp,bool firstLost){
    Rig l;
    // Keep the side channel separate from the data socket: these test
    // bytes are the server's control message, never part of goodput.
    auto down=l.b.tcp.output;unsigned held=0;
    l.b.tcp.output=[&](auto dst,auto src,const auto& bytes,auto code,[[maybe_unused]] uint8_t dscp){
        auto h=TcpHdr::parse(bytes.data(),bytes.size());
        if(h&&bytes.size()==h->headerLen()+2u&&bytes[bytes.size()-2]==Start&&bytes.back()==Running&&!held++){
            if(!firstLost)l.clock.schedule(120*MS,[=]{down(dst,src,bytes,code,dscp);});
        }else down(dst,src,bytes,code,dscp);
    };
    Config cfg=useUdp?udp(true):Config{};cfg.reverse=true;
    l.cable->profile.queuePolicy=phy::RedEcn;
    EXPECT(l.rx.listen(true)&&l.tx.start(l.dest,cfg));l.run(90*MS);
    EXPECT(held&&l.tx.state==Meter::Opening&&l.tx.received().bytes>0);
    l.run(3*SEC);
    auto& r=l.tx.received();
    EXPECT(l.tx.state==Meter::Complete&&l.rx.state==Meter::Complete);
    EXPECT(l.tx.sent().bytes==r.bytes&&r.bytes>0);
    EXPECT(useUdp?(r.mbps()>1.98&&r.mbps()<2.02):(r.mbps()>8&&r.mbps()<=9.6));
    EXPECT((held>1)==firstLost);
}
static void queueRecovery(){
    // Exercise both an entire tail loss and early signaling. The connection
    // must finish even when no three duplicate ACKs can be produced.
    unsigned timeouts=0,clean=0;
    for(unsigned size:{2,4,8,12,16,24,28,32,36,44,52,64,96,128}){
        Rig l;l.cable->profile.queueLimit=size;l.cable->profile.queuePolicy=phy::RedEcn;
        // A tiny buffer may also discard a control ACK or a FIN *after*
        // the meter has taken its final sample. Account for data only.
        auto down=l.a.tcp.output;unsigned dropped=0,all=0;
        l.a.tcp.output=[&](auto dst,auto src,const auto& bytes,auto code,[[maybe_unused]] uint8_t dscp){
            auto& nic=l.a.nic();auto before=nic.txDrops;down(dst,src,bytes,code,dscp);
            if(nic.txDrops>before){
                ++all;
                if(l.tx.state==Meter::Measuring&&bytes.size()>(bytes[12]>>4)*4u)++dropped;
            }
        };
        EXPECT(l.rx.listen(true)&&l.tx.start(l.dest,Config{}));
        l.run(10*SEC);
        EXPECT(l.tx.state==Meter::Complete&&l.rx.state==Meter::Complete);
        auto& s=l.tx.sent();auto& r=l.tx.received();
        EXPECT(r.bytes==1048576&&s.bytes==r.bytes&&r.mbps()>0&&r.mbps()<=10);
        EXPECT(l.a.nic().txDrops==all&&s.retries>=dropped&&l.a.nic().queuePeak<=size);
        EXPECT(l.tx.samples.size()>=2&&l.tx.samples.size()<=400);
        uint64_t bytes=0;Ns prev=0;bool ordered=true;
        for(auto& bin:l.tx.samples){bytes+=bin.bytes;ordered&=bin.since>prev;prev=bin.since;}
        EXPECT(ordered&&bytes==s.bytes&&prev==s.span);
        timeouts+=l.a.tcp.timeouts>0;
        clean+=!s.retries&&r.marks>0;
    }
    EXPECT(timeouts>=1&&clean>=1);
}
static void failure(){
    Rig l;Config cfg;
    EXPECT(l.tx.start(l.dest,cfg));l.run(2*SEC);
    EXPECT(l.tx.state==Meter::Failed&&l.tx.message.find("5201")!=Text::npos);
    EXPECT(l.rx.listen(true));l.cable->signal=false;
    EXPECT(!l.tx.start(l.dest,cfg));l.run(10*SEC);
    EXPECT(l.tx.state==Meter::Failed);
    l.cable->signal=true;
    EXPECT(l.tx.start(l.dest,udp(true)));l.run(100*MS);
    EXPECT(l.tx.active()&&l.rx.active());l.tx.cancel();l.run(100*MS);
    EXPECT(l.tx.state==Meter::Stopped&&!l.rx.active());
    EXPECT(!l.b.udp.socks.count(port)&&l.rx.serving());
    EXPECT(l.tx.start(l.dest,cfg));l.run(100*MS);
    EXPECT(l.rx.listen(false));l.run(2*SEC);
    EXPECT(!l.tx.active()&&!l.rx.active());
    EXPECT(l.rx.listen(true));EXPECT(l.tx.start(l.dest,cfg));l.run(1500*MS);
    EXPECT(l.tx.state==Meter::Complete&&l.rx.state==Meter::Complete);
    EXPECT(l.tx.start(l.dest,udp(false,1,1600)));l.run(2*SEC);
    EXPECT(l.tx.state==Meter::Complete&&l.tx.loss()==0&&l.b.fragments.completed>0);
    EXPECT(!l.tx.start(l.dest,udp(false,0))&&!l.tx.start(l.dest,udp(true,150)));
    EXPECT(!l.tx.start(l.dest,udp(true,1,96)));
    // Neither the listener nor the finished measurements poll when idle.
    l.run(180*SEC);auto steps=l.clock.steps();l.run(600*SEC);EXPECT(l.clock.steps()==steps);
}
int main(){
    codec();failure();queueRecovery();
    for(bool drop:{true,false})for(bool udp:{false,true})lateControl(udp,drop);
    for(bool ipv6:{false,true})for(bool reverse:{false,true}){marked(ipv6,reverse);tcp(ipv6,reverse,false);tcp(ipv6,reverse,true);paced(ipv6,reverse);}
    std::cout<<checks<<" throughput checks, "<<failures<<" failures\n";return failures?1:0;
}
