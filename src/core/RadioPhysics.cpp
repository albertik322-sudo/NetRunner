#include "RadioModel.h"

// Measured reference panels and receiver levels. All frequency interpolation
// in this file is in dB. The bibliography and limitations live in docs/RADIO.md.
namespace net::rf {
namespace {
struct Row {
    int mhz;
    double db[10];
};
constexpr Row table[] = {
#include "RadioSamples.inc"
};
double normalLoss(int mhz,int column){
    auto end=std::end(table);
    auto it=std::lower_bound(std::begin(table),end,mhz,[](const Row& row,int f){return row.mhz<f;});
    if(it==std::begin(table))return it->db[column];
    if(it==end)return (end-1)->db[column];
    const auto& left=it[-1];
    double k=double(mhz-left.mhz)/(it->mhz-left.mhz);
    return left.db[column]+k*(it->db[column]-left.db[column]);
}
using Complex=std::complex<double>;
struct Fields {Complex transmit,reflect;};
struct Layer {
    int mhz=0;
    Complex eps{};
    double kd=0,transmitScale=1,reflectScale=1;
    // Parallel partitions on a ray often have identical incidence. A bin
    // selects a slot only. Cache hits must exactly match the canonical
    // angle and roughness, independent of which path was traced first.
    struct Incidence { double cosine=-1., roughness=0.; Surface result{}; };
    std::array<Incidence,32> recent;

    // ITU-R P.2040-4, (37a-b), (43a-b), (44). Vertical walls use
    // perpendicular polarisation. For horizontal slabs use parallel (TM).
    Fields evaluate(double cosI,bool parallel=false)const{
        auto q=std::sqrt(eps-(1.-cosI*cosI));
        auto r=parallel?(eps*cosI-q)/(eps*cosI+q):(cosI-q)/(cosI+q);
        auto p=std::exp(Complex(0,-kd)*q);
        auto denom=1.-r*r*p*p;
        return {(1.-r*r)*p/denom,r*(1.-p*p)/denom};
    }
    void calibrate(int index,int frequency){
        mhz=frequency;
        for(auto& slot:recent)slot.cosine=-1.;
        // E10589, Tables 1-2, geometric thickness and fitted dielectric
        // constants / loss tangents. For concrete use P.2040 Table 3.
        static constexpr double mm[]={12.8,2.5,37.7,102.,102.,203.};
        static constexpr double real[]={2.19,6.38,2.58,5.86};
        static constexpr double lossTangent[]={.0111,.026,.20,.116};
        kd=2.*pi*mhz*1.e3*mm[index]/c0;
        eps=index<4?Complex(real[index],-real[index]*lossTangent[index])
                   :permittivity(Material::Concrete,mhz*.001);
        Fields normal=evaluate(1.);
        const auto scale=[&](int column,Complex field){
            return mw(-normalLoss(mhz,column))/std::max(1.e-16,std::norm(field));
        };
        transmitScale=scale(index<4?index*2:index+4,normal.transmit);
        reflectScale=index<4?scale(index*2+1,normal.reflect):1.;
    }
};
} // namespace

static Surface materialResponse(const Wall& wall,const Band& band,double cosI,bool parallel){
    cosI=std::clamp(cosI,0.,1.);
    // Equivalent directions can differ in their last few bits when a ray
    // is split at a reflection. Canonicalize before *both* lookup and
    // calculation. The step in cos(theta) is below 8e-15, not the 1/4096
    // quantization used for the coarse heat map.
    cosI=std::floor(cosI*0x1p47+.5)*0x1p-47;
    if(!wall.specimen)return {double(wall.loss(band.ghz)),0.,fresnel(wall,band,cosI)};
    int mhz=band.frequency();
    double sigma=4.*pi*wall.roughMm*.001*mhz*1.e6*cosI/c0;
    if(wall.material==Material::Metal){
        const auto coherent=std::exp(-.5*sigma*sigma);
        // Good conductor with no openings. Cap through loss at the editor's
        // numerical limit. The reflecting interface still has a finite impedance.
        auto q=std::sqrt(permittivity(Material::Metal,mhz*.001)-(1.-cosI*cosI));
        return {80.,0.,coherent*std::sqrt(1.-mw(-80))*(cosI-q)/(cosI+q)};
    }
    const int index=wall.material==Material::Concrete&&wall.specimen==2
                       ?5:std::clamp(int(wall.material),0,4);
    // Qt's image worker and the event engine must not share mutable lookup state.
    thread_local std::array<Layer,7> cache;
    auto& layer=cache[parallel?6:index];
    if(layer.mhz!=mhz)layer.calibrate(index,mhz);
    auto& hit=layer.recent[unsigned(cosI*16384.)%layer.recent.size()];
    if(hit.cosine==cosI&&hit.roughness==wall.roughMm)return hit.result;
    const auto coherent=std::exp(-.5*sigma*sigma);
    auto f=layer.evaluate(cosI,parallel);
    // Apply the slab's angular response to the measured normal-incidence
    // energy. Independent laboratory T/R curves can slightly exceed unity.
    // Keep transmitted power and bound the specular component by the remainder.
    double t=std::clamp(std::norm(f.transmit)*layer.transmitScale,0.,1.);
    double r=std::min(1.-t,std::norm(f.reflect)*layer.reflectScale);
    double phase=std::remainder(std::arg(f.transmit)+layer.kd*cosI,2.*pi);
    hit={cosI,wall.roughMm,{-dbm(t),phase,std::polar(coherent*std::sqrt(r),std::arg(f.reflect))}};
    return hit.result;
}

Surface surface(const Wall& wall,const Band& band,double cosI){
    return materialResponse(wall,band,cosI,false);
}

Surface floorSurface(const Band& band,double cosI){
    // 203 mm plain concrete, not a reinforced slab or a building-wide
    // empirical floor-loss factor. Normal incidence uses the NIST sample.
    static constexpr Wall slab{0,{},{},0,0,0,Material::Concrete,0,2};
    return materialResponse(slab,band,cosI,true);
}

namespace {
// Typical SISO sensitivity at the RF pin, dBm. NXP IW623 rev. 4 tables
// 36-38, 802.11ax HE LDPC at 20/40/80 MHz. No 160 MHz sample was published.
struct Receiver {
    double low,mid,high;
    double adjacent,alternate;
};
constexpr Receiver receivers[]={
    {-95.25,0.,-65.75,27.,47.25},{-92.50,0.,-63.50,0.,0.},
    {-94.75,-71.,-65.50,27.50,45.},{-92.,-68.75,-63.,27.,44.25},
    {-88.75,-65.75,-59.75,24.50,44.50},
    {-94.50,-70.75,-65.,27.50,44.50},{-91.75,-68.75,-63.,27.,43.50},
    {-88.50,-65.50,-59.,23.50,42.50}
};
const Receiver& receiver(const Band& b){
    int widthIndex=b.width==20?0:b.width==40?1:2;
    return receivers[b.ghz==24?std::min(1,widthIndex):(b.ghz==50?2:5)+widthIndex];
}
// Use the shape of the AWGN capacity curve between reported data points.
// This estimates a margin for the missing MCSs, not an actual firmware policy.
double interpolate(double lower,double upper,int left,int right,int mcs){
    static constexpr double bits[]={.5,1.,1.5,2.,3.,4.,4.5,5.,6.,20./3.,7.5,25./3.};
    if(mcs<=left)return lower;
    if(mcs>=right)return upper;
    auto gap=[](int i){return std::log(std::exp2(bits[i])-1.);};
    return lower+(upper-lower)*(gap(mcs)-gap(left))/(gap(right)-gap(left));
}
} // namespace

double sensitivity(const Band& b,int mcs,bool he){
    const double extra=b.width>80?10.*std::log10(b.width/80.):0.;
    if(!he&&b.ghz==24)
        return b.width==20?interpolate(-94.50,-75.50,0,7,mcs)
                          :interpolate(-91.75,-73.,0,7,mcs);
    if(!he&&b.ghz==50){
        if(b.width==20)return mcs>=8?-73.25:interpolate(-94.75,-77.50,0,7,mcs);
        double low=b.width==40?-91.50:-87.75;
        double middle=b.width==40?-74.75:-71.75;
        double high=b.width==40?-69.00:-66.;
        return extra+(mcs<7?interpolate(low,middle,0,7,mcs):interpolate(middle,high,7,9,mcs));
    }
    const auto& r=receiver(b);
    if(r.mid==0.)return interpolate(r.low,r.high,0,11,mcs);
    return extra+(mcs<=9?interpolate(r.low,r.mid,0,9,mcs):interpolate(r.mid,r.high,9,11,mcs));
}

double adjacentPower(const Band& b,const Band& other){
    if(b.ghz!=other.ghz||b.width!=other.width||b.width>80)return 0.;
    const auto& r=receiver(b);
    if(!r.adjacent)return 0.;
    // An equivalent in-band blocker, calibrated to MCS0 with the wanted
    // signal 3 dB above sensitivity. Use only the tested adjacent spacings.
    double separation=std::abs(b.frequency()-other.frequency());
    double first=b.width;
    if(separation<first||separation>first*2)return 0.;
    double rejection=r.adjacent+(r.alternate-r.adjacent)*(separation/first-1.);
    return (mw(3.)-1.)*mw(b.thermal()+3.-r.low-3.-rejection);
}
} // namespace net::rf
