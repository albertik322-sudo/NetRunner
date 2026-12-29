// NetCat. This is the offline pixel artist, not part of the application.
// A cell is the native on-screen size. Parts share an integer grid and palette.
// The direction of a stride changes, the side of the cybernetic eye never does.
#pragma once

#include <QImage>
#include <QPainter>
#include <QVarLengthArray>
#include <algorithm>
#include <array>
#include <cmath>

namespace kitten {
constexpr int W=128, H=112, steps=12;
enum Pose : int { Sit, Walk, Held, Fall, Land, Wash, Stretch, Sleep, Play, Listen, WalkLeft, Count };
enum Eyes : int { Open, Soft, Closed, Happy, Wide };
enum Mouth : int { Smile, Tongue, Yawn, Round, Grin };
enum class Paw { Near, Far, Pads };
enum : QRgb {
    ink=0xff070818, deep=0xff100c20, coal=0xff171328, fur=0xff231c35,
    dusk=0xff2e2542, mauve=0xff403353, plum=0xff594061, smoke=0xff785778,
    night=0xff141730, navy=0xff202446, blue=0xff2c3561, slate=0xff455286,
    steel=0xff727dab, silver=0xffafbce3, ice=0xffd5efff, white=0xffffffff,
    mulberry=0xff421339, wine=0xff721849, berry=0xffae2366, rose=0xffdf357e,
    blush=0xffff6198, petal=0xffffacca, purple=0xff63217a, violet=0xff9a53b5,
    neon=0xffff21b4, gum=0xffff61d0, flare=0xffffb1ea,
    abyss=0xff082653, ocean=0xff075683, azure=0xff008fc4, sky=0xff19c8ef,
    cyan=0xff4cefff, frost=0xffb7fcff
};

using Points = std::initializer_list<QPoint>;
using Keys = std::array<int,steps>;
constexpr int wave(int f) {
    return Keys{0,2,3,4,3,2,0,-2,-3,-4,-3,-2}[(f+steps)%steps];
}

// Small, reproducible raster primitives. No antialiasing, system fonts or
// fractional texture coordinates. Local coordinates let the ears, muzzle,
// forepaws and clothing move independently of their supporting joints.
struct Pen {
    QImage& image;
    int ox=0,oy=0;
    bool reverse=false;

    explicit Pen(QImage& canvas,int x=0,int y=0,bool flip=false)
        : image(canvas),ox(x),oy(y),reverse(flip) {}
    Pen offset(int dx,int dy) const { return Pen(image,ox+dx,oy+dy,reverse); }
    void dot(int x,int y,QRgb c) const {
        x+=ox;
        y+=oy;
        if(reverse)x=W-1-x;
        if(image.valid(x,y))image.setPixel(x,y,c);
    }
    void box(int x,int y,int w,int h,QRgb c) const {
        for(int j=0;j<h;++j)for(int i=0;i<w;++i)dot(x+i,y+j,c);
    }
    void oval(int x,int y,int rx,int ry,QRgb c) const {
        for(int j=-ry;j<=ry;++j){
            int span=rx;
            while(span>0&&span*span*ry*ry+j*j*rx*rx>rx*rx*ry*ry)--span;
            box(x-span,y+j,2*span+1,1,c);
        }
    }
    void line(QRgb c,Points path,int radius=0) const {
        QPoint a=*path.begin();
        for(auto b:path){
            const int dx=b.x()-a.x(),dy=b.y()-a.y();
            int n=(std::max)({1,std::abs(dx),std::abs(dy)});
            for(int i=0;i<=n;++i){
                int x=a.x()+(i*dx+(dx>=0?n:-n)/2)/n;
                int y=a.y()+(i*dy+(dy>=0?n:-n)/2)/n;
                if(radius)oval(x,y,radius,radius,c);else dot(x,y,c);
            }
            a=b;
        }
    }
    void fill(QRgb c,Points path) const {
        // Sample at pixel centres. Include the one-pixel ridges along edges.
        int top=path.begin()->y(),bottom=top;
        for(auto b:path){top=(std::min)(top,b.y());bottom=(std::max)(bottom,b.y());}
        QVarLengthArray<int,32> cuts;
        for(int y=top;y<bottom;++y){
            cuts.clear();
            auto a=*(path.end()-1);
            for(auto b:path){
                if((a.y()>y)!=(b.y()>y)){
                    auto l=a.y()<b.y()?a:b,h=a.y()<b.y()?b:a;
                    int d=2*(h.y()-l.y());
                    cuts.append((l.x()*d+(2*(y-l.y())+1)*(h.x()-l.x())+d/2)/d);
                }
                a=b;
            }
            std::sort(cuts.begin(),cuts.end());
            for(int i=1;i<cuts.size();i+=2)box(cuts[i-1],y,cuts[i]-cuts[i-1],1,c);
        }
        line(c,path);
        line(c,{*path.begin(),*(path.end()-1)});
    }
};

struct Cat {
    QImage im = QImage(W,H,QImage::Format_ARGB32);
    Cat(){im.fill(Qt::transparent);}

    // The ear tips fold outwards when picked up. Two independent hinges
    // keep the piercings attached to the tip when he pricks up an ear.
    static void ears(const Pen& p,int tuck,int flick) {
        const int ax=40-tuck-flick,ay=4+tuck+2*flick;
        const int bx=94+tuck/2,by=11+tuck-flick;
        p.fill(ink,{{28,32},{29,22},{32,13},{ax-2,ay+2},{ax,ay},{ax+3,ay+1},{ax+10,ay+7},{56,23},{44,32}});
        p.fill(mulberry,{{30,28},{32,16},{ax,ay+2},{ax+6,ay+6},{52,21},{41,27}});
        p.fill(dusk,{{32,22},{ax-2,ay+6},{ax+1,ay+3},{ax+7,ay+8},{53,23},{40,25},{32,30}});
        p.fill(berry,{{32,24},{33,16},{ax,ay+5},{ax+6,ay+10},{47,22},{35,27}});
        p.fill(rose,{{33,23},{34,17},{ax,ay+6},{ax+5,ay+11},{41,17},{44,20},{37,18},{39,21}});
        p.line(blush,{{34,19},{ax,ay+7},{ax+1,ay+7}});
        p.line(neon,{{29,26},{30,20},{33,12+tuck/2},{ax-1,ay+1},{ax,ay+2}});
        p.line(gum,{{31,17+tuck},{33,12+tuck},{ax-1,ay+2}});
        p.line(berry,{{ax+1,ay+2},{ax+6,ay+6},{49,17}});
        p.line(violet,{{ax+2,ay+1},{ax+7,ay+6},{ax+10,ay+10}});
        p.fill(mulberry,{{31,28},{32,21},{34,24},{34,20},{38,24},{39,20},{44,23},{44,21},{49,20},{48,29}});

        p.fill(ink,{{67,25},{75,18},{bx-8,by+2},{bx-1,by-1},{bx+1,by},{bx+1,by+9},{92,32},{87,40},{74,30}});
        p.fill(dusk,{{70,24},{81,17},{bx-2,by+1},{bx,by+8},{90,33},{86,37}});
        p.fill(mulberry,{{73,25},{84,18},{bx-3,by+3},{bx-2,by+11},{88,33},{84,34}});
        p.fill(berry,{{76,25},{82,20},{bx-4,by+5},{bx-3,by+9},{87,32}});
        p.fill(rose,{{79,25},{86,19},{bx-4,by+5},{bx-5,by+10},{88,27},{87,24},{84,27}});
        p.line(blush,{{82,24},{86,20},{bx-5,by+7}});
        p.line(berry,{{69,23},{78,17},{bx-3,by},{bx-1,by}});
        p.line(gum,{{73,21},{78,18},{bx-5,by+1}});
        p.line(slate,{{bx,by},{bx+1,by+6},{91,33},{88,38}});
        p.line(sky,{{bx,by+1},{bx+1,by+5},{bx,by+11}});
        p.fill(mulberry,{{74,26},{80,23},{79,25},{84,24},{81,27},{86,26},{84,29},{88,29},{85,35}});
        auto ring=p.offset(bx-2,by+10);
        ring.line(berry,{{1,4},{-2,13}},1);
        ring.line(gum,{{1,6},{-2,12}});
        for(int i:{0,5}){
            auto q=ring.offset(-i/5,i);
            q.fill(ink,{{-3,-1},{-2,-3},{3,-1},{3,2},{2,3},{-3,1}});
            q.line(steel,{{-2,0},{-2,-2},{2,-1},{2,1}});
            q.line(i?azure:cyan,{{-1,-1},{2,0},{2,1}});
            q.line(i?violet:sky,{{-2,1},{1,2}});
            q.dot(-1,-1,frost);
        }
    }

    static void cheeks(const Pen& p,int breeze) {
        p.fill(ink,{{29,29},{36,23},{49,18},{60,17},{73,21},{82,26},{90,36},{90,40},{94,44},
                    {90,44},{93,48},{88,48},{90,52},{85,51},{82,55},{74,56},{63,59},{47,58},
                    {36,54},{30,51},{24,48},{28,47},{22,43},{25,42},{21,39},{25,38},{21,35},{26,34},{24,32}});
        p.fill(fur,{{26,35},{34,26},{46,21},{58,18},{71,21},{81,27},{88,38},{89,42},{91,43},
                    {87,44},{90,47},{85,47},{87,50},{83,50},{79,54},{60,58},{48,57},{33,52},{26,48},
                    {30,47},{25,43},{29,42},{24,39},{30,38},{24,35}});
        p.fill(dusk,{{30,32},{38,25},{46,22},{43,25},{52,21},{50,25},{62,18},{68,21},{59,26},
                     {67,23},{59,32},{55,36},{52,30},{45,27},{37,30},{32,35},{25,35}});
        p.fill(mauve,{{26,35},{35,28},{34,26},{42,24},{38,27},{43,26},{35,31}});
        p.fill(coal,{{62,31},{69,24},{78,29},{89,39},{84,48},{79,52},{65,55},{52,54},{44,52},
                     {36,48},{39,42},{54,40},{58,33},{58,37}});
        p.fill(dusk,{{27,40},{34,34},{45,37},{53,38},{58,36},{63,39},{75,42},{83,46},{71,49},
                     {62,48},{56,47},{47,49},{37,46}});
        p.fill(mauve,{{42,41},{50,38},{57,39},{54,41},{56,42},{49,44}});
        p.fill(mauve,{{60,41},{63,40},{71,43},{68,45},{62,44}});
        // Tufts on the left pick up the pink key light, cool light on the right.
        p.line(berry,{{31,28},{24,32},{30,31},{23,35},{29,36},{23,39},{27,42},{24,43},{29,47},{26,48},{34,52},{42,55}});
        p.fill(neon,{{23,35},{34,29},{31,32},{36,31},{29,35},{32,36}});
        p.line(gum,{{21,35},{26,34},{31,31}});
        p.line(gum,{{26,31},{29,30},{32,28}});
        p.line(rose,{{24,39},{30,38},{27,40},{30,42}});
        p.line(neon,{{23,43},{29,45},{27,46},{35,50},{32,50},{38,53}});
        p.line(gum,{{25,48},{30,49},{33,51}});
        p.line(berry,{{36,51},{42,54},{47,55}});
        p.line(purple,{{86,35},{90,41},{93,44},{87,43},{91,47},{86,47},{89,51},{84,50},{81,53},{76,55}});
        p.line(violet,{{90,41},{92,43},{89,43}});
        p.line(steel,{{89,48},{88,48},{90,50},{85,49}});
        p.line(sky,{{91,35},{89,39},{91,41}});
        p.line(slate,{{72,22},{79,25},{76,25},{80,27}});
        p.line(mauve,{{54,23},{52,28},{56,24}});
        p.line(mauve,{{49,26},{53,30}});
        p.line(mauve,{{63,25},{60,29}});
        p.line(dusk,{{45,51},{53,54},{52,52},{56,54},{62,54},{66,53}});
        // The fringe lags behind the ear motion.
        Pen q=p.offset(breeze,0);
        q.fill(deep,{{43,21},{51,19},{45,17},{54,17},{50,14},{59,17},{59,14},{67,20},{72,19},
                     {66,23},{57,22},{47,28},{52,22}});
        q.fill(purple,{{46,21},{54,18},{48,16},{57,17},{54,14},{64,18},{68,21},{58,20},{49,26},{53,21}});
        q.fill(neon,{{42,21},{53,18},{48,16},{59,18},{54,14},{64,18},{67,21},{59,19},{53,22},{49,25},{54,19}});
        q.line(gum,{{44,21},{54,18},{50,17},{59,18}});
        q.line(gum,{{59,15},{66,19},{65,16},{68,20}});
        q.line(flare,{{51,17},{55,17},{58,18}});
        q.line(berry,{{49,26},{59,20},{64,21}});
        q.dot(56,15,petal);
    }

    static void eye(const Pen& p,Eyes how,bool lens,int look,int phase) {
        const int half=how==Wide?8:7;
        if(how==Closed||how==Happy){
            const int arch=how==Happy?-2:2;
            p.line(ink,{{-6,0},{-3,arch},{2,arch},{6,0}},1);
            p.line(lens?neon:sky,{{-5,0},{-2,arch},{2,arch},{5,0}});
            p.line(lens?gum:cyan,{{-2,arch},{1,arch}});
            return;
        }
        // Rim, iris, lower crescent, pupil and the pair of catchlights.
        const int lift=how==Wide?-1:0;
        p.oval(0,lift,8+(lens?1:0),half+1,ink);
        p.oval(0,0,7+(lens?1:0),half-1,lens?mulberry:abyss);
        p.oval(look,1,6,6,lens?berry:ocean);
        p.oval(look,2,6,5,lens?rose:azure);
        p.oval(look,2,5,4,lens?neon:sky);
        p.line(lens?gum:cyan,{{-5,3},{-4,5},{-2,6},{2,6},{5,4}},1);
        p.line(lens?flare:frost,{{-4,5},{-2,6},{0,6}});
        p.line(lens?rose:azure,{{2,5},{3,6}});
        p.dot(-5,1,lens?gum:sky);
        if(lens){
            p.oval(look-1,0,4,5,mulberry);
            p.oval(look-1,0,3,4,deep);
            p.line(neon,{{-7,1},{-5,-3},{0,-5},{4,-3},{6,0},{5,3},{2,5}});
            p.line(berry,{{look-1,-4},{look+2,-2},{look+2,2},{look-2,4}});
            p.line(gum,{{look,0},{7,1}});p.dot(look,0,flare);
            p.box(-6,1,3,1,gum);
            p.box(0,3,1,3,flare);
            p.dot(5,-2,petal);
            p.dot(3,3,white);
            p.dot(1+phase,5,flare);
        }else{
            p.oval(look+1,-1,how==Wide?5:4,5,ink);
            p.oval(look+2,1,3,3,ink);
            p.line(blue,{{-6,-1},{-5,-3},{-2,-5}});
            p.box(-6,1,1,3,ice);
            p.line(azure,{{-5,-3},{-6,-1},{-6,1}});
            p.dot(-4,3,white);
            p.dot(3,4,frost);
        }
        p.oval(look-2,-3,2,2,lens?gum:ice);
        p.box(look-3,-4,2,2,white);
        p.dot(look-1,-3,white);
        p.dot(look+3,0,lens?flare:white);
        if(how==Soft){
            p.fill(fur,{{-8,-7},{8,-7},{8,0},{4,-1},{0,-2},{-5,-1},{-8,1}});
            p.line(ink,{{-7,1},{-5,-1},{0,-2},{5,-1},{7,0}},1);
            p.dot(look-2,0,ice);
        }
    }

    static void visor(const Pen& p,Eyes how,int phase) {
        // A titanium eyebrow and hinged tab around the magenta optic.
        p.fill(ink,{{-11,1},{-11,-3},{-7,-9},{-3,-10},{4,-13},{3,-9},{10,-7},
                    {14,-2},{14,1},{12,3},{10,3},{8,6},{6,6},{7,1},{5,-4},{0,-6},{-6,-5}});
        p.fill(mauve,{{-10,0},{-10,-3},{-5,-9},{3,-12},{1,-8},{9,-6},{13,-1},
                      {13,1},{10,1},{8,5},{7,5},{8,-1},{5,-5},{1,-6},{-5,-5}});
        p.fill(slate,{{-10,-2},{-6,-8},{2,-11},{0,-8},{8,-6},{11,0},{8,-1},{6,-4},{2,-6},{-4,-6}});
        p.line(steel,{{-10,-2},{-6,-7},{2,-11},{0,-8},{8,-6},{11,-1},{13,0}});
        p.line(steel,{{-8,-4},{-5,-7},{0,-8},{7,-6},{10,-3}});
        p.line(silver,{{-9,-3},{-6,-7},{0,-10}});
        p.line(smoke,{{-6,-6},{0,-7},{5,-6}});
        p.line(how==Closed?berry:neon,{{-9,1},{-7,-2},{-3,-5},{1,-5},{5,-3}});
        p.line(steel,{{8,4},{10,1},{9,0}});
        p.line(violet,{{-4,7},{0,8},{4,7},{7,5}});
        p.oval(7,-4,1,1,night);
        p.dot(7,-4,phase?sky:steel);
        p.dot(11,0,neon);p.dot(12,1,gum);
    }

    static void muzzle(const Pen& p,Mouth mouth,int lick) {
        const int low=mouth==Yawn?12:mouth==Tongue?7+lick:8;
        if(mouth==Round){
            p.oval(0,6,3,3,ink);
            p.oval(0,7,2,1,rose);
        }else if(mouth!=Smile){
            p.fill(ink,{{-6,3},{-4,low-1},{-2,low+1},{1,low+1},{4,low-1},{6,3},{0,1}});
            p.oval(0,low-2,4,2,wine);
            p.oval(0,low-1,3,2,rose);
            p.box(-2,low,5,1,blush);p.box(0,low-2,1,2,berry);
            if(mouth==Tongue){
                p.fill(rose,{{-3,5},{2,5},{1,low+1},{-2,low+2},{-4,low-1}});
                p.line(blush,{{-3,6},{-3,low},{-2,low+1},{0,low+1}});
                p.box(-1,5,1,3,berry);
            }else{
                p.dot(-4,4,ice);p.dot(4,4,ice);
                p.dot(0,low-1,blush);
            }
        }
        p.line(ink,{{-9,1},{-7,3},{-4,3},{0,1},{3,3},{6,3},{8,2}});
        p.line(ink,{{0,1},{0,-1}});
        p.fill(deep,{{-4,-3},{-3,-4},{3,-3},{4,-2},{0,1}});
        p.line(rose,{{-3,-3},{2,-3},{0,0},{-2,-2}});
        p.line(blush,{{-3,-3},{0,-3},{2,-2}});
        p.box(-2,-3,2,1,petal);
    }

    static void whiskers(const Pen& p,int s,int flex,int shorten) {
        const int tip=44-shorten;
        for(int i=-1;i<=1;++i){
            int x=s*(tip-(i==0?0:i<0?3:6)),y=8+4*s+(s>0?5:7)*i+flex;
            auto a=QPoint(s*16,9+2*i+2*s);
            auto b=QPoint(s*(29-shorten/2),6+4*i+3*s+flex);
            auto c=QPoint(s*(tip-6),y);
            p.line(abyss,{a+QPoint(0,1),b+QPoint(0,1),c+QPoint(0,1),{x,y+1}});
            p.line(cyan,{a,b,c,{x,y}});
            p.line(frost,{b,c});
            p.oval(x,y,2,2,ocean);
            p.oval(x,y,1,1,cyan);
            p.dot(x,y,sky);
        }
    }

    void head(int x,int y,int f,Eyes eyes=Open,Mouth mouth=Grin,int look=0,int tuck=0,
              int flick=0,int lick=0,int shorten=0) {
        Pen p(im,x-59,y-36);
        int flex=wave(f)/3;
        ears(p,tuck,flick);
        cheeks(p,wave(f-1)/4);
        eye(p.offset(47+look,34),eyes,false,look,wave(f)/2);
        eye(p.offset(72+look,37),eyes,true,look,wave(f)/2);
        visor(p.offset(72+look,37),eyes,wave(f)>0);
        muzzle(p.offset(58+2*look,42),mouth,lick);
        for(int s:{-1,1})whiskers(p.offset(59+look,36),s,flex,s<0?shorten:(std::min)(shorten,6));
    }

    // A soft tail follows seven joints. Bend at the base, then the tip. Use
    // integer Catmull-Rom interpolation to keep both glowing rings on the fur.
    static void tail(const Pen& p,const std::array<QPoint,7>& joints,bool sleeping=false) {
        constexpr std::array<int,7> radii{5,6,6,7,8,7,4};
        enum { subdivisions=8, end=6*subdivisions };
        auto at=[&](int i){return joints[std::clamp(i,0,6)];};
        std::array<QPoint,end+1> path;
        for(int k=0;k<=end;++k){
            const int i=k/subdivisions,t=k%subdivisions;
            auto a=at(i-1),b=at(i),c=at(i+1),d=at(i+2);
            const auto v=(c-a)*64*t+(a*2-b*5+c*4-d)*8*t*t+(b*3-a-c*3+d)*t*t*t;
            auto round=[](int n){return (n+(n<0?-512:512))/1024;};
            path[k]=b+QPoint(round(v.x()),round(v.y()));
        }
        auto radius=[&](int k){
            int i=k/subdivisions,t=k%subdivisions;
            return (radii[i]*(8-t)+radii[(std::min)(i+1,6)]*t+4)/8;
        };
        auto layer=[&](int dx,int dy,int inset,QRgb color,int from=0,int to=end){
            for(int k=from;k<=to;++k){
                int r=(std::max)(1,radius(k)-inset);
                p.oval(path[k].x()+dx,path[k].y()+dy,r,r,color);
            }
        };
        layer(0,0,-1,ink);
        layer(0,0,0,blue);
        layer(-1,-1,1,berry,9);
        layer(-1,-1,1,neon,26,41);
        layer(1,0,1,azure,38);
        layer(0,0,1,fur);
        layer(-1,-1,2,mulberry,10);
        layer(1,0,2,ocean,40);
        layer(0,0,2,coal);
        layer(0,0,3,fur,21);
        layer(-1,-1,4,dusk,30);
        layer(1,1,4,coal,35);
        for(int i:{15,23,29,33,38}){
            const auto a=path[i-3],b=path[i],c=path[i+2];
            QPoint side=sleeping?QPoint(0,-1):i<28?QPoint(-1,0):QPoint(0,-1);
            p.line(i>=29?gum:rose,{a+side*(radius(i)-1),b+side*radius(i),c+side*(radius(i)+1)});
            p.line(i>=29?mauve:plum,{a+side*2,b+side*3,c+side*4});
        }
        for(int band:{0,1}){
            int i=sleeping?28+band*6:13+band*7;
            const auto tangent=path[i+2]-path[i-2];
            int len=(std::max)({1,std::abs(tangent.x()),std::abs(tangent.y())});
            QPoint side(-tangent.y(),tangent.x());
            const int r=radius(i)-2;
            auto center=path[i+1];
            auto a=path[i-1]+side*r/len,b=path[i+1]-side*r/len;
            p.line(abyss,{a,center,b},2);
            p.line(abyss,{a+QPoint(1,-1),center,b},1);
            p.line(sleeping?ocean:azure,{a,center,b},1);
            p.line(sleeping?sky:cyan,{a,center,b});
            p.dot(center.x(),center.y(),sleeping?sky:frost);
        }
        if(!sleeping){
            auto tip=path[end];
            p.line(sky,{{tip.x()-3,tip.y()-5},{tip.x()+1,tip.y()-3},{tip.x()+3,tip.y()}});
            p.line(cyan,{{tip.x()-2,tip.y()-5},{tip.x()+1,tip.y()-3}});
        }
    }

    static void raisedTail(const Pen& p,int f,int down=0){
        int sw=wave(f),tip=wave(f-2);
        tail(p,{{{78,94},{96,88},{101+sw/2,80},{100+sw,70+down/2},
                 {104+sw,63+down},{112+tip,59+down},{115+tip,62+down-sw/2}}});
    }

    static void haunch(const Pen& p,int x,int y,int side) {
        auto q=p.offset(x,y);
        q.oval(0,0,13,16,ink);
        q.oval(0,0,12,15,side<0?berry:blue);
        q.oval(0,0,11,15,fur);
        q.oval(0,2,10,14,coal);
        q.oval(2,5,8,11,deep);
        if(side<0){
            q.line(neon,{{-7,-11},{-10,-7},{-12,0},{-10,-2},{-11,6}});
            q.line(rose,{{-10,3},{-10,6},{-7,10}});
            q.line(plum,{{-7,-5},{-9,1},{-6,-1},{-7,4}});
            q.line(mauve,{{-5,-2},{-6,5},{-4,2}});
        }else{
            q.line(slate,{{9,-7},{11,-1},{9,-3},{11,3}});
            q.line(sky,{{10,-6},{12,0},{11,4}});
            q.line(dusk,{{7,-5},{8,1},{5,-1},{6,5}});
        }
    }

    static void paw(const Pen& p,int x,int y,Paw view=Paw::Near){
        const bool far=view==Paw::Far;
        Pen q=p.offset(x,y);
        if(view==Paw::Pads){
            // A raised paw with three toe beans and the large central pad.
            q.oval(0,0,8,8,ink);
            q.oval(0,0,7,7,fur);
            for(int i:{-1,0,1}){
                const int a=i*5,b=i==0?-5:-3;
                q.oval(a,b,3,4,ink);q.oval(a,b,2,3,mauve);
                q.oval(a,b,2,2,berry);q.oval(a,b,1,2,neon);
                q.dot(a-1,b-1,petal);
            }
            q.oval(0,2,4,3,berry);
            q.oval(0,1,3,2,neon);q.oval(-2,3,2,1,neon);q.oval(2,3,2,1,neon);
            q.line(gum,{{-2,1},{0,0},{2,1}});
            q.line(gum,{{-8,-2},{-7,2},{-4,5}});
            q.box(1,-8,2,1,cyan);
            return;
        }
        q.oval(0,0,8,5,ink);
        q.box(-5,1,11,4,ink);
        q.oval(0,-1,7,4,far?coal:fur);
        for(int i:{1,0,-1}){
            const int a=4*i;
            q.oval(a,0,3,4,deep);q.oval(a,0,2,4,far?coal:fur);
            q.line(far?mauve:plum,{{a-2,0},{a-1,-3},{a+1,-3}});
            q.line(far?deep:coal,{{a+2,1},{a+2,3}});
        }
        q.line(far?berry:rose,{{-7,1},{-7,-1},{-5,-3},{-3,-4}});
        q.line(far?slate:steel,{{5,-3},{7,-1},{7,1}});
        q.line(dusk,{{-3,-1},{-3,1},{-2,2}});q.box(-1,-2,2,1,mauve);
        q.box(-5,3,11,1,deep);
    }

    static void leg(const Pen& p,int x,int y,int tx,int ty,Paw view=Paw::Near) {
        const bool far=view==Paw::Far;
        auto knee=QPoint((x+tx)/2+(far?2:0),(y+ty)/2-1);
        p.line(ink,{{x,y},knee,{tx,ty-2}},7);
        p.line(far?deep:coal,{{x,y},knee,{tx,ty-2}},6);
        p.line(far?coal:fur,{{x-2,y},knee-QPoint(2,0),{tx-2,ty}},3);
        p.line(far?mulberry:berry,{{x-5,y},knee-QPoint(5,0),{tx-5,ty}});
        if(!far){
            auto cuff=p.offset(tx,ty-7);
            cuff.line(berry,{{-5,1},{-2,-1},{2,-1},{5,1}},1);
            cuff.line(neon,{{-5,1},{-2,-1},{2,-1},{5,1}});
            cuff.line(sky,{{3,-5},{5,-3}},1);
            cuff.line(cyan,{{3,-6},{5,-4}});
        }
        paw(p,tx,ty,view);
    }

    // Three network nodes stitched on the sleeve or chest patch.
    static void badge(const Pen& p,bool square){
        p.line(sky,{{-4,2},{0,-2},{4,2}});
        for(auto point:{QPoint(-4,2),QPoint(0,-2),QPoint(4,2)}){
            auto q=p.offset(point.x(),point.y());
            if(square){
                q.box(-2,-1,5,3,sky);q.box(-1,0,3,1,night);
                q.box(-1,2,3,1,cyan);
            }else{
                q.oval(0,0,1,1,cyan);
                q.dot(0,0,frost);
            }
        }
    }

    static void sleeve(const Pen& p,int x,int y,bool left){
        auto q=p.offset(x,y);
        q.fill(ink,{{-8,-10},{-3,-15},{4,-15},{10,-9},{11,-1},{8,4},{-7,4},{-11,1}});
        q.fill(navy,{{-7,-9},{-3,-13},{3,-13},{8,-8},{10,-2},{7,2},{-8,2},{-9,1}});
        q.fill(blue,{{-5,-10},{0,-13},{3,-12},{8,-7},{3,-8},{-6,-3}});
        q.line(left?berry:slate,{{-8,0},{-2,-5},{-5,-1},{3,-3},{7,-1}});
        q.line(left?rose:azure,{{7,-9},{9,-5},{10,-1}});
        if(left){
            q.line(rose,{{-4,-13},{-7,-9},{-9,-3}});
            q.line(mauve,{{-5,-8},{-1,-10},{3,-9}});
            q.box(-4,-10,6,5,ink);q.box(-4,-10,6,3,slate);
            q.box(-3,-9,4,1,mulberry);q.box(-3,-11,4,1,silver);
        }
        q.line(ink,{{-10,0},{-4,-2},{4,-2},{9,0}},2);
        q.line(mulberry,{{-9,0},{-4,-2},{4,-2},{9,0}},1);
        q.line(berry,{{-9,-1},{-5,-3},{3,-3},{7,-2}});
        q.line(rose,{{-8,-1},{-4,-2},{-1,-2}});
        if(!left)badge(q.offset(0,-8),true);
    }

    static void jacket(const Pen& p,int f,bool longFit=false) {
        const int hem=longFit?87:84;
        p.fill(ink,{{30,73},{36,57},{69,53},{84,64},{89,76},{84,hem},{60,hem+5},{53,hem-4},{47,hem+4},{27,hem}});
        p.fill(night,{{30,hem-2},{35,64},{42,55},{72,56},{81,62},{88,76},{82,hem-1},{58,hem+3},{52,hem-5},{45,hem+1}});
        p.fill(navy,{{34,76},{39,61},{51,63},{47,79},{46,70}});
        p.fill(navy,{{55,67},{72,60},{81,67},{61,79},{58,83}});
        p.line(berry,{{31,hem-2},{39,hem-1},{46,hem+1}});
        p.line(blue,{{59,hem+1},{81,hem-1},{85,78}});
        // Open zip, contrasting teeth and an aqua pull tab.
        p.fill(ink,{{50,63},{55,64},{58,hem+3},{46,hem+4}});
        p.line(mauve,{{51,65},{50,76},{45,hem+3}},1);
        p.line(mulberry,{{53,65},{54,75},{59,hem+3}},1);
        for(int i=0;i<8;++i){
            int d=i*i/10;
            p.box(50-d,70+i*2,2,1,i%2?rose:smoke);
            p.box(53+d,70+i*2,2,1,i%2?plum:berry);
        }
        p.line(ink,{{47,60},{52,66},{66,57}},2);
        p.fill(ink,{{49,65},{54,65},{54,72},{48,72}});
        p.box(50,65,4,7,steel);p.box(50,66,3,5,ocean);
        p.box(50,67,3,4,sky);p.box(51,67,1,3,frost);
        p.box(51,64,2,2,ice);
        p.box(56,63,14,9,ink);
        p.box(57,64,12,7,night);
        badge(p.offset(63,67),false);
        for(int i:{0,4}){
            p.line(berry,{{57+i,79},{62+i,73}},1);
            p.line(neon,{{57+i,79},{62+i,73}});
        }
        // Shoulder strap and clasp.
        p.line(ink,{{74,58},{78,64},{81,69}},3);
        p.line(mauve,{{74,58},{78,64},{81,69}},2);
        p.line(night,{{74,58},{78,64},{81,69}},1);
        p.box(76,63,7,6,steel);p.box(77,64,5,4,deep);p.box(77,65,5,1,silver);
        p.box(80,67,2,1,wave(f)>1?cyan:azure);
    }

    static void hood(const Pen& p){
        // Raised collar around the chin with a satin, raspberry-coloured welt.
        p.fill(ink,{{31,54},{35,50},{47,55},{52,62},{65,53},{80,52},{88,57},{84,63},{75,60},
                    {67,61},{54,66},{48,66},{39,61},{34,63}});
        p.fill(mulberry,{{32,54},{36,51},{46,55},{49,64},{39,59},{36,61}});
        p.fill(purple,{{32,54},{37,52},{41,55},{46,61},{36,57}});
        p.line(gum,{{36,51},{33,53},{33,55},{44,63}});
        p.line(rose,{{34,57},{37,61}});
        p.fill(navy,{{54,64},{61,57},{69,54},{80,54},{86,57},{83,61},{77,59},{67,59}});
        p.line(blue,{{55,64},{65,58},{76,56},{85,59}});
        p.line(berry,{{54,63},{60,57},{68,54},{77,53},{86,56}},1);
        p.line(neon,{{54,63},{60,57},{68,54},{77,53},{86,56}});
        p.line(gum,{{61,57},{68,54},{76,53}});
        p.line(neon,{{70,57},{72,56},{73,57},{71,59},{69,59},{70,57}});
        p.box(47,58,6,7,ink);p.box(48,59,4,5,steel);p.box(49,60,2,3,night);
        p.dot(49,60,rose);p.dot(50,63,cyan);
    }

    // A packet floats up from the raised paw. Only the click animation
    // produces a hologram. It isn't a simulated packet or a traffic event.
    static void hologram(const Pen& p,int f){
        if(f<2||f>10)return;
        const int lift=Keys{0,0,0,7,10,12,13,13,12,9,3,0}[f];
        auto q=p.offset(13,60-lift);
        const int r=f==2||f==10?5:9,h=r==5?3:6;
        q.oval(2,10,10,2,ocean);
        q.oval(2,10,8,1,abyss);
        q.line(sky,{{-7,10},{-3,11},{7,11},{11,10}});
        q.line(cyan,{{-6,9},{-3,8},{6,8}});
        q.box(-r-1,-h-1,2*r+3,2*h+3,abyss);
        q.box(-r,-h,2*r+1,2*h+1,sky);
        q.box(1-r,1-h,2*r-1,2*h-1,ocean);
        q.line(azure,{{1-r,1-h},{0,1},{r-1,1-h}},1);
        q.line(cyan,{{-r,h},{-3,0},{0,2},{3,0},{r,h}});
        q.line(frost,{{-r,-h},{0,2},{r,-h}});
        q.line(cyan,{{-r,-h},{r,-h},{r,h}});
        q.box(-r,-h,4,1,white);
        if(f>2&&f<10){
            q.line(azure,{{-11,-4},{-11,-8},{-7,-8}});
            q.line(azure,{{8,8},{11,8},{11,4}});
            q.box(-11,1,1,2,cyan);
            const int s=5+wave(f)/2;
            q.line(sky,{{s,-13},{s,-9}});
            q.line(cyan,{{s-2,-11},{s+2,-11}});
            q.dot(s,-11,white);
        }
    }

    static void forearm(const Pen& p,QPoint elbow,QPoint end,bool pads){
        p.line(ink,{elbow,end},8);
        p.line(mulberry,{elbow,end},7);
        p.line(fur,{elbow,end},6);
        p.line(coal,{elbow+QPoint(2,0),end+QPoint(2,0)},4);
        p.line(berry,{elbow-QPoint(6,0),end-QPoint(6,0)});
        p.line(neon,{elbow-QPoint(5,1),elbow-QPoint(5,4)});
        paw(p,end.x(),end.y(),pads?Paw::Pads:Paw::Near);
    }

    static void wash(const Pen& p,int f,int chin) {
        const int x=Keys{45,48,52,54,54,53,49,45,43,42,42,44}[f];
        const int y=Keys{95,77,68,65,66,65,58,50,42,39,54,79}[f];
        forearm(p,{39,80},{x,y},f==8||f==9);
        if(f>=2&&f<=5){
            const int l=f==3||f==4?2:1;
            p.line(rose,{{54,chin},{53,chin+l}},2);
            p.line(blush,{{53,chin},{52,chin+l}});
        }
    }

    static void play(const Pen& p,int f) {
        const int x=Keys{45,40,31,28,26,27,28,29,30,31,35,41}[f];
        const int y=Keys{102,87,76,71,68,66,64,65,68,72,80,95}[f];
        const int lift=(104-y)/4;
        forearm(p,{40-lift,84-lift/2},{x,y},f>=2&&f<=9);
        hologram(p,f);
    }

    void sit(int f,Pose pose) {
        Pen p(im);
        const bool washPaw=pose==Wash,game=pose==Play,listening=pose==Listen;
        const int squash=pose==Land?Keys{3,10,15,13,9,4,0,-1,-1,0,0,0}[f]:0;
        const int breath=wave(f)/3;
        const int down=squash-breath;
        const auto torso=p.offset(0,down/2);
        raisedTail(p,f,squash);
        p.oval(57,86,26,15,ink);
        p.oval(56,85,22,17,coal);
        p.oval(53,92,16,6,fur);
        p.line(dusk,{{48,93},{54,96},{54,94},{57,95},{62,90}});
        for(int s:{-1,1}){
            haunch(p,57+s*(20+squash/6),91,s);
            paw(p,57+s*(22+squash/5),101,Paw::Far);
        }
        if(!washPaw&&!game)leg(p,42,77+down/2,46-squash/3,104);
        leg(p,72,77+down/2,64+squash/3,104);
        jacket(torso,f);
        sleeve(torso,40,81,true);
        sleeve(torso,74,82,false);

        int hx=59+wave(f+1)/4,hy=36+down;
        Eyes eyes=f==4?Closed:f==3||f==5?Soft:Open;
        Mouth mouth=Grin;
        int look=0,tuck=0,flick=f==8?2:f==7||f==9?1:0,lick=0;
        if(washPaw){
            hx=56;
            hy+=Keys{0,2,4,6,6,5,4,3,2,2,1,0}[f];
            eyes=f==0||f==11?Soft:Happy;
            mouth=f>=2&&f<=5?Tongue:Smile;
            lick=(f==3||f==4)?3:1;
        }else if(pose==Land){
            eyes=f>=1&&f<=5?Closed:f<8?Soft:Open;
            tuck=(std::max)(0,squash/3);
            mouth=f<3?Round:f<7?Smile:Grin;
        }else if(game){
            eyes=f<7?Wide:Happy;
            look=f<9?-1:0;
            hx=62+wave(f)/2;
            hy+=f<5?2:0;
            mouth=f<3?Round:Grin;
        }else if(listening){
            int turn=Keys{0,1,2,2,1,0,0,-1,-2,-2,-1,0}[f];
            hx=59+2*turn;look=std::clamp(turn,-1,1);
            eyes=f==6?Closed:Wide;
            flick=f%4==0?2:0;
            mouth=f>1&&f<5?Round:Smile;
        }
        head(hx,hy,f,eyes,mouth,look,tuck,flick,lick,game?9:0);
        if(squash<9)hood(torso);
        if(washPaw)wash(p,f,hy+15);
        if(game)play(p,f);
    }

    static void back(const Pen& p,int x,int y) {
        auto q=p.offset(x,y);
        q.oval(0,0,30,16,ink);
        q.oval(0,0,29,15,fur);
        q.oval(-1,4,27,11,coal);
        q.line(mauve,{{-26,-5},{-18,-11},{-9,-13}});
        q.line(berry,{{-27,-5},{-22,-10},{-15,-13}});
        q.fill(night,{{-17,-13},{-10,-16},{16,-16},{24,-5},{16,9},{-18,9}});
        q.line(blue,{{-14,-12},{-3,-14},{9,-14}},3);
        q.line(mauve,{{-17,-11},{-13,-15},{4,-16}});
        q.line(rose,{{-3,-14},{9,-15},{13,-13}});
        q.line(slate,{{-14,4},{-2,7},{11,7}});
        q.line(neon,{{-11,4},{-4,5},{3,5}});
        q.line(ink,{{-10,-13},{-10,8}},2);
        q.box(-12,-1,5,5,steel);q.box(-11,0,3,3,night);q.box(-11,2,3,1,cyan);
        q.box(-7,-12,16,14,ink);q.box(-6,-11,14,12,blue);
        q.box(-6,-7,14,8,navy);q.box(-5,-10,11,1,slate);
        badge(q.offset(1,-5),false);
    }

    void walk(int f,bool left) {
        // At the normal scale, 44 px/s times 69 ms is three pixels per frame.
        // On the ground each paw therefore travels three pixels backwards.
        static constexpr Keys stride{11,8,5,2,-1,-4,-7,-10,-9,-5,2,8};
        static constexpr Keys lift{0,0,0,0,0,0,0,0,4,8,8,4};
        int shoulder=std::abs(wave(f-1))/2,hip=std::abs(wave(f+2))/2;
        Pen front(im,0,0,left),rear(im,0,0,!left);
        int s=wave(f),t=wave(f-2);
        tail(rear,{{{91,74-hip},{108,66},{113,54},{112+s,43},
                    {110+s,32},{103+t,26},{97+t,28+s/2}}});
        auto foot=[&](int origin,int offset,Paw view,bool hind){
            const int i=(f+offset)%steps;
            const int y=hind?77-hip:78-shoulder;
            int x=origin+stride[i],floor=(view==Paw::Far?100:104)-lift[i];
            leg(front,origin,y,x,floor,view);
            if(hind){
                front.oval(origin,y,11,11,view==Paw::Far?deep:fur);
                front.oval(origin,y+2,10,9,coal);
                front.line(berry,{{origin-8,y-6},{origin-11,y},{origin-9,y+7}});
            }
        };
        foot(37,9,Paw::Far,true);foot(79,6,Paw::Far,false);
        back(front,51,74-hip);
        foot(33,3,Paw::Near,true);foot(73,0,Paw::Near,false);
        auto neck=front.offset(15,5-shoulder);
        sleeve(neck,54,78,false);
        hood(neck.offset(1,2));
        // Face forward in either direction. A change of direction changes
        // ear carriage and gaze without reflecting the optic or the cuffs.
        head(left?45:82,45-shoulder,f,Open,Smile,left?-1:1,1,f==8?1:0,0,6);
    }

    void air(int f,bool falling){
        // The scruff stays under the cursor. The lower body, back feet, front
        // paws and tail hang at successively later phases of the same swing.
        const int sw=wave(f),hind=wave(f+3);
        const int spread=falling?(std::min)(f,8):0;
        const int side=falling?0:sw;
        const int reach=falling?spread/2:0;
        Pen p(im);
        tail(p,{{{74+side,87},{91+side,93},{105+side,91},{112+sw,83},
                 {111+sw,74},{107+hind,69},{102+hind,68+sw}}});
        p.oval(64+side,82,20,17,ink);p.oval(64+side,82,19,16,fur);
        for(int s:{-1,1}){
            leg(p,64+side+s*8,84,64+side+s*(10+reach)+hind/2,104-reach,Paw::Far);
        }
        auto coat=p.offset(6+side,0);
        jacket(coat,f,true);
        for(int s:{-1,1}){
            int x=64+side+s*17;
            int y=falling?95+spread:92+s*hind/2;
            leg(p,x,73,x+s*(2+spread)+sw/2,y,falling&&f<5?Paw::Pads:Paw::Near);
            sleeve(p,x,78,s<0);
        }
        if(!falling){
            p.fill(ink,{{61,2},{67,2},{69,9},{78,25},{51,25},{59,10}});
            p.fill(blue,{{62,4},{66,4},{68,12},{74,23},{54,22},{61,9}});
            p.line(berry,{{60,9},{56,18},{63,10}});
            p.line(night,{{62,8},{60,16},{64,13},{66,17},{67,16},{65,8}},1);
            p.line(slate,{{64,8},{63,12},{64,15}});
            p.line(steel,{{65,6},{68,14},{71,16}});
            p.box(60,4,8,4,ink);p.box(61,5,6,2,sky);p.box(62,5,3,1,frost);
        }
        auto eyes=falling?(f>8?Soft:Wide):(f==8?Closed:f==7||f==9?Soft:Wide);
        head(64,falling?38+f/3:42,f,eyes,falling||f<3?Round:Smile,sw/3,falling?1:5);
        hood(coat);
    }

    void stretch(int f) {
        // Front paws slide out first. The hips rise while the chest sinks,
        // followed by a yawn, then the back rounds up again.
        const int down=Keys{0,3,10,19,29,37,40,40,34,21,8,1}[f];
        const int reach=down/2;
        Pen p(im);
        int t=wave(f-2),curl=(20-reach)/2;
        tail(p,{{{80+reach/2,90-reach},{96+reach/3,84-reach},{101+reach/3,73-reach},
                 {101+reach/4,62-2*reach+curl},{103+t,53-2*reach+curl},{111+t,50-2*reach+curl},{116+t,54-2*reach+curl}}});
        leg(p,75,82-reach,74+reach/3,101,Paw::Far);
        leg(p,80+reach/2,80-reach,87+reach/3,104,Paw::Far);
        haunch(p,77+reach/2,85-reach,1);
        p.line(ink,{{55,79+reach/3},{75+reach/2,81-reach}},15);
        p.line(navy,{{55,79+reach/3},{75+reach/2,81-reach}},14);
        p.line(blue,{{60,73+reach/3},{75+reach/2,73-reach}},4);
        p.line(slate,{{58,66+reach/3},{74+reach/2,66-reach}});
        p.line(neon,{{64,69+reach/3},{74+reach/2,69-reach}});
        leg(p,42,76+reach,45-reach,104);
        leg(p,66,79+reach/2,63-reach/2,104);
        if(down<20){
            auto coat=p.offset(-reach/3,reach);
            jacket(coat,f);sleeve(coat,42,81,true);sleeve(coat,73,81,false);
        }else{
            sleeve(p,68,87,false);
            p.line(berry,{{71,78},{74,83},{73,91}});
        }
        head(59-reach/2,36+down,f,f>1&&f<10?Happy:Soft,f>=3&&f<=8?Yawn:Smile,0,down/13,f==1?2:0,0,reach/3);
        if(down<10)hood(p.offset(0,down));
    }

    void sleep(int f) {
        Pen p(im);
        int breath=wave(f)/3;
        haunch(p,94,83-breath,1);
        back(p,75,78-breath);
        p.oval(71,90,35,16,ink);
        p.oval(72,90,32,14,navy);
        p.line(rose,{{54,91},{74,81},{80,67}});
        p.line(blue,{{75,79},{91,79},{99,85}},5);
        p.line(slate,{{80,80},{95,82},{98,85}});
        badge(p.offset(94,88),false);
        paw(p,29,103,Paw::Far);paw(p,44,104);
        head(47,78-breath,f,Closed,Smile,0,4,f==8?3:0,0,5);
        tail(p,{{{90,73},{106,78},{111,91},{102,99},{85,101},{68,101},{55+wave(f)/2,100-wave(f+2)/2}}},true);
        if(f>=2&&f<11){
            // A quiet pulse above the shoulder. Draw the letters as pixels.
            Pen q=p.offset(86+wave(f)/2,42-(f-2)*2);
            q.box(0,0,8,2,steel);q.box(0,6,8,2,steel);
            for(int i=1;i<6;++i)q.box(6-i,i,2,1,steel);
            if(f>4){
                q.box(-9,9,5,1,azure);q.box(-9,13,5,1,azure);
                q.line(azure,{{-5,9},{-9,13}});
            }
        }
    }

    void draw(Pose pose,int frame) {
        switch(pose){
        case Walk:case WalkLeft:walk(frame,pose==WalkLeft);break;
        case Held:case Fall:air(frame,pose==Fall);break;
        case Stretch:stretch(frame);break;
        case Sleep:sleep(frame);break;
        default:sit(frame,pose);break;
        }
    }

};
static QImage atlas(){
    QImage sheet(W*steps,H*Count,QImage::Format_ARGB32);
    sheet.fill(Qt::transparent);
    QPainter p(&sheet);
    for(int row=0;row<Count;++row)for(int f=0;f<steps;++f){
        Cat cat;
        cat.draw(Pose(row),f);
        p.drawImage(W*f,H*row,cat.im);
    }
    p.end();
    return sheet;
}
} // namespace kitten
