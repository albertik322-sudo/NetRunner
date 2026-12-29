#include "RadioModel.h"
#include <iostream>

using namespace net::rf;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<16)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
static bool near(double a,double b,double tolerance=1.e-8){return std::abs(a-b)<tolerance;}
static Site radio(Band b={50,36,20}){return {1,{0,0},b,15.,.10,true,true,1,800,true};}
static constexpr Wall screen{5,{40,-5},{40,5},80,80,80,Material::Metal,0.,1};

static void elevatedEdges(){
    // Splitting the screen path in plan fixes its stationary height on a
    // vertical edge. Both endpoints must lie in the same storey.
    const auto ap=radio();
    for(double z:{-14.,-.001,0.,.001,14.}){
        const Point rx{100,0,z};
        const auto path=receive(ap,rx,{screen});
        EXPECT(path.edges.size()==2);
        for(const auto& edge:path.edges){
            const auto legA=std::hypot(40.,5.);
            const auto legB=std::hypot(60.,5.);
            EXPECT(near(edge.point.z,z*legA/(legA+legB)));
            EXPECT(near(edge.metres,.1*std::hypot(legA+legB,z)));
            EXPECT(near(edge.firstLeg,edge.metres*legA/(legA+legB)));
            EXPECT(near(edge.delay,(edge.metres-path.metres)*1e9/c0));
        }
    }
    EXPECT(receive(ap,{100,0,16.},{screen}).edges.empty());
}

static Path room(const Site& ap,const Point& rx,const std::vector<Wall>& walls={}){
    return receive(ap,rx,walls,-1.e9,8,nullptr,true);
}
static const Echo* findEcho(const Path& path,int id,int secondId=-1){
    for(const auto& ray:path.echoes)if(ray.id==id&&ray.secondId==secondId)return &ray;
    return nullptr;
}

static void horizontal(){
    // Independent ABCD transmission-line matrix for a 203 mm concrete
    // slab, TM admittance eps/sqrt(eps-sin^2(theta)), ITU-R P.2040-4.
    // 4 m in plan, heights 1.50 and 0.10 m. Include free-space phase.
    struct Expected {
        Band band;
        double bottom=0.,phaseB=0.,top=0.,phaseT=0.;
        double upDb=0.,upPhase=0.,downDb=0.,downPhase=0.;
    };
    constexpr Expected data[]={
        {{24,6,20},27.45662299647,.18101776953,11.02615207471,.64133005229,
                   17.75186508884,.32405697401,21.50300955897,-.76478115822},
        {{50,36,20},27.58223230866,2.36082646581,11.01711249097,2.93196437494,
                    18.31486003672,-.89600800506,21.54133427849,-.8058716834},
        {{60,113,20},27.68442363516,.37543310113,11.03641950261,-.88609951436,
                     18.33471956786,1.70904318662,21.58290257752,-2.51976099088}
    };
    for(const auto& row:data){
        auto ap=radio(row.band);
        for(int level:{1,4,16}){
            ap.at.z=elevation(level);
            const Point low{40,0,ap.at.z-14.},high{40,0,ap.at.z+14.};
            const auto off=receive(ap,low,{});
            EXPECT(off.echoes.empty()&&off.slabs==0&&near(off.signal,ap.direct(low)));
            const auto down=room(ap,low);
            const auto up=room(ap,high);
            auto end=ap;end.at=low;
            const auto back=room(end,ap.at);
            EXPECT(down.echoes.size()==4&&up.echoes.size()==4&&back.echoes.size()==4);
            EXPECT(near(down.signal,up.signal)&&near(down.pointLevel,up.pointLevel));
            // The local spatial mean follows the receiver. The point field
            // and delay spread are reciprocal when exchanging the endpoints.
            EXPECT(near(down.spread,back.spread)&&near(down.pointLevel,back.pointLevel));
            EXPECT(near(down.metres,std::hypot(4.,1.4))&&near(down.directLevel,off.directLevel));
            for(const auto& ray:down.echoes){
                const bool floor=ray.id==floorEchoId;
                if(ray.twice()){
                    const double vertical=floor?7.4:4.6;
                    EXPECT((floor||ray.id==ceilingEchoId)&&ray.secondId==(floor?ceilingEchoId:floorEchoId));
                    EXPECT(near(ray.metres,std::hypot(4.,vertical)));
                    EXPECT(near(ray.firstLeg,ray.metres*1.5/vertical)&&near(ray.middleLeg,ray.metres*3./vertical));
                    EXPECT(near(ray.point.z,ap.at.z+(floor?-15.:15.))&&near(ray.second.z,ap.at.z+(floor?15.:-15.)));
                    EXPECT(near(ray.point.x,40.*1.5/vertical)&&near(ray.second.x,40.*4.5/vertical));
                    EXPECT(near(ray.angle,ray.secondAngle)&&near(ray.angle,std::atan2(4.,vertical)*180./pi));
                    EXPECT(near(ray.reflectionDb,floor?row.upDb:row.downDb));
                    EXPECT(near(ray.phase,floor?row.upPhase:row.downPhase));
                    EXPECT(near(ray.delay,floor?13.92287299583:6.19754163918));
                    const auto reverse=findEcho(back,ray.secondId,ray.id);
                    EXPECT(reverse&&near(reverse->point.x,ray.second.x)&&near(reverse->phase,ray.phase));
                    continue;
                }
                const double dz=floor?1.6:4.4;
                EXPECT((floor||ray.id==ceilingEchoId)&&!ray.twice());
                EXPECT(near(ray.point.z,ap.at.z+(floor?-15.:15.)));
                EXPECT(near(ray.point.x,40.*1.5/dz)&&near(ray.point.y,0.));
                EXPECT(near(ray.metres,std::hypot(4.,dz))&&near(ray.firstLeg,ray.metres*1.5/dz));
                EXPECT(near(ray.angle,std::atan2(4.,dz)*180./pi));
                EXPECT(near(ray.reflectionDb,floor?row.bottom:row.top));
                EXPECT(near(ray.phase,floor?row.phaseB:row.phaseT));
                EXPECT(near(ray.delay,(ray.metres-down.metres)*1e9/c0));
                EXPECT(near(ray.dbm,ap.atDistance(ray.metres)-ray.reflectionDb));
                auto mirrored=findEcho(up,floor?ceilingEchoId:floorEchoId);
                auto reverse=findEcho(back,ray.id);
                EXPECT(mirrored&&near(mirrored->phase,ray.phase)&&near(mirrored->dbm,ray.dbm));
                EXPECT(reverse&&near(reverse->point.x,ray.point.x)&&near(reverse->firstLeg,ray.metres-ray.firstLeg));
            }
        }
    }
}

static void partitions(){
    auto ap=radio();
    const Point rx{100,0};
    // The same wall on either leg, or exactly at the bounce. In the last
    // case the shared floor/wall seam must not create an unobstructed ray.
    for(double x:{25.,49.9999,50.,50.0001,75.}){
        Wall wall{6,{x,-40},{x,40},7,7,7};
        const auto forward=room(ap,rx,{wall});
        auto end=ap;end.at=rx;
        const auto back=room(end,ap.at,{wall});
        EXPECT(forward.echoes.size()==4&&near(forward.signal,back.signal));
        wall.start.x=wall.end.x=-x;
        const auto flipped=room(ap,{-100,0},{wall});
        EXPECT(near(forward.pointLevel,flipped.pointLevel)&&near(forward.signal,flipped.signal));
        for(const auto& ray:forward.echoes){
            EXPECT(near(ray.wallLoss,7.));
            const auto mirror=findEcho(flipped,ray.id,ray.secondId);
            EXPECT(mirror&&near(mirror->point.x,-ray.point.x)&&near(mirror->phase,ray.phase));
        }
    }
    // At exactly the same seam only the occupied side of the slab counts.
    Wall below{7,{50,-40},{50,40},3,3,3},aboveRoom=below;
    below.storey=3;aboveRoom.storey=5;aboveRoom.id=8;
    auto upstairs=ap;upstairs.at.z=elevation(4);
    const auto adjacent=room(upstairs,{100,0,elevation(4)},{below,aboveRoom});
    EXPECT(adjacent.echoes.size()==4&&near(adjacent.signal,room(ap,rx).signal));
    for(const auto& ray:adjacent.echoes)EXPECT(near(ray.wallLoss,0.));
    const Wall entry{2,{20,-30},{20,30},3,3,3};
    const Wall exit{3,{80,-30},{80,30},6,6,6};
    const auto both=room(ap,rx,{entry,exit});
    // Two single and two paired slab echoes, plus a wall pair from exit to entry.
    EXPECT(both.echoes.size()==5&&near(both.wallLoss,9.));
    EXPECT(findEcho(both,floorEchoId)&&findEcho(both,ceilingEchoId));
    const auto pair=findEcho(both,exit.id,entry.id);
    EXPECT(pair&&pair->secondId==entry.id);
    for(const auto& ray:both.echoes)EXPECT(near(ray.wallLoss,9.));
    // Ceiling and floor see opposite sides of the inter-storey slab.
    auto left=entry;left.start.x=left.end.x=30;
    auto right=exit;right.start.x=right.end.x=70;right.storey=2;
    const auto multi=room(ap,{100,0,30},{left,right});
    const auto reflected=findEcho(multi,floorEchoId),above=findEcho(multi,ceilingEchoId);
    EXPECT(multi.slabs==1&&near(multi.slabLoss,50.21938088613)&&near(multi.wallLoss,multi.slabLoss+9.));
    EXPECT(reflected&&near(reflected->wallLoss,49.58116797834+3.));
    EXPECT(above&&near(above->wallLoss,49.58116797834+6.));
    for(const auto& ray:multi.echoes){
        EXPECT(near(ray.metres,std::hypot(10.,6.))&&near(ray.reflectionDb,18.27577849739));
        EXPECT(near(ray.phase,-3.07831181562));
    }
}

static void angledGlass(){
    // Independent ABCD matrices. For 2.5 mm glass use TE, normal loss
    // 1.662 dB at 5180 MHz, and 4 m normal offset over 5 m in plan.
    // Test both legs and both exact reflection seams at unequal heights.
    const auto ap=radio();
    for(double x:{5.,40.*1.5/4.4,40.*1.5/1.6,39.}){
        const Wall glass{6,{x,-40},{x,60},0,0,0,Material::Glass,0.,1};
        const auto p=room(ap,{40,30,-14},{glass});
        EXPECT(near(p.wallLoss,2.53171830878)&&near(p.throughPhase,-.71634849826));
        const auto bottom=findEcho(p,floorEchoId),top=findEcho(p,ceilingEchoId);
        EXPECT(bottom&&near(bottom->wallLoss,2.57447472798)&&near(bottom->phase,-2.94072066352));
        EXPECT(top&&near(top->wallLoss,3.62363843006)&&near(top->phase,-2.51327593826));
    }
}

static void edgeReference(){
    // Four uncombined cotangent terms, eqs. 157-164 of Sionna RT,
    // F(x)=sqrt(j*pi*x)*erfcx(sqrt(j*x)), computed in SciPy. Each
    // leg is inclined, so the distance parameter includes sin^2(beta).
    struct Case {Band band;double x=0,d=0,h=0,loss=0,phase=0;};
    constexpr Case data[]={
        {{24,6,20},40,100,5,16.68059990324,3.04356073528},
        {{50,36,20},40,100,5,19.60077093647,.00769834531},
        {{60,113,20},40,100,5,20.54468698353,-1.44858889406},
        {{24,6,20},5,13,1.9,18.07893340941,-2.53136031201},
        {{50,36,20},5,13,1.9,20.75657409129,1.37506713998},
        {{60,113,20},5,13,1.9,21.65785886546,.24830120970}
    };
    for(const auto& row:data){
        const auto ap=radio(row.band);
        Wall w=screen;w.start={row.x,-row.h};w.end={row.x,160};
        const Point rx{row.d,0,14.};
        const auto path=receive(ap,rx,{w});
        EXPECT(!path.edges.empty());
        if(path.edges.empty())continue;
        const auto& edge=path.edges.front();
        EXPECT(edge.side==0&&near(edge.edgeDb,row.loss,.0001)&&near(edge.phase,row.phase,.00001));
        auto end=ap;end.at=rx;
        auto back=receive(end,ap.at,{w});
        EXPECT(near(path.spread,back.spread)&&near(path.pointLevel,back.pointLevel));
        std::swap(w.start,w.end);
        const auto flipped=receive(ap,rx,{w});
        EXPECT(near(path.signal,flipped.signal)&&near(path.pointLevel,flipped.pointLevel));
        w.start.x=w.end.x=-row.x;
        const auto mirrored=receive(ap,{-row.d,0,-14.},{w});
        EXPECT(near(path.signal,mirrored.signal)&&near(path.pointLevel,mirrored.pointLevel));
    }
}

static void mixedReflections(){
    // Two perpendicular planes. Sionna RT 2.2.1 returns (2,0,.825) m,
    // (4.44444,1.22222,0) m and 3.64001 ns excess delay for wall + floor.
    const Wall metal{1,{-1000,0},{1000,0},80,80,80,Material::Metal,0.,1};
    const Point rx{80,30,-3};
    // Independent TE metal interface and TM concrete ABCD matrix.
    struct Coefficients {
        Band band;
        double groundDb=0.,groundPhase=0.,roofDb=0.,roofPhase=0.;
    };
    constexpr Coefficients refs[]={
        {{24,6,20},16.22818622876,.94942075964,22.88726388045,-2.30506206713},
        {{50,36,20},16.01777497772,1.04327574793,22.74309410774,-.64115853938},
        {{60,113,20},16.0308186248,1.92196544355,22.77448744688,1.17716084268}
    };
    for(const auto& row:refs){
        auto ap=radio(row.band);
        ap.at={0,10,0};
        const auto path=room(ap,rx,{metal});
        EXPECT(path.echoes.size()==7);
        auto end=ap;end.at=rx;
        const auto back=room(end,ap.at,{metal});
        EXPECT(near(path.spread,back.spread)&&near(path.pointLevel,back.pointLevel));
        for(const int plane:{floorEchoId,ceilingEchoId}){
            const auto ray=findEcho(path,metal.id,plane),other=findEcho(back,plane,metal.id);
            EXPECT(ray&&other);
            if(!ray||!other)continue;
            const bool floor=plane==floorEchoId;
            EXPECT(ray->twice()&&near(ray->point.x,20.)&&near(ray->point.y,0.));
            EXPECT(near(ray->point.z,floor?-6.75:8.25));
            EXPECT(near(ray->second.x,floor?400./9.:400./11.));
            EXPECT(near(ray->second.y,floor?110./9.:90./11.));
            EXPECT(near(ray->second.z,floor?-15.:15.));
            EXPECT(near(ray->delay,floor?3.64001:4.27616,.0001));
            EXPECT(near(ray->reflectionDb,floor?row.groundDb:row.roofDb));
            EXPECT(near(ray->phase,floor?row.groundPhase:row.roofPhase));
            EXPECT(near(ray->dbm,ap.atDistance(ray->metres)-ray->reflectionDb));
            EXPECT(near(ray->firstLeg,ray->metres*.25));
            EXPECT(near(other->firstLeg,ray->metres-ray->firstLeg-ray->middleLeg));
            EXPECT(near(ray->angle,other->secondAngle)&&near(ray->secondAngle,other->angle));
            EXPECT(near((ray->point-other->second).length(),0.)&&near((ray->second-other->point).length(),0.));
            EXPECT(near(ray->phase,other->phase)&&near(ray->dbm,other->dbm));
            // A partition cuts either leg or their exact join at the slab.
            for(double x:{10.,30.,ray->second.x,65.}){
                const Wall pane{8,{x,-60},{x,60},7,7,7};
                const auto screened=room(ap,rx,{metal,pane});
                const auto backwards=room(end,ap.at,{metal,pane});
                const auto a=findEcho(screened,metal.id,plane),b=findEcho(backwards,plane,metal.id);
                EXPECT(a&&b&&near(a->wallLoss,7.)&&near(b->wallLoss,7.));
                EXPECT(a&&b&&near(a->dbm,ray->dbm-7.)&&near(a->phase,b->phase));
            }
        }
        EXPECT(receive(ap,rx,{metal}).echoes.size()==1);
        auto flipped=metal;std::swap(flipped.start,flipped.end);
        EXPECT(near(room(ap,rx,{flipped}).signal,path.signal));
        auto shortWall=metal;shortWall.start.x=20.1;
        EXPECT(room(ap,rx,{shortWall}).echoes.size()==4);
        const auto seam=room(ap,{80,10,0},{metal});
        EXPECT(seam.echoes.size()==5); // wall and slab intersect at a single vertex
        ap.measured=false;
        EXPECT(room(ap,rx,{metal}).echoes.size()==3);
        ap.measured=true;ap.reflections=false;
        EXPECT(room(ap,rx,{metal}).echoes.empty());
    }
    // On the way upstairs only the lower wall can intercept the bottom
    // bounce and only the upper wall the ceiling bounce. One slab crossing
    // remains on each ray, at the unfolded incidence.
    auto ap=radio();ap.at={0,10};
    auto above=metal;above.storey=2;above.id=3;
    const auto levels=room(ap,{80,30,27},{metal,above});
    const auto ground=findEcho(levels,metal.id,floorEchoId),roof=findEcho(levels,above.id,ceilingEchoId);
    EXPECT(ground&&near(ground->point.z,-14.25)&&near(ground->wallLoss,floorSurface(ap.band,5.7/ground->metres).loss));
    EXPECT(roof&&near(roof->point.z,15.75)&&near(roof->wallLoss,floorSurface(ap.band,6.3/roof->metres).loss));
    EXPECT(!findEcho(levels,above.id,floorEchoId)&&!findEcho(levels,metal.id,ceilingEchoId));
}

static void controls(){
    auto ap=radio();
    const Point rx{40,0};
    const auto middle=room(ap,rx);
    EXPECT(middle.echoes.size()==4);
    for(const auto& ray:middle.echoes){
        if(ray.twice()){
            EXPECT(near(ray.metres,std::sqrt(52.))&&near(ray.phase,3.10084048871));
            EXPECT(near(ray.reflectionDb,19.3657282377));
            continue;
        }
        EXPECT(near(ray.metres,5.)&&near(ray.angle,std::acos(.6)*180./pi));
        EXPECT(near(ray.phase,-1.86955745621)&&near(ray.reflectionDb,14.37813998076));
    }
    AngularGrid grid;
    EXPECT(near(middle.signal,receive(ap,rx,{},-130.,8,&grid,true).signal));
    EXPECT(receive(ap,rx,{},-130.,1,&grid,true).echoes.size()==1);
    EXPECT(receive(ap,rx,{},-130.,0,&grid,true).echoes.empty());
    EXPECT(receive(ap,rx,{}).echoes.empty());
    ap.reflections=false;
    EXPECT(room(ap,rx).echoes.empty());
}

int main(){
    mixedReflections();
    elevatedEdges();
    horizontal();
    partitions();
    angledGlass();
    edgeReference();
    controls();
    std::cout<<"room physics checks "<<checks<<" failed "<<failures<<"\n";
    return failures?1:0;
}
