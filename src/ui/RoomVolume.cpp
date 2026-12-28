#include "RoomVolume.h"
#include "RadioModel.h"
#include <algorithm>
#include <cmath>
#include <complex>

namespace room {
namespace {
using namespace net::rf;
using Voltage=std::complex<double>;

// Cap the work in nodes, not just texture bytes. Each retained reflected
// path must also test its legs against the partitions it can cross.
void sizeGrid(Volume& v,QRectF bounds,const Site& ap,const std::vector<Wall>& walls,int sources){
    // Full-length partitions are likelier to intersect multiple legs than
    // short panels. This empirical render budget never changes the ray model.
    double span=0.;
    for(const auto& wall:walls){
        const auto d=wall.end-wall.start;
        span+=std::min(1.,std::hypot(d.x/bounds.width(),d.y/bounds.height()));
    }
    const double n=walls.size();
    const double cost=1.+.15*n+.0003*n*n+.0017*span*span;
    const int nodes=int(100000./(cost*(.25+.75*sources)));
    v.nz=nodes>=50000?11:nodes>=10000?9:7;
    const int area=std::max(25,nodes/v.nz);
    // Target 12 samples per displayed wavelength. Odd counts keep the
    // midplane exactly at antenna height even under a reduced budget.
    constexpr int maxSide=185; // 185*11 rows fit a 2048-high texture
    const double spacing=10.*40.*c0/(12.e6*ap.band.frequency());
    const auto goal=[](double n){return std::max(17.,std::ceil(n)+1.);};
    const double x=goal(bounds.width()/spacing),y=goal(bounds.height()/spacing);
    const auto odd=[maxSide](double n){return (std::clamp(int(n),5,maxSide)-1)|1;};
    v.nx=odd(std::min({x,std::sqrt(area*x/y),area/5.}));
    v.ny=odd(std::min(y,double(area/v.nx)));
}

unsigned char quantize(double db){
    return static_cast<unsigned char>(std::lround(1.5*std::clamp(db+140.,0.,170.)));
}

unsigned char pulseLength(double excess){
    // Reserve zero for no arrival. Suppress longer detours instead of
    // clipping them to a false front at the last representable distance.
    if(!(excess<=255.75))return 0;
    return static_cast<unsigned char>(1+std::lround((254./10.)*std::log2(1.+4.*std::max(0.,excess))));
}

// Like echoesAt() in roomfield.frag, each node contributes to the cells
// on either side. Use the farthest corner of this support for the direct
// flight time, including at the boundary of the texture.
double farSquared(double delta,double step,int index,int count){
    const double low=index?delta-step:delta;
    const double high=index+1<count?delta+step:delta;
    return std::max(low*low,high*high);
}

void trackPulse(Volume& v,const Path& path,double farMetres,
                const unsigned char* levels,const unsigned char* pulses){
    // Match the shader's smoothstep cutoffs on the transmitted byte values.
    if(levels[1]>quantize(-102.))v.pulseReach=std::max(v.pulseReach,farMetres);
    auto arrival=[&](double& reach,int code,int strength,const auto& rays,size_t rank){
        if(!code||strength<=quantize(-112.))return;
        const double decoded=.25*(std::exp2((code-1)*10./254.)-1.);
        reach=std::max({reach,rays[rank].metres,farMetres+decoded});
    };
    arrival(v.echoReach,pulses[0],levels[2],path.echoes,0);
    arrival(v.echoReach,pulses[1],pulses[3],path.echoes,1);
    arrival(v.pulseReach,pulses[2],levels[3],path.edges,0);
}

void writeSample(const Path& path,double omega,unsigned char* wave,unsigned char* levels,unsigned char* pulses){
    const double echo=path.echoes.empty()?-160.:path.echoes.front().dbm;
    const double edge=path.edges.empty()?-160.:path.edges.front().dbm;
    levels[0]=quantize(path.signal);
    levels[1]=quantize(path.directLevel);
    levels[2]=quantize(echo);
    levels[3]=quantize(edge);
    // receive() already ranks the rays by power. Keep that order even
    // when the second echo arrives earlier than the first.
    pulses[0]=path.echoes.empty()?0:pulseLength(path.echoes[0].metres-path.metres);
    pulses[1]=path.echoes.size()<2?0:pulseLength(path.echoes[1].metres-path.metres);
    pulses[2]=path.edges.empty()?0:pulseLength(path.edges[0].metres-path.metres);
    pulses[3]=pulses[1]?quantize(path.echoes[1].dbm):0;

    // Divide voltages by the strongest physical tap before summing. The
    // shader restores the common direct path phase analytically, leaving
    // only material phase and the magnified excess length in the texture.
    double peak=path.directLevel;
    if(!path.echoes.empty())peak=std::max(peak,echo);
    if(!path.edges.empty())peak=std::max(peak,edge);
    auto phasor=[&](double db,double phase){
        return std::polar(std::pow(10.,.05*(db-peak)),phase-path.throughPhase);
    };
    auto tap=[&](const auto& ray){
        // receive() already subtracted omega * delay from the material phase.
        return phasor(ray.dbm,-ray.phase-(1.-1./40.)*omega*ray.delay);
    };
    Voltage base=phasor(path.directLevel,0.);
    for(const auto& ray:path.edges)base+=tap(ray);
    Voltage total=base;
    for(const auto& ray:path.echoes)total+=tap(ray);
    // One soft limiter preserves the relative amplitude and the nulls when
    // switching between the two views. Absolute power lives in levels.
    const double gain=127./std::sqrt(.25+std::max(std::norm(total),std::norm(base)));
    auto encode=[&](double v){return static_cast<unsigned char>(std::lround(128.+gain*v));};
    wave[0]=encode(total.real());wave[1]=encode(total.imag());
    wave[2]=encode(base.real());wave[3]=encode(base.imag());
}
} // namespace

Volume buildVolume(const Site& ap,const std::vector<Wall>& walls,QRectF bounds,int storey,
                   bool roomBounces,const std::atomic_bool* cancel,int activeSources){
    auto stopped=[cancel](){return cancel&&cancel->load(std::memory_order_relaxed);};
    auto valid=[](const Point& p){
        return std::abs(p.x)<=1.e6&&std::abs(p.y)<=1.e6&&std::abs(p.z)<=1.e6;
    };
    if(stopped()||storey<1||storey>topStorey||activeSources<1||walls.size()>256||
       !(bounds.width()>0.&&bounds.height()>0.)||!valid({bounds.left(),bounds.top()})||
       !valid({bounds.right(),bounds.bottom()})||!valid(ap.at)||!(std::abs(ap.power)<=200.)||
       storeyAt(ap.at.z)<1||storeyAt(ap.at.z)>topStorey||!ap.band.valid())return {};
    // Neither a vertical mirror nor the first-order floor/ceiling path
    // leaves the interval of storeys occupied by the two endpoints.
    const int source=storeyAt(ap.at.z);
    std::vector<Wall> panels;
    panels.reserve(walls.size());
    for(const auto& w:walls){
        if(stopped()||!valid(w.start)||!valid(w.end)||w.storey<1||w.storey>topStorey||
           !(w.roughMm>=0.&&w.roughMm<=30.)||w.material>Material::Metal||
           w.db24<0||w.db24>80||w.db5<0||w.db5>80||w.db6< -1||w.db6>80)return {};
        if(w.storey>=std::min(source,storey)&&w.storey<=std::max(source,storey))panels.push_back(w);
    }

    Volume v;
    sizeGrid(v,bounds,ap,panels,activeSources);
    const int bytes=4*v.nx*v.ny*v.nz;
    v.wave=QByteArray(bytes,Qt::Uninitialized);
    v.levels=QByteArray(bytes,Qt::Uninitialized);
    v.pulses=QByteArray(bytes,Qt::Uninitialized);
    auto* wave=reinterpret_cast<unsigned char*>(v.wave.data());
    auto* levels=reinterpret_cast<unsigned char*>(v.levels.data());
    auto* pulses=reinterpret_cast<unsigned char*>(v.pulses.data());
    const double omega=2.*pi*ap.band.frequency()*.001; // radians per ns
    const double dx=bounds.width()/(v.nx-1),dy=bounds.height()/(v.ny-1),dz=28./(v.nz-1);
    for(int iz=0;iz<v.nz;++iz){
        const double z=elevation(storey)+28.*iz/(v.nz-1)-14.;
        const double farZ=farSquared(z-ap.at.z,dz,iz,v.nz);
        for(int iy=0;iy<v.ny;++iy){
            const double y=bounds.top()+bounds.height()*iy/(v.ny-1);
            const double farYZ=farZ+farSquared(y-ap.at.y,dy,iy,v.ny);
            for(int ix=0;ix<v.nx;++ix){
                if(stopped())return {};
                const double x=bounds.left()+bounds.width()*ix/(v.nx-1);
                const auto path=receive(ap,{x,y,z},panels,-1.e9,8,nullptr,roomBounces);
                writeSample(path,omega,wave,levels,pulses);
                const double farMetres=std::sqrt(farYZ+farSquared(x-ap.at.x,dx,ix,v.nx))*.1;
                trackPulse(v,path,farMetres,levels,pulses);
                wave+=4;levels+=4;pulses+=4;
            }
        }
    }
    return stopped()?Volume{}:v;
}
} // namespace room
