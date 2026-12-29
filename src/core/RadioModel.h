#pragma once
#include "WifiRate.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>
#include <utility>

// A deterministic indoor planning model. Distances are in
// canvas units (10 per metre). The receiver and the drawing use the same path
// loss, channel frequencies, wall intersections and receiver threshold.
namespace net::rf {
constexpr double c0=299792458.;
constexpr double pi=3.14159265358979323846;
// The storey mid-plane is the default antenna height. Same units as x,y.
constexpr int topStorey=16;
constexpr double storeyPitch=30.;
constexpr double elevation(int level){return (level-1)*storeyPitch;}
inline int storeyAt(double z){return int(std::floor(z/storeyPitch+.5))+1;}
struct Point {
    double x=0,y=0,z=0;
    Point operator-(const Point& p)const{return {x-p.x,y-p.y,z-p.z};}
    double length()const{
        const double planar=std::hypot(x,y);
        return z==0.?planar:std::hypot(planar,z);
    }
};
inline double cross(const Point& a,const Point& b){return a.x*b.y-a.y*b.x;}
enum class Material : uint8_t { Drywall, Glass, Wood, Brick, Concrete, Metal };
struct Wall {
    int id=0;
    Point start,end;
    int db24=0,db5=0;
    int db6=-1;
    Material material=Material::Drywall;
    double roughMm=0;
    int specimen=0; // 0: saved/manual dB, 1: reference specimen, 2: 203 mm concrete
    int storey=1;
    bool covers(double z)const{return std::abs(z-elevation(storey))<storeyPitch*.5-1.e-8;}
    int loss(int band)const{return band==24?db24:band==60&&db6>=0?db6:db5;}
    double planCrossing(const Point& source,const Point& receiver)const{
        auto ray=receiver-source,barrier=end-start;
        double det=cross(ray,barrier);
        if(std::abs(det)<1e-8)return -1;
        double u=cross(start-source,barrier)/det;
        double v=cross(start-source,ray)/det;
        return u>1e-7&&u<1-1e-7&&v>=-1e-7&&v<=1+1e-7?u:-1;
    }
    double crossing(const Point& source,const Point& receiver)const{
        const double t=planCrossing(source,receiver);
        // A ray exactly on a slab boundary passes through the slab once.
        return t>0&&covers(source.z+(receiver.z-source.z)*t)?t:-1;
    }
};
struct Band {
    int ghz=24; // tenths of GHz
    int channel=6;
    int width=20;
    static constexpr int blocks[]={36,52,100,116,132,149};
    int block()const{
        for(auto first:blocks)if(channel>=first&&channel<=first+12&&(channel-first)%4==0)return first;
        return 0;
    }
    bool valid()const{
        if(width!=20&&width!=40&&width!=80&&width!=160)return false;
        if(ghz==60){
            if(channel<1||channel>233||(channel-1)%4!=0)return false;
            int count=width/20;
            return ((channel-1)/(4*count)+1)*count<=59;
        }
        if(width==160)return ghz==50&&block()!=0&&channel<=128;
        if(ghz==24)return channel>=1&&channel<=13&&width<=40;
        return ghz==50&&block()!=0;
    }
    int frequency()const{
        if(ghz==24)return 2407+5*channel+(width==40?(channel<=7?10:-10):0);
        if(ghz==60){
            int count=width/20;
            int first=1+4*count*((channel-1)/(4*count));
            return 5950+5*(first+2*(count-1));
        }
        if(width==160)return channel<=64?5250:5570;
        int start=block();
        if(width==80)return 5000+5*(start+6);
        if(width==40)return 5000+5*(start+(channel>=start+8?10:2));
        return 5000+5*channel;
    }
    double overlap(const Band& other)const{
        int lo=std::max(frequency()-width/2,other.frequency()-other.width/2);
        int hi=std::min(frequency()+width/2,other.frequency()+other.width/2);
        return std::max(hi-lo,0)/double(other.width);
    }
    double threshold()const{return -82+10*std::log10(width/20.);}
    double noise()const{return threshold()-12;}
    double thermal()const{return 10*std::log10(1.380649e-23*290.*width*1e6*1000.);}
};
struct Surface {
    double loss=0;       // transmission loss in dB
    double phase=0;      // extra field phase relative to the air it replaces
    std::complex<double> reflected{};
};
Surface surface(const Wall& wall,const Band& band,double cosI);
Surface floorSurface(const Band& band,double cosI);
double sensitivity(const Band& band,int mcs,bool he=true);
double adjacentPower(const Band& receiver,const Band& neighbor);
struct Site {
    int id=0;
    Point at;
    Band band;
    double power=15; // effective transmit power, dBm
    double utilization=.10; // ambient traffic in the scenario
    bool reflections=true;
    bool wifi6=false;
    int streams=1;
    int guardNs=800;
    bool measured=false;
    bool legacyControl=false; // Transient basic-rate PPDU on the primary 20 MHz.
    static constexpr double exponent=3.2;
    static double powerFromRadius(double radius){return 15+10*exponent*std::log10(radius/300.);}
    double levelAtOneMetre()const{
        if(measured)return power-20*std::log10(4*pi*band.frequency()*1.e6/c0);
        // Reference calibration: -82 dBm at 30 m, 15 dBm, channel 6, 20 MHz.
        return -82+10*exponent*std::log10(30.)+power-15-20*std::log10(band.frequency()/2437.);
    }
    double slope()const{return measured?20.:10.*exponent;}
    double threshold()const{return measured?sensitivity(band,0,wifi6||band.ghz==60):band.threshold();}
    double floorDbm()const{return measured?band.thermal()+3.:band.noise();}
    double coupling(const Band& other)const{
        double shared=band.overlap(other);
        return (shared>0||!measured||!wifi6)?shared:adjacentPower(band,other);
    }
    double radius()const{return 10*std::pow(10,(levelAtOneMetre()-threshold())/slope());}
    double atDistance(double metres)const{return levelAtOneMetre()-slope()*std::log10(std::max(1.,metres));}
    double direct(const Point& p)const{return atDistance((p-at).length()/10);}
};
// Cap the link at the capabilities of the listening station. Access point
// to access point carrier sensing still uses their original radio settings.
struct ClientMode {
    bool wifi6=true;
    int streams=4;
    Site link(Site ap)const{
        ap.streams=std::min(ap.streams,streams);
        if(ap.band.ghz!=60)ap.wifi6=ap.wifi6&&wifi6;
        return ap;
    }
};
#include "Multipath.inc"
struct Interferer {
    int id=0;
    double dbm=-120,overlap=0,duty=0;
    bool shared=false;
    double contribution=0; // mean received in-band power, mW
};
struct Sample {
    Path path;
    double noise=-94,snr=0,airtime=1;
    double floor=-94,interference=0,returnLevel=-160,returnNoise=-94;
    double downMargin=-200,upMargin=-200;
    int phy=0,mbps=0,mcs=-1,usedStreams=1;
    bool reachable=false;
    std::vector<Interferer> neighbors;
};
// Clear-channel assessment on one 20 MHz subchannel. If that raster
// carries a recognizable preamble we use signal detection (-82 primary,
// -72 secondary in VHT/HE). A staggered channel has only energy detection
// at -62 dBm. The argument is the total received power in the sender's BW.
inline double ccaGate(const Site& listener,const Site& sender){
    const Band& rx=listener.band;
    const Band& tx=sender.band;
    const int primary=Band{rx.ghz,rx.channel,20}.frequency();
    double gate=1.e6;
    for(int f=rx.frequency()-rx.width/2+10;f<rx.frequency()+rx.width/2;f+=20){
        int portion=std::min(f+10,tx.frequency()+tx.width/2)-std::max(f-10,tx.frequency()-tx.width/2);
        if(portion<=0)continue;
        bool aligned=(f-tx.frequency()+tx.width/2-10)%20==0;
        double threshold=!aligned?-62.:f==primary?-82.:rx.ghz!=24||listener.wifi6?-72.:-62.;
        gate=std::min(gate,threshold+10*std::log10(double(tx.width)/portion));
    }
    return gate;
}
// Shared plan for clients. Whether the two APs defer to one another and the
// interference seen at each AP are independent of the receiver location.
class Coordination {
    const std::vector<Site>& sites;
    const std::vector<Wall>& walls;
    std::vector<std::vector<int8_t>> known;
    std::vector<double> returnEnergy;
public:
    Coordination(const std::vector<Site>& transmitters,const std::vector<Wall>& barriers)
        :sites(transmitters),walls(barriers),known(sites.size()),returnEnergy(sites.size(),-1.){}
    bool senses(size_t i,size_t j){
        if(i>j)std::swap(i,j);
        const auto& a=sites[i];const auto& b=sites[j];
        bool actual=a.measured&&b.measured;
        if(a.band.ghz!=b.band.ghz||(actual?a.band.overlap(b.band)<=0.:a.band.channel!=b.band.channel))return false;
        auto& row=known[i];
        if(row.empty())row.resize(sites.size()-i);
        auto& flag=row[j-i];
        if(!flag){
            // Preamble detection threshold differs from the sensitivity of
            // the reference chipset. Compare both directions, including walls.
            const double gateA=(actual?ccaGate(b,a):a.band.threshold())-1.e-6;
            const double gateB=(actual?ccaGate(a,b):b.band.threshold())-1.e-6;
            bool both=receive(a,b.at,walls,gateA).signal>=gateA&&
                      receive(b,a.at,walls,gateB).signal>=gateB;
            flag=both?1:-1;
        }
        return flag>0;
    }
    double atAccessPoint(size_t i){
        if(returnEnergy[i]>=0)return returnEnergy[i];
        double sum=0;
        const auto& ap=sites[i];
        for(size_t j=0;j<sites.size();++j){
            if(j==i||sites[j].utilization<=0)continue;
            double coupling=ap.coupling(sites[j].band);
            if(!coupling||senses(i,j))continue;
            sum+=coupling*sites[j].utilization*mw(receive(sites[j],ap.at,walls).signal);
        }
        return returnEnergy[i]=sum;
    }
};
inline std::vector<Path> pathsAt(const Point& receiver,const std::vector<Site>& sites,const std::vector<Wall>& walls,int onlyId=0){
    std::vector<Path> paths;
    paths.reserve(sites.size());
    for(const auto& site:sites)paths.push_back(receive(site,receiver,walls,site.id==onlyId?-1e9:site.measured?-130:-100));
    return paths;
}
inline Sample sample(size_t apIndex,const std::vector<Site>& sites,const std::vector<Path>& paths,
                     const std::vector<Wall>& walls,Coordination* survey=nullptr,bool details=true,
                     double clientPower=15.,ClientMode client={}){
    Sample out;
    if(apIndex>=sites.size()||paths.size()!=sites.size())return out;
    if(!survey){
        Coordination plan(sites,walls);
        return sample(apIndex,sites,paths,walls,&plan,details,clientPower,client);
    }
    const Site ap=client.link(sites[apIndex]);
    out.path=paths[apIndex];
    if(ap.measured&&ap.wifi6!=sites[apIndex].wifi6)combine(out.path,ap);
    out.floor=ap.floorDbm();
    double share=1-ap.utilization;
    for(size_t j=0;j<sites.size();++j){
        if(j==apIndex)continue;
        auto& other=sites[j];
        double coupling=ap.coupling(other.band);
        if(coupling<=0||other.utilization<=0||(!ap.measured&&paths[j].signal<-100.))continue;
        // A coordinated co-channel neighbor uses airtime. Its contribution
        // must not also be subtracted from the signal-to-noise ratio.
        bool shared=survey->senses(apIndex,j);
        double contribution=0;
        if(shared){
            // Leung & Kim, VTC 2003, Eq. 3, class-1 contending cells.
            if(ap.measured)share-=other.utilization;
            else share/=1+other.utilization;
        }else if(paths[j].signal>=-130.){
            contribution=coupling*other.utilization*mw(paths[j].signal);
            out.interference+=contribution;
        }
        if(details)out.neighbors.push_back({other.id,paths[j].signal,ap.band.overlap(other.band),
                                            other.utilization,shared,contribution});
    }
    out.noise=dbm(mw(out.floor)+out.interference);
    out.snr=out.path.signal-out.noise;
    out.airtime=std::clamp(share,ap.measured?0.:.04,1.);
    // The handheld's effective power is independent of AP power. Its reply
    // sees the reciprocal path but interference at the *AP*, not at the client.
    out.returnLevel=out.path.signal+clientPower-ap.power;
    out.returnNoise=ap.measured?dbm(mw(out.floor)+survey->atAccessPoint(apIndex)):out.floor;
    double cleanDown=out.path.signal-(out.noise-out.floor);
    double cleanUp=out.returnLevel-(out.returnNoise-out.floor);
    double minimum=ap.threshold();
    out.downMargin=ap.measured?cleanDown-minimum:std::min(out.path.signal-minimum,out.snr-7.);
    out.upMargin=ap.measured?cleanUp-minimum:out.downMargin;
    out.reachable=std::min(out.downMargin,out.upMargin)>=-1e-6;
    if(!out.reachable)return out;
    // In the measured mode choose a symmetric link rate that works in both
    // directions. Preserve the saved 1.x calibration for historical labs.
    static constexpr int thresholds[]={7,10,13,16,19,23,26,29,33,36,39,42};
    double available=std::min(cleanDown,cleanUp);
    if(ap.wifi6||ap.band.ghz==60){
        for(int streams=1;streams<=std::clamp(ap.streams,1,4);++streams){
            int step=0;
            if(ap.measured){
                // Equal allocation of total EIRP over independent spatial streams.
                double perStream=available-10.*std::log10(double(streams));
                if(perStream<minimum-1e-6)break;
                while(step<11&&perStream>=sensitivity(ap.band,step+1)-1e-6)++step;
            }else while(step<11&&out.snr>=thresholds[step+1])++step;
            int phy=int(std::lround(net::phy::rateMbps(true,ap.band.width,streams,step,ap.guardNs)));
            if(phy>out.phy){out.mcs=step;out.phy=phy;out.usedStreams=streams;}
        }
        out.mbps=std::max(1,int(std::lround(out.phy*out.airtime)));
        return out;
    }
    int step=0;
    int last=ap.band.ghz==24?7:ap.band.width==20?8:9;
    while(step<last&&(ap.measured?available>=sensitivity(ap.band,step+1,false)-1e-6:
                              out.snr>=thresholds[step+1]))++step;
    out.mcs=step;
    out.phy=int(std::lround(net::phy::rateMbps(false,ap.band.width,1,step,800)));
    out.mbps=std::max(1,int(std::round(out.phy*out.airtime)));
    return out;
}
inline std::vector<Sample> measure(const Point& receiver,const std::vector<Site>& sites,const std::vector<Wall>& walls,int onlyId=0,double clientPower=15.,ClientMode client={}){
    auto paths=pathsAt(receiver,sites,walls,onlyId);
    Coordination survey(sites,walls);
    std::vector<Sample> values;
    for(size_t i=0;i<sites.size();++i)if(onlyId?sites[i].id==onlyId:paths[i].signal>=-100)
        values.push_back(sample(i,sites,paths,walls,&survey,true,clientPower,client));
    return values;
}
} // namespace net::rf

