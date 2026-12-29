#include "AirSpectrum.h"
#include <iostream>
using namespace net;
using namespace net::phy;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(failures<15)std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
struct Room {
    Engine clock;
    std::shared_ptr<unsigned> life=std::make_shared<unsigned>();
    std::shared_ptr<AirSpectrum> floor;
    std::map<int,std::shared_ptr<AirMedium>> cells;
    std::vector<std::pair<int,AirResult>> delivered;
    std::map<int,rf::Site> sites;
    Room(std::vector<rf::Wall> walls={}):floor(std::make_shared<AirSpectrum>(std::move(walls))){}
    void ap(int id,rf::Point spot,double power=15,rf::Band band={50,36,20}){
        rf::Site s{id,spot,band,power,0,false,true,1,800,true};
        sites[id]=s;
        cells[id]=std::make_shared<AirMedium>();
        floor->attach(cells[id],s);
    }
    void client(int id,int k,rf::Point spot,double power=15){
        auto ap=sites[id],tx=ap;tx.id=id*100+k;tx.at=spot;tx.power=power;
        double down=ap.direct(tx.at),up=tx.direct(ap.at),noise=tx.floorDbm();
        auto threshold=tx.threshold();
        floor->station(id,k,{tx,down,up,noise,noise,down-threshold,up-threshold,down-threshold,up-threshold});
    }
    static uint64_t choose(unsigned slots,uint64_t i=0){
        while(AirMedium::draw(i,0)!=slots)++i;
        return i;
    }
    AirMedium::Job data(int id,uint64_t seed,bool up=true,Ns flight=0){
        AirMedium::Job j;j.seed=seed;j.bytes=768;j.duration=120*US;j.ack=44*US;
        j.sifs=16*US;j.difs=34*US;j.propagation=flight;j.ack+=2*flight;
        j.recipients.push_back({life,seed,0,[this,id,flight](const auto& r){
            EXPECT(r.noData||r.start+r.duration+flight==clock.now());delivered.emplace_back(id,r);
        }});
        j.recipients.front().station=up?0:1;j.recipients.front().flight=flight;
        return j;
    }
    void wait(){
        clock.runIdle(100000);
        EXPECT(!clock.pending());
        for(auto& c:cells)EXPECT(c.second->pending()==0);
    }
};
static void chunks(){
    Reception rx;
    rx.level=-60;rx.noise=-96;rx.margin=10.*std::log10(2.);
    rx.start=100*US;rx.end=1100*US;rx.bytes=4096;
    auto baseline=AirFormat::per(rx.bytes,rx.margin);
    auto per=[&](){ForeignSignal f;return rx.evaluate(baseline,f);};
    EXPECT(per()==baseline);
    rx.sources.push_back({42,4201,600*US,1200*US,rf::mw(-96.),false});
    double partial=per();
    EXPECT(std::abs(partial-(1.-std::sqrt(.9*(1.-baseline))))<1.e-10);
    rx.sources[0].start=100*US;
    EXPECT(std::abs(per()-.1)<1.e-10);
    rx.sources.push_back({43,4301,300*US,800*US,rf::mw(-96.),false});
    double three=AirFormat::per(2048,rx.margin-10.*std::log10(3.));
    ForeignSignal stats;
    auto risk=rx.evaluate(baseline,stats);
    EXPECT(std::abs(risk-(1.-std::sqrt(.9)*(1.-three)))<1.e-10);
    EXPECT(stats.time==1000*US&&stats.overlaps==1&&stats.ap==42&&stats.transmitter==4201);
    EXPECT(std::abs(stats.minSinr-(36.-10.*std::log10(3.)))<1.e-8);
    rx.margin=35.;rx.sources.resize(1);
    rx.sources.front().power=rf::mw(-68.);
    EXPECT(per()==1.); // preamble not acquired
    rx.sources.front().start=120*US;
    EXPECT(per()<.001); // same power after preamble lock
    rx.sources.front()={7,701,80*US,160*US,rf::mw(-77.),true};
    stats={};EXPECT(rx.evaluate(baseline,stats)==1.&&stats.locked);
    rx.sources.front().recognizable=false;
    EXPECT(per()<.001);
    rx.sources.front().end=100*US;
    EXPECT(per()==baseline);
}
static void paths(){
    Room r;r.ap(1,{0,0});r.ap(2,{1000,0},-5);r.ap(3,{120,0},14,{60,5,20});
    r.floor->connect();
    EXPECT(r.cells[1]->spectrum&&r.cells[2]->spectrum&&!r.cells[3]->spectrum);
    auto one=r.floor->path(1,0,2,0),two=r.floor->path(2,0,1,0);
    EXPECT(!one.recognized&&two.recognized&&std::abs(two.received-one.received-20.)<.001);
    EXPECT(one.propagation==334&&two.propagation==334);
    EXPECT(!r.floor->path(1,0,3,0).inBand);
    r.floor->send(r.clock,1,0,0,100*US,160*US,false);
    r.floor->send(r.clock,2,0,0,100*US,160*US,false);
    EXPECT(r.floor->available(2,0,4*US+333)==4*US+333);
    EXPECT(r.floor->available(2,0,4*US+334)==160*US+334);
    EXPECT(r.floor->available(1,0,55*US)==55*US);
    EXPECT(r.floor->available(3,0,55*US)==55*US);
    // Two staggered, individually sub-threshold signals reach -61 dBm combined.
    Room p;p.ap(1,{0,0},15,{24,1,20});
    p.ap(2,{100,0},0,{24,3,20});p.ap(3,{-100,0},0,{24,3,20});
    p.floor->connect();
    auto side=p.floor->path(1,0,2,0);
    EXPECT(!side.recognized&&!side.detectable&&std::abs(rf::dbm(side.inBand)-side.received+3.0103)<.001);
    EXPECT(rf::dbm(side.inBand)<-62&&rf::dbm(side.inBand*2)>-62);
    p.floor->send(p.clock,2,0,0,200*US,1000*US,false);
    EXPECT(p.floor->available(1,0,15*US)==15*US);
    p.floor->send(p.clock,3,0,10*US,80*US,500*US,false);
    EXPECT(p.floor->available(1,0,30*US)==90*US+33);
    EXPECT(p.floor->available(1,0,95*US)==95*US);
    Room wide;wide.ap(1,{0,0},15,{50,36,20});wide.ap(2,{90,0},15,{50,44,80});
    wide.floor->connect();
    auto a=wide.floor->path(1,0,2,0);
    EXPECT(a.recognized&&std::abs(rf::dbm(a.inBand)-a.received+6.0206)<.001);
    EXPECT(!wide.floor->path(1,0,2,0,true).recognized);
    auto b=wide.floor->path(2,0,1,0);
    EXPECT(!b.recognized&&b.detectable);
}

static void ack(){
    // The packet reaches its AP; a rival corrupts only the reply at the
    // sender. The retransmission must never deliver a second packet.
    for(int mode=0;mode<5;++mode){
        Room r;r.ap(1,{0,0});r.client(1,1,{100,0});
        r.ap(2,{100,0});r.client(2,1,{110,0});
        r.floor->connect();
        auto a=r.cells[1];
        auto data=r.data(1,Room::choose(0));
        if(mode==2)data.ackLoss=1.;
        if(mode>=3)data.protect({},0);
        if(mode==1||mode==3||mode==4){
            auto t=mode==1?170*US:mode==3?102*US:38*US;
            r.clock.schedule(t,[&](){
                r.floor->send(r.clock,2,0,r.clock.now(),22*US,r.clock.now()+22*US,true);
            });
        }
        EXPECT(a->submit(r.clock,1,std::move(data),3));r.wait();
        EXPECT(r.delivered.size()==1&&!r.delivered.front().second.lost&&!a->drops);
        if(mode==0)EXPECT(!a->ackLoss&&!a->retries&&a->sent==1);
        if(mode==1)EXPECT(a->ackLoss==1&&a->duplicates==1&&a->retries==1&&a->sent==2&&a->foreignLosses==1);
        if(mode==2)EXPECT(a->ackLoss==7&&a->duplicates==6&&a->retries==6&&a->sent==7&&a->unconfirmed==1);
        if(mode>=3){
            EXPECT(a->rtsLost==1&&a->rtsSent==2&&a->ctsSent==(mode==3?2u:1u)&&a->sent==1);
            EXPECT(r.delivered.front().second.requests==2&&r.delivered.front().second.foreign.failures==1);
        }
    }
}
static void group(){
    // A beacon is emitted once. The receiver next to the interferer
    // loses that beacon; the one close to its own AP accepts it.
    Room r;r.ap(1,{0,0});r.client(1,1,{10,0});r.client(1,2,{390,0});
    r.ap(2,{400,0});r.client(2,1,{400,10});r.floor->connect();
    auto beacon=r.data(1,Room::choose(0),false);
    beacon.ack=0;beacon.group=true;beacon.groupId=123;
    auto next=r.data(2,Room::choose(0),false);
    next.ack=0;next.group=true;next.groupId=123;
    next.recipients.front().station=2;
    auto a=r.cells[1];
    EXPECT(a->submit(r.clock,0,std::move(beacon),2)&&a->submit(r.clock,0,std::move(next),2));
    r.clock.schedule(34*US,[&](){r.floor->send(r.clock,2,0,r.clock.now(),120*US,154*US,true);});
    r.wait();
    EXPECT(a->sent==1&&a->groups==1&&!a->retries&&a->drops==1&&r.delivered.size()==2);
    EXPECT(!r.delivered[0].second.lost&&r.delivered[1].second.lost);
    EXPECT(a->foreignOverlaps==2&&a->foreignCaptures==1&&a->foreignLosses==1);
    EXPECT(r.delivered[1].second.foreign.ap==2&&r.delivered[1].second.foreign.transmitter==2);
}
static void concurrent(){
    for(int mode=0;mode<5;++mode){
        Room r;r.ap(1,{0,0});r.client(1,1,{0,10});
        double dx=mode<3?10:400;
        r.ap(2,{dx,0},15,mode==4?rf::Band{50,149,20}:rf::Band{50,36,20});
        r.client(2,1,{dx,10});r.floor->connect();
        auto a=r.cells[1],b=r.cells[2];
        uint64_t x=Room::choose(0),y=Room::choose(mode==0?10:0,x+1);
        while(AirMedium::draw(x,1)==AirMedium::draw(y,1))y=Room::choose(mode==0?10:0,y+1);
        auto first=[&](){EXPECT(a->submit(r.clock,1,r.data(1,x),2));};
        auto second=[&](){EXPECT(b->submit(r.clock,1,r.data(2,y),2));};
        if(mode==2){second();first();}else{first();second();}
        r.wait();EXPECT(r.delivered.size()==2&&!a->drops&&!b->drops);
        if(mode==0){
            EXPECT(a->sent==1&&b->sent==1&&!a->foreignOverlaps&&!b->foreignOverlaps);
            EXPECT(r.delivered[0].second.start==34*US&&r.delivered[1].second.start>=322*US);
            EXPECT(!a->deferred&&b->deferred&&b->externalWait>=190*US);
        }else if(mode==1||mode==2){
            EXPECT(a->retries==1&&b->retries==1&&a->foreignLosses==1&&b->foreignLosses==1);
            EXPECT(r.delivered[0].second.attempt==2&&r.delivered[1].second.attempt==2);
            EXPECT(r.delivered[0].second.foreign.failures==1&&r.delivered[1].second.foreign.failures==1);
        }else{
            EXPECT(a->sent==1&&b->sent==1&&!a->retries&&!b->retries);
            EXPECT(r.delivered[0].second.start==34*US&&r.delivered[1].second.start==34*US);
            EXPECT(bool(a->foreignCaptures)==(mode==3)&&bool(b->foreignCaptures)==(mode==3));
        }
    }
}
static void lastBit(){
    // The last 0.8 us of a wavefront collide at the receiver even though
    // the original transmitter has finished. The earlier nearby receiver
    // has already decoded the multicast and must not be retroactively lost.
    for(bool group:{false,true}){
        Room r;
        r.ap(1,{0,0});r.client(1,1,{3000,0});r.client(1,2,{30,0});
        r.ap(2,{3000,0});r.client(2,1,{3000,10});
        r.floor->connect();
        auto a=r.cells[1];
        auto tx=r.data(1,Room::choose(0),false,1001);
        if(group){tx.ack=0;tx.group=true;tx.groupId=42;}
        EXPECT(a->submit(r.clock,0,std::move(tx),2));
        if(group){
            auto next=r.data(11,Room::choose(0),false,10);
            next.recipients.front().station=2;
            next.ack=0;next.group=true;next.groupId=42;
            EXPECT(a->submit(r.clock,0,std::move(next),2));
        }
        r.clock.schedule(154*US+200,[&](){
            r.floor->send(r.clock,2,0,r.clock.now(),50*US,r.clock.now()+50*US,false);
        });
        r.wait();
        EXPECT(a->foreignOverlaps==1&&a->foreignLosses==1&&a->overlapTime==801);
        if(group){
            EXPECT(a->sent==1&&a->drops==1&&r.delivered.size()==2);
            EXPECT(r.delivered.front().first==11&&!r.delivered.front().second.lost);
            EXPECT(r.delivered.back().first==1&&r.delivered.back().second.lost);
        }else{
            EXPECT(a->sent==2&&a->retries==1&&a->drops==0&&r.delivered.size()==1);
            EXPECT(!r.delivered.front().second.lost&&r.delivered.front().second.foreign.time==801);
        }
    }
}
static void controlErrors(){
    // A weak returning control signal is independent of the forward
    // direction even on an otherwise empty channel.
    for(bool rts:{false,true}){
        Room r;r.ap(1,{0,0});r.client(1,1,{10,0});r.floor->connect();
        auto a=r.cells[1];auto j=r.data(1,Room::choose(2));
        if(rts){j.protect({},0);j.ctsLoss=1.;}
        else j.ackLoss=1.;
        EXPECT(a->submit(r.clock,1,std::move(j),1));r.wait();
        EXPECT(!a->spectrum&&a->retries==6&&r.delivered.size()==1);
        if(rts){
            EXPECT(!a->sent&&a->rtsSent==7&&a->ctsSent==7&&a->rtsLost==7);
            EXPECT(r.delivered.front().second.noData&&r.delivered.front().second.lost);
        }else{
            EXPECT(a->sent==7&&a->ackLoss==7&&a->unconfirmed==1&&a->duplicates==6);
            EXPECT(!r.delivered.front().second.lost);
        }
    }
}
static void offices(){
    // Four nonoverlapping blocks spanning 2.4, 5 and 6 GHz. An idle AP
    // between two others cannot extend a carrier reservation by proxy.
    Room r;
    constexpr int n=24,batch=32;
    const rf::Band bands[]={{24,1,20},{50,36,20},{50,149,20},{60,5,20}};
    for(int id=1;id<=n;++id){
        const double x=120*((id-1)%6),y=160*((id-1)/6);
        r.ap(id,{x,y},12,bands[(id-1)%4]);r.client(id,1,{x+60,y},7);
    }
    r.floor->connect();
    for(int id=1;id<=n;++id){
        auto a=r.cells[id];EXPECT(a->spectrum);
        for(int m=0;m<batch;++m){
            auto j=r.data(id,mix(97*id+m));
            if(m%7==0)j.protect({},0);
            EXPECT(a->submit(r.clock,1,std::move(j),batch));
        }
    }
    r.wait();
    EXPECT(r.delivered.size()==n*batch);
    uint64_t deferred=0,sent=0,lost=0,retries=0;
    for(auto& row:r.cells){
        auto& a=*row.second;
        deferred+=a.deferred;sent+=a.sent;lost+=a.drops;retries+=a.retries;
        EXPECT(a.sent>=batch-a.drops&&a.sent<=batch+a.retries&&a.airtime<r.clock.now()+MS);
    }
    EXPECT(deferred>0&&retries>0&&lost<n*batch/5);
    EXPECT(std::count_if(r.delivered.begin(),r.delivered.end(),[](auto& r){return r.second.lost;})==long(lost));
    std::cout<<n<<" AP, "<<n*batch<<" frames, "<<sent<<" DATA, "<<deferred<<" deferred, "
             <<retries<<" retries, "<<lost<<" lost, "<<r.clock.steps()<<" events\n";
}
static void basicSpectrum(){
    const std::vector<rf::Wall> walls={{2,{-500,0},{500,0},80,80,80,rf::Material::Metal,0.,1}};
    Room r(walls);
    r.ap(1,{0,20},15,{50,36,80});
    r.ap(2,{80,20},15,{50,36,20});
    auto tx=r.sites[1];tx.reflections=true;
    r.floor->attach(r.cells[1],tx);
    r.floor->connect();
    const auto broad=r.floor->path(2,0,1,0,false).received;
    const auto basic=r.floor->path(2,0,1,0,true).received;
    const auto rx=r.sites[2].at;
    EXPECT(std::abs(broad-rf::receive(tx,rx,walls).signal)<1.e-9);
    tx.band.width=20;tx.legacyControl=true;
    EXPECT(std::abs(basic-rf::receive(tx,rx,walls).signal)<1.e-9);
    tx.legacyControl=false;
    EXPECT(std::abs(basic-rf::receive(tx,rx,walls).signal)>1.e-5);
}
int main(){
    basicSpectrum();
    chunks();paths();ack();group();concurrent();lastBit();controlErrors();offices();
    std::cout<<checks<<" shared Wi-Fi checks, "<<failures<<" failures\n";
    return failures?1:0;
}
