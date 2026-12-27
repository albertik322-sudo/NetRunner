// Timing and padding at the simulated MAC/PHY boundary. No real network I/O.
#include "Node.h"
#include <iostream>

using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
struct Sink final : Node {
    Engine& clock;
    std::vector<Ns> arrival;
    std::vector<Frame> frames;
    Sink(Engine& e):Node(Kind::Pc),clock(e){}
    void onFrame(Port&,const Frame& f) override {arrival.push_back(clock.now());frames.push_back(f);}
};
Frame request(){
    Frame f;f.bytes.resize(42);
    EthHdr h;h.ethertype=ETH_ARP;h.write(f.data());
    ArpPkt p;p.op=ArpPkt::REQUEST;p.tpa=Ipv4::bytes(192,0,2,1);p.write(f.data()+14);
    return f;
}
int main(){
    for(uint64_t rate:{10'000'000,100'000'000,1'000'000'000}){
        Engine engine;Sink a(engine),b(engine);
        auto p=a.addPort("a",rate),q=b.addPort("b",1'000'000'000);
        auto wire=connect(p,q);wire->lengthM=100;
        std::vector<Ns> observed;
        wire->observe=[&](const FrameSight& s){
            if(!s.dir)observed.push_back(s.time);
            EXPECT(s.frame->size()==60);
        };
        auto f=request();
        a.sendFrame(engine,*p,f);
        a.sendFrame(engine,*p,f);
        b.sendFrame(engine,*q,f);
        engine.runIdle();
        // 8 preamble + 64 minimum frame. 12 more octets until next frame.
        Ns nsPerBit=1'000'000'000/rate;
        EXPECT(observed==std::vector<Ns>({0,672*nsPerBit}));
        EXPECT(b.arrival==std::vector<Ns>({576*nsPerBit+500,1248*nsPerBit+500}));
        EXPECT(a.arrival==std::vector<Ns>({576*nsPerBit+500}));
        EXPECT(p->txBytes==120&&q->rxBytes==120&&p->rxBytes==60&&q->txBytes==60);
        EXPECT(f.size()==42);
        for(auto& packet:b.frames){
            EXPECT(packet.size()==60&&std::equal(f.bytes.begin(),f.bytes.end(),packet.bytes.begin()));
            EXPECT(std::all_of(packet.bytes.begin()+42,packet.bytes.end(),[](auto n){return n==0;}));
            auto decoded=ArpPkt::parse(packet.data()+14,packet.size()-14);
            EXPECT(decoded&&decoded->op==ArpPkt::REQUEST&&decoded->tpa==Ipv4::bytes(192,0,2,1));
        }
    }
    {
        Engine e;Sink a(e),b(e);
        auto p=a.addPort("a",1'000'000'000),q=b.addPort("b",1'000'000'000);
        auto wire=connect(p,q);wire->lengthM=0;
        Frame full;full.bytes.resize(1514,0xab);
        a.sendFrame(e,*p,full);
        auto tagged=request();tagged.bytes.resize(46);
        wr16(tagged.data()+12,ETH_VLAN);
        a.sendFrame(e,*p,tagged);
        e.runIdle();
        EXPECT(b.arrival==std::vector<Ns>({12208,12880}));
        EXPECT(b.frames.size()==2&&b.frames[0].bytes==full.bytes&&b.frames[1].size()==60);
    }
    {
        Engine e;Sink a(e),b(e);
        auto p=a.addPort("a"),q=b.addPort("b");
        auto wire=connect(p,q);wire->lengthM=0;
        wire->air=std::make_shared<Link::Medium>();
        a.sendFrame(e,*p,request());
        b.sendFrame(e,*q,request());
        e.runIdle();
        EXPECT(b.arrival==std::vector<Ns>({112*US+3360}));
        EXPECT(a.arrival==std::vector<Ns>({2*(112*US+3360)}));
        EXPECT(a.frames.size()==1&&a.frames[0].size()==42);
    }
    {
        Engine e;Sink a(e),b(e);
        auto p=a.addPort("a",1'000'000'000),q=b.addPort("b",1'000'000'000);
        auto wire=connect(p,q);
        std::vector<Ns> delays,waiting;
        wire->observe=[&](const FrameSight& s){
            delays.push_back(s.propagation);waiting.push_back(s.queued);
            EXPECT(s.serialization==576);
            EXPECT(s.metres*5==s.propagation);
        };
        // Change the layout after enqueue, before the observer runs. Even an
        // extreme shortening must leave the reserved slot at the receiver intact.
        wire->lengthM=1000;
        a.sendFrame(e,*p,request());
        wire->lengthM=10;
        a.sendFrame(e,*p,request());
        wire->lengthM=30;
        e.runIdle();
        EXPECT(b.arrival==std::vector<Ns>({5576,6248}));
        EXPECT(delays==std::vector<Ns>({5000,50}));
        EXPECT(waiting==std::vector<Ns>({0,5622}));
        wire->lengthM=500;
        a.sendFrame(e,*p,request());
        wire->flush();
        wire->lengthM=10;
        a.sendFrame(e,*p,request());e.runIdle();
        EXPECT(waiting.back()==0&&delays.back()==50);
        EXPECT(b.arrival.size()==3&&b.arrival.back()==6248+626);
    }
    EXPECT(durationRu(700)=="700 нс"&&durationRu(1000)=="1 мкс");
    EXPECT(durationRu(1001)=="1,001 мкс"&&durationRu(1000001)=="1,000001 мс");
    EXPECT(timingNumber(5200,MS)=="0.0052");
    std::cout<<checks<<" link checks, "<<failures<<" failures\n";
    return failures?1:0;
}
