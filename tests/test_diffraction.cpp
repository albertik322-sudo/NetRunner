#include "RadioModel.h"
#include <iostream>

using namespace net::rf;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<16)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
static bool near(double a,double b,double tolerance=1.e-6){return std::abs(a-b)<tolerance;}
static Site radio(Band b={24,6,20}){return {1,{0,0},b,15.,.10,true,true,1,800,true};}
static Wall screen(double x,double y,double end=160){return {10,{x,y},{x,end},80,80,80,Material::Metal,0.,1};}

static void transition(){
    // Independent values from scipy.special.erfcx(sqrt(1j*x))/2.
    struct Value {double x,re,im;};
    constexpr Value values[]={
        {0,.5,0},{1e-8,.499960105772,-.0000398892283061},
        {.05,.413201076451,-.0671298505041},{.4,.284934870035,-.113008723858},
        {1,.207794047954,-.115159893777},{2,.152372102628,-.104109469101},
        {3.999999,.107023955651,-.0856229552243},{4,.107023941538,-.0856229479359},
        {5,.0950795296077,-.0790786864254},{12,.0596406481107,-.0549558640868},
        {16,.0512630554493,-.0481894852511},{100,.0200453175203,-.0198459210644},
        {10000,.00199481112261,-.00199461165148}
    };
    for(auto v:values)EXPECT(std::abs(edgeTransition(v.x)-std::complex<double>(v.re,v.im))<1.e-7);
}
static void wedge(){
    // Direct evaluation of all four UTD terms of P.526 (90-101), using
    // complex erfcx and the original angle/cotangent form in Python.
    struct Expected {Band band;double x,d,h,loss,phase;};
    constexpr Expected data[]={
        {{24,6,20},50,100,5,16.527942091,3.125926902},
        {{50,36,20},50,100,5,19.435432040,.178264535},
        {{60,113,20},50,100,5,20.377010461,-1.234929793},
        {{24,6,20},50,150,24,31.189301935,.814595477},
        {{50,36,20},50,150,24,34.460334755,-2.936169457},
        {{60,113,20},50,150,24,35.455704785,-1.031976561},
        {{24,6,20},40,120,-4,13.114610408,1.030862751},
        {{50,36,20},40,120,-4,15.826513273,-.773225067},
        {{60,113,20},40,120,-4,16.725474866,-1.631448377},
        {{24,6,20},50,100,90,61.304937004,-1.384115390}
    };
    for(auto e:data){
        auto ap=radio(e.band);Point rx{e.d,0};
        auto w=screen(e.x,-e.h);
        auto path=receive(ap,rx,{w});
        EXPECT(path.edges.size()>=1);
        if(path.edges.empty())continue;
        auto& ray=path.edges.front();
        EXPECT(ray.side==0&&near(ray.edgeDb,e.loss,.0001));
        EXPECT(near(ray.phase,e.phase,1.e-5));
        EXPECT(near(ray.delay,(ray.metres-path.metres)*1.e9/c0)&&ray.delay>=0.);
        EXPECT(near(path.wallLoss,e.h>0?80.:0.));
        EXPECT(near(ray.dbm,path.freeLevel-e.loss,.0001));
        EXPECT(path.echoes.empty());
        auto other=ap;other.at=rx;
        auto reverse=receive(other,ap.at,{w});
        EXPECT(near(path.pointLevel,reverse.pointLevel));
        std::swap(w.start,w.end);
        auto flipped=receive(ap,rx,{w});
        EXPECT(near(path.signal,flipped.signal));
        EXPECT(near(path.pointLevel,flipped.pointLevel));
    }
}
static void geometry(){
    EXPECT(near(firstFresnelRadius({24,6,20},16),.701475621529));
    EXPECT(near(firstFresnelRadius({50,36,20},16),.481144435245));
    EXPECT(near(firstFresnelRadius({60,113,20},16),.429025530603));
    auto ap=radio();
    Point rx{100,0};
    auto sheet=screen(50,-5,5);
    auto middle=receive(ap,rx,{sheet});
    EXPECT(middle.edges.size()==2&&middle.wallLoss==80.);
    EXPECT(near(middle.edges[0].dbm,middle.edges[1].dbm));
    EXPECT(middle.pointLevel>middle.edges.front().dbm+5.9&&middle.signal>middle.directLevel+65.);
    EXPECT(!receive(ap,{40,70},{sheet}).edges.size());
    auto old=ap;old.measured=false;
    EXPECT(receive(old,rx,{sheet}).edges.empty());
    auto manual=sheet;manual.specimen=0;
    EXPECT(receive(ap,rx,{manual}).edges.empty());
    auto brick=sheet;brick.material=Material::Brick;
    EXPECT(receive(ap,rx,{brick}).edges.empty());
    auto top=sheet,bottom=sheet;top.end.y=0.;bottom.start.y=0.;bottom.id++;
    auto seam=receive(ap,rx,{top,bottom});
    EXPECT(seam.edges.size()==2&&near(seam.signal,middle.signal));
    auto second=screen(65,-5,5);second.id++;
    auto blocked=receive(ap,rx,{sheet,second});
    EXPECT(blocked.edges.empty()&&blocked.wallLoss==160.);
    Wall cover{12,{25,-8},{25,-1},8,10,14,Material::Wood};
    auto partial=receive(ap,rx,{sheet,cover});
    EXPECT(partial.edges.size()==2&&partial.edges[1].wallLoss==8.);
    EXPECT(near(partial.edges[1].dbm,middle.edges[1].dbm-8.));
    ap.reflections=false;
    EXPECT(near(middle.signal,receive(ap,rx,{sheet}).signal));
    ap.power+=12;
    auto loud=receive(ap,rx,{sheet});
    EXPECT(near(loud.signal,middle.signal+12.)&&near(loud.pointLevel,middle.pointLevel+12.));
    for(auto band:{Band{24,6,20},Band{50,36,20},Band{60,113,20}}){
        ap=radio(band);
        auto edge=receive(ap,rx,{screen(50,0)});
        EXPECT(near(edge.freeLevel-edge.signal,6.02,.27)); // Fresnel transition
        double previous=edge.signal;
        for(int i=-350;i<=350;++i){
            auto p=receive(ap,rx,{screen(50,i*.002)});
            EXPECT(std::isfinite(p.signal)&&std::isfinite(p.pointLevel));
            EXPECT(p.signal>p.directLevel-8.&&p.signal<p.freeLevel+3.);
            if(i!=-350)EXPECT(std::abs(p.signal-previous)<.08);
            previous=p.signal;
        }
    }
}
// Zhang et al., "From Fresnel Diffraction Model to Fine-grained Human
// Respiration Sensing with Commodity Wi-Fi Devices", section 2.3 / Fig 4a.
// Match their geometry, not an amplitude fit. The authors described their
// metal plate experiment but only the *theoretical* curve is in the figure.
static void plate(){
    const auto ap=radio({50,48,20});
    const double r=firstFresnelRadius(ap.band,1.);
    EXPECT(ap.band.frequency()==5240&&std::abs(r-.11935)<.0004);
    auto gain=[&](double u){
        const auto w=screen(5,-10.*r*u,10.-10.*r*u);
        const auto p=receive(ap,{10,0},{w});
        return p.pointLevel-p.freeLevel;
    };
    // Small ripples before the first zone, a peak near u=-0.85, then a
    // decline into shadow. The distant edge of the finite plate remains.
    EXPECT(gain(-1.73)>0.&&gain(-1.41)<0.);
    double peak=-2.,level=gain(peak);
    for(int i=-199;i<=200;++i){
        double u=i*.01,db=gain(u);
        if(db>level){level=db;peak=u;}
    }
    EXPECT(std::abs(peak+.85)<.05&&level>0.);
    EXPECT(gain(0.)> -7.&&gain(0.)< -5.);
    EXPECT(gain(.5)<gain(0.)&&gain(1.)<gain(.5)&&gain(2.)<gain(1.));
}
int main(){
    transition();wedge();geometry();plate();
    std::cout<<checks<<" diffraction checks, "<<failures<<" failures\n";
    return failures?1:0;
}
