// NetCat. One unit per pixel. All poses share a skeleton and a small set of
// colour ramps. No smoothing, resampling, fonts or external artwork.
#pragma once
#include <QImage>
#include <QPainter>
#include <array>
#include <cmath>

namespace kitten {
constexpr int W=64,H=56,steps=12;
enum Pose { Sit,Walk,Held,Fall,Land,Wash,Stretch,Sleep,Play,Listen,Count };
enum Eyes { Open,Soft,Closed,Happy,Wide };
enum Mouth { Smile,Tongue,Yawn,Round };
enum : QRgb {
    ink=0xff0a1028,shade=0xff181f42,coat=0xff293563,slate=0xff46578d,steel=0xff778cc1,
    ash=0xffa3bfdf,fog=0xffc7dae9,silk=0xffe6f4f6,cream=0xfffff8e9,snow=0xffffffff,
    pearl=0xfff7fcff,cuff=0xff6253a4,violet=0xff9187dc,lavender=0xffc5bfff,
    teal=0xff00566b,sea=0xff008da0,aqua=0xff24d8ce,mint=0xff64ffdf,light=0xffd5fff2,
    citrus=0xffcaff5b,orange=0xffa64a2c,honey=0xffffa735,yellow=0xffffe866,
    wine=0xff832e61,plum=0xff422852,rose=0xffea6681,blush=0xffff9a9d,petal=0xffffc5b5
};
struct Cat {
    QImage im{W,H,QImage::Format_ARGB32};
    Cat(){im.fill(Qt::transparent);}
    static int wave(int f){return std::array<int,12>{0,1,2,2,2,1,0,-1,-2,-2,-2,-1}[(f+120)%12];}
    void px(int x,int y,QRgb c){if(im.valid(x,y))im.setPixel(x,y,c);}
    void box(int x,int y,int w,int h,QRgb c){
        for(int i=y;i<y+h;++i)for(int j=x;j<x+w;++j)px(j,i,c);
    }
    void oval(int x,int y,int rx,int ry,QRgb c){
        for(int i=-ry;i<=ry;++i){
            int d=int((rx+.45)*std::sqrt(1.-i*i/((ry+.45)*(ry+.45))));
            box(x-d,y+i,2*d+1,1,c);
        }
    }
    void line(const QList<QPoint>& points,int radius,QRgb c){
        for(int i=1;i<points.size();++i){
            auto a=points[i-1],d=points[i]-a;
            int steps=std::max(1,std::max(std::abs(d.x()),std::abs(d.y())));
            for(int j=0;j<=steps;++j){
                auto p=a+d*(double(j)/steps);
                if(radius)oval(p.x(),p.y(),radius,radius,c);else px(p.x(),p.y(),c);
            }
        }
    }
    void eye(int x,int y,int side,Eyes expression,int look){
        const bool blue=side<0;
        const QRgb outer=blue?teal:orange,mid=blue?aqua:honey,inner=blue?mint:yellow;
        if(expression==Closed||expression==Happy){
            int d=expression==Happy?-1:1;
            box(x-3,y+d,7,2,ink);px(x-4,y,ink);px(x+4,y,ink);
            box(x-2,y+d+2,4,1,blue?sea:orange);
            return;
        }
        // Large glassy iris, a curved lower reflection and square catchlights.
        int h=expression==Wide?5:4;
        oval(x,y,4,h,ink);
        box(x-3,y-h,7,2,ink);
        px(x+side*5,y-2,ink);
        oval(x,y,3,h-1,outer);
        oval(x,y+1,3,h-2,mid);
        oval(x,y+2,2,1,inner);
        oval(x+look,y-1,2,h-2,ink);
        box(x+look-1,y-2,3,4,ink);
        px(x+1,y+h-1,blue?light:cream);
        px(x-3,y+1,blue?light:petal);
        box(x-2+look,y-2,2,2,snow);
        px(x-2+look,y-3,snow);px(x+2+look,y+1,snow);
        if(expression==Soft){
            box(x-4,y-h-1,9,4,slate);box(x-4,y-1,9,2,ink);
            box(x-1,y+1,2,1,snow);
        }
    }
    void head(int x,int y,Eyes eyes=Open,Mouth mouth=Smile,int tilt=0,int look=0,int twitch=0,int lick=0){
        auto r=[&](int a,int b,int w,int h,QRgb c){box(x+a,y+b,w,h,c);};
        auto d=[&](int a,int b,QRgb c){px(x+a,y+b,c);};
        auto e=[&](int a,int b,int w,int h,QRgb c){oval(x+a,y+b,w,h,c);};
        // Ears are independently jointed. Tilt lowers both when dangling.
        for(int s:{-1,1}){
            int low=tilt+(s<0?twitch:0),tip=s*(14+low/2);
            QList<QPoint> ear={{x+s*10,y+11},{x+s*13,y+8},{x+tip,y+1+low}};
            for(int k=0;k<12-low;++k){
                int outer=15+low/2,inner=13-k;
                int a=s<0?-outer:inner,yy=k+low;
                r(a,yy,outer-inner+1,1,ink);
                if(k>=2)r(a+1,yy,outer-inner-1,1,k<4?steel:slate);
                if(k>=4)r(a+2,yy,outer-inner-3,1,k<7?blush:rose);
                if(k>=7)r(a+3,yy,outer-inner-5,1,wine);
            }
            d(tip,low+1,silk);d(tip,low+2,ash);
            d(s*13,low+5,petal);d(s*12,low+6,blush);
            if(low>2)line(ear,0,slate);
        }
        // Blue-grey cap, loose tufts, silver blaze, warm cream cheeks.
        e(0,17,16,12,ink);e(0,17,15,11,slate);
        r(-8,6,16,1,steel);r(-4,5,7,1,ink);
        r(-3,4,3,2,ink);r(-5,3,2,2,ink);r(-4,4,2,1,fog);
        r(0,4,3,2,ink);r(2,3,2,1,ink);r(0,5,2,1,steel);
        r(-3,6,5,1,ash);r(-3,7,2,1,steel);
        for(int s:{-1,1}){
            int a=s<0?-12:8;
            r(a,8,5,1,steel);r(a+1,7,3,1,ash);d(s*13,9,steel);
            d(s*11,9,steel);d(s*10,10,steel);
            r(s<0?-8:6,8,2,3,coat);r(s<0?-7:5,10,2,2,coat);
            r(s<0?-16:13,19,4,4,ink);d(s*17,20,ink);d(s*16,23,ink);
            e(s*9,22,6,4,ink);e(s*9,22,5,3,ash);
            r(s<0?-15:12,20,4,2,fog);d(s*15,23,ash);
        }
        r(-2,10,4,3,steel);r(-1,11,3,5,ash);r(-1,13,3,4,silk);d(0,12,cream);
        e(0,22,7,6,ash);e(0,21,6,6,silk);
        for(int s:{-1,1}){
            e(s*7,22,5,3,fog);e(s*5,22,5,3,cream);
            r(s<0?-9:6,12,4,1,ash);r(s<0?-8:6,12,3,1,cream);
            eye(x+s*7,y+17,s,eyes,look);
            r(s<0?-12:9,22,4,1,blush);r(s<0?-11:9,23,3,1,petal);
            d(s*10,22,rose);
            d(s*6,23,steel);d(s*8,24,steel);
            r(s<0?-18:13,22,6,1,ink);r(s<0?-17:13,25,5,1,ink);
            d(s*12,24,slate);d(s*18,25,steel);
        }
        // Muzzle, nose, tiny double smile.
        e(0,24,4,2,cream);
        r(-2,20,5,1,plum);r(-1,20,3,1,rose);r(-1,21,3,1,wine);d(0,22,ink);
        if(mouth==Smile||mouth==Tongue){
            r(-2,23,2,1,plum);d(-3,22,plum);r(1,23,2,1,plum);d(3,22,plum);
            if(mouth==Tongue){
                e(0,25,2,2+lick,plum);e(0,26,1,1+lick,rose);r(-1,26+lick,3,1,blush);
            }
        }else{
            int h=mouth==Yawn?3:1;
            e(0,24,h==3?3:1,h,plum);r(-1,24+h-1,3,1,rose);
            if(h==3){r(-2,26,5,1,rose);d(2,23,snow);d(-2,23,snow);}
        }
        // Small ear implant, receiver and a line of status lights.
        r(-17,11,5,9,ink);r(-18,13,6,5,ink);r(-16,10,4,1,ink);
        r(-16,12,3,7,steel);r(-17,13,4,5,coat);r(-16,13,3,4,sea);
        r(-16,13,3,2,mint);r(-16,14,2,2,aqua);d(-15,13,snow);d(-14,17,light);
        r(-16,18,3,1,teal);d(-15,18,mint);
        r(-15,8,2,2,teal);r(-15,8,2,1,mint);
        r(13,9,3,1,ink);r(14,9,2,1,honey);d(15,10,yellow);
    }
    void tail(const QList<QPoint>& p,bool lit=true){
        line(p,4,ink);line(p,3,coat);
        auto rim=p;for(auto& pt:rim)pt.ry()-=1;
        line(rim,2,slate);line(rim,0,steel);
        auto tip=p.back(),band=p[p.size()-3];
        oval(band.x(),band.y(),3,3,teal);
        oval(band.x(),band.y(),2,2,lit?mint:sea);
        oval(band.x()+1,band.y()+1,2,1,lit?aqua:teal);
        QList<QPoint> tuft={p[p.size()-2],tip};
        line(tuft,3,ash);line(tuft,2,silk);
        box(tip.x()-1,tip.y()-2,3,2,cream);
        px(tip.x()-2,tip.y(),snow);
    }
    void paw(int x,int y,bool back=false,bool pads=false){
        oval(x,y,4,3,ink);oval(x,y,3,2,back?steel:ash);
        box(x-3,y-1,7,2,back?ash:silk);
        box(x-2,y-2,5,1,back?fog:cream);
        if(pads){
            oval(x,y+1,1,1,wine);box(x-1,y,3,1,rose);
            px(x-2,y-1,rose);px(x,y-2,rose);px(x+2,y-1,rose);
        }else{
            box(x-3,y,7,1,back?fog:cream);
            px(x-2,y+1,back?slate:steel);px(x+1,y+1,back?slate:steel);
        }
    }
    void leg(int x,int y,int dx,int dy,bool back=false,bool pads=false){
        QList<QPoint> joint={{x,y},{x+dx/3,y+dy/2},{x+dx,y+dy}};
        line(joint,4,ink);line(joint,3,back?shade:slate);line(joint,2,back?shade:coat);
        box(x+dx-3,y+dy-5,7,2,teal);box(x+dx-2,y+dy-5,5,1,back?sea:mint);
        paw(x+dx,y+dy,back,pads);
    }
    void jacket(int x,int y,bool stretched=false){
        int h=stretched?12:9;
        oval(x,y+5,11,h,ink);oval(x,y+5,10,h-1,shade);
        oval(x,y+5,8,h-1,coat);oval(x+1,y+6,5,h-3,slate);
        box(x-1,y+4,3,h-2,ink);box(x,y+4,1,h-2,steel);
        for(int s:{-1,1}){
            line({{x+s*8,y+1},{x+s*6,y+6},{x+s*2,y+9}},1,shade);
            line({{x+s*8,y+2},{x+s*6,y+6},{x+s*2,y+9}},0,s>0?cuff:violet);
        }
        // Ribbed high collar, clasp and a tiny illuminated badge.
        oval(x,y+1,13,4,ink);oval(x,y+1,12,3,teal);
        box(x-11,y,23,2,sea);box(x-10,y+1,21,2,aqua);box(x-9,y+2,19,1,mint);
        box(x-12,y,2,3,slate);box(x+11,y,2,3,slate);
        box(x-3,y+2,7,5,ink);box(x-2,y+3,5,3,orange);box(x-1,y+4,3,3,honey);
        box(x-1,y+3,3,2,yellow);px(x-1,y+3,snow);px(x,y+4,shade);
        box(x+5,y+5,3,1,mint);
    }
    void pack(int x,int y,int h=9){
        box(x,y,9,h,ink);box(x-1,y+2,11,h-4,ink);box(x+1,y+1,7,h-2,coat);
        box(x,y+2,2,h-4,slate);box(x+1,y+1,6,1,steel);
        box(x+2,y+3,5,3,shade);box(x+2,y+3,3,1,mint);px(x+6,y+3,rose);
        box(x+2,y+h-3,5,1,cuff);box(x+2,y+h-3,2,1,violet);
    }
    void sit(int f,Pose pose){
        int rise=wave(f)>0?1:0,sway=wave(f+1)/2;
        bool washing=pose==Wash,play=pose==Play,listening=pose==Listen;
        int squash=pose==Land?std::array<int,12>{2,6,8,7,5,2,0,-1,-1,0,0,0}[f]:0;
        int x=34,y=29-rise+squash;
        int swing=wave(f);
        tail({{25,44},{18,47},{13,46},{9,43},{7,39},{7,34},{8+swing,30},{10+swing,28},{12+swing,28+sway}});
        oval(30,44,13,8,ink);oval(30,44,12,7,coat);
        oval(24,44,7,5,slate);box(20,41,4,1,steel);
        box(19,46,6,2,coat);box(21,48,7,2,shade);
        paw(23,49,true);
        if(squash<5)jacket(x,y);
        else{oval(x,44,12,6,shade);box(x-9,y+2,19,2,aqua);}
        pack(19,33+squash/2);
        // Keep the paws planted when the chest rises or compresses.
        if(!washing)leg(29,38+squash/2,-1-squash/3,12-squash/2);
        if(!play)leg(39,38+squash/2,1+squash/3,12-squash/2);
        int hx=x+sway,hy=3-rise+squash;
        Eyes eyes=f==4?Closed:f==3||f==5?Soft:Open;
        Mouth mouth=Smile;
        int look=0,tilt=0,twitch=f==8?2:f==7||f==9?1:0,lick=0;
        if(washing){
            int nod=std::array<int,12>{0,1,2,3,3,2,1,0,0,1,1,0}[f];
            hx-=1;hy+=nod;eyes=f==0||f==11?Soft:Happy;
            if(f>=2&&f<=5){mouth=Tongue;lick=(f==3||f==4)?1:0;}
        }else if(pose==Land){
            eyes=f>=1&&f<=5?Closed:f<8?Soft:Open;
            tilt=squash>3?3:0;mouth=f<3?Round:Smile;
        }else if(play){
            eyes=f<7?Wide:Happy;look=1;hx+=2;
            if(f<7)mouth=Round;
        }else if(listening){
            int sign=f<5?1:f>=7?-1:0;
            hx=x+sign*2;look=sign;eyes=f==6?Closed:Wide;twitch=f%4==0?2:0;
            if(f>1&&f<5)mouth=Round;
        }
        head(hx,hy,eyes,mouth,tilt,look,twitch,lick);
        if(washing){
            int py=std::array<int,12>{43,40,37,36,36,35,31,25,20,19,23,34}[f];
            int px=std::array<int,12>{27,28,30,31,31,31,28,26,25,25,25,26}[f];
            QList<QPoint> arm={{28,39},{24,41},{23,37},{px,py}};
            line(arm,4,ink);line(arm,3,slate);line(arm,2,coat);
            box(22,37,5,1,mint);
            paw(px,py,false,f==8||f==9);
            if(f==3||f==4){box(hx-1,hy+25,3,4,rose);box(hx-1,hy+29,3,1,blush);}
        }else if(play){
            int ht=std::array<int,12>{0,3,8,14,18,19,14,9,7,6,4,1}[f];
            int py=49-ht,px=40+ht/2;
            QList<QPoint> arm={{40,39},{43,42},{px,py}};
            line(arm,4,ink);line(arm,3,slate);line(arm,2,coat);
            paw(px,py,false,ht>6);
            if(f>1&&f<9){
                int sx=54+wave(f),sy=20+wave(f+3);
                box(sx-3,sy,7,1,teal);box(sx,sy-3,1,7,teal);
                box(sx-1,sy-1,3,3,mint);this->px(sx,sy,snow);
                box(sx+3,sy-5,2,2,honey);
            }
        }
    }
    void walk(int f){
        // Stance legs travel back at a constant speed. Opposite paws swing
        // forward above the floor, with hind feet following the forefeet.
        static constexpr int stride[]={5,4,3,2,1,-1,-3,-5,-4,-1,2,4};
        static constexpr int lift[]={0,0,0,0,0,0,0,0,2,4,4,2};
        int rise=std::abs(wave(f-1))>1;
        int shoulder=35-rise,hip=34-rise,sw=wave(f);
        tail({{21,37},{13,36},{9,33},{7,29},{7,24},{7,19},{8+sw,16},{11+sw,14},{13+sw,14}});
        auto foot=[&](int origin,int offset,bool back){
            int i=(f+offset)%steps;
            leg(origin,40-rise,stride[i]+(back?3:0),10+rise-lift[i]-(back?2:0),back);
        };
        foot(17,9,true);foot(35,6,true);
        oval(27,hip+3,17,9,ink);oval(27,hip+3,16,8,coat);
        oval(20,hip+1,8,5,slate);box(15,hip-3,6,1,steel);
        box(12,hip+2,8,2,coat);box(13,hip+6,10,1,shade);
        foot(18,3,false);foot(34,0,false);
        jacket(36,shoulder-3);
        pack(20,30-rise,11);
        box(23,39-rise,7,1,mint);box(24,40-rise,6,1,sea);
        head(41,7-rise,Open,Smile,0,1,f==8?1:0);
    }
    void air(int f,bool falling){
        // The jacket lifts at the scruff. Hocks extend under gravity. Before
        // contact the front paws reach out, the back paws fold under the hips.
        int sw=wave(f),hind=wave(f+3);
        int spread=falling?std::min(f,8):0;
        int y=falling?4+f/5:5;
        int body=falling?0:sw;
        tail({{31+body,41},{25+body,44},{19+body,46},{14,46},{10,44},{8,41},{8+sw,37},{9+sw,34},{10+sw,33}});
        oval(32+body,40,9,9,ink);oval(32+body,40,8,8,shade);
        leg(28+body,42,-3+hind/2,8-spread/2,true);
        leg(36+body,42,3+hind/2,8-spread/2,true);
        jacket(32+body,29,true);
        pack(19+body,32);
        for(int s:{-1,1}){
            int dx=s*(falling?3+spread/2:1)+sw/2;
            leg(32+body+s*7,33,dx,falling?12+spread/2:11+s*hind/2,false,falling&&f<5);
        }
        Eyes eyes=falling?(f>8?Soft:Wide):(f==8?Closed:f==7||f==9?Soft:Wide);
        if(!falling){
            // Tucked fabric on the raised hood, centred under the cursor.
            for(int i=1;i<=12;++i){
                int dx=(i+1)/2+1;
                box(32-dx,i,2*dx+1,1,ink);
                if(i>1)box(33-dx,i,2*dx-1,1,slate);
            }
            line({{31,3},{31,6},{28,11}},0,steel);
            line({{33,3},{34,7},{37,11}},0,coat);
            box(30,2,5,2,teal);box(31,2,3,1,mint);
        }
        head(32,y,eyes,falling||f<3?Round:Smile,falling?1:3,sw/2);
    }
    void stretch(int f){
        int down=std::array<int,12>{0,2,6,10,13,16,17,17,14,9,4,0}[f];
        int push=down/3;
        tail({{22,41-push},{16,42-push},{10,39-push},{7,34-push},{7,29-push*2},
              {7,25-push*2},{8,22-push*2},{11,20-push*2},{13+wave(f),20-push*2}});
        leg(23,38-push,-4,12+push,true);leg(29,38-push,-1,11+push,true);
        oval(29,38-push/2,15,9,ink);oval(29,38-push/2,14,8,coat);
        oval(23,34-push/2,6,3,slate);pack(20,30-push/2,10);
        jacket(34,30+push);
        leg(29,37+push,push*2,13-push);leg(40,37+push,push*2,13-push);
        head(34+push,3+down,f>1&&f<10?Happy:Soft,f>=3&&f<=8?Yawn:Smile,0,0,f==1?2:0);
    }
    void sleeping(int f){
        int rise=wave(f)>0,s=wave(f+2);
        // Curl up with the tail in front of the chest and an ear twitch.
        oval(29,40-rise,22,12,ink);oval(29,40-rise,21,11,slate);
        oval(27,41-rise,17,10,coat);box(10,36,6,2,steel);
        pack(13,31-rise);
        paw(46,50,true);paw(38,50);
        head(39,20-rise,Closed,Smile,2,0,f==8?2:0);
        tail({{19,38},{13,38},{11,41},{13,46},{17,48},{21,49},{26,49},{30,49},{33,48+s/2}},false);
        if(f>=2&&f<11){
            int x=22+s,y=17-(f-2);
            box(x,y,5,1,steel);box(x,y+4,5,1,steel);
            for(int j=1;j<=3;++j)px(x+4-j,y+j,steel);
            if(f>4){box(x-8,y+7,3,1,steel);px(x-7,y+8,steel);box(x-8,y+9,3,1,steel);}
        }
    }
    void draw(Pose pose,int frame){
        switch(pose){
        case Walk:walk(frame);break;
        case Held:case Fall:air(frame,pose==Fall);break;
        case Stretch:stretch(frame);break;
        case Sleep:sleeping(frame);break;
        default:sit(frame,pose);break;
        }
    }
};
static QImage atlas(){
    QImage atlas(W*steps,H*Count,QImage::Format_ARGB32);atlas.fill(Qt::transparent);
    QPainter p(&atlas);
    for(int row=0;row<Count;++row)for(int f=0;f<steps;++f){
        Cat cat;cat.draw(Pose(row),f);
        p.drawImage(W*f,H*row,cat.im);
    }
    p.end();
    return atlas;
}
} // namespace kitten
