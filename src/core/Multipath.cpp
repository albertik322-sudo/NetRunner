#include "RadioModel.h"

namespace net::rf {
namespace {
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

bool samePath(const Echo& a, const Echo& b) {
    return a.twice() == b.twice() && (a.point-b.point).length() < 1e-4 &&
           (!a.twice() || (a.second-b.second).length() < 1e-4);
}
} // namespace

Path receive(const Site& ap, const Point& p, const std::vector<Wall>& walls, double floor,
             size_t rays, AngularGrid* grid, bool roomBounces) {
    Path path;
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
        if(!path.edges.empty())combine(path,ap.at,p,ap.band);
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
        if (second) r *= coefficient(*second,e.secondAngle);
        const double power = std::norm(r);
        if (power < 1.e-12) return;
        e.reflectionDb = -dbm(power);
        e.dbm = level-e.reflectionDb;
        if (e.dbm < cutoff) return;
        e.phase = std::arg(r);
        candidates.push_back(e);
    };
    const bool pairs = ap.measured && walls.size() > 1;
    Reflectors shortlist;
    candidates.reserve(walls.size()+(pairs ? 4 : 0)+(roomBounces ? 2 : 0));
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
        horizontal(floorEchoId,elevation(std::min(source,target))-.5*storeyPitch);
        horizontal(ceilingEchoId,elevation(std::max(source,target))+.5*storeyPitch);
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
        const bool horizontal=e.id==floorEchoId||e.id==ceilingEchoId;
        if(path.slabs){
            const auto layer=floorSurface(ap.band,horizontal?e.angle:vertical/e.metres);
            e.wallLoss=path.slabs*layer.loss;
            if(e.wallLoss>limit+1.e-6)continue;
            phase=path.slabs*layer.phase;
        }
        if(horizontal){
            // One projected segment covers both legs, including a partition
            // crossing exactly at the bounce. Vertical wall incidence is
            // invariant to the sign of the ray's vertical component.
            auto image=ap.at;
            image.z=2.*e.point.z-image.z;
            e.wallLoss+=crosses(image,p,ap.band,walls,scratch,phase,e.id,limit-e.wallLoss,grid,nullptr,&e);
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
        path.echoes.insert(std::lower_bound(path.echoes.begin(),path.echoes.end(),e,stronger),e);
        if(path.echoes.size()>rays)path.echoes.pop_back();
    }
    if(!path.echoes.empty()||!path.edges.empty())combine(path,ap.at,p,ap.band);
    return path;
}

} // namespace net::rf
