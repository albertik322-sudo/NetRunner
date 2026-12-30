#include "RadioProbe.h"
#include <chrono>
#include <random>
#include <iostream>

using namespace net::rf;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<16)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
static bool near(double a,double b,double tolerance=1e-6){return std::abs(a-b)<tolerance;}

static Site access(Band b={24,6,20}){
    return {1,{0,0},b,15.,.10,true,true,1,800,true};
}
static Wall panel(Material material,int sample=1){
    return {10,{50,-90},{50,90},9,13,16,material,0.,sample};
}
static void freeSpace(){
    // Friis free-space loss at ten metres, 0 dBi receiver, 15 dBm EIRP.
    for(const auto& [band,loss]:std::vector<std::pair<Band,double>>{
            {{24,6,20},60.18489},{{50,36,20},66.73438},{{60,5,20},67.97454},
            {{60,113,20},68.72607},{{60,233,20},69.49128}}){
        auto ap=access(band);
        EXPECT(near(ap.atDistance(10),15-loss,.00001));
        EXPECT(near(ap.atDistance(10)-ap.atDistance(20),6.02059991));
        EXPECT(near(ap.atDistance(0),ap.atDistance(1)));
        EXPECT(near(ap.atDistance(ap.radius()/10),ap.threshold()));
        EXPECT(near(band.thermal(),-100.964887));
        EXPECT(near(ap.floorDbm(),-97.964887));
        ap.band.width=40;
        EXPECT(near(ap.floorDbm()-band.thermal()-3,3.0103));
        EXPECT(ap.threshold()>access(band).threshold());
    }
    auto old=access();old.measured=false;
    EXPECT(near(old.radius(),300)&&near(old.atDistance(30),-82));
    EXPECT(near(old.floorDbm(),-94)&&near(old.threshold(),-82));
}

static void planDistances(){
    // 10 plan units per metre. The range is the last two-way link in
    // this particular quiet, perpendicular, single-panel experiment.
    struct Ref {Band band;double clear,brick,concrete;};
    for(auto ref:std::array<Ref,3>{{
            {{24,6,20},3186.07,1830.52,48.11},
            {{50,36,20},1415.08,273.14,5.01},
            {{60,113,20},1093.19,90.93,2.21}}}){
        auto ap=access(ref.band);
        auto diagonal=measure({30,40},{ap},{},1,15).at(0);
        EXPECT(near(diagonal.path.metres,5.0));
        EXPECT(near(diagonal.path.signal,ap.atDistance(5.0)));
        EXPECT(near(measure({3,4},{ap},{},1).at(0).path.metres,.5));
        for(int specimen:{0,1,2}){
            std::vector<Wall> walls;
            if(specimen)walls.push_back({10,{10,-500},{10,500},0,0,0,
                                    specimen==1?Material::Brick:Material::Concrete,0.,specimen});
            const double limit=specimen==2?ref.concrete:specimen?ref.brick:ref.clear;
            for(double offset:{-.05,.05}){
                const double distance=limit+offset;
                auto reading=measure({10*distance,0},{ap},walls,1,15).at(0);
                EXPECT(near(reading.path.metres,distance));
                EXPECT(reading.reachable==(offset<0));
                EXPECT(near(reading.upMargin,reading.downMargin));
            }
        }
    }
}

static void specimens(){
    // Direct table cross-check, E10589 Table 3 at 5.25 GHz. The glass
    // reflection is bounded by the energy remaining after transmission.
    Band five{50,36,160};
    struct Ref {Material material;double t,r;};
    for(auto ref:std::array<Ref,4>{{
           {Material::Drywall,.5149,11.50},{Material::Glass,1.6906,4.90},
           {Material::Wood,6.1253,14.8},{Material::Brick,14.621,8.98}}}){
        auto f=surface(panel(ref.material),five,1.);
        EXPECT(near(f.loss,ref.t,.02));
        EXPECT(near(-dbm(std::norm(f.reflected)),ref.r,.08));
    }
    // Magis E10589, table 2, 12.8 mm drywall: eps'=2.19, tan(delta)=0.0111.
    // Independent TE transfer matrix at 5250 MHz, 60 degrees from normal.
    // Normal incidence alone cannot catch a wrong loss tangent after calibration.
    const auto drywall=panel(Material::Drywall);
    const auto tilted=surface(drywall,five,.5);
    EXPECT(five.frequency()==5250);
    EXPECT(near(tilted.loss-surface(drywall,five,1.).loss,2.43680032));
    EXPECT(near(tilted.phase,-.94652825));
    EXPECT(near(std::arg(tilted.reflected),3.05138231));
    auto slab=panel(Material::Concrete);
    EXPECT(near(surface(slab,{24,6,20},1).loss,18.54,.02)); // interpolated gap
    EXPECT(near(surface(slab,{60,113,20},1).loss,25.,.3)); // Durham WP2 Table 1
    slab.specimen=2;
    EXPECT(near(surface(slab,{60,113,20},1).loss,54.,.3));
    EXPECT(near(surface(slab,{24,6,20},1).loss,36.42,.02));
    EXPECT(near(surface(panel(Material::Brick),{24,6,20},1).loss,4.81,.02));
    EXPECT(near(surface(panel(Material::Brick),{60,113,20},1).loss,21.6,.02));
    for(auto b:{Band{24,1,20},Band{24,13,20},Band{50,36,80},Band{50,161,20},
                Band{60,5,20},Band{60,113,20},Band{60,233,20}}){
        for(int i=0;i<6;++i)for(int deg=0;deg<=90;deg+=2){
            auto wall=panel(Material(i));
            double cosine=std::cos(pi*deg/180.);
            auto s=surface(wall,b,cosine);
            EXPECT(std::isfinite(s.phase)&&std::isfinite(s.loss)&&s.loss>=0);
            EXPECT(mw(-s.loss)+std::norm(s.reflected)<=1.+1e-10);
            wall.roughMm=5;
            auto rough=surface(wall,b,cosine);
            EXPECT(near(rough.loss,s.loss)&&std::norm(rough.reflected)<=std::norm(s.reflected)+1.e-10);
        }
    }
    auto brick=panel(Material::Brick);
    auto a=receive(access(),{100,0},{brick});
    auto oblique=receive(access(),{100,100},{brick});
    EXPECT(a.hits.size()==1&&near(a.hits[0].angle,0.));
    EXPECT(oblique.hits.size()==1&&near(oblique.hits[0].angle,45.));
    EXPECT(!near(a.wallLoss,oblique.wallLoss)&&!near(a.throughPhase,oblique.throughPhase));
    auto half=brick;half.id=11;half.end.y=0;brick.start.y=0;
    EXPECT(near(receive(access(),{100,0},{brick,half}).wallLoss,a.wallLoss));
}
static void reception(){
    EXPECT(near(sensitivity({24,6,20},0),-95.25));
    EXPECT(near(sensitivity({50,36,40},9),-68.75));
    // IW623 rev. 4, table 37. The same 40 MHz VHT MCS 9 row for
    // 2.4 GHz (table 36) has a different sensitivity.
    auto vht=access({50,36,40});vht.wifi6=false;
    EXPECT(near(sensitivity(vht.band,9,false),-69.));
    // At 15 dBm EIRP the 5.19 GHz link crosses -69 dBm between
    // 72 and 75 m. The client can still use MCS 8 at the latter.
    EXPECT(measure({720,0},{vht},{},1).at(0).mcs==9);
    EXPECT(measure({750,0},{vht},{},1).at(0).mcs==8);
    EXPECT(near(sensitivity({60,5,80},11),-59.));
    EXPECT(near(sensitivity({60,5,160},11),-55.9897));
    for(int id:{24,50,60})for(int channel=1;channel<=233;++channel)for(int width:{20,40,80,160}){
        Band b{id,channel,width};if(!b.valid())continue;
        for(int i=1;i<=11;++i)EXPECT(sensitivity(b,i)>sensitivity(b,i-1));
        auto ap=access(b);
        auto client=measure({100,0},{ap},{},1).at(0);
        EXPECT(client.reachable&&client.mcs==11&&client.phy>0&&client.interference==0);
        EXPECT(near(client.floor,client.noise)&&near(client.downMargin,client.upMargin));
        EXPECT(near(client.returnLevel,client.path.signal));
    }
    auto ap=access({60,113,20});
    auto wall=panel(Material::Concrete,2);
    ap.power=32;
    auto oneWay=measure({100,0},{ap},{wall},1,15).at(0);
    EXPECT(oneWay.downMargin>0&&oneWay.upMargin<0&&!oneWay.reachable);
    auto both=measure({100,0},{ap},{wall},1,32).at(0);
    EXPECT(both.upMargin>0&&both.reachable&&both.phy>0);
    EXPECT(near(both.path.signal,oneWay.path.signal));
    EXPECT(near(both.returnLevel-oneWay.returnLevel,17.));
}
static void powerSweep(){
    const Point probe{140,0};
    auto glass=panel(Material::Glass);
    auto metal=panel(Material::Metal);metal.id=11;metal.start={-140,-70};metal.end={230,-70};
    std::vector<Wall> walls{glass,metal};
    for(auto b:{Band{24,6,20},Band{50,36,20},Band{60,113,20}}){
        auto ap=access(b);
        auto quiet=measure(probe,{ap},walls,1).at(0);
        EXPECT(quiet.path.echoes.size()==1&&quiet.path.hits.size()==1);
        for(int p=-5;p<=32;++p){
            ap.power=p;
            auto s=measure(probe,{ap},walls,1).at(0);
            EXPECT(near(s.path.signal-quiet.path.signal,p-15));
            EXPECT(near(s.path.pointLevel-quiet.path.pointLevel,p-15));
            EXPECT(near(s.noise,quiet.noise)&&near(s.upMargin,quiet.upMargin));
            EXPECT(near(s.path.wallLoss,quiet.path.wallLoss)&&near(s.path.spread,quiet.path.spread));
            EXPECT(near(s.path.echoes.at(0).dbm-quiet.path.echoes.at(0).dbm,p-15));
            EXPECT(near(s.path.echoes.at(0).phase,quiet.path.echoes.at(0).phase));
        }
    }
    auto ap=access(),other=access({24,8,20});
    other.id=2;other.at={160,0};other.utilization=.5;other.power=-5;
    auto test=[&](){return measure(probe,{ap,other},{},1).at(0);};
    auto low=test();
    other.power+=10;
    auto high=test();
    EXPECT(near(high.path.signal,low.path.signal)&&near(high.floor,low.floor));
    EXPECT(near(high.interference,10*low.interference,1.e-14));
    EXPECT(near(dbm(high.interference),other.direct(probe)+dbm(.25)));
    EXPECT(high.snr<low.snr-9.9&&high.returnNoise<high.noise);
    EXPECT(low.reachable&&!high.reachable);
    other.power=10;
    auto defer=test();
    EXPECT(defer.reachable&&!defer.interference&&near(defer.airtime,.4));
    EXPECT(defer.neighbors[0].shared);
    other.power=5;
    other.band.channel=6;
    auto shared=test();
    EXPECT(shared.reachable&&!shared.interference&&near(shared.airtime,.4));
    EXPECT(shared.neighbors.size()==1&&shared.neighbors[0].shared);
    other.band.channel=11;
    auto adjacent=test();
    EXPECT(adjacent.interference>0&&adjacent.interference<high.interference/100);
    other.band={50,36,20};
    auto away=test();
    EXPECT(!away.interference&&away.neighbors.empty()&&near(away.floor,away.noise));
    other.band={24,8,20};other.utilization=0;
    EXPECT(!test().interference);
}
static void sensing(){
    auto a=access({50,36,20}),b=access({50,40,40});
    EXPECT(near(ccaGate(b,a),-72.)); // overlapping secondary
    EXPECT(near(ccaGate(a,b),-82.+10*std::log10(2.)));
    b.band.channel=36;
    EXPECT(near(ccaGate(b,a),-82.));
    a.band={24,6,20};b.band={24,8,20};
    EXPECT(near(ccaGate(b,a),-62.+10*std::log10(2.)));
    b.band={24,11,20};
    EXPECT(ccaGate(b,a)>0.);
    a.band={60,5,20};b.band={60,1,160};
    EXPECT(near(ccaGate(a,b),-82.+10*std::log10(8.)));
    EXPECT(near(ccaGate(b,a),-72.));
    b.id=2;b.at={60,0};b.utilization=.60;
    auto c=b;c.at={80,50};c.id=3;c.utilization=.30;
    auto full=measure({15,45},{a,b,c},{},1).front();
    EXPECT(full.reachable&&!full.interference&&near(full.airtime,0.));
    EXPECT(full.mbps>0); // positive serialization rate for the event engine
}
// A dense floor. Compare every client's reading before and after the
// lazy path selection, including multiple band plans and legacy receivers.
static void stations(){
 std::mt19937 gen(37);
 for(auto n:{8,24,64}){
    std::vector<Site> aps;
    std::vector<Wall> walls;
    for(int j=0;j<n;++j){
       Band channel[]={Band{24,6,20},Band{24,11,20},Band{50,36,80},Band{60,113,80},Band{60,9,20},Band{24,1,20},Band{50,116,40},Band{50,149,20}};
       aps.push_back({j+1,{(j%8)*165.+50,(j/8)*140.+50},channel[j%8],15,.06,true,true,2,800,true});
       int i=j*3+100;
       double x=j%8*165,y=j/8*140;
       walls.push_back({i,{x,y},{x+126,y},10,12,16,Material::Brick,0.,1});
       walls.push_back({i+1,{x+130,y},{x+163,y},1,2,3,Material::Glass,0.,1});
       walls.push_back({i+2,{x,y+3},{x,y+136},9,10,16,(j%7==6?Material::Metal:Material::Drywall),0.,1});
    }
    auto elapsed=[](auto t){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();};
    std::vector<Point> clients;
    for(int j=0;j<n*6;++j)clients.push_back(aps[j/6].at-Point{double(int(gen()%60)-28),double(int(gen()%75)-30)});
    std::vector<Sample> readings;
    auto t=std::chrono::steady_clock::now();
    Coordination surveyed(aps,walls);
    for(size_t j=0;j<clients.size();++j){
        auto paths=pathsAt(clients[j],aps,walls);
        readings.push_back(sample(j/6,aps,paths,walls,&surveyed,false,15.));
    }
    auto full=elapsed(t);
    t=std::chrono::steady_clock::now();
    Coordination filtered(aps,walls);
    auto compare=[](const Sample& a,const Sample& b){
        EXPECT(a.reachable==b.reachable&&a.phy==b.phy&&a.mbps==b.mbps);
        EXPECT(a.usedStreams==b.usedStreams&&a.mcs==b.mcs);
        EXPECT(a.path.signal==b.path.signal&&a.path.wallLoss==b.path.wallLoss);
        EXPECT(a.downMargin==b.downMargin&&a.upMargin==b.upMargin);
        EXPECT(a.noise==b.noise&&a.airtime==b.airtime&&a.interference==b.interference);
        EXPECT(a.returnLevel==b.returnLevel&&a.returnNoise==b.returnNoise);
        EXPECT(a.neighbors.size()==b.neighbors.size());
        for(size_t i=0;i<std::min(a.neighbors.size(),b.neighbors.size());++i){
            const auto& x=a.neighbors[i];const auto& y=b.neighbors[i];
            EXPECT(x.id==y.id&&x.shared==y.shared&&x.contribution==y.contribution&&x.dbm==y.dbm);
        }
    };
    for(size_t j=0;j<clients.size();++j){
        RadioProbe probe(clients[j],aps,walls,filtered);
        compare(readings[j],probe.read(j/6,15.,{},false));
    }
    std::cout<<n<<" AP, "<<walls.size()<<" partitions, "<<clients.size()<<" stations, full "<<full<<" ms, selective "<<elapsed(t)<<" ms\n";
    // Changing the selected AP, mode and detail level during a probe
    // must not change its results, even with custom profiles.
    aps[0].measured=false;aps[1].utilization=0.;aps[2].wifi6=false;
    aps[3].band={24,8,20};aps[4].band={50,36,20};
    Coordination scan(aps,walls);
    const auto at=clients[9];
    const auto paths=pathsAt(at,aps,walls);
    RadioProbe probe(at,aps,walls,scan);
    for(size_t i=0;i<8;++i)for(bool details:{false,true}){
        ClientMode mode{i%2==0,i%3==0?1:2};
        compare(sample(i,aps,paths,walls,nullptr,details,8.,mode),probe.read(i,8.,mode,details));
    }
 }
}
int main(){
    freeSpace();planDistances();specimens();reception();powerSweep();sensing();stations();
    std::cout<<checks<<" physical radio checks, "<<failures<<" failures\n";
    return failures?1:0;
}
