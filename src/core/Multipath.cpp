#include "RadioModel.h"

namespace net::rf {
TonePlan tonePlan(const Site& ap){
    const auto& b=ap.band;
    if(!ap.measured||!b.valid())return {};
    if(ap.legacyControl&&b.ghz!=60)return {OfdmMode::Legacy,.3125,1,26};
    if(ap.wifi6||b.ghz==60){
        if(b.width==20)return {OfdmMode::HE,.078125,2,122};
        if(b.width==40)return {OfdmMode::HE,.078125,3,244};
        return {OfdmMode::HE,.078125,3,500,b.width==160?512:0};
    }
    const auto mode=b.ghz==24?OfdmMode::HT:OfdmMode::VHT;
    if(b.width==20)return {mode,.3125,1,28};
    if(b.width==40)return {mode,.3125,2,58};
    return {mode,.3125,2,122,b.width==160?128:0};
}

double subcarrierLevel(const Path& path,double offsetMHz){
    const double omega=2.*pi*.001*offsetMHz; // radians per ns
    std::complex<double> field(std::sqrt(mw(path.directLevel)),0.);
    auto add=[&](const auto& tap){
        field+=std::polar(std::sqrt(mw(tap.dbm)),tap.phase-omega*tap.delay);
    };
    for(const auto& ray:path.echoes)add(ray);
    for(const auto& ray:path.edges)add(ray);
    return dbm(std::norm(field));
}

std::vector<double> subcarrierLevels(const Path& path,const TonePlan& tones){
    if(tones.count()<=0)return {};
    const auto count=static_cast<size_t>(tones.count());
    std::vector<std::complex<double>> field(count,std::sqrt(mw(path.directLevel)));
    auto add=[&](const auto& tap){
        // All offsets in one contiguous run differ by one FFT bin.
        // Restart at every gap to skip DC and bound round-off drift.
        const double slope=-2.*pi*.001*tap.delay;
        const auto rotation=std::polar(1.,slope*tones.stepMHz);
        const auto amplitude=std::sqrt(mw(tap.dbm));
        const int run=tones.last-tones.first+1;
        for(int begin=0;begin<tones.count();begin+=run){
            auto wave=std::polar(amplitude,tap.phase+slope*tones.offsetMHz(begin));
            for(int i=begin;i<begin+run;++i){
                field[i]+=wave;
                wave*=rotation;
            }
        }
    };
    for(const auto& ray:path.echoes)add(ray);
    for(const auto& ray:path.edges)add(ray);
    std::vector<double> levels;
    levels.reserve(count);
    for(const auto& value:field)levels.push_back(dbm(std::norm(value)));
    return levels;
}

namespace {
// Mean cosine of a phase ramp over symmetric, equally powered carriers.
// Evaluate the finite geometric series in constant time, including the
// null tones around DC and the gap between the two 80 MHz segments.
double coherence(const TonePlan& tones,int width,double delayNs){
    if(tones.mode==OfdmMode::Flat)return sinc(pi*width*.001*delayNs);
    double cycles=tones.stepMHz*.001*delayNs;
    if(std::abs(cycles)>.5)cycles-=std::round(cycles);
    const double x=pi*cycles;
    if(std::abs(x)<1.e-14)return 1.;
    // A symmetric run [-k,k] has sum sin((2k+1)x) / sin(x). Subtract
    // the unoccupied center bins using sin(3x) or sin(5x) in closed form.
    const double s=std::sin(x);
    const double u=4.*s*s;
    const double hole=tones.first==1?1.:(tones.first==2?3.-u:5.-u*(5.-u));
    const double value=(std::sin((2*tones.last+1)*x)/s-hole)/(2*(tones.last-tones.first+1));
    return tones.shift?value*std::cos(2*tones.shift*x):value;
}

struct Levels {double point,average,spread;};
Levels integrate(const Path& path,const Site& ap){
    if(path.echoes.empty()&&path.edges.empty())return {path.pointLevel,path.signal,path.spread};
    const auto tones=tonePlan(ap);
    const auto& rx=path.receiver;
    struct Tap {
        double power=0.,delay=0.,phase=0.;
        Point arrival;
        double real=0.,imag=0.;
    };
    std::array<Tap,11> taps;
    size_t n=0;
    taps[n++]={mw(path.directLevel),0,0,unit(rx-ap.at)};
    for(const auto& echo:path.echoes){
        if(n==taps.size())break;
        taps[n++]={mw(echo.dbm),echo.delay,echo.phase,unit(rx-echo.last())};
    }
    for(const auto& edge:path.edges){
        if(n==taps.size())break;
        taps[n++]={mw(edge.dbm),edge.delay,edge.phase,unit(rx-edge.point)};
    }
    // For many paths, form the field once per tap instead of evaluating
    // trigonometric functions for every pair. Preserve legacy rounding.
    const bool fields=ap.measured&&n>=4;
    if(fields){
        for(size_t i=0;i<n;++i){
            auto& tap=taps[i];
            const auto v=std::polar(std::sqrt(tap.power),tap.phase);
            tap.real=v.real();
            tap.imag=v.imag();
        }
    }
    double weight=0,first=0,second=0,spot=0,mean=0;
    const double k=2*pi*ap.band.frequency()*1e6*.03/c0; // Gaussian position sigma 3 cm
    for(size_t i=0;i<n;++i){
        const auto& a=taps[i];
        weight+=a.power;first+=a.power*a.delay;second+=a.power*a.delay*a.delay;
        for(size_t j=0;j<i;++j){
            const auto& b=taps[j];
            const double product=fields?a.real*b.real+a.imag*b.imag
                                       :std::sqrt(a.power*b.power)*std::cos(a.phase-b.phase);
            const double interference=2.*product*coherence(tones,ap.band.width,a.delay-b.delay);
            const Point diff=a.arrival-b.arrival;
            spot+=interference;
            mean+=interference*std::exp(-.5*k*k*dot(diff,diff));
        }
    }
    const double spread=weight>0?std::sqrt(std::max(0.,second/weight-(first/weight)*(first/weight))):0.;
    return {dbm(weight+spot),dbm(weight+mean),spread};
}

// Score both ends symmetrically. This bounds the pair search on a busy floor
// plan without ignoring any partitions when testing a path for obstruction.
struct Mirror {
    const Wall* wall = nullptr;
    double score = 0;
    Point txImage, rxImage;
    Point along;
    double length = 0, fromTx = 0, fromRx = 0;
};

double distance2(const Point& p, const Point& line, double length2) {
    Point delta = p - scaled(line, std::clamp(dot(p,line)/length2, 0., 1.));
    return dot(delta,delta);
}

struct Reflectors {
    std::array<Mirror,8> mirrors{};
    size_t count = 0;

    void consider(const Wall& w, const Point& tx, const Point& rx, size_t limit) {
        const auto line = w.end-w.start;
        const double length2 = dot(line,line);
        if (length2 < 1e-10) return;
        const auto a = tx-w.start, b = rx-w.start;
        auto visibleDistance=[&](Point delta) {
            delta.z=std::max(0.,std::abs(delta.z-elevation(w.storey))-storeyPitch*.5);
            return distance2(delta,line,length2);
        };
        const double score = visibleDistance(a) + visibleDistance(b);
        size_t pos = count;
        while (pos && (score < mirrors[pos-1].score ||
               (score == mirrors[pos-1].score && w.id < mirrors[pos-1].wall->id))) {
            if (pos < limit) mirrors[pos] = mirrors[pos-1];
            --pos;
        }
        if (pos == limit) return;
        const auto length = std::sqrt(length2);
        const auto along = scaled(line,1./length);
        const Point normal{-along.y,along.x};
        const double left = dot(a,normal), right = dot(b,normal);
        mirrors[pos] = {&w, score, tx-scaled(normal,2.*left), rx-scaled(normal,2.*right),
                        along, length, left, right};
        if (count < limit) ++count;
    }
};

// Reflect the source in A, and the receiver in B. On the unfolded path
// both bounces lie on a single line from the source image to the receiver
// image. Check ordering, both finite panels and grazing singularities before
// evaluating any material coefficients.
bool twiceReflected(const Mirror& a, const Mirror& b, Echo& ray) {
    const Point line = b.rxImage-a.txImage;
    const double na = cross(a.along,line);
    const double nb = -cross(b.along,line);
    if (na*a.fromTx<=0 || nb*b.fromRx<=0 ||
        std::abs(a.fromTx)<.01 || std::abs(b.fromRx)<.01) return false;
    const double first = a.fromTx/na, last = b.fromRx/nb;
    const double mid = 1.-first-last;
    if (mid<=0 || mid*std::min(std::abs(na),std::abs(nb))<.01) return false;
    const auto p1 = a.txImage-scaled(line,-first);
    const auto p2 = b.rxImage-scaled(line,last);
    if (!a.wall->covers(p1.z)||!b.wall->covers(p2.z)) return false;
    const auto u = dot(p1-a.wall->start,a.along);
    const auto v = dot(p2-b.wall->start,b.along);
    if (u < -1e-8 || u > a.length+1e-8 || v < -1e-8 || v > b.length+1e-8) return false;
    const auto length = std::sqrt(dot(line,line));
    ray.metres = length*.1;
    ray.firstLeg = first*ray.metres;
    ray.middleLeg = mid*ray.metres;
    ray.point = p1;
    ray.second = p2;
    ray.angle = std::min(1.,std::abs(na)/length);
    ray.secondAngle = std::min(1.,std::abs(nb)/length);
    ray.id = a.wall->id;
    ray.secondId = b.wall->id;
    return true;
}

// A vertical plane and a horizontal plane commute. Mirror TX in the
// wall and RX in the slab. The two intersection fractions on that one
// straight line determine the actual order, even across storeys.
bool mixedReflection(const Mirror& m,const Point& tx,const Point& rx,
                     int slabId,double plane,Echo& ray){
    if(m.fromTx*m.fromRx<=0.||std::min(std::abs(m.fromTx),std::abs(m.fromRx))<.01)return false;
    const double h=tx.z-plane,g=rx.z-plane;
    if(h*g<=0.)return false;
    const double across=m.fromTx+m.fromRx;
    const double wallAt=m.fromTx/across,slabAt=h/(h+g);
    const double gap=std::abs(wallAt-slabAt);
    // A simultaneous hit on the common edge has no finite middle segment.
    if(gap*std::min(std::abs(across),std::abs(h+g))<.01)return false;
    const bool wallFirst=wallAt<slabAt;
    auto image=rx;
    image.z=2.*plane-rx.z;
    const auto unfolded=image-m.txImage;
    auto wall=m.txImage-scaled(unfolded,-wallAt);
    if(!wallFirst)wall.z=2.*plane-wall.z;
    if(!m.wall->covers(wall.z))return false;
    const double along=dot(wall-m.wall->start,m.along);
    if(along< -1.e-8||along>m.length+1.e-8)return false;
    auto slab=wallFirst?m.txImage-scaled(unfolded,-slabAt):tx-scaled(m.rxImage-tx,-slabAt);
    slab.z=plane;
    const double length=std::sqrt(dot(unfolded,unfolded));
    const double wallCos=std::min(1.,std::abs(across)/length);
    const double slabCos=std::min(1.,std::abs(h+g)/length);
    ray.metres=length*.1;
    ray.firstLeg=std::min(wallAt,slabAt)*ray.metres;
    ray.middleLeg=gap*ray.metres;
    ray.id=wallFirst?m.wall->id:slabId;
    ray.secondId=wallFirst?slabId:m.wall->id;
    ray.point=wallFirst?wall:slab;
    ray.second=wallFirst?slab:wall;
    ray.angle=wallFirst?wallCos:slabCos;
    ray.secondAngle=wallFirst?slabCos:wallCos;
    return true;
}

bool samePath(const Echo& a, const Echo& b) {
    const auto samePoint=[](const Point& d){return dot(d,d)<1.e-8;};
    return a.twice()==b.twice()&&samePoint(a.point-b.point)&&(!a.twice()||samePoint(a.second-b.second));
}
// Fold the straight line between the source image in the first slab and
// the receiver image in the other slab. Only meaningful in the same room.
Echo slabPair(const Point& tx,const Point& rx,int first,double z1,double z2){
    const double a=std::abs(tx.z-z1),b=std::abs(rx.z-z2);
    const double pitch=std::abs(z2-z1);
    const double height=a+pitch+b;
    const auto delta=rx-tx;
    const double metres=.1*std::sqrt(delta.x*delta.x+delta.y*delta.y+height*height);
    Echo e;
    e.id=first;
    e.secondId=first==floorEchoId?ceilingEchoId:floorEchoId;
    e.point=tx-scaled(delta,-a/height);
    e.second=rx-scaled(delta,b/height);
    e.point.z=z1;
    e.second.z=z2;
    e.metres=metres;
    e.firstLeg=metres*a/height;
    e.middleLeg=metres*pitch/height;
    e.angle=e.secondAngle=std::min(1.,.1*height/metres);
    return e;
}
} // namespace

void combine(Path& path,const Site& ap){
    const auto levels=integrate(path,ap);
    path.pointLevel=levels.point;
    path.signal=levels.average;
    path.spread=levels.spread;
}

double clientLevel(const Path& path,const Site& ap,ClientMode client){
    const auto link=client.link(ap);
    if(!ap.measured||link.wifi6==ap.wifi6)return path.signal;
    return integrate(path,link).average;
}

Path receive(const Site& ap, const Point& p, const std::vector<Wall>& walls, double floor,
             size_t rays, AngularGrid* grid, bool roomBounces) {
    Path path;
    path.receiver=p;
    path.id=ap.id;path.metres=(p-ap.at).length()/10;
    path.freeLevel=ap.direct(p);
    path.signal=path.pointLevel=path.directLevel=path.freeLevel;
    if(path.freeLevel<floor-20||(!roomBounces&&walls.empty()&&ap.at.z==p.z))return path;
    path.wallLoss=crosses(ap.at,p,ap.band,walls,path.hits,path.throughPhase,-1,1.e10,grid);
    const auto source=storeyAt(ap.at.z),target=storeyAt(p.z);
    const double vertical=std::abs(p.z-ap.at.z)*.1;
    path.slabs=std::abs(target-source);
    if(path.slabs){
        const double cosine=std::min(1.,vertical/path.metres);
        const auto layer=floorSurface(ap.band,cosine);
        path.slabLoss=layer.loss*path.slabs;
        path.wallLoss+=path.slabLoss;
        path.throughPhase+=layer.phase*path.slabs;
        const auto angle=std::acos(cosine)*180./pi;
        for(int lower=std::min(source,target);lower<std::max(source,target);++lower){
            const double fraction=(elevation(lower)+storeyPitch*.5-ap.at.z)/(p.z-ap.at.z);
            // Wall IDs are positive, -k is the slab above floor k.
            path.hits.push_back({fraction,-lower,layer.loss,layer.phase,angle});
        }
        std::sort(path.hits.begin(),path.hits.end(),[](auto& a,auto& b){return a.position<b.position;});
    }
    path.signal=path.pointLevel=path.directLevel=path.freeLevel-path.wallLoss;
    if(ap.measured)diffract(path,ap,p,walls,floor,grid);
    if(!ap.reflections||!rays||path.metres<.02){
        if(!path.edges.empty())combine(path,ap);
        return path;
    }
    // Retain geometrically possible paths in descending potential power.
    // Even in a large plan all walls are still tested as blockers.
    std::vector<Echo> candidates;
    const double cutoff = std::max(floor-20.,path.directLevel-45.);
    const double refLevel = ap.levelAtOneMetre();
    const double slope = ap.slope();
    const auto coefficient = [&](const Wall& w, double cosine) {
        return grid && w.specimen ? grid->lookup(w,ap.band,cosine).reflected
                                  : fresnel(w,ap.band,cosine);
    };
    const auto consider = [&](Echo& e, const Wall* first, const Wall* second) {
        const double level = refLevel-slope*std::log10(std::max(1.,e.metres));
        if (level < cutoff) return;
        // The vertical field is parallel (TM) at a horizontal slab. Keep
        // the complex coefficient, including its phase across Brewster's angle.
        auto r = first ? coefficient(*first,e.angle) : floorSurface(ap.band,e.angle).reflected;
        if (e.twice()) {
            // Parallel slabs have identical coefficients at both bounces.
            if (!first && !second) r *= r;
            else r *= second ? coefficient(*second,e.secondAngle)
                             : floorSurface(ap.band,e.secondAngle).reflected;
        }
        const double power = std::norm(r);
        if (power < 1.e-12) return;
        e.reflectionDb = -dbm(power);
        e.dbm = level-e.reflectionDb;
        if (e.dbm < cutoff) return;
        e.phase = std::arg(r);
        candidates.push_back(e);
    };
    const bool pairs = ap.measured && (walls.size()>1||roomBounces);
    Reflectors shortlist;
    const size_t extra=roomBounces?4+2*std::min<size_t>(8,walls.size()):0;
    candidates.reserve(walls.size()+(pairs?4:0)+extra);
    const double floorZ=elevation(std::min(source,target))-.5*storeyPitch;
    const double ceilingZ=elevation(std::max(source,target))+.5*storeyPitch;
    if (roomBounces) {
        // Image method. The nearest floor below BOTH terminals and ceiling
        // above BOTH terminals are the first-order horizontal reflectors.
        auto horizontal = [&](int id, double z) {
            const double a = ap.at.z-z, b = p.z-z;
            if (a*b<=0.) return;
            const double fraction = a/(a+b);
            Echo e;
            e.id = id;
            e.point = ap.at-scaled(ap.at-p,fraction);
            e.point.z = z;
            e.metres = .1*std::hypot(std::hypot(p.x-ap.at.x,p.y-ap.at.y),a+b);
            e.firstLeg = fraction*e.metres;
            e.angle = std::min(1.,.1*std::abs(a+b)/e.metres);
            consider(e,nullptr,nullptr);
        };
        horizontal(floorEchoId,floorZ);
        horizontal(ceilingEchoId,ceilingZ);
        if(ap.measured&&source==target&&std::min(ap.at.z,p.z)>floorZ&&std::max(ap.at.z,p.z)<ceilingZ){
            auto up=slabPair(ap.at,p,floorEchoId,floorZ,ceilingZ);
            auto down=slabPair(ap.at,p,ceilingEchoId,ceilingZ,floorZ);
            consider(up,nullptr,nullptr);
            consider(down,nullptr,nullptr);
        }
    }
    for (const auto& w : walls) {
        if(w.storey<std::min(source,target)||w.storey>std::max(source,target))continue;
        if (!w.specimen && w.loss(ap.band.ghz)==0) continue;
        if (pairs) shortlist.consider(w,ap.at,p,grid ? 4 : 8);
        Echo e;
        if (specular(ap.at,p,w,e,e.angle)) consider(e,&w,nullptr);
    }
    for (size_t i = 0; i < shortlist.count; ++i) {
        const auto& a = shortlist.mirrors[i];
        if(roomBounces){
            for(int id:{floorEchoId,ceilingEchoId}){
                Echo e;
                if(mixedReflection(a,ap.at,p,id,id==floorEchoId?floorZ:ceilingZ,e))
                    consider(e,e.id==id?nullptr:a.wall,e.secondId==id?nullptr:a.wall);
            }
        }
        for (size_t j = 0; j < shortlist.count; ++j) {
            if (i == j) continue;
            const auto& b = shortlist.mirrors[j];
            Echo e;
            if (twiceReflected(a,b,e)) consider(e,a.wall,b.wall);
        }
    }
    if(candidates.empty()&&path.edges.empty())return path;
    rays=std::min<size_t>(8,rays);
    auto stronger=[](const Echo& a,const Echo& b){
        if (a.dbm != b.dbm) return a.dbm > b.dbm;
        if (a.id != b.id) return a.id < b.id;
        return a.secondId < b.secondId;
    };
    if(grid&&candidates.size()>12){
        std::partial_sort(candidates.begin(),candidates.begin()+12,candidates.end(),stronger);
        candidates.resize(12);
    }else std::sort(candidates.begin(),candidates.end(),stronger);
    std::vector<Hit> scratch;
    for(auto& e:candidates){
        if(path.echoes.size()>=rays&&path.echoes.back().dbm>=e.dbm)break;
        double phase=0;
        double limit=e.dbm-cutoff;
        if(path.echoes.size()>=rays)limit=std::min(limit,e.dbm-path.echoes.back().dbm);
        if(limit<0)continue;
        // Each intervening slab is crossed once. A horizontal reflection
        // uses the unfolded vertical separation, not the direct height gap.
        const bool slabFirst=e.id==floorEchoId||e.id==ceilingEchoId;
        const bool slabLast=e.secondId==floorEchoId||e.secondId==ceilingEchoId;
        if(path.slabs){
            const auto layer=floorSurface(ap.band,slabFirst?e.angle:slabLast?e.secondAngle:vertical/e.metres);
            e.wallLoss=path.slabs*layer.loss;
            if(e.wallLoss>limit+1.e-6)continue;
            phase=path.slabs*layer.phase;
        }
        if(slabFirst&&slabLast){
            // The projected ray crosses each partition once, even where
            // it touches the joint with a floor or ceiling.
            auto from=ap.at,to=p;
            from.z=2.*e.point.z-from.z;
            to.z=2.*e.second.z-to.z;
            e.wallLoss+=crosses(from,to,ap.band,walls,scratch,phase,e.id,limit-e.wallLoss,grid,nullptr,&e);
        }else if(slabFirst||slabLast){
            // One projected segment covers both legs, including a partition
            // crossing exactly at the bounce. Vertical wall incidence is
            // invariant to the sign of the ray's vertical component.
            auto image=slabFirst?ap.at:p;
            image.z=2.*(slabFirst?e.point.z:e.second.z)-image.z;
            const Point& stop=e.twice()?(slabFirst?e.second:e.point):p;
            const int ignore=e.twice()&&slabFirst?e.secondId:e.id;
            e.wallLoss+=crosses(image,stop,ap.band,walls,scratch,phase,ignore,limit-e.wallLoss,grid,nullptr,&e);
            if(e.twice()&&e.wallLoss<=limit+1.e-6)
                e.wallLoss+=crosses(stop,slabFirst?p:ap.at,ap.band,walls,scratch,phase,ignore,limit-e.wallLoss,grid);
        }else{
            e.wallLoss+=crosses(ap.at,e.point,ap.band,walls,scratch,phase,e.id,limit-e.wallLoss,grid);
            if(e.wallLoss>limit+1.e-6)continue;
            // The remaining segments can transmit through either reflector.
            if (e.twice()) {
                e.wallLoss+=crosses(e.point,e.second,ap.band,walls,scratch,phase,e.id,limit-e.wallLoss,grid);
                if(e.wallLoss>limit+1.e-6)continue;
            }
            e.wallLoss+=crosses(e.last(),p,ap.band,walls,scratch,phase,
                                e.twice()?e.secondId:e.id,limit-e.wallLoss,grid);
        }
        if(e.wallLoss>limit+1.e-6)continue;
        e.dbm-=e.wallLoss;
        if(e.dbm<cutoff)continue;
        if(std::any_of(path.echoes.begin(),path.echoes.end(),[&](const Echo& x){return samePath(e,x);}))continue;
        e.delay=std::max(0.,e.metres-path.metres)*1e9/c0;
        e.phase=std::remainder(e.phase-2.*pi*ap.band.frequency()*.001*e.delay+phase-path.throughPhase,2.*pi);
        e.angle=std::acos(e.angle)*180./pi;
        if(e.twice())e.secondAngle=std::acos(e.secondAngle)*180./pi;
        // Allocate only once there is a surviving path. A full list may
        // briefly hold one extra ray while evicting its weakest entry.
        if(path.echoes.empty())path.echoes.reserve(std::min(candidates.size(),rays+1));
        path.echoes.insert(std::lower_bound(path.echoes.begin(),path.echoes.end(),e,stronger),e);
        if(path.echoes.size()>rays)path.echoes.pop_back();
    }
    if(!path.echoes.empty()||!path.edges.empty())combine(path,ap);
    return path;
}

} // namespace net::rf
