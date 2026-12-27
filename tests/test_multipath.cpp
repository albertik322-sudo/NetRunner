#include "RadioModel.h"
#include <iostream>
using namespace net::rf;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
int main(){
    Site ap{1,{-30,40},{24,6,20},15,0};
    Point rx{30,40};
    Wall mirror{8,{-100,0},{100,0},28,36,39,Material::Metal};
    Echo ray;double cosine;
    EXPECT(specular(ap.at,rx,mirror,ray,cosine));
    EXPECT(std::abs(ray.metres-10.)<1e-8);
    EXPECT(std::abs(ray.firstLeg-5.)<1e-8);
    EXPECT(std::abs(cosine-.8)<1e-8);
    EXPECT(std::abs(ray.point.x)+std::abs(ray.point.y)<1e-8);
    EXPECT(!specular(ap.at,{30,-40},mirror,ray,cosine));
    EXPECT(!specular(ap.at,{30,0},mirror,ray,cosine));
    EXPECT(!specular(ap.at,rx,{9,{10,0},{100,0},9,10},ray,cosine));
    auto path=receive(ap,rx,{mirror});
    EXPECT(path.echoes.size()==1&&path.spread>0&&path.wallLoss==0);
    auto echo=path.echoes.at(0);
    EXPECT(std::abs(echo.angle-36.869898)<1.e-5);
    EXPECT(std::abs(echo.delay-13.34256)<.001);
    EXPECT(echo.firstLeg==5&&echo.reflectionDb>0&&echo.reflectionDb<.1);
    auto concrete=mirror;concrete.material=Material::Concrete;
    double normal=std::abs(fresnel(concrete,ap.band,1));
    EXPECT(normal>.39&&normal<.40);
    EXPECT(std::abs(fresnel(concrete,ap.band,.5))>normal);
    auto rough=concrete;rough.roughMm=8;
    EXPECT(std::abs(fresnel(rough,ap.band,1))<normal);
    auto transparent=mirror;transparent.db24=0;
    EXPECT(receive(ap,rx,{transparent}).echoes.empty());
    Wall blocker{4,{-15,9},{-15,28},9,12,16,Material::Brick};
    auto reflected=receive(ap,rx,{mirror,blocker});
    EXPECT(reflected.hits.empty());
    EXPECT(reflected.echoes.size()==1&&reflected.echoes[0].wallLoss==9);
    EXPECT(std::abs(echo.dbm-reflected.echoes[0].dbm-9)<1e-6);
    auto second=blocker;second.start.x=second.end.x=15;second.id=5;
    EXPECT(receive(ap,rx,{second,mirror,blocker}).echoes.at(0).wallLoss==18);
    auto left=mirror;left.end={0,0};auto right=mirror;right.id=9;right.start={0,0};
    EXPECT(receive(ap,rx,{left,right}).echoes.size()==1);
    auto reverse=ap;reverse.at=rx;
    EXPECT(std::abs(receive(reverse,ap.at,{mirror,blocker}).signal-reflected.signal)<1e-9);
    ap.reflections=false;EXPECT(receive(ap,rx,{mirror}).echoes.empty());ap.reflections=true;
    // A metal mirror reverses electric-field phase near normal incidence.
    // Tune excess path length to an integer and a half-integer wavelength.
    double lambda=c0/(ap.band.frequency()*1e6);
    auto sampleAt=[&](double waves){
        auto w=mirror;
        w.start.y=w.end.y=40-5*std::sqrt(std::pow(6+waves*lambda,2)-36);
        return receive(ap,rx,{w});
    };
    auto cancel=sampleAt(5),boost=sampleAt(5.5);
    EXPECT(cancel.pointLevel<cancel.directLevel-7.);
    EXPECT(boost.pointLevel>boost.directLevel+3.);
    EXPECT(cancel.signal>cancel.pointLevel&&boost.signal<boost.pointLevel);
    auto six=ap;six.band={60,5,160};six.wifi6=true;six.streams=2;
    EXPECT((Band{60,1,20}.frequency()==5955));
    EXPECT((Band{60,233,20}.frequency()==7115));
    EXPECT((Band{60,5,80}.frequency()==5985));
    EXPECT((Band{60,33,160}.frequency()==6185));
    EXPECT((Band{50,128,160}.frequency()==5570));
    EXPECT((Band{50,36,160}.frequency()==5250));
    EXPECT(!(Band{60,233,160}.valid()));
    EXPECT(!(Band{60,235,20}.valid()));
    EXPECT(!(Band{50,149,160}.valid()));
    EXPECT(!(Band{60,6,20}.valid()));
    EXPECT((Band{60,1,80}.overlap({60,17,80})==0));
    EXPECT((Band{60,1,80}.overlap({60,9,40})==1));
    EXPECT((Band{60,1,80}.overlap({50,149,80})==0));
    EXPECT((Band{60,5,20}.overlap({24,5,20})==0));
    EXPECT(receive(six,rx,{{1,{0,20},{0,60},12,18,24,Material::Brick}}).wallLoss==24);
    six.power=28;
    auto strongest=measure(six.at,{six},{}).at(0);
    EXPECT(strongest.phy==2402&&strongest.mcs==11);
    six.streams=1;
    EXPECT(measure(six.at,{six},{}).at(0).phy==1201);
    six.guardNs=3200;
    EXPECT(measure(six.at,{six},{}).at(0).phy==1021);
    six.guardNs=800;
    for(auto spec:std::array<std::pair<int,int>,3>{{{20,143},{40,287},{80,600}}}){
        six.band.width=spec.first;auto rate=measure(six.at,{six},{}).at(0).phy;
        EXPECT(rate==spec.second);
    }
    for(int i=1;i<=180;++i){
        auto w=mirror;w.start.x=-111+i*.2;w.end.y=i-90;w.roughMm=i*.02;
        auto y=receive(ap,{35,i*.5},{w,blocker,concrete,second});
        EXPECT(std::isfinite(y.signal)&&std::isfinite(y.pointLevel)&&std::isfinite(y.spread));
        EXPECT(y.echoes.size()<=8&&y.spread>=0);
        for(auto& e:y.echoes)EXPECT(e.metres>=y.metres-1e-6&&e.delay>=0&&e.reflectionDb>=0);
    }
    std::cout<<checks<<" propagation checks, "<<failures<<" failures\n";
    return failures?1:0;
}
