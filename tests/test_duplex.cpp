#include "Node.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<30)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
struct Endpoint : Node {
    Engine& clock;
    std::vector<std::pair<Ns,unsigned>> received;
    Endpoint(Engine& e):Node(Kind::Pc),clock(e){}
    void onFrame(Port&,const Frame& frame)override{
        EXPECT(frame.size()>=60);
        received.push_back({clock.now(),rd16(frame.data()+14)});
    }
};
struct Lab {
    Engine e;
    Endpoint a{e},b{e};
    Port *left=a.addPort("a",1'000'000'000),*right=b.addPort("b",1'000'000'000);
    std::unique_ptr<Link> cable=connect(left,right);
    struct View {unsigned dir;Ns start,duration,wait,prop;unsigned attempts,collisions;bool lost;};
    std::vector<View> frames;
    Lab(unsigned duplex=phy::Half,int rate=100,double metres=100,bool watch=true){
        left->mac=Mac{{2,1,1,1,1,1}};right->mac=Mac{{2,1,1,1,1,2}};
        cable->profile.duplex=duplex;cable->profile.speedMbps=rate;cable->lengthM=metres;
        EXPECT(cable->profile.valid());
        if(watch)cable->observe=[this](const FrameSight& s){
            EXPECT(s.frame->size()>=60);
            EXPECT(s.time+s.serialization+s.propagation>=e.now());
            frames.push_back({unsigned(s.dir),s.time,s.serialization,s.queued,s.propagation,s.attempts,s.collisions,s.lost});
        };
    }
    void send(int d,unsigned id=1,size_t bytes=60){
        auto src=cable->end[d],dst=cable->end[1-d];
        auto f=makeFrame(dst->mac,src->mac,0x88b5,std::vector<uint8_t>(bytes-14,0));
        wr16(f.data()+14,uint16_t(id));
        src->owner->sendFrame(e,*src,std::move(f));
    }
    void run(Ns d=MS){EXPECT(e.runUntil(e.now()+d,600000));}
};
static void basics(){
    for(int mbps:{10,100}){
        Ns unit=100/mbps,preamble=640*unit,jam=320*unit,gap=960*unit,packet=5760*unit;
        for(auto duplex:{phy::Full,phy::Half}){
            Lab x(duplex,mbps);x.send(0,1,42);x.send(0,2);x.run();
            EXPECT(x.frames.size()==2&&x.frames.at(0).duration==packet);
            EXPECT(x.frames.at(1).start==packet+gap&&x.b.received.at(1).first==packet*2+gap+500);
            EXPECT(x.left->collisions==0&&x.left->txBytes==120);
            EXPECT(x.cable->egress[0].waiting(x.e.now())==0);
        }
        // No detectable carrier yet. Both transmissions collide while
        // transmitting their preamble. Neither partial frame is captured.
        for(int delay:{0,1,250,499}){
            Lab x(phy::Half,mbps);
            x.send(0);x.run(delay);x.send(1);x.run(10*MS);
            EXPECT(x.frames.size()==2);
            EXPECT(x.left->collisions&&x.left->collisions==x.right->collisions);
            EXPECT(x.left->retries==x.left->collisions&&x.right->retries==x.right->collisions);
            EXPECT(!x.left->rxErrors&&!x.right->rxErrors);
            EXPECT(x.frames.front().start>=preamble+jam+500+gap);
            EXPECT(x.frames.back().start>=x.frames.front().start+packet+500+gap);
            for(auto& f:x.frames)EXPECT(f.attempts>1&&f.collisions==f.attempts-1&&!f.lost&&f.prop==500);
            EXPECT(x.a.received.size()==1&&x.b.received.size()==1);
        }
        for(int delay:{501,900,4500}){
            Lab x(phy::Half,mbps);
            x.send(0);x.run(delay);x.send(1);x.run();
            EXPECT(x.frames.size()==2&&!x.left->collisions&&!x.right->collisions);
            EXPECT(x.right->deferrals==1&&x.frames.at(1).start==packet+500+gap);
        }
        Lab full(phy::Full,mbps);
        full.send(0);full.send(1);full.run();
        EXPECT(full.frames.size()==2&&full.frames.at(0).start==0&&full.frames.at(1).start==0);
        EXPECT(!full.left->collisions&&!full.right->collisions);
    }
    // With an identical offset, only the longer cable still has both
    // endpoints transmitting before the other end's signal arrives.
    for(int metres:{10,25,40,60,90,100}){
        Lab x(phy::Half,100,metres);x.send(0);x.run(251);x.send(1);x.run();
        EXPECT((x.left->collisions>0)==(metres>=60));
        EXPECT(x.frames.size()==2);
    }
    Lab x(phy::Half,0);EXPECT(x.left->negotiated()==100'000'000);
    x.cable->profile.speedMbps=1000;EXPECT(!x.cable->profile.valid());
}
static void mismatch(){
    for(auto mode:{phy::HalfLeft,phy::HalfRight}){
        int half=mode==phy::HalfLeft?0:1,full=1-half;
        for(int delay:{0,500,4500,4619,4620,4621,5000,5300,30000}){
            Lab m(mode);
            auto& slow=*m.cable->end[half];auto& fast=*m.cable->end[full];
            m.send(half,1,1514);m.run(delay);m.send(full,2);m.run();
            bool late=delay+500>=5120;
            EXPECT(slow.collisions==1&&!fast.collisions);
            EXPECT(slow.lateCollisions==unsigned(late)&&!fast.lateCollisions);
            EXPECT(slow.txDrops==unsigned(late)&&slow.retries==unsigned(!late));
            EXPECT(slow.rxErrors==1&&fast.rxErrors==1);
            EXPECT(fast.txFrames==1&&fast.rxFrames==unsigned(!late));
            EXPECT(m.frames.at(0).lost&&m.frames.at(0).dir==unsigned(full));
            EXPECT(m.frames.size()==(late?1u:2u));
            slow.clearCounters(m.e.now());
            EXPECT(!slow.collisions&&!slow.lateCollisions&&!slow.txDrops&&!slow.backoffSlots);
        }
    }
}
static void exhaustion(){
    Lab m(phy::HalfLeft);m.send(0,1,1514);
    // Keep the receiver of the half-duplex end busy on each new attempt.
    // Wait for that end's actual MAC deadline, not an assumed RNG outcome.
    for(unsigned n=1;n<=16;++n){
        m.send(1);m.run(7000);
        EXPECT(m.left->collisions==n);
        if(n<16){
            auto next=std::max(m.cable->busyUntil[0],m.e.now()+Ns(220));
            m.run(next-m.e.now());
        }
    }
    EXPECT(m.left->retries==15&&m.left->txDrops==1&&m.left->excessiveCollisions==1);
    EXPECT(!m.left->lateCollisions&&!m.left->txFrames&&!m.right->rxFrames);
    m.send(0,2);m.run();EXPECT(m.right->rxFrames==1&&m.b.received.at(0).second==2);
}
static void load(){
    for(auto count:{1u,2u,8u,128u,512u}){
        Lab a,b(phy::Half,100,100,false);
        for(auto lab:{&a,&b}){
            lab->cable->profile.queueLimit=count;
            for(unsigned k=0;k<count+10;++k){
                lab->send(0,k,60+size_t(k%41)*23);lab->send(1,k,1514);
            }
            lab->run(500*MS);
            for(auto p:{lab->left,lab->right}){
                EXPECT(p->txFrames+p->retryDrops==count+1);
                EXPECT(p->txDrops==p->retryDrops+9&&p->queuePeak==count);
                EXPECT(!p->rxErrors&&!p->lateCollisions);
            }
            for(auto& q:lab->cable->egress)EXPECT(q.waiting(lab->e.now())==0);
            for(auto p:{&lab->a,&lab->b}){
                int last=-1;for(auto& packet:p->received){
                    EXPECT(int(packet.second)>last);last=int(packet.second);
                }
            }
        }
        EXPECT(a.a.received==b.a.received&&a.b.received==b.b.received);
        EXPECT(a.left->collisions==b.left->collisions);
        for(size_t i=1;i<a.frames.size();++i){
            auto& prev=a.frames[i-1];
            EXPECT(a.frames[i].start>=prev.start+prev.duration+960+(prev.dir==a.frames[i].dir?0:500));
        }
    }
    for(int age:{0,25,550,1000,2500,6000,10000}){
        Lab a;a.send(0,1,1514);a.send(1,1,1514);a.send(0,2);a.run(age);
        a.cable->flush();a.send(1,9);a.run(5*MS);
        EXPECT(a.b.received.empty()&&a.a.received.size()==1&&a.a.received.at(0).second==9);
    }
    for(auto policy:{phy::Red,phy::RedEcn}){
        Lab m;m.cable->profile.queueLimit=32;m.cable->profile.queuePolicy=policy;
        unsigned marks=0;
        m.cable->observe=[&](const FrameSight& s){if(ecn::get6(s.frame->data()+14)==ecn::Ce)++marks;};
        // Give the transmitter time to drain between arrivals. A single
        // burst can fill the FIFO before RED's EWMA starts to respond.
        for(int k=0;k<1024;++k){
            std::vector<uint8_t> v6(46);v6[0]=0x60;v6[6]=59;
            ecn::set6(v6.data(),ecn::Ect0);
            m.a.sendFrame(m.e,*m.left,makeFrame(m.right->mac,m.left->mac,ETH_IPV6,v6));m.run(4000);
        }
        m.run(20*MS);EXPECT(m.left->earlyDrops>0&&m.left->txDrops+m.left->txFrames==1024);
        EXPECT((marks>0)==(policy==phy::RedEcn)&&marks==m.left->ceMarks);
    }
    Lab mixed(phy::Half,0);mixed.right->speed=10'000'000;
    mixed.send(0);mixed.send(1);mixed.run(20*MS);
    EXPECT(mixed.left->negotiated()==10'000'000&&mixed.frames.size()==2);
    EXPECT(mixed.frames.front().duration==57600&&mixed.frames.back().duration==57600);
    Lab cut;cut.send(0,1);cut.run(100);cut.cable->detach(1);cut.run();
    EXPECT(cut.b.received.empty()&&cut.frames.empty());
    Lab zero(phy::Half,100,0);zero.send(0);zero.send(1);zero.run();
    EXPECT(zero.frames.size()==2&&zero.left->collisions&&zero.right->collisions);
}
int main(){
    basics();mismatch();exhaustion();load();
    std::cout<<checks<<" Ethernet duplex checks, "<<failures<<" failures\n";return failures!=0;
}
