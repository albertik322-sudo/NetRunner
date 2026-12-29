#include "RoomVolume.h"
#include "RadioModel.h"
#include <iostream>
#include <limits>

using namespace net::rf;
using namespace room;
namespace {
int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)&&++failures<10)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}while(false)
int code(const QByteArray& data,int index){
    if(index<0||index>=data.size()){
        EXPECT(index>=0&&index<data.size());
        return -1;
    }
    return static_cast<unsigned char>(data.at(index));
}
int level(double value){
    return int(std::clamp(std::lround((value+140.)*1.5),0L,255L));
}
Site station(int storey=1){
    return {1,{-19,2,elevation(storey)},{50,36,20},18,0,true,true,1,800,true};
}
bool matchesLength(int byte,double metres){
    if(metres>255.75)return byte==0;
    if(!byte)return false;
    const double decoded=.25*(std::exp2((byte-1)*10./254.)-1.);
    const double tolerance=(metres+.25)*(std::exp2(5./254.)-1.);
    return std::abs(decoded-metres)<=tolerance+1.e-9;
}
void checkPulses(const Volume& v,int offset,const Path& path){
    const auto sample=[&](int i){return code(v.pulses,offset+i);};
    auto check=[&](int channel,const auto& rays,size_t rank){
        if(rays.size()<=rank)EXPECT(sample(channel)==0);
        else EXPECT(matchesLength(sample(channel),rays[rank].delay*c0*1.e-9));
        if(!sample(channel)||rank>=rays.size()||level(rays[rank].dbm)<=level(-112.))return;
        const double reach=channel==2?v.pulseReach:v.echoReach;
        EXPECT(reach>=rays[rank].metres);
        EXPECT(reach>=path.metres+.25*(std::exp2((sample(channel)-1)*10./254.)-1.)-1.e-8);
    };
    check(0,path.echoes,0);
    check(1,path.echoes,1);
    check(2,path.edges,0);
    EXPECT(sample(3)==(sample(1)&&path.echoes.size()>1?level(path.echoes[1].dbm):0));
}
void samples(){
    const Site ap=station(3);
    const QRectF box(-40,-20,90,54);
    const std::vector<Wall> walls{
        {1,{-50,-14},{50,-14},4,6,9,Material::Glass,0,1,3},
        {2,{0,-6},{0,14},54,70,80,Material::Metal,0,1,3},
        {3,{30,-20},{30,40},3,4,5,Material::Wood,0,1,3},
    };
    const auto volume=buildVolume(ap,walls,box,3,false);
    EXPECT(volume.nx>2&&volume.ny>2&&volume.nz>=7&&volume.nz<=11&&volume.nz%2==1);
    EXPECT(volume.levels.size()==4*volume.nx*volume.ny*volume.nz);
    EXPECT(volume.wave.size()==volume.levels.size());
    EXPECT(volume.pulses.size()==volume.levels.size());
    EXPECT(volume.ny*volume.nz<=2048);
    if(volume.nx<3||volume.ny<3||volume.nz<3||volume.pulses.size()!=volume.levels.size())return;
    const auto wavenumber=2*pi*ap.band.frequency()*1.e6/(40*c0);
    int edges=0,echoes=0,phaseChecks=0;
    for(int z=0;z<volume.nz;++z)for(int y=0;y<volume.ny;++y)for(int x=0;x<volume.nx;++x){
        const int offset=4*((z*volume.ny+y)*volume.nx+x);
        Point p{box.left()+box.width()*x/(volume.nx-1),box.top()+box.height()*y/(volume.ny-1),
                elevation(3)+28.*z/(volume.nz-1)-14.};
        const auto path=receive(ap,p,walls);
        checkPulses(volume,offset,path);
        EXPECT(code(volume.levels,offset)==level(path.signal));
        EXPECT(code(volume.levels,offset+1)==level(path.directLevel));
        EXPECT(code(volume.levels,offset+2)==level(path.echoes.empty()?-160.:path.echoes.front().dbm));
        EXPECT(code(volume.levels,offset+3)==level(path.edges.empty()?-160.:path.edges.front().dbm));
        if(!path.edges.empty())++edges;
        if(!path.echoes.empty())++echoes;
        // Reconstruct both waves in the original overview frame. Verify phase,
        // diffraction, and relative magnitude without assuming a specific gain.
        auto tap=[&](double metres,double db,double shift){
            return std::polar(std::sqrt(mw(db)),wavenumber*metres-path.throughPhase-shift);
        };
        auto base=tap(path.metres,path.directLevel,0.);
        for(const auto& ray:path.edges)base+=tap(ray.metres,ray.dbm,ray.phase+2*pi*ap.band.frequency()*.001*ray.delay);
        auto total=base;
        for(const auto& ray:path.echoes)total+=tap(ray.metres,ray.dbm,ray.phase+2*pi*ap.band.frequency()*.001*ray.delay);
        auto read=[&](int ch){
            return std::complex<double>(code(volume.wave,offset+ch)-128.,code(volume.wave,offset+ch+1)-128.)*
                    std::polar(1./127.,wavenumber*path.metres);
        };
        auto a=read(0),b=read(2);
        EXPECT(std::max(std::abs(a),std::abs(b))<=1.006);
        if(std::max(std::abs(a),std::abs(b))<.04)continue;
        ++phaseChecks;
        const double scale=std::real(a*std::conj(total)+b*std::conj(base))/(std::norm(total)+std::norm(base));
        EXPECT(scale>0.&&std::abs(a-scale*total)<.009&&std::abs(b-scale*base)<.009);
    }
    EXPECT(edges&&echoes&&phaseChecks>volume.wave.size()/8);
}
void freeSpace(){
    auto ap=station();
    const QRectF box(-29,-8,20,20);
    const auto volume=buildVolume(ap,{},box,1,false);
    EXPECT(!volume.wave.isEmpty());
    EXPECT(volume.pulses==QByteArray(volume.wave.size(),0));
    EXPECT(volume.echoReach==0.&&std::abs(volume.pulseReach-std::sqrt(3.96))<1.e-8);
    for(int i=0;i<volume.wave.size();i+=4){
        EXPECT(code(volume.wave,i)>220&&code(volume.wave,i+1)==128);
        EXPECT(code(volume.wave,i)==code(volume.wave,i+2)&&code(volume.wave,i+3)==128);
        EXPECT(code(volume.levels,i)==code(volume.levels,i+1));
        EXPECT(code(volume.levels,i+2)==0&&code(volume.levels,i+3)==0);
    }
}
void storeys(){
    auto ap=station(2);
    const QRectF box(-39.,-18.,40.,40.);
    const auto flat=buildVolume(ap,{},box,2,false);
    const auto room=buildVolume(ap,{},box,2,true);
    EXPECT(flat.wave!=room.wave&&flat.levels!=room.levels);
    const auto upper=buildVolume(ap,{},box,3,true);
    EXPECT(room.nx%2==1&&room.ny%2==1&&room.nz%2==1);
    EXPECT(room.wave.size()==upper.wave.size());
    if(room.wave.isEmpty()||room.wave.size()!=upper.wave.size())return;
    Wall outside{1,{-5,-20},{-5,20},80,80,80,Material::Metal,0.,1,1};
    const auto filtered=buildVolume(ap,{outside},box,3,true);
    EXPECT(filtered.levels==upper.levels&&filtered.wave==upper.wave&&filtered.pulses==upper.pulses);
    for(const int floor:{2,3}){
        const auto& v=floor==2?room:upper;
        EXPECT(v.pulses.size()==v.levels.size());
        if(v.pulses.size()!=v.levels.size())return;
        for(const int z:{0,v.nz/2,v.nz-1})for(const int x:{0,v.nx/2,v.nx-1}){
            const auto o=4*((z*v.ny+v.ny/2)*v.nx+x);
            const Point p{box.left()+box.width()*x/(v.nx-1),ap.at.y,elevation(floor)+28.*z/(v.nz-1)-14.};
            const auto path=receive(ap,p,{},-1.e9,8,nullptr,true);
            checkPulses(v,o,path);
            EXPECT(code(v.levels,o)==level(path.signal));
            EXPECT(code(v.levels,o+1)==level(path.directLevel));
            EXPECT(code(v.levels,o+2)==level(path.echoes.empty()?-160.:path.echoes.front().dbm));
            EXPECT(code(v.levels,o+3)==0);
            if(floor==2&&x==v.nx/2&&z!=v.nz/2)EXPECT(code(v.levels,o+2)>0);
            if(floor==3&&x==v.nx/2&&z==v.nz/2)EXPECT(path.metres==3.);
        }
    }
    ap.reflections=false;
    const auto disabled=buildVolume(ap,{},box,2,true);
    EXPECT(disabled.wave==flat.wave&&disabled.levels==flat.levels&&disabled.pulses==flat.pulses);
}
void pulseGeometry(){
    auto ap=station();
    ap.at={0,0};
    auto centre=[](const Volume& v){return 4*((v.nz/2*v.ny+v.ny/2)*v.nx+v.nx/2);};
    // At 5.18 GHz, 4 m across and 0.1 m above the floor, the first floor
    // return is near the TM reflection minimum. Of four physical echoes the
    // two strongest are the ceiling, then floor -> ceiling (1.5+3+2.9 m).
    const QRectF box(30,-10,20,20);
    const auto room=buildVolume(ap,{},box,1,true);
    auto bottom=[](const Volume& v){return 4*(v.ny/2*v.nx+v.nx/2);};
    const int low=bottom(room);
    const double direct=std::hypot(4.,1.4);
    EXPECT(matchesLength(code(room.pulses,low),std::hypot(4.,4.4)-direct));
    EXPECT(matchesLength(code(room.pulses,low+1),std::hypot(4.,7.4)-direct));
    EXPECT(code(room.levels,low+2)>code(room.pulses,low+3)&&code(room.pulses,low+3)>0);
    const auto path=receive(ap,{40.,0.,-14.},{},-1.e9,8,nullptr,true);
    EXPECT(path.echoes.size()==4);
    checkPulses(room,low,path);
    EXPECT(code(room.levels,low)==level(path.signal));

    // The legacy profile keeps only the two first-order returns. The
    // stronger ceiling echo must occupy slot 0 even though it arrives later.
    auto legacy=ap;
    legacy.measured=false;
    const auto original=buildVolume(legacy,{},box,1,true);
    const int old=bottom(original);
    EXPECT(matchesLength(code(original.pulses,old),std::hypot(4.,4.4)-direct));
    EXPECT(matchesLength(code(original.pulses,old+1),std::hypot(4.,1.6)-direct));
    EXPECT(code(original.levels,old+2)>code(original.pulses,old+3)&&code(original.pulses,old+3)>0);

    Wall panel{9,{20,-5},{20,5},80,80,80,Material::Metal,0,1};
    const auto edge=buildVolume(ap,{panel},QRectF(30,-10,20,20),1,false);
    EXPECT(matchesLength(code(edge.pulses,centre(edge)+2),2.*std::hypot(2.,.5)-4.));
    EXPECT(edge.pulseReach>=2.*std::hypot(2.,.5));
    // In front of a finite mirror the last lit node borders an absent ray.
    // The nearest-node fetch must never invent a partial delay at that edge.
    panel.start.x=panel.end.x=12.;
    const auto mirror=buildVolume(ap,{panel},QRectF(-22,-30,20,60),1,false);
    const int base=centre(mirror),stride=4*mirror.nx;
    EXPECT(matchesLength(code(mirror.pulses,base),2.4));
    int transitions=0;
    for(int row=0;row<mirror.ny/2;++row){
        const int offset=base+row*stride;
        if(!code(mirror.pulses,offset)||code(mirror.pulses,offset+stride))continue;
        ++transitions;
        EXPECT(code(mirror.levels,offset+2)>0&&code(mirror.levels,offset+stride+2)==0);
        const double y=6.*row/(mirror.ny-1);
        EXPECT(matchesLength(code(mirror.pulses,offset),std::hypot(3.6,y)-std::hypot(1.2,y)));
    }
    EXPECT(transitions==1);
    // A very short detour is present (1). Beyond the pulse horizon,
    // retain physical power but suppress an incorrectly early arrival.
    for(double x:{.011,1277.5,1300.}){
        panel.start.x=panel.end.x=x;
        const auto v=buildVolume(ap,{panel},QRectF(-110,-10,20,20),1,false);
        const auto i=centre(v);
        EXPECT(code(v.levels,i+2)>0);
        EXPECT(code(v.pulses,i)==(x<1?1:x<1300?255:0));
        if(x>1280)EXPECT(v.echoReach==0.);
    }
}
void budget(){
    auto ap=station();
    const QRectF box(-100,-80,200,160);
    const auto single=buildVolume(ap,{},box,1,false);
    const auto many=buildVolume(ap,{},box,1,false,nullptr,12);
    EXPECT(single.wave.size()>many.wave.size()&&!many.wave.isEmpty());
    std::vector<Wall> panels;
    for(int i=1;i<=256;++i)panels.push_back({i,{5.*i,-80},{5.*i,80},0,0,0});
    const auto dense=buildVolume(ap,panels,box,1,false,nullptr,256);
    EXPECT(!dense.wave.isEmpty()&&dense.wave.size()<many.wave.size());
    const auto thin=buildVolume(ap,{},QRectF(-2,-30,1.,1.e5),1,false);
    EXPECT(thin.nx>2&&thin.ny>thin.nx&&thin.ny*thin.nz<=2048);
}
void limits(){
    auto ap=station();
    const QRectF box(-100,-80,200,160);
    std::atomic_bool cancel{true};
    auto empty=[](const Volume& v){
        return v.wave.isEmpty()&&v.levels.isEmpty()&&v.pulses.isEmpty()&&!v.nx&&!v.ny&&!v.nz;
    };
    EXPECT(empty(buildVolume(ap,{},box,1,false,&cancel)));
    EXPECT(empty(buildVolume(ap,{},QRectF(),1,false)));
    EXPECT(empty(buildVolume(ap,{},box,0,false)));
    EXPECT(empty(buildVolume(ap,{},box,topStorey+1,false)));
    EXPECT(empty(buildVolume(ap,std::vector<Wall>(257),box,1,false)));
    EXPECT(empty(buildVolume(ap,{},QRectF{0,0,1.e307,2.},1,false)));
    EXPECT(empty(buildVolume(ap,{},box,1,false,nullptr,0)));
    Wall invalid;
    invalid.roughMm=std::numeric_limits<double>::quiet_NaN();
    EXPECT(empty(buildVolume(ap,{invalid},box,1,false)));
    ap.at.x=std::numeric_limits<double>::quiet_NaN();
    EXPECT(empty(buildVolume(ap,{},box,1,false)));
}
}
int main(){
    freeSpace();samples();storeys();pulseGeometry();budget();limits();
    std::cout<<checks<<" volume checks, "<<failures<<" failures\n";
    return failures?1:0;
}
