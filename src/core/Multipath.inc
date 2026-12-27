// Geometric optics in the horizontal plane, vertically polarized antennas.
// Angles are measured from the surface normal. 10 drawing units = 1 m.
struct Hit { double position; int id; double loss,phase,angle; };
struct Echo {
    int id=0;
    Point point;
    double metres=0, angle=0, dbm=-160, delay=0, reflectionDb=0;
    double firstLeg=0, phase=0;
    double wallLoss=0;
};
struct EdgeRay {
    int id=0,side=0;
    Point point;
    double metres=0,firstLeg=0,delay=0,phase=0;
    double dbm=-160,edgeDb=0,wallLoss=0;
};
struct Path {
    int id=0;
    double metres=0,signal=-120,freeLevel=-120;
    double wallLoss=0;
    std::vector<Hit> hits;
    double throughPhase=0;
    double directLevel=-120,pointLevel=-120,spread=0;
    std::vector<Echo> echoes;
    std::vector<EdgeRay> edges;
};
inline double dot(Point a,Point b){return a.x*b.x+a.y*b.y;}
inline Point scaled(Point a,double k){return {a.x*k,a.y*k};}
inline Point unit(Point p){return scaled(p,1/std::max(p.length(),1e-10));}
inline double sinc(double x){return std::abs(x)<1.e-6?1.:std::sin(x)/x;}
inline double mw(double dbm){return std::pow(10.,dbm*.1);}
inline double dbm(double power){return 10.*std::log10(std::max(1e-16,power));}
// Optional lookup for a low-resolution display tile. Each table belongs to
// one transmitter frequency in a single render pass. Never used by a meter
// or a simulated station. Quantization is in cos(theta), step 1/4096.
struct AngularGrid {
    std::array<std::vector<Surface>,7> byPanel;
    int frequency=0;
    Surface lookup(const Wall& wall,const Band& band,double cosine){
        if(!wall.specimen)return surface(wall,band,cosine);
        if(frequency!=band.frequency()){
            for(auto& cache:byPanel)cache.clear();
            frequency=band.frequency();
        }
        auto& table=byPanel[wall.specimen==2&&wall.material==Material::Concrete?6:int(wall.material)];
        if(table.empty())table.resize(4097,Surface{-1.,0.,{}});
        auto bin=std::clamp(int(std::lround(4096.*cosine)),0,4096);
        if(table[bin].loss<0){
            auto smooth=wall;smooth.roughMm=0.;
            table[bin]=surface(smooth,band,bin/4096.);
        }
        auto value=table[bin];
        if(wall.roughMm>0.){
            double sigma=4.*pi*wall.roughMm*.001*frequency*1.e6*cosine/c0;
            value.reflected*=std::exp(-.5*sigma*sigma);
        }
        return value;
    }
};
inline double crosses(Point from,Point to,const Band& band,const std::vector<Wall>& walls,
                      std::vector<Hit>& hits,double& phase,int ignore=-1,
                      double budget=1.e10,AngularGrid* grid=nullptr,bool* blockedMetal=nullptr){
    hits.clear();
    auto direction=unit(to-from);
    double minT=2.,maxT=-1.,bound=0.;
    for(const auto& w:walls){
        if(w.id==ignore)continue;
        double t=w.crossing(from,to);
        if(t<=0)continue;
        if(blockedMetal&&w.specimen&&w.material==Material::Metal)*blockedMetal=true;
        double cosine=std::min(1.,std::abs(cross(unit(w.end-w.start),direction)));
        auto layer=w.specimen?(grid?grid->lookup(w,band,cosine):surface(w,band,cosine))
                             :Surface{double(w.loss(band.ghz)),0,{}};
        // A conservative bound. Only count hits outside the current interval,
        // so shared wall vertices cannot be counted twice. A discarded echo
        // cannot reach the noise floor or displace a stronger retained ray.
        if(t<minT-1.e-6||t>maxT+1.e-6){
            bound+=layer.loss;
            if(bound>budget+1.e-6)return bound;
            minT=std::min(minT,t);maxT=std::max(maxT,t);
        }
        hits.push_back({t,w.id,layer.loss,layer.phase,std::acos(cosine)*180./pi});
    }
    // Count a vertex shared by two partitions only once.
    if(hits.size()>1)std::sort(hits.begin(),hits.end(),[](auto& a,auto& b){
        return a.position==b.position?a.loss>b.loss:a.position<b.position;
    });
    size_t n=0;
    for(auto h:hits){
        if(n&&std::abs(hits[n-1].position-h.position)<1e-6){
            if(hits[n-1].loss<h.loss)hits[n-1]=h;
        }else hits[n++]=h;
    }
    hits.resize(n);
    double total=0;for(auto& h:hits){total+=h.loss;phase+=h.phase;}
    return total;
}
// ITU-R P.2040-4 table 3. Frequency is in GHz for conductivity.
inline std::complex<double> permittivity(Material material,double ghz){
    struct Params {double a,c,d;};
    static constexpr Params media[]={{2.73,.0085,.9395},{6.31,.0036,1.3394},
        {1.99,.0047,1.0718},{3.91,.0238,.16},{5.24,.0462,.7822},{1.,1.e7,0.}};
    auto p=media[static_cast<unsigned>(material)];
    return {p.a,-17.98*p.c*std::pow(ghz,p.d-1.)};
}
inline std::complex<double> fresnel(const Wall& wall,const Band& band,double cosI){
    if(wall.specimen)return surface(wall,band,cosI).reflected;
    double f=band.frequency()*.001;
    auto q=std::sqrt(permittivity(wall.material,f)-(1.-cosI*cosI));
    std::complex<double> r=(cosI-q)/(cosI+q);
    // Specular field lost to surface roughness. The user can set sigma=0.
    double k=4.*pi*wall.roughMm*.001*band.frequency()*1e6*cosI/c0;
    r*=std::exp(-.5*k*k);
    // Transmission and reflection must not create energy even with custom dB.
    double available=1.-mw(-wall.loss(band.ghz));
    if(std::norm(r)>available)r*=std::sqrt(available/std::norm(r));
    return r;
}
inline bool specular(const Point& tx,Point rx,const Wall& wall,Echo& ray,double& cosI){
    auto tangent=wall.end-wall.start;
    double len=std::sqrt(dot(tangent,tangent));
    if(len<1e-5)return false;
    tangent=scaled(tangent,1./len);
    Point normal{-tangent.y,tangent.x};
    double a=dot(tx-wall.start,normal),b=dot(rx-wall.start,normal);
    if(a*b<=0||std::min(std::abs(a),std::abs(b))<.01)return false;
    // Intersect the ray from the virtual transmitter with the finite wall.
    double u=(b*dot(tx-wall.start,tangent)+a*dot(rx-wall.start,tangent))/(a+b);
    if(u<0||u>len)return false;
    ray.point=wall.start-scaled(tangent,-u);
    ray.id=wall.id;
    ray.firstLeg=(ray.point-tx).length()*.1;
    ray.metres=ray.firstLeg+(ray.point-rx).length()*.1;
    cosI=std::clamp(std::abs(a+b)*.1/ray.metres,0.,1.);
    return true;
}
std::complex<double> edgeTransition(double x);
void diffract(Path& path,const Site& ap,Point p,const std::vector<Wall>& walls,
              double floor,AngularGrid* grid);
inline double firstFresnelRadius(const Band& band,double metres){
    // ITU-R P.526-16 (2), paraxial F1 radius at the midpoint.
    return std::sqrt(std::max(0.,c0/(band.frequency()*1.e6)*metres*.25));
}
inline void combine(Path& path,Point tx,Point rx,const Band& band){
    // Integrate pairs over the occupied rectangular band. An RSSI reading
    // averages nearby positions (Gaussian sigma 3 cm); pointLevel also
    // exposes small-scale fading at the exact probe location.
    struct Tap {double power,delay,phase;Point arrival;};
    std::array<Tap,11> taps;
    size_t n=0;
    taps[n++]={mw(path.directLevel),0,0,unit(rx-tx)};
    for(const auto& echo:path.echoes){
        if(n==taps.size())break;
        taps[n++]={mw(echo.dbm),echo.delay,echo.phase,unit(rx-echo.point)};
    }
    for(const auto& edge:path.edges){
        if(n==taps.size())break;
        taps[n++]={mw(edge.dbm),edge.delay,edge.phase,unit(rx-edge.point)};
    }
    double weight=0,first=0,second=0,spot=0,mean=0;
    double k=2*pi*band.frequency()*1e6*.03/c0;
    for(size_t i=0;i<n;++i){
        auto& a=taps[i];
        weight+=a.power;first+=a.power*a.delay;second+=a.power*a.delay*a.delay;
        for(size_t j=0;j<i;++j){
            auto& b=taps[j];
            double interference=2*std::sqrt(a.power*b.power)*std::cos(a.phase-b.phase)
                *sinc(pi*band.width*.001*(a.delay-b.delay));
            Point diff=a.arrival-b.arrival;
            spot+=interference;
            mean+=interference*std::exp(-.5*k*k*dot(diff,diff));
        }
    }
    path.pointLevel=dbm(weight+spot);
    path.signal=dbm(weight+mean);
    if(weight>0)path.spread=std::sqrt(std::max(0.,second/weight-(first/weight)*(first/weight)));
}

inline Path receive(const Site& ap,Point p,const std::vector<Wall>& walls,double floor=-1e9,size_t rays=8,AngularGrid* grid=nullptr){
    Path path;
    path.id=ap.id;path.metres=(p-ap.at).length()/10;
    path.freeLevel=ap.direct(p);
    path.signal=path.pointLevel=path.directLevel=path.freeLevel;
    if(path.freeLevel<floor-20||walls.empty())return path;
    path.wallLoss=crosses(ap.at,p,ap.band,walls,path.hits,path.throughPhase,-1,1.e10,grid);
    path.signal=path.pointLevel=path.directLevel=path.freeLevel-path.wallLoss;
    if(ap.measured)diffract(path,ap,p,walls,floor,grid);
    if(!ap.reflections||!rays||path.metres<.02){
        if(!path.edges.empty())combine(path,ap.at,p,ap.band);
        return path;
    }
    // Retain geometrically possible paths in descending potential power.
    // Even in a large plan all walls are still tested as blockers.
    std::vector<Echo> candidates;
    if(walls.size()>8)candidates.reserve(walls.size());
    for(const auto& w:walls){
        if(!w.specimen&&w.loss(ap.band.ghz)==0)continue;
        Echo e;double cosine;
        if(!specular(ap.at,p,w,e,cosine))continue;
        double level=ap.atDistance(e.metres);
        if(level<std::max(floor-20.,path.directLevel-45.))continue;
        auto r=grid&&w.specimen?grid->lookup(w,ap.band,cosine).reflected:fresnel(w,ap.band,cosine);
        if(std::norm(r)<1.e-12)continue;
        e.reflectionDb=-dbm(std::norm(r));e.dbm=level-e.reflectionDb;
        e.delay=std::max(0.,e.metres-path.metres)*1e9/c0;
        e.phase=std::remainder(std::arg(r)-2.*pi*ap.band.frequency()*.001*e.delay,2.*pi);
        e.angle=cosine; // defer acos until the ray is retained
        candidates.push_back(e);
    }
    if(candidates.empty()&&path.edges.empty())return path;
    rays=std::min<size_t>(8,rays);
    auto stronger=[](const Echo& a,const Echo& b){return a.dbm==b.dbm?a.id<b.id:a.dbm>b.dbm;};
    if(grid&&candidates.size()>12){
        std::partial_sort(candidates.begin(),candidates.begin()+12,candidates.end(),stronger);
        candidates.resize(12);
    }else std::sort(candidates.begin(),candidates.end(),stronger);
    std::vector<Hit> scratch;
    for(auto& e:candidates){
        if(path.echoes.size()>=rays&&path.echoes.back().dbm>=e.dbm)break;
        double phase=0;
        double limit=e.dbm-std::max(floor-20.,path.directLevel-45.);
        if(path.echoes.size()>=rays)limit=std::min(limit,e.dbm-path.echoes.back().dbm);
        if(limit<0)continue;
        e.wallLoss=crosses(ap.at,e.point,ap.band,walls,scratch,phase,e.id,limit,grid);
        if(e.wallLoss>limit+1.e-6)continue;
        e.wallLoss+=crosses(e.point,p,ap.band,walls,scratch,phase,e.id,limit-e.wallLoss,grid);
        if(e.wallLoss>limit+1.e-6)continue;
        e.phase=std::remainder(e.phase+phase-path.throughPhase,2.*pi);
        e.dbm-=e.wallLoss;
        if(e.dbm<std::max(floor-20.,path.directLevel-45.))continue;
        if(std::any_of(path.echoes.begin(),path.echoes.end(),[&](const Echo& x){return (e.point-x.point).length()<1e-4;}))continue;
        e.angle=std::acos(e.angle)*180./pi;
        path.echoes.insert(std::lower_bound(path.echoes.begin(),path.echoes.end(),e,stronger),e);
        if(path.echoes.size()>rays)path.echoes.pop_back();
    }
    if(!path.echoes.empty()||!path.edges.empty())combine(path,ap.at,p,ap.band);
    return path;
}
