#include "RadioImage.h"
#include "RadioModel.h"
#include <QStringList>
#include <array>
#include <future>
#include <thread>

namespace {
using namespace net::rf;
constexpr double tau=2*pi;
constexpr int bias=128;
int byte(double v){return std::clamp(int(std::lround(v)),0,255);}
int energyByte(double mwValue){return mwValue<=0?0:std::max(1,byte((dbm(mwValue)+130.)*2));}
struct Phasor {
    int x=bias,y=bias;
    Phasor()=default;
    Phasor(double amplitude,double phase)
        :x(byte(bias+127*amplitude*std::cos(phase))),y(byte(bias+127*amplitude*std::sin(phase))){}
};
// Heights and positions are in world units. The visible crests are magnified
// 40x. Material phase is preserved at the interface, even in slow motion.
double period(const Band& band){return c0*1.e-6*10.*40./band.frequency();}
double visualPhase(double metres,double spacing,double shift){
    return tau*metres*10./spacing-shift;
}
bool readSite(const QStringList& v,Site& site){
    if(v.size()!=11&&v.size()!=12)return false;
    site.id=v[1].toInt();
    site.at={v[2].toDouble(),v[3].toDouble()};
    if(v.size()==12){
        const auto level=v[11].toInt();
        if(level<1||level>topStorey)return false;
        site.at.z=elevation(level);
    }
    site.band={v[4].toInt(),v[5].toInt(),v[6].toInt()};
    site.power=v[7].toDouble();site.utilization=std::clamp(v[8].toInt(),0,95)*.01;
    int flags=v[9].toInt();
    site.measured=flags&1;site.reflections=flags&2;site.wifi6=flags&4;
    site.streams=std::clamp(v[10].toInt(),1,4);
    return site.band.valid()&&site.power>=-5&&site.power<=32&&std::abs(site.at.x)<400000&&std::abs(site.at.y)<400000;
}
struct Emitter {size_t index;double coupling;};
struct Plan {
    int count=1;
    double left=0,top=0,w=0,h=0,zoom=1;
    bool software=false,air=false,heat=false,echoes=false,pulse=false,patch=false;
    std::vector<Site> sites;
    std::vector<Wall> walls;
    std::vector<Emitter> emitters;
    double returnEnergy=0.,clientPower=15.;
    double receiverZ=0.;
    bool motion=true,roomBounces=false;
    std::vector<AngularGrid> bins;
    AngularGrid* grid(size_t i){return bins.empty()?nullptr:&bins[i];}
    bool parse(const QString& url){
        const auto parts=url.split('/');
        if(parts.size()<2)return false;
        const auto c=parts[0].split(',');
        if(c.size()!=8&&c.size()!=10&&c.size()!=11&&c.size()!=13)return false;
        if(c.size()>=10){clientPower=std::clamp(c[8].toDouble(),-5.,32.);motion=c[9].toInt()!=0;}
        if(c.size()>=11){
            int level=c[10].toInt();
            if(level<1||level>topStorey)return false;
            receiverZ=elevation(level);
        }
        auto options=c[0].toInt();
        const bool observed=options&16; // meter has already excluded all jointly deferring nodes
        software=options&1;air=options&2;heat=options&4;echoes=options&8;
        pulse=options&32;
        patch=options&64;
        if(c.size()==13){
            bool valid=false;
            const auto height=c[11].toDouble(&valid);
            if(!patch||!valid||!(height>=.1&&height<=2.9)||(c[12]!="0"&&c[12]!="1"))return false;
            receiverZ+=(height-1.5)*10.;
            roomBounces=c[12]=="1";
        }
        if((pulse||patch)&&(software||heat||air))return false;
        if(pulse&&patch)return false;
        left=c[1].toDouble();top=c[2].toDouble();w=c[3].toDouble();h=c[4].toDouble();
        zoom=c[5].toDouble();count=std::clamp(c[6].toInt(),1,8);
        if(c[7]!="v2"||!(w>0&&h>0&&w<1e6&&h<1e6&&zoom>0&&zoom<=4)
                ||!(std::abs(left)<1e6&&std::abs(top)<1e6))return false;
        for(int i=1;i<parts.size();++i){
            auto v=parts[i].split(',');
            if(v[0]=="s"){
                Site s;
                if(!readSite(v,s))return false;
                if(!sites.empty()&&(s.utilization<=0||sites[0].coupling(s.band)<=0))continue;
                sites.push_back(s);
            }else if(v[0]=="w"&&(v.size()==11||v.size()==12)&&walls.size()<257){
                int level=v.size()==12?v[11].toInt():1;
                if(level<1||level>topStorey)return false;
                Point a{v[1].toDouble(),v[2].toDouble()},b{v[3].toDouble(),v[4].toDouble()};
                if(!((a-b).length()>=.1&&(a-b).length()<=1.e5))continue;
                walls.push_back({i,a,b,v[5].toInt(),v[6].toInt(),v[7].toInt(),
                                 Material(std::clamp(v[8].toInt(),0,5)),v[9].toDouble(),v[10].toInt(),level});
            }
        }
        if(sites.empty())return false;
        if(!patch&&walls.size()>4)bins.resize(sites.size());
        Coordination plan(sites,walls);
        for(size_t j=1;j<sites.size();++j){
            if(!observed&&plan.senses(0,j))continue;
            double coupling=sites[0].coupling(sites[j].band)*sites[j].utilization;
            emitters.push_back({j,coupling});
            if(sites[0].measured)returnEnergy+=coupling*mw(receive(sites[j],sites[0].at,walls).signal);
        }
        // Keep the 16 strongest potential interferers over the viewport.
        // The numerical meter uses all sites and the full ray limit.
        if(emitters.size()>16){
            auto potential=[&](const Emitter& e){
                auto& s=sites[e.index];
                Point p{std::clamp(s.at.x,left,left+w),std::clamp(s.at.y,top,top+h),receiverZ};
                return e.coupling*mw(s.direct(p));
            };
            std::partial_sort(emitters.begin(),emitters.begin()+16,emitters.end(),
                [&](const Emitter& a,const Emitter& b){return potential(a)>potential(b);});
            emitters.resize(16);
        }
        return true;
    }
    QSize resolution()const{
        if(!software&&walls.empty()&&emitters.empty()&&sites[0].at.z==receiverZ)return {4,4};
        double complexity=std::sqrt((1.+walls.size()*.8)*(1.+emitters.size()*.78)*count);
        double limit=std::clamp(765./complexity,48.,440.);
        // At tiny zoom do not spend more work than a pixel's visible footprint.
        double scale=std::min({zoom*.63,limit/std::max(w,h),1.25});
        return {std::max(12,int(std::ceil(w*scale))),std::max(12,int(std::ceil(h*scale)))};
    }
};
struct Pollution {
    double sum=0,strongest=0;
    int offset=0;
    Phasor phase;
    void add(Plan& plan,const Point& p,const Emitter& e){
        const auto& other=plan.sites[e.index];
        const auto path=receive(other,p,plan.walls,-130,plan.walls.size()<=4?8:3,plan.grid(e.index));
        if(path.signal<(plan.sites.front().measured?-130:-100))return;
        double power=mw(path.signal)*e.coupling;
        sum+=power;
        if(power<=strongest)return;
        strongest=power;
        offset=other.band.frequency()-plan.sites.front().band.frequency();
        double len=path.metres,shift=path.throughPhase;
        if(!path.echoes.empty()&&path.echoes[0].dbm>path.directLevel){
            auto& ray=path.echoes[0];len=ray.metres;
            shift+=ray.phase+tau*other.band.frequency()*.001*ray.delay;
        }
        if(!path.edges.empty()&&path.edges[0].dbm>path.directLevel&&
           (path.echoes.empty()||path.edges[0].dbm>path.echoes[0].dbm)){
            auto& ray=path.edges[0];len=ray.metres;
            shift=path.throughPhase+ray.phase+tau*other.band.frequency()*.001*ray.delay;
        }
        phase=Phasor(1.,visualPhase(len,period(other.band),shift));
    }
};
// Smooth only scalar envelopes, once per viewport on the image worker.
// Averaging the oscillating phasors would cancel adjacent crests and move
// the reflection. The meter and the heat map still use unfiltered data.
using Envelope=std::array<float,8>;
enum Channel {Loss,LossSquared,Interference,Direct,EchoA,EchoB,EdgeA,EdgeB};
struct Paths {
    std::array<uint32_t,4> ray{}; // two reflections, two edges
    std::array<uint8_t,5> phase{}; // material phase only, including the direct path
    static uint8_t angle(double radians){
        return static_cast<uint8_t>(std::lround(256.*radians/tau));
    }
    bool changed(const Paths& last,int i)const{
        if(i){
            const auto a=last.ray[i-1],b=ray[i-1];
            if(!a||!b)return false;
            if(a!=b)return true;
        }
        // The animated carrier advances normally between texels. Only an
        // abrupt material phase change (> 1/10 turn) needs feathering.
        const int d=std::abs(int(phase[i])-int(last.phase[i]));
        return std::min(d,256-d)>25;
    }
};
// Between two samples of different paths, interpolation of travel times
// would invent a ray. Fade the old and new paths on their own sides.
// The separable distance scan uses the existing blur scratch buffer.
void separate(const std::vector<Paths>& paths,std::vector<Envelope>& scratch,int w,int h,int rx,int ry){
    auto axis=[&](int origin,int step,int count,int radius,bool horizontal){
        std::array<int,5> distance{};
        distance.fill(radius);
        for(int i=0,at=origin;i<count;++i,at+=step){
            for(int j=0;j<5;++j){
                if(i&&paths[at].changed(paths[at-step],j))distance[j]=0;
                const float t=std::min(1.f,float(distance[j]++)/radius);
                auto& gate=scratch[at][Direct+j];
                gate=horizontal&&step>0?t:std::min(gate,t);
            }
        }
    };
    for(int y=0;y<h;++y){
        axis(y*w,1,w,rx,true);
        axis(y*w+w-1,-1,w,rx,true);
    }
    for(int x=0;x<w;++x){
        axis(x,w,h,ry,false);
        axis(x+(h-1)*w,-w,h,ry,false);
    }
}
float visibility(double level){
    const float t=float(std::clamp((level+108.)/70.,0.,1.));
    return t*t;
}
int taper(float centre,float mean){
    // Fade a terminating path on its own side of the edge. Never manufacture
    // a ray where the solver returned none.
    if(centre<=.001f)return 0;
    float t=std::clamp((mean/centre-.545f)/.43f,0.f,1.f);
    return byte(255.*t*t*(3.-2.*t));
}
void boxPass(const Envelope* src,Envelope* dst,int count,int stride,int radius){
    Envelope sum{};
    const float weight=1.f/float(2*radius+1);
    for(int k=-radius;k<=radius;++k){
        const auto& p=src[std::max(0,k)*stride];
        for(size_t j=0;j<sum.size();++j)sum[j]+=p[j];
    }
    for(int i=0;i<count;++i){
        auto& out=dst[i*stride];
        const auto& left=src[std::max(i-radius,0)*stride];
        const auto& right=src[std::min(i+radius+1,count-1)*stride];
        for(size_t j=0;j<sum.size();++j){
            out[j]=sum[j]*weight;
            sum[j]+=right[j]-left[j];
        }
    }
}
void soften(QImage& map,const Plan& plan,const std::vector<Envelope>& samples,const std::vector<Paths>& paths,int w,int h){
    // Three separable boxes approximate a Gaussian at constant cost per
    // texel. Keep a similar apparent transition at different zoom levels.
    const double sigma=std::clamp(14.*std::sqrt(plan.zoom),6.,24.);
    auto radius=[&](double span,int count){
        return std::clamp(int(std::lround(sigma*count/(span*plan.zoom)-.5)),1,std::min(18,count-1));
    };
    const int rx=radius(plan.w,w),ry=radius(plan.h,h);
    std::vector<Envelope> temp(samples.size()),blur(samples.size());
    for(int pass=0;pass<3;++pass){
        const auto& in=pass?blur:samples;
        for(int y=0;y<h;++y)boxPass(in.data()+y*w,temp.data()+y*w,w,1,rx);
        for(int x=0;x<w;++x)boxPass(temp.data()+x,blur.data()+x,h,w,ry);
    }
    if(!paths.empty())separate(paths,temp,w,h,rx,ry);
    for(int y=0;y<h;++y){
        auto row=[&](int i){return reinterpret_cast<QRgb*>(map.scanLine(y+i*h));};
        auto base=row(0);
        auto edgeA=plan.software?nullptr:row(4),edgeB=plan.software?nullptr:row(5);
        auto light=plan.software?nullptr:row(6),gates=plan.software?nullptr:row(7);
        for(int x=0;x<w;++x){
            const auto& local=samples[y*w+x];
            const auto& avg=blur[y*w+x];
            auto gate=[&](int i){
                int alpha=taper(local[i],avg[i]);
                if(paths.empty()||i<Direct)return alpha;
                auto t=temp[y*w+x][i];
                return byte(alpha*t*t*(3.-2.*t));
            };
            if(plan.software){
                // Blend the static premultiplied base separately from the
                // narrow crest, just as on the accelerated path.
                const float f=gate(4)/255.f;
                const auto p=base[x];
                auto channel=[&](int i,int value){return byte(avg[i]+(value-local[i])*f);};
                const int alpha=channel(3,qAlpha(p));
                base[x]=qRgba(std::min(alpha,channel(0,qRed(p))),std::min(alpha,channel(1,qGreen(p))),
                              std::min(alpha,channel(2,qBlue(p))),alpha);
                continue;
            }
            const float variance=std::max(0.f,avg[LossSquared]-avg[Loss]*avg[Loss]);
            light[x]=qRgb(byte(64.+2.*avg[Loss]),byte(8.*std::sqrt(variance)),byte(avg[Interference]));
            gates[x]=qRgb(gate(Direct),gate(EchoA),gate(EchoB));
            if(plan.pulse){
                row(3)[x]=qRgb(gate(EdgeA),gate(EdgeB),0);
            }else{
                edgeA[x]=(edgeA[x]&0xffffff00u)|gate(EdgeA);
                edgeB[x]=(edgeB[x]&0xffffff00u)|gate(EdgeB);
            }
        }
    }
}
// Timing atlas, only for the impulse view. During playback the shader
// advances a *distance*, without generating a new image for each instant.
// Store sqrt(extra metres) weighted by gain, so bilinear interpolation
// against an empty texel cannot make a late reflection arrive early.
QRgb arrival(double extra,double gain){
    const int weight=byte((gain+155.)*255./120.);
    const int tick=std::min(65535,int(std::lround(weight*std::sqrt(std::max(0.,extra)))));
    return qRgb(tick>>8,tick&255,weight);
}
QRgb softPixel(const Plan& plan,const Path& path,double interference,double spacing,Envelope* sample){
    const auto& ap=plan.sites.front();
    auto floor=mw(ap.floorDbm());
    double sinr=path.signal-dbm(floor+interference);
    double margin=path.signal-ap.threshold();
    if(ap.measured)margin=std::min(margin+ap.floorDbm()-dbm(floor+interference),
        path.signal-ap.power+plan.clientPower-ap.threshold()+ap.floorDbm()-dbm(floor+plan.returnEnergy));
    else margin=std::min(margin,sinr-7.);
    int a=byte(std::clamp((path.signal+108.)*1.25,0.,96.));
    if(plan.heat)return qPremultiply(margin<0?qRgba(202,80,40,55):margin<12?qRgba(209,143,39,80):qRgba(0,147,146,96));
    const bool polluted=plan.air&&interference>0.&&sinr<20.;
    const bool bent=!path.edges.empty()&&path.edges[0].dbm>path.directLevel;
    auto color=[&](int alpha){
        if(polluted)return qRgba(202,48,74,alpha+24);
        return ap.band.ghz==24?qRgba(0,140,126,alpha):ap.band.ghz==50?qRgba(18,96,182,alpha):qRgba(89,77,189,alpha);
    };
    if(sample){
        const QRgb base=qPremultiply(color(a));
        *sample={float(qRed(base)),float(qGreen(base)),float(qBlue(base)),float(qAlpha(base)),
                 visibility(bent?path.edges[0].dbm:path.directLevel)};
    }
    if(!plan.motion)return qPremultiply(color(a));
    double phase=visualPhase(path.metres,spacing,path.throughPhase);
    if(bent){
        const auto& r=path.edges[0];
        phase=visualPhase(r.metres,spacing,path.throughPhase+r.phase+tau*ap.band.frequency()*.001*r.delay);
    }
    const double crest=std::exp(11.*(std::cos(phase)-1.));
    if(bent&&!polluted){
        const auto base=color(a);
        return qPremultiply(qRgba(byte(qRed(base)*(1.-crest)),byte(qGreen(base)*(1.-crest)+125.*crest),
                                  byte(qBlue(base)*(1.-crest)+166.*crest),a+byte(35.*crest)));
    }
    return qPremultiply(color(a+byte(a*.5*crest)));
}
// A small physical patch at the channel centre, sampled at the actual
// wavelength. Keep complex voltages: interpolating wrapped phase angles
// would create jumps at +/- pi. The two views share a single reference
// amplitude so turning off the specular rays does not rescale the scene.
QImage carrierPatch(const Plan& plan,QSize* size){
    if(plan.sites.size()!=1)return {};
    const auto& ap=plan.sites.front();
    const double wavelength=c0*1.e-6/ap.band.frequency();
    if(std::max(plan.w,plan.h)>12.01*wavelength*10.)return {};
    const int n=plan.walls.size()>8?97:plan.walls.size()>3?129:161;
    QImage map(n,4*n,QImage::Format_ARGB32_Premultiplied);
    if(map.isNull())return {};
    if(size)*size=map.size();
    struct Sample {std::complex<double> total,base;};
    std::vector<Sample> samples(n*n);
    const double stepX=plan.w/n,stepY=plan.h/n;
    auto sampleRows=[&](int first,int last){
        double high=0.;
        for(int y=first;y<last;++y)for(int x=0;x<n;++x){
            const Point pos{plan.left+(x+.5)*stepX,plan.top+(y+.5)*stepY,plan.receiverZ};
            // Use the meter's full ray budget and material angles. The overview's
            // four-mirror shortlist can miss entire pairs of reflections here.
            const auto path=receive(ap,pos,plan.walls,-1.e9,8,nullptr,plan.roomBounces);
            auto& sample=samples[y*n+x];
            // Real part of E * exp(-j*w*t). Relative phases from the model use
            // exp(+j*w*t), hence the minus sign on every relative tap angle.
            const auto phase=tau*path.metres/wavelength-path.throughPhase;
            auto tap=[&](double level,double shift){
                return std::polar(std::sqrt(mw(level)),phase-shift);
            };
            sample.base=tap(path.directLevel,0.);
            for(const auto& ray:path.edges)sample.base+=tap(ray.dbm,ray.phase);
            sample.total=sample.base;
            if(plan.echoes)for(const auto& ray:path.echoes)sample.total+=tap(ray.dbm,ray.phase);
            high=std::max({high,std::abs(sample.total),std::abs(sample.base)});
        }
        return high;
    };
    // This provider already runs off the GUI thread. Complete the last strip
    // here and use at most two helpers for the more expensive plans. Each
    // writes disjoint rows with its own thread-local material cache.
    const int strips=plan.walls.size()>2?int(std::clamp(std::thread::hardware_concurrency()/4u,1u,3u)):1;
    std::array<std::future<double>,2> pending;
    for(int i=1;i<strips;++i)
        pending[i-1]=std::async(sampleRows,(i-1)*n/strips,i*n/strips);
    double peak=sampleRows((strips-1)*n/strips,n);
    for(auto& task:pending)if(task.valid())peak=std::max(peak,task.get());
    const double scale=32767./std::max(peak,1.e-14);
    auto encode=[&](double value){
        const int q=int(std::lround(32768.+value*scale));
        return qRgb(q>>8,q&255,0);
    };
    for(int y=0;y<n;++y){
        QRgb* row[4];
        for(int i=0;i<4;++i)row[i]=reinterpret_cast<QRgb*>(map.scanLine(y+i*n));
        for(int x=0;x<n;++x){
            const auto& v=samples[y*n+x];
            row[0][x]=encode(v.total.real());
            row[1][x]=encode(v.total.imag());
            row[2][x]=encode(v.base.real());
            row[3][x]=encode(v.base.imag());
        }
    }
    return map;
}
} // namespace

QImage RadioImage::requestImage(const QString& url,QSize* size,const QSize&){
    Plan plan;
    if(!plan.parse(url))return {};
    if(plan.patch)return carrierPatch(plan,size);
    const auto& ap=plan.sites.front();
    const auto resolution=plan.resolution();
    const int width=resolution.width(),height=resolution.height();
    const QSize shape(width,height*(plan.software?1:layers));
    if(size)*size=shape;
    QImage map(shape,QImage::Format_ARGB32_Premultiplied);
    if(map.isNull())return {};
    const bool filter=!plan.heat&&(!plan.walls.empty()||ap.at.z!=plan.receiverZ);
    std::vector<Envelope> samples(filter?width*height:0);
    std::vector<Paths> paths(!plan.software&&(filter||plan.walls.size()>1)?width*height:0);
    double spacing=period(ap.band);
    int uplink=energyByte(plan.returnEnergy);
    for(int y=0;y<height;++y){
        auto pathRow=reinterpret_cast<QRgb*>(map.scanLine(y));
        auto echoRow=plan.software?nullptr:reinterpret_cast<QRgb*>(map.scanLine(y+height));
        auto airRow=plan.software?nullptr:reinterpret_cast<QRgb*>(map.scanLine(y+2*height));
        auto upRow=plan.software?nullptr:reinterpret_cast<QRgb*>(map.scanLine(y+3*height));
        auto sideA=plan.software?nullptr:reinterpret_cast<QRgb*>(map.scanLine(y+4*height));
        auto sideB=plan.software?nullptr:reinterpret_cast<QRgb*>(map.scanLine(y+5*height));
        if(!plan.software){
            // Identity values for wall-free plans and for the level map.
            for(int i=6;i<layers;++i){
                auto row=reinterpret_cast<QRgb*>(map.scanLine(y+i*height));
                std::fill_n(row,width,i==6?qRgb(64,0,0):qRgb(255,255,255));
            }
        }
        for(int x=0;x<width;++x){
            Point p{plan.left+(x+.5)*plan.w/width,plan.top+(y+.5)*plan.h/height,plan.receiverZ};
            auto at=receive(ap,p,plan.walls,-130,plan.walls.size()<=4?8:3,plan.grid(0));
            Pollution interference;
            for(const auto& e:plan.emitters)interference.add(plan,p,e);
            auto envelope=filter?&samples[y*width+x]:nullptr;
            if(plan.software){
                pathRow[x]=softPixel(plan,at,interference.sum,spacing,envelope);
                continue;
            }
            if(envelope){
                const float loss=float(plan.pulse?at.wallLoss:at.freeLevel-at.signal);
                (*envelope)[Loss]=loss;
                (*envelope)[LossSquared]=loss*loss;
                (*envelope)[Interference]=float(energyByte(interference.sum));
                (*envelope)[Direct]=visibility(at.directLevel-ap.power+15.);
            }
            // Use one display slot for the same reflector as far as
            // possible, even when two paths exchange their power ranking.
            if(!paths.empty()){
                auto& keys=paths[y*width+x].ray;
                if(plan.echoes)for(size_t i=0;i<at.echoes.size()&&i<2;++i){
                    const auto& r=at.echoes[i];
                    keys[i]=(uint32_t(r.id)<<16)|uint32_t(r.secondId+1);
                }
                if(keys[1]){
                    auto score=[&](const Paths& previous){
                        const auto& past=previous.ray;
                        return int(keys[0]==past[0])+int(keys[1]==past[1])-
                               int(keys[0]==past[1])-int(keys[1]==past[0]);
                    };
                    int keep=(x?score(paths[y*width+x-1]):0)+(y?score(paths[(y-1)*width+x]):0);
                    if(keep<0||(keep==0&&keys[0]>keys[1])){
                        std::swap(keys[0],keys[1]);std::swap(at.echoes[0],at.echoes[1]);
                    }
                }
                for(size_t i=0;i<at.edges.size()&&i<2;++i){
                    auto& r=at.edges[i];
                    const int slot=i==1&&r.side==at.edges[0].side?1-r.side:r.side;
                    keys[2+slot]=2*r.id+r.side;
                }
            }
            if(plan.pulse){
                // The two strongest specular paths and two edges are
                // independent arrivals. A foreign AP is not an echo.
                pathRow[x]=qRgb(byte(2.*at.wallLoss),0,0);
                QRgb echo[2]={qRgb(0,0,0),qRgb(0,0,0)};
                QRgb edge[2]={qRgb(0,0,0),qRgb(0,0,0)};
                if(plan.echoes)for(size_t i=0;i<at.echoes.size()&&i<2;++i){
                    const auto& r=at.echoes[i];
                    echo[i]=arrival(r.metres-at.metres,r.dbm-ap.power);
                    if(envelope)(*envelope)[EchoA+i]=visibility(r.dbm-ap.power+15.);
                }
                for(size_t i=0;i<at.edges.size()&&i<2;++i){
                    const auto& r=at.edges[i];
                    const int slot=i==1&&r.side==at.edges[0].side?1-r.side:r.side;
                    edge[slot]=arrival(r.metres-at.metres,r.dbm-ap.power);
                    if(envelope)(*envelope)[EdgeA+slot]=visibility(r.dbm-ap.power+15.);
                }
                echoRow[x]=echo[0];airRow[x]=echo[1];upRow[x]=qRgb(255,255,0);
                sideA[x]=edge[0];sideB[x]=edge[1];
                continue;
            }
            // Store gain independently of EIRP so a
            // power slider can be animated without tracing the geometry again.
            auto direct=Phasor(std::clamp(1.-at.wallLoss/127.,0.,1.),at.throughPhase);
            auto* phases=paths.empty()?nullptr:&paths[y*width+x].phase;
            if(phases)(*phases)[0]=Paths::angle(at.throughPhase);
            Phasor echoes[2];
            if(plan.echoes)for(size_t i=0;i<at.echoes.size()&&i<2;++i){
                auto& ray=at.echoes[i];
                double level=std::clamp((ray.dbm-ap.power+155.)/120.,0.,1.);
                double shift=ray.phase+tau*ap.band.frequency()*.001*ray.delay+at.throughPhase;
                if(envelope)(*envelope)[EchoA+i]=visibility(ray.dbm-ap.power+15.);
                if(phases)(*phases)[i+1]=Paths::angle(shift);
                echoes[i]=Phasor(level,visualPhase(ray.metres,spacing,shift));
            }
            Phasor edges[2];
            for(size_t i=0;i<at.edges.size()&&i<2;++i){
                auto& ray=at.edges[i];
                double level=std::clamp((ray.dbm-ap.power+155.)/120.,0.,1.);
                double shift=ray.phase+tau*ap.band.frequency()*.001*ray.delay+at.throughPhase;
                // Keep a given end in the same texture slot across the
                // symmetry line, even when the strongest ray changes.
                const int slot=i==1&&ray.side==at.edges[0].side?1-ray.side:ray.side;
                if(envelope)(*envelope)[EdgeA+slot]=visibility(ray.dbm-ap.power+15.);
                if(phases)(*phases)[slot+3]=Paths::angle(shift);
                edges[slot]=Phasor(level,visualPhase(ray.metres,spacing,shift));
            }
            sideA[x]=qRgb(edges[0].x,edges[0].y,255);
            sideB[x]=qRgb(edges[1].x,edges[1].y,255);
            pathRow[x]=qRgb(byte(64.+(at.freeLevel-at.signal)*2.),direct.x,energyByte(interference.sum));
            echoRow[x]=qRgb(echoes[0].x,echoes[0].y,echoes[1].x);
            airRow[x]=qRgb(echoes[1].y,interference.phase.x,interference.phase.y);
            upRow[x]=qRgb(uplink,direct.y,byte(bias+interference.offset/5.));
        }
    }
    if(filter)soften(map,plan,samples,paths,width,height);
    return map;
}
