#include "Node.h"
#include "TraceSelector.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<30)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
struct Sink:Node{
    int count=0;
    Sink():Node(Kind::Pc){addPort("eth0");}
    void onFrame(Port&,const Frame&)override{++count;}
};
struct Seen {Ns at,delay;unsigned cost;int band,dir;uint64_t id;};
struct Lab {
    Engine clock;
    Sink a,b;
    std::unique_ptr<Link> cable=connect(a.port("eth0"),b.port("eth0"));
    phy::ServiceProfile& svc=cable->profile.service[0];
    Port& tx=*a.port("eth0");
    std::vector<Seen> events;
    Lab(){
        cable->profile.queueLimit=128;
        cable->observe=[this](const FrameSight& s){
            auto& f=*s.frame;
            if(rd16(f.data()+12)==ETH_IPV4)EXPECT(ipChecksum(f.data()+14,20)==0);
            events.push_back({s.time,s.queued,unsigned(f.size()+24),s.band,s.dir,s.serial});
        };
    }
    void run(Ns d){EXPECT(clock.runUntil(clock.now()+d,1'000'000));}
    void offer(int code,unsigned cost,int dir=0,unsigned tag=0){
        Frame f;f.bytes.resize(cost-24);auto p=f.data();unsigned off=14;
        p[0]=p[6]=2;
        if(tag){wr16(p+12,ETH_VLAN);wr16(p+14,uint16_t(tag<<13)|123);off+=4;}
        wr16(p+off-2,ETH_IPV4);
        Ipv4Hdr ip;ip.src=Ipv4(0xc0000201);ip.dst=Ipv4(0xc0000202);ip.tos=uint8_t(code<<2)|2;
        ip.proto=17;ip.totalLen=uint16_t(f.size()-off);ip.write(p+off);
        cable->transmit(clock,cable->end[dir],std::move(f));
    }
};
static void admission(){
    phy::WireProfile profile;auto& svc=profile.service[0];EXPECT(profile.valid());
    svc.kbps=63;EXPECT(!profile.valid());svc.kbps=64;EXPECT(profile.valid());
    svc.priority=true;svc.voice=0;EXPECT(!profile.valid());svc.voice=45;EXPECT(profile.valid());
    svc.burst=1537;EXPECT(!profile.valid());svc.burst=1538;EXPECT(profile.valid());
    profile.duplex=phy::Half;EXPECT(!profile.valid());profile.duplex=phy::Full;
    profile.queueLimit=3;EXPECT(!profile.valid());svc.priority=false;EXPECT(profile.valid());
    Lab a;a.svc.kbps=1000;a.svc.burst=2000;
    for(int i=0;i<32;++i)a.offer(i%2?46:8,1000);
    a.offer(0,2001);EXPECT(a.tx.txDrops==1);
    a.run(250*MS);
    EXPECT(a.events.size()==32&&a.b.count==32);
    for(size_t i=0;i<a.events.size();++i){
        auto& e=a.events[i];
        EXPECT(e.id==i+1&&e.band==2&&e.at==e.delay);
        EXPECT(e.at==(i==0?0:i==1?80*US:(i-1)*8*MS));
    }
    auto stats=a.cable->trafficStats(0);
    EXPECT(stats.oversize==1&&stats.deferred==30&&stats.bands[2].lost==1);
    EXPECT(stats.bands[2].frames==32&&stats.bands[2].bytes==32000&&stats.bands[2].maximum==240*MS);
    a.run(30*86400*SEC);auto t=a.clock.now();a.offer(0,2000);a.run(MS);
    EXPECT(a.events.back().at==t&&a.cable->egress[0].starts.empty());
}
static void expedited(){
    Lab a;a.svc.priority=true;a.svc.kbps=1000;a.svc.burst=1538;
    a.offer(0,1538);a.offer(8,1538);a.run(MS);
    a.offer(46,125,0,1);a.offer(46,125);a.offer(0,1200,1);a.run(23*MS);
    EXPECT(a.events.size()==5&&a.a.count==1&&a.b.count==4);
    if(a.events.size()==5){
        auto& e=a.events;
        EXPECT(e[0].at==0&&e[0].band==2);
        EXPECT(e[1].at==MS&&e[1].band==0&&e[1].id==3);
        EXPECT(e[2].at==MS&&e[2].dir==1&&e[2].band==-1);
        EXPECT(e[3].at==2*MS&&e[3].band==0&&e[3].id==4);
        EXPECT(e[4].at==1788*8000&&e[4].band==3&&e[4].id==2);
    }
    Lab b;b.svc.priority=true;b.cable->profile.speedMbps=10;
    b.offer(0,1500);b.offer(0,1500);b.run(100*US);b.offer(46,200);b.run(5*MS);
    EXPECT(b.events.size()==3&&b.events[1].at==1200*US&&b.events[1].band==0);
    EXPECT(b.events.back().id==2&&b.events.back().at==1360*US);
    Lab c;c.svc.priority=true;c.cable->profile.queueLimit=4;
    for(int i=0;i<50;++i)c.offer(8,1200);
    c.offer(34,220);c.offer(46,220);c.offer(0,220);
    EXPECT(c.tx.queuePeak==4&&c.tx.txDrops==48);
    c.run(5*MS);
    EXPECT(c.events.size()==5&&c.events.at(1).band==0&&c.b.count==5);
    for(unsigned i=0;i<4;i++)EXPECT(c.cable->trafficStats(0).bands[i].frames>=1);
}
static void weights(){
    Lab m;m.cable->profile.queueLimit=2048;m.svc.priority=true;
    m.offer(0,1000);
    for(int i=0;i<460;++i){
        m.offer(34,1500);m.offer(0,768);m.offer(8,512);
    }
    m.run(30*MS);
    auto s=m.cable->trafficStats(0);
    EXPECT(s.bands[3].bytes>58000&&s.bands[3].bytes<66000);
    EXPECT(std::abs(double(s.bands[1].bytes)/s.bands[3].bytes-3)<.1);
    EXPECT(std::abs(double(s.bands[2].bytes)/s.bands[3].bytes-2)<.1);
    for(int i=1;i<4;i++)EXPECT(s.bands[i].waiting>0&&!s.bands[i].lost);
    m.run(120*MS);EXPECT(m.b.count==1381&&!m.tx.txDrops);
    auto all=m.cable->trafficStats(0);
    for(int i=1;i<4;i++)EXPECT(!all.bands[i].waiting);
    // Bound a marked overload, but let a single uncongested source use idle link capacity.
    Lab p;p.svc.priority=true;p.svc.kbps=1000;p.svc.voice=10;p.cable->profile.queueLimit=512;
    p.offer(0,1500);
    for(int i=0;i<200;++i)p.offer(46,125);
    p.run(400*MS);
    auto ef=p.cable->trafficStats(0).bands[0];
    EXPECT(ef.frames==20&&ef.policed==180&&ef.lost==180&&p.b.count==21);
    for(int i=0;i<100;++i){p.offer(46,1000);p.run(10*MS);}
    EXPECT(p.cable->trafficStats(0).bands[0].frames==120&&p.tx.txDrops==180);
}
static void running(){
    // FIFO reservations before the change, then pending shaped and priority
    // packets, then return to FIFO. In-flight signals must arrive just once.
    Lab a;a.cable->profile.speedMbps=10;
    for(int i=0;i<5;i++)a.offer(0,1250);
    phy::ServiceProfile config;config.kbps=1000;config.burst=1538;
    a.cable->updateService(0,config);
    for(int i=0;i<5;i++)a.offer(8,1250);
    a.run(2500*US);EXPECT(a.events.size()==3);
    config.priority=true;a.cable->updateService(0,config);a.offer(46,125);
    a.run(3500*US);
    EXPECT(a.events.size()==7&&a.events[5].at==5*MS&&a.events[5].id==11&&a.events[6].id==6);
    a.cable->updateService(0,{});a.offer(46,125);
    a.run(50*MS);
    EXPECT(a.events.size()==12&&a.b.count==12&&!a.tx.txDrops&&a.cable->egress[0].starts.empty());
    if(a.events.size()==12){
        for(int i=0;i<5;i++)EXPECT(a.events[i].id==uint64_t(i+1)&&a.events[i].at==i*MS);
        for(int i=6;i<11;i++)EXPECT(a.events[i].id==uint64_t(i));
        EXPECT(a.events.back().id==12&&a.events.back().band==-1);
    }
    Lab b;b.svc.priority=true;b.svc.kbps=64;b.svc.burst=1538;
    for(int i=0;i<12;i++)b.offer(i%2?34:8,1538);
    b.offer(0,1300,1);b.run(MS);
    b.cable->updateService(0,config);
    for(int i=0;i<10;++i){
        b.run(MS);config.kbps+=16;config.priority=!config.priority;
        b.cable->updateService(0,config);
    }
    b.run(SEC);
    EXPECT(b.b.count==12&&b.a.count==1&&b.events.size()==13&&!b.tx.txDrops);
    EXPECT(!b.clock.pending());
}
static void reset(){
    Lab c;c.svc.kbps=64;c.svc.burst=1538;c.svc.priority=true;
    for(int i=0;i<10;++i)c.offer(0,1500);
    c.run(MS);EXPECT(c.b.count==1&&c.cable->trafficStats(0).bands[2].waiting==9);
    c.cable->flush();
    c.offer(46,200);c.run(SEC);
    EXPECT(c.b.count==2&&!c.clock.pending()&&c.cable->trafficStats(0).bands[0].frames==1);
    c.offer(0,1500);c.offer(0,1500);c.cable->detach(1);c.run(SEC);
    EXPECT(c.b.count==2&&c.cable->egress[0].starts.empty());
}
static void marking(){
    Lab m;m.svc.priority=true;
    for(int code:{0,1,8,26,34,40,44,46,48,56}){
        Frame f;f.bytes.resize(72);auto p=f.data();
        wr16(p+12,ETH_IPV6);p[14]=uint8_t(0x60|(code>>2));p[15]=uint8_t(((code&3)<<6)|0x2a);
        m.cable->transmit(m.clock,&m.tx,std::move(f));
    }
    for(int prio:{1,4,6}){
        for(int type:{0x8847,0x8100}){
            Frame f;f.bytes.resize(72);auto p=f.data();wr16(p+12,type);
            if(type==0x8847){p[16]=uint8_t((prio<<1)|1);p[17]=64;}
            else {p[14]=uint8_t(prio<<5);wr16(p+16,ETH_ARP);}
            m.cable->transmit(m.clock,&m.tx,std::move(f));
        }
    }
    m.run(MS);
    auto s=m.cable->trafficStats(0);
    EXPECT(s.bands[0].frames==4&&s.bands[1].frames==7&&s.bands[2].frames==1&&s.bands[3].frames==4);
    Lab c;c.svc.priority=true;c.cable->profile.queuePolicy=phy::RedEcn;c.cable->profile.queueLimit=80;
    c.offer(0,1500);
    for(int i=0;i<500;++i)c.offer(34,1100);
    c.offer(46,200);
    c.run(30*MS);
    auto video=c.cable->trafficStats(0).bands[1];
    EXPECT(video.frames+video.lost==500&&video.marks>0&&video.marks==c.tx.ceMarks);
    EXPECT(c.cable->trafficStats(0).bands[0].frames==1&&c.events.at(1).id==502);
}
#include "TraceWire.inc"
// Optional offline oracle input for verify_pcaps.py. One hex Ethernet frame
// per line. Return the eight display decisions made by the real selector.
static int checkLayers(){
    using S=trace::Selector;
    std::ios::sync_with_stdio(false);std::cin.tie(nullptr);
    std::string hex;
    while(std::getline(std::cin,hex)){
        if(hex.empty()||hex.size()%2||hex.size()>2*65535u)return 2;
        Frame f;f.bytes.resize(hex.size()/2);
        for(size_t i=0;i<f.size();++i){
            auto begin=hex.data()+2*i;
            auto parsed=std::from_chars(begin,begin+2,f.bytes[i],16);
            if(parsed.ec!=std::errc{}||parsed.ptr!=begin+2)return 2;
        }
        S selector;
        for(auto layer:{S::V4,S::V6,S::Tcp,S::Udp,S::Icmp,S::Icmp6,S::Tagged,S::Labels}){
            selector.layer=layer;
            std::cout<<(selector.matches(f)?'1':'0');
        }
        std::cout<<'\n';
    }
    return std::cin.bad()?2:0;
}
int main(int argc,char** argv){
    if(argc==2&&std::string(argv[1])=="--layers")return checkLayers();
    selectors();
    admission();expedited();weights();running();reset();marking();
    std::cout<<checks<<" traffic scheduling checks, "<<failures<<" failures\n";return failures?1:0;
}
