#include "RadioModel.h"

// A vertical, finite metal screen on one floor. The two exposed vertical
// edges can return a field in the geometric shadow. No roof or floor path.
// See docs/RADIO.md for geometry, exclusions and independent reference checks.
namespace net::rf {
using Phasor=std::complex<double>;

// Uniform diffraction transition after removing the cotangent singularity.
// T(x) = erfcx(sqrt(j*x))/2 = (1+j)/2 * exp(j*x) * A(x).
// ITU-R P.526-16, 2.7 (Boersma coefficients) and 6, equations 92-95.
Phasor edgeTransition(double x) {
    constexpr Phasor low[]={
        {1.595769140,-.000000033},{-.000001702,4.255387524},
        {-6.808568854,-.000092810},{-.000576361,-7.780020400},
        {6.920691902,-.009520895},{-.016898657,5.075161298},
        {-3.050485660,-.138341947},{-.075752419,-1.363729124},
        {.850663781,-.403349276},{-.025639041,.702222016},
        {-.150230960,-.216195929},{.034404779,.019547031}
    };
    constexpr Phasor high[]={
        {0.,.199471140},{-.024933975,.000000023},
        {.000003936,-.009351341},{.005770956,.000023006},
        {.000689892,.004851466},{-.009497136,.001903218},
        {.011948809,-.017122914},{-.006748873,.029064067},
        {.000246420,-.027928955},{.002102967,.016497308},
        {-.001217930,-.005598515},{.000233939,.000838386}
    };
    if(x<=0.)return {.5,0.};
    const auto* c=x<4.?low:high;
    double t=x<4.?x*.25:4./x;
    Phasor v=c[11];
    for(int i=10;i>=0;--i)v=v*t+c[i];
    auto tail=Phasor{-.5,-.5}*std::sqrt(t)*v;
    return x<4.?std::polar(.5,x)+tail:tail;
}

namespace {
// A half-plane is a wedge of exterior angle 2*pi. The two UTD terms of
// each pair in (91) have the same a=2*cos^2(beta/2). Combine them before
// evaluation, including the sign change where the direct ray disappears.
// The result is a field relative to the free-space ray without propagation
// phase. The latter is restored by the excess delay in diffract().
Phasor halfPlane(const Band& band,const Wall& wall,const Point& tip,const Point& tangent,
                 const Point& source,const Point& receiver,double s1,double s2,double direct,double sinBeta){
    const auto a=scaled(source-tip,.1/s1);
    const auto b=scaled(receiver-tip,.1/s2);
    // Wedge azimuths are measured in the plane normal to the edge. For
    // the material response below, retain the actual 3-D incidence.
    const auto ca=std::clamp(dot(a,tangent)/sinBeta,-1.,1.);
    const auto cb=std::clamp(dot(b,tangent)/sinBeta,-1.,1.);
    // phi_1 = alpha, phi_2 = 2*pi - gamma for opposite faces.
    const double ua=std::sqrt(.5*(1.+ca)),va=std::sqrt(.5*(1.-ca));
    const double ub=std::sqrt(.5*(1.+cb)),vb=std::sqrt(.5*(1.-cb));
    const double minus=va*vb-ua*ub,plus=-ua*ub-va*vb;
    const double sinPlus=ua*vb-va*ub;
    // Sionna RT Technical Report (157-161). The 1/sin(beta) in the UTD
    // coefficient cancels sqrt(sin^2(beta)) from F, leaving sin^2(beta)
    // in the argument of the regularized transition.
    const double kL=2.*pi*band.frequency()*1.e6/c0*(s1*s2/(s1+s2))*sinBeta*sinBeta;
    // At grazing the geometric ray is considered blocked, so use the
    // shadow-side limit (P.526-16, 102-105), not a 0/0 cotangent.
    auto signedTransition=[&](double cosine){
        return (cosine>1.e-12?1.:-1.)*edgeTransition(2.*kL*cosine*cosine);
    };
    const auto ra=surface(wall,band,std::abs(cross(a,tangent))).reflected;
    const auto rb=surface(wall,band,std::abs(cross(b,tangent))).reflected;
    const auto r=.5*((1.+sinPlus)*ra+(1.-sinPlus)*rb);
    return -direct/(s1+s2)*(signedTransition(minus)+r*signedTransition(plus));
}

bool exposed(const Wall& screen,const Point& tip,const std::vector<Wall>& walls){
    for(auto& w:walls){
        if(w.id==screen.id||w.storey!=screen.storey)continue;
        auto delta=tip-w.start,axis=w.end-w.start;
        if(std::abs(cross(delta,axis))>1.e-5)continue;
        if(dot(delta,axis)>=-1.e-6&&dot(tip-w.end,axis)<=1.e-6)return false;
    }
    return true;
}
} // namespace

void diffract(Path& path,const Site& ap,const Point& p,const std::vector<Wall>& walls,
              double floor,AngularGrid* grid){
    // No single-edge shortcut through a floor slab.
    if(path.metres<1.||storeyAt(p.z)!=storeyAt(ap.at.z))return;
    std::vector<Hit> scratch;
    const double lambda=c0/(ap.band.frequency()*1.e6);
    // Keep at most the two strongest first-order lateral paths. A ray
    // arriving at a shared vertex or crossing another screen is not a
    // first-order route around a free edge.
    auto order=[](const EdgeRay& a,const EdgeRay& b){
        if(a.dbm!=b.dbm)return a.dbm>b.dbm;
        if(a.point.x!=b.point.x)return a.point.x<b.point.x;
        return a.point.y<b.point.y;
    };
    for(auto& w:walls){
        if(!w.specimen||w.material!=Material::Metal||!w.covers(ap.at.z))continue;
        auto vector=w.end-w.start;
        if(cross(vector,ap.at-w.start)*cross(vector,p-w.start)>=0.)continue;
        const auto axis=unit(vector);
        for(int side:{0,1}){
            auto tip=side?w.end:w.start;
            tip.z=ap.at.z;
            double sinBeta=1.;
            if(p.z!=ap.at.z){
                // Fermat point on a vertical edge: both legs make the
                // same angle to it (Keller cone, Sionna RT appendix C).
                const double a=std::hypot(tip.x-ap.at.x,tip.y-ap.at.y);
                const double b=std::hypot(tip.x-p.x,tip.y-p.y);
                if(a+b<=0.)continue;
                const double dz=p.z-ap.at.z;
                tip.z+=dz*(a/(a+b));
                if(!w.covers(tip.z))continue;
                sinBeta=(a+b)/std::hypot(a+b,dz);
            }
            const double s1=(tip-ap.at).length()*.1,s2=(tip-p).length()*.1;
            if(std::min(s1,s2)<lambda)continue;
            const auto coefficient=halfPlane(ap.band,w,tip,side?scaled(axis,-1.):axis,ap.at,p,s1,s2,path.metres,sinBeta);
            double power=std::norm(coefficient);
            if(power<1.e-14)continue;
            double loss=-dbm(power);
            double cutoff=std::max(floor-20.,path.directLevel-45.);
            if(path.edges.size()==2)cutoff=std::max(cutoff,path.edges.back().dbm);
            double budget=path.freeLevel-loss-cutoff;
            if(budget<0.||!exposed(w,tip,walls))continue;
            double shift=0.;bool blockedMetal=false;
            double through=crosses(ap.at,tip,ap.band,walls,scratch,shift,w.id,budget,grid,&blockedMetal);
            if(blockedMetal||through>budget+1.e-6)continue;
            through+=crosses(tip,p,ap.band,walls,scratch,shift,w.id,budget-through,grid,&blockedMetal);
            if(blockedMetal||through>budget+1.e-6)continue;
            EdgeRay ray;
            ray.id=w.id;ray.side=side;ray.point=tip;
            ray.firstLeg=s1;ray.metres=s1+s2;ray.edgeDb=loss;ray.wallLoss=through;
            ray.dbm=path.freeLevel-loss-through;
            ray.delay=std::max(0.,ray.metres-path.metres)*1.e9/c0;
            ray.phase=std::remainder(std::arg(coefficient)+shift-path.throughPhase-
                                     2.*pi*ap.band.frequency()*.001*ray.delay,2.*pi);
            path.edges.insert(std::lower_bound(path.edges.begin(),path.edges.end(),ray,order),ray);
            if(path.edges.size()>2)path.edges.pop_back();
        }
    }
}
} // namespace net::rf
