#include "Tcp.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(failures<20)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static bool near(double a,double b){return std::abs(a-b)<1.e-7;}
static void rounds(){
    EXPECT(HyStart::threshold(MS)==4*MS);
    EXPECT(HyStart::threshold(80*MS)==10*MS);
    EXPECT(HyStart::threshold(400*MS)==16*MS);
    HyStart h;
    uint32_t first=0xfffffff0;
    for(int i=1;i<=8;i++)EXPECT(!h.observe(first+i,first+8+i,20*MS));
    EXPECT(!h.css()&&h.samples==8);
    EXPECT(!h.observe(first+9,first+17,21*MS)&&h.last==20*MS&&!h.samples);
    for(int i=10;i<=16;i++)EXPECT(!h.observe(first+i,first+25,24*MS)&&!h.css());
    EXPECT(!h.observe(first+17,first+25,24*MS)&&h.css()&&h.rounds==1);
    for(int i=18;i<=24;i++)EXPECT(!h.observe(first+i,first+33,25*MS)&&h.css());
    EXPECT(!h.observe(first+25,first+33,23*MS)&&!h.css()&&h.rounds==0);
    // One incomplete sampling round and one without any sample.
    for(int i=26;i<=33;++i)EXPECT(!h.observe(first+i,first+41,i%2?70*MS:0)&&!h.css());
    for(int i=34;i<=41;++i)EXPECT(!h.observe(first+i,first+49,0)&&!h.css());
    EXPECT(h.last==HyStart::inf);
}
static void startup(){
    Cubic mode;
    uint32_t window=10000,threshold=Cubic::ceiling;
    mode.clock(0,true);
    auto step=[&](uint32_t i,Ns rtt,uint32_t bytes=1000){
        mode.acknowledge(window,threshold,1000,bytes,i,i+8,rtt,20,MS*i);
    };
    step(1,20*MS,20000);EXPECT(window==18000); // L=8 (non-paced)
    for(unsigned i=2;i<=9;i++)step(i,20*MS);
    for(unsigned i=10;i<=17;i++)step(i,24*MS);
    EXPECT(mode.startup.css()&&window==34000&&mode.startup.rounds==1);
    step(18,25*MS,2000);EXPECT(window==34500);
    for(unsigned i=19;i<=49;i++)step(i,25*MS);
    EXPECT(mode.avoid&&!mode.initial&&mode.passedCss&&threshold==42250&&window==42250);
    EXPECT(near(mode.k,0)&&near(mode.window(0),42.25)&&near(mode.estimate,42.25));
    step(50,22*MS);EXPECT(mode.renoRegion&&window==42273);
    EXPECT(mode.decrease(window,40000,1000,true)==28000);
    EXPECT(!mode.avoid&&!mode.initial&&mode.cuts==1);
    window=1000;threshold=28000;mode.clock(100*MS,true);
    for(unsigned i=101;i<=127;i++)step(i,22*MS,4000);
    EXPECT(window==28000&&mode.avoid&&near(mode.k,0)&&near(mode.window(0),28));
}
static void formula(){
    for(uint16_t mss:{536,1220,1448,1460}){
        Cubic mode;
        uint32_t window=100*mss,threshold=0;
        threshold=mode.decrease(window,window,mss);
        EXPECT(threshold==70u*mss&&mode.prior==100&&mode.maximum==100);
        window=threshold;mode.begin(window,mss,0);mode.clock(0,true);
        const double k=std::cbrt(75.);
        EXPECT(near(mode.k,k)&&near(mode.window(0),70.)&&near(mode.window(k),100.));
        EXPECT(near(mode.window(k+1),100.4)&&near(mode.window(k-1),99.6));
        // Compare 25 seconds of alternating ACK ratios and RTTs against a
        // scalar, segment-based integration of RFC 9438 figures 1–4.
        double expected=70,west=70;int concave=0,convex=0;
        for(int i=1;i<=2500;++i){
            auto next=10*MS*i;
            int n=(i%3)+1;
            double seconds=i*.01,rtt=(i%2)?.032:.045;
            west+=(west>=100?1.:9./17.)*n/expected;
            auto at=[&](double t){return .4*std::pow(t-k,3)+100;};
            auto target=std::min(expected*1.5,std::max(expected,at(seconds+rtt)));
            if(at(seconds)<west)expected=std::max(expected,west);
            else{
                if(expected<100)++concave;else ++convex;
                expected+=(target-expected)/expected;
            }
            mode.acknowledge(window,threshold,mss,n*mss,0,0,0,rtt*1000,next);
            EXPECT(near((window+mode.residue)/mss,expected));
        }
        EXPECT(concave>0&&convex>0);
        mode.clock(25*SEC,false);auto previous=window;
        mode.acknowledge(window,threshold,mss,mss,0,0,0,33.,900*SEC);
        EXPECT(previous==window&&mode.elapsed==25*SEC);
        mode.clock(990*SEC,true);mode.acknowledge(window,threshold,mss,mss,0,0,0,33.,990*SEC+MS);
        EXPECT(mode.elapsed==25*SEC+MS&&window<=previous+mss/2+1);
        mode.fast=true;mode.decrease(80*mss,60*mss,mss);
        EXPECT(mode.prior==80&&mode.maximum==68&&mode.cuts==2);
        mode.fast=false;mode.decrease(60*mss,50*mss,mss);EXPECT(mode.maximum==60);
        mode.resize(mss,500);EXPECT(near(mode.maximum*500,60*mss)&&!mode.active);
    }
}
static void idleAndRestart(){
    // Exercise the real segment sender. A flow with tiny messages must not
    // expand its window after a long application-limited period.
    TcpStack tcp;
    Ns now=SEC;tcp.now=[&](){return now;};
    tcp.output=[](auto,auto,const auto&,auto,[[maybe_unused]] uint8_t dscp){};
    auto& t=tcp.conns[1];
    t.id=1;t.state=TcpState::Established;t.sndMss=1000;t.sndWnd=t.maxWnd=100000;
    t.localIp=Ipv4::bytes(192,0,2,1);t.remoteIp=Ipv4::bytes(192,0,2,2);
    t.sndUna=t.sndNxt=1;t.cwnd=40000;t.ssthresh=30000;
    EXPECT(tcp.algorithm(1,true));t.ssthresh=30000;
    t.cubic.begin(t.cwnd,t.sndMss,now);
    std::vector<uint8_t> sample(50000,7);
    EXPECT(tcp.send(1,sample.data(),7)&&!t.cubic.active&&!tcp.algorithm(1,false));
    tcp.ackUnacked(t,t.sndNxt);t.sndUna=t.sndNxt;
    now+=100*SEC;
    EXPECT(tcp.send(1,sample.data(),sample.size()));
    EXPECT(t.cwnd==10000&&t.sndNxt-t.sndUna==10000&&t.cubic.active);
    EXPECT(t.cubic.elapsed==0&&t.cubic.cuts==0);
}
int main(){
    rounds();startup();formula();idleAndRestart();
    std::cout<<checks<<" CUBIC checks, "<<failures<<" failures\n";return failures?1:0;
}
