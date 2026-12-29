#include "RadioProbe.h"
#include <iostream>
using namespace net::rf;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static void storeys(){
    const Point above{0,0,elevation(2)};
    const Point upper{0,0,elevation(3)};
    Wall slab{0,{},{},0,0,0,Material::Concrete,0,2};
    for(auto band:{Band{24,6,20},Band{50,36,20},Band{60,113,20}}){
        Site ap{1,{0,0},band,15,0,true,true,1,800,true};
        const auto transfer=surface(slab,band,1.);
        auto ray=receive(ap,above,{});
        EXPECT(ray.hits.size()==1&&ray.slabs==1&&ray.hits.front().id==-1);
        EXPECT(std::abs(ray.metres-3.)<1e-10);
        EXPECT(std::abs(ray.slabLoss-transfer.loss)<1e-9);
        EXPECT(std::abs(ray.directLevel-(ap.atDistance(3.)-transfer.loss))<1e-8);
        auto two=receive(ap,upper,{});
        EXPECT(two.slabs==2&&two.hits.size()==2);
        EXPECT(std::abs(two.wallLoss-2.*transfer.loss)<1e-8);
        EXPECT(std::abs(two.throughPhase-2.*transfer.phase)<1e-8);
        Site high=ap;high.at=upper;
        auto reverse=receive(high,ap.at,{});
        EXPECT(std::abs(reverse.signal-two.signal)<1e-8);
        EXPECT(reverse.hits.size()==2&&reverse.hits[0].id==-2&&reverse.hits[1].id==-1);
        AngularGrid grid;
        auto tile=receive(high,ap.at,{},-150.,3,&grid);
        EXPECT(std::abs(tile.signal-two.signal)<.01);
    }
    Site tx{1,{0,0},{50,36,20},18,0,true,true,1,800,true};
    const Point end{40,0,elevation(2)};
    Wall left{1,{10,-30},{10,30},3,3,3};
    Wall right{2,{30,-30},{30,30},5,5,5};
    right.storey=2;
    Wall wrong=right;wrong.id=3;wrong.storey=1;
    wrong.db5=22;
    auto angle=receive(tx,end,{left,right,wrong});
    EXPECT(std::abs(angle.metres-5.)<1e-12);
    EXPECT(angle.hits.size()==3&&angle.hits[0].id==1&&angle.hits[1].id==-1&&angle.hits[2].id==2);
    EXPECT(std::abs(angle.wallLoss-angle.slabLoss-8.)<1e-7);
    EXPECT(std::abs(angle.slabLoss-floorSurface(tx.band,.6).loss)<1e-8);
    EXPECT(std::abs(angle.hits.at(0).angle-std::acos(.8)*180./pi)<1e-7);
    EXPECT(std::abs(angle.hits.at(1).angle-std::acos(.6)*180./pi)<1e-7);
    Site rx=tx;rx.at=end;
    auto back=receive(rx,tx.at,{left,right,wrong});
    EXPECT(std::abs(back.signal-angle.signal)<1e-8);
    auto same=receive(rx,above,{left,right,wrong});
    EXPECT(same.hits.size()==1&&same.hits.front().id==2&&same.slabs==0);
    EXPECT(std::abs(same.wallLoss-5.)<1e-9);
    // Both bounce points must lie on the finite wall on the proper floor.
    Wall a{4,{-10,-30},{120,-30},80,80,80,Material::Metal,0,1};
    auto b=a;b.id=5;b.start.y=b.end.y=30;b.storey=2;
    const Point exit{100,0,elevation(2)};
    const auto hall=receive(tx,exit,{a,b});
    int doubles=0;
    for(const auto& ray:hall.echoes)if(ray.twice()){
        ++doubles;
        EXPECT(ray.id==4&&ray.secondId==5);
        EXPECT(std::abs(ray.point.z-7.5)<1e-8);
        EXPECT(std::abs(ray.second.z-22.5)<1e-8);
        EXPECT(std::abs(ray.metres-std::sqrt(253.))<1e-8);
        EXPECT(std::abs(ray.wallLoss-floorSurface(tx.band,3./ray.metres).loss)<1e-8);
    }
    EXPECT(doubles==1);
    auto elevated=tx;elevated.at=above;
    auto ignored=receive(elevated,{100,0,elevation(2)},{a,left});
    EXPECT(ignored.hits.empty()&&ignored.echoes.empty()&&ignored.edges.empty());
}
static void checkSpectrum(const Site& ap,const Path& path){
    const auto plan=tonePlan(ap);
    const auto all=subcarrierLevels(path,plan);
    EXPECT(int(all.size())==plan.count()&&plan.count()>0);
    if(all.empty()||int(all.size())!=plan.count())return;
    double sum=0.,maxError=0.;
    bool ordered=true;
    for(int i=0;i<plan.count();++i){
        const auto f=plan.offsetMHz(i);
        ordered&=std::abs(f)<ap.band.width*.5&&f!=0.&&f==-plan.offsetMHz(plan.count()-1-i);
        if(i>0)ordered&=f>plan.offsetMHz(i-1);
        const auto level=subcarrierLevel(path,f);
        maxError=std::max(maxError,std::abs(all[i]-level));
        sum+=mw(all[i]);
    }
    EXPECT(ordered);
    EXPECT(maxError<1.e-7);
    EXPECT(std::abs(dbm(sum/plan.count())-path.pointLevel)<1.e-7);
}
static void occupiedCarriers(){
    // Independent Sionna RT 2.2.1 Paths.cfr over the data and pilot bins.
    // 15 dBm, isotropic TE, 7 m link, each end 5.3 m from a metal plane.
    // RF coefficients and delays in the reference are single precision.
    struct Case {int ghz,channel,width;bool he;double level;};
    constexpr Case cases[]={
        {24,6,20,false,-39.3745786},{24,6,20,true,-39.41512229},
        {24,6,40,false,-39.86915984},{24,6,40,true,-39.95979145},
        {50,36,20,false,-45.24643089},{50,36,20,true,-45.30060519},
        {50,36,40,false,-47.30892274},{50,36,40,true,-47.32634689},
        {50,36,80,false,-46.91466781},{50,36,80,true,-46.94396438},
        {50,36,160,false,-47.56274976},{50,36,160,true,-47.56470641},
        {60,113,20,true,-53.54164299},{60,113,40,true,-50.45404523},
        {60,113,80,true,-50.40983763},{60,113,160,true,-49.4668079}
    };
    const Wall mirror{1,{-1000,0},{1000,0},80,80,80,Material::Metal,0.,1};
    for(const auto& row:cases){
        const Site ap{1,{0,53},{row.ghz,row.channel,row.width},15.,0.,true,row.he,1,800,true};
        const auto path=receive(ap,{70,53},{mirror});
        EXPECT(path.echoes.size()==1&&path.edges.empty());
        EXPECT(std::abs(path.pointLevel-row.level)<.001);
        const auto plan=tonePlan(ap);
        EXPECT(plan.stepMHz==(row.he?.078125:.3125));
        EXPECT(plan.mode==(row.he?OfdmMode::HE:row.ghz==24?OfdmMode::HT:OfdmMode::VHT));
        const int expected=row.width==20?(row.he?242:56):row.width==40?(row.he?484:114):
                           row.width==80?(row.he?996:242):(row.he?1992:484);
        EXPECT(plan.count()==expected);
        checkSpectrum(ap,path);
        checkSpectrum(ap,receive(ap,{70,53},{}));
        auto legacy=ap;legacy.measured=false;
        const auto old=receive(legacy,{70,53},{mirror});
        EXPECT(tonePlan(legacy).mode==OfdmMode::Flat&&tonePlan(legacy).count()==0);
        EXPECT(subcarrierLevels(old,tonePlan(legacy)).empty());
        const auto& echo=old.echoes.front();
        const auto a=mw(old.directLevel),b=mw(echo.dbm);
        const auto flat=a+b+2.*std::sqrt(a*b)*std::cos(echo.phase)*sinc(pi*row.width*.001*echo.delay);
        EXPECT(std::abs(old.pointLevel-dbm(flat))<1.e-8);
    }
}
static void crowdedCarriers(){
    // At the path limit the fast integral must match enumeration, even
    // across the guard bands of a 160 MHz channel and at delay aliases.
    Site ap{1,{0,20},{50,36,20},15.,0.,true,true,1,800,true};
    for(bool he:{false,true})for(int width:{20,40,80,160}){
        ap.wifi6=he;
        ap.band.width=width;
        Path p;p.directLevel=-47.;p.receiver={80,20};
        const double symbol=he?12800.:3200.;
        for(int i=0;i<8;++i){
            Echo e;
            e.dbm=-51.-i;e.phase=.76*i;e.point={30.,5.*i};
            e.delay=i<4?i*14.37:(i-3)*.5*symbol;
            p.echoes.push_back(e);
        }
        for(int i=0;i<2;++i){
            EdgeRay e;
            e.dbm=-57.;e.phase=1.25-i;e.point={40.,20.*i};
            e.delay=symbol*(1+i)+.0001;
            p.edges.push_back(e);
        }
        combine(p,ap);
        checkSpectrum(ap,p);
    }
}
static void negotiatedCarriers(){
    Site ap{1,{0,20},{50,36,80},15.,0.,true,true,1,800,true};
    Site client=ap;client.wifi6=false;
    const std::vector<Wall> walls={{2,{-80,0},{180,0},80,80,80,Material::Metal,0.,1},
        {4,{40,15},{40,25},80,80,80,Material::Metal,0.,1}};
    const Point target{80,20};
    const std::vector<Site> aps={ap};
    Coordination survey(aps,walls);
    RadioProbe probe(target,aps,walls,survey);
    auto wide=probe.read(0,15.);
    EXPECT(!wide.path.edges.empty()&&!wide.path.echoes.empty());
    checkSpectrum(ap,wide.path);
    const auto old=probe.read(0,15.,{false,1});
    const auto direct=receive(client,target,walls);
    EXPECT(std::abs(old.path.pointLevel-direct.pointLevel)<1.e-9);
    EXPECT(std::abs(old.path.signal-direct.signal)<1.e-9);
    EXPECT(std::abs(old.path.signal-probe.level(0,{false,1}))<1.e-9);
    EXPECT(std::abs(wide.path.signal-probe.level(0,{}))<1.e-9);
    checkSpectrum(client,old.path);
    // A room lesson may opt in to slab reflections without changing the
    // standard station survey, including when a client falls back to VHT.
    RadioProbe room(target,aps,walls,survey,ap.id,true);
    const auto lesson=room.read(0,15.,{false,1});
    const auto reference=receive(client,target,walls,-1.e9,8,nullptr,true);
    EXPECT(reference.echoes.size()>direct.echoes.size());
    EXPECT(std::abs(lesson.path.signal-reference.signal)<1.e-9);
    EXPECT(std::abs(lesson.path.pointLevel-reference.pointLevel)<1.e-9);
    EXPECT(std::abs(probe.read(0,15.,{false,1}).path.signal-direct.signal)<1.e-9);
    // At an integer multiple of the useful OFDM symbol, every bin aligns.
    for(const bool he:{true,false}){
        ap.wifi6=he;ap.band.width=160;
        Path p;p.directLevel=-47.;p.receiver=target;
        Echo e;e.dbm=-51.;e.phase=.75;e.point={30,15};
        for(double shift:{-1.e-7,0.,1.e-7}){
            e.delay=(he?12800.:3200.)+shift;
            p.echoes={e};combine(p,ap);checkSpectrum(ap,p);
            EXPECT(std::abs(p.pointLevel-subcarrierLevel(p,0.))<1.e-8);
        }
    }
    ap.band.width=20;ap.legacyControl=true;
    EXPECT(tonePlan(ap).mode==OfdmMode::Legacy&&tonePlan(ap).count()==52);
    checkSpectrum(ap,receive(ap,target,walls));
    ap.band={60,113,20};
    EXPECT(tonePlan(ap).mode==OfdmMode::HE);
    ap.band={60,230,20};
    EXPECT(tonePlan(ap).count()==0);
}
int main(){
    occupiedCarriers();
    crowdedCarriers();
    negotiatedCarriers();
    storeys();
    {
        Site radio{1,{0,0},{50,36,20},15,0,true,true,1,800,true};
        const Point receiver{100,0};
        std::vector<Wall> corridor{{1,{-40,-30},{170,-30},80,80,80,Material::Metal,0,1},
                                   {2,{-40,30},{170,30},80,80,80,Material::Metal,0,1}};
        const auto result=receive(radio,receiver,corridor);
        // Unfold the 6 m corridor twice. The end moves 12 m laterally.
        const auto length=std::hypot(10.,12.);
        EXPECT(result.echoes.size()==4);
        EXPECT(std::count_if(result.echoes.begin(),result.echoes.end(),[&](const Echo& e){
            return std::abs(e.metres-length)<1e-8;
        })==2);
        Site opposite=radio;opposite.at=receiver;
        auto back=receive(opposite,radio.at,corridor);
        EXPECT(std::abs(back.pointLevel-result.pointLevel)<1e-8);
        EXPECT(std::abs(back.spread-result.spread)<1e-8);
        for(const auto& ray:result.echoes)if(ray.twice()){
            EXPECT(ray.secondId!=ray.id);
            EXPECT(std::abs(ray.point.x-25.)<1e-8&&std::abs(ray.second.x-75.)<1e-8);
            EXPECT(std::abs(ray.point.y+ray.second.y)<1e-8);
            EXPECT(std::abs(ray.firstLeg-length*.25)<1e-8);
            EXPECT(std::abs(ray.middleLeg-length*.5)<1e-8);
            EXPECT(std::abs(ray.angle-std::acos(12./length)*180./pi)<1e-8);
            EXPECT(std::abs(ray.angle-ray.secondAngle)<1e-8);
            EXPECT(std::abs(ray.delay-(length-10.)*1e9/c0)<1e-8);
            const auto r=fresnel(corridor[0],radio.band,12./length);
            EXPECT(std::abs(ray.reflectionDb+2*dbm(std::norm(r)))<1e-8);
            EXPECT(std::abs(std::remainder(ray.phase-2*std::arg(r)+
                         2*pi*radio.band.frequency()*.001*ray.delay,2*pi))<1e-8);
        }
        auto changed=corridor;
        changed.push_back({3,{50,-8},{50,8},5,8,11,Material::Glass});
        auto screened=receive(radio,receiver,changed);
        EXPECT(screened.echoes.size()==4);
        for(const auto& ray:screened.echoes)EXPECT(ray.wallLoss==(ray.twice()?8.:0.));
        changed.back().db5=80;
        // A practical receiver threshold excludes both attenuated paths.
        EXPECT(receive(radio,receiver,changed,-90.).echoes.size()==2);
        changed=corridor;
        changed[0].start.x=40;
        EXPECT(receive(radio,receiver,changed).echoes.size()==3);
        changed[1].start=changed[1].end;
        EXPECT(receive(radio,receiver,changed).echoes.size()==1);
        changed=corridor;
        changed[1].roughMm=4.;
        auto rough=receive(radio,receiver,changed);
        for(const auto& e:rough.echoes)if(e.twice())
            EXPECT(e.reflectionDb>result.echoes.back().reflectionDb+.5);
        auto split=corridor[0];split.id=4;split.end.x=25.;
        changed=corridor;changed[0].start.x=25.;changed.push_back(split);
        EXPECT(receive(radio,receiver,changed).echoes.size()==4);
        EXPECT(receive(radio,receiver,corridor,-130.,2).echoes.size()==2);
        radio.reflections=false;
        EXPECT(receive(radio,receiver,corridor).echoes.empty());
        radio.reflections=true;radio.measured=false;
        EXPECT(receive(radio,receiver,corridor).echoes.size()==2);
    }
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
