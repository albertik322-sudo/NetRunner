#include "RadioImage.h"
#include "RadioModel.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <iostream>

using namespace net::rf;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<16)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
int main(int argc,char** argv){
    QCoreApplication core(argc,argv);
    RadioImage provider;
    QSize shape;
    auto render=[&](QString url){return provider.requestImage(url,&shape,QSize());};
    QString view="10,-200,-150,400,300,1,1,v2/";
    QString source="s,1,0,0,24,6,20,15,10,7,1";
    QString peer="/s,2,170,15,24,8,20,2,45,7,1";
    QString room="/w,0,-80,170,-80,28,36,39,5,0,1/w,50,-40,50,100,9,13,16,3,0,1";
    EXPECT(render("").isNull());
    EXPECT(render(view).isNull());
    EXPECT(render(view+"s,1,0,0,50,6,20,15,10,7,1").isNull());
    EXPECT(render("0,0,0,nan,100,1,1,v2/"+source).isNull());
    auto empty=render(view+source);
    EXPECT(!empty.isNull()&&shape==QSize(4,4*RadioImage::layers));
    EXPECT(qRed(empty.pixel(0,0))==64&&qGreen(empty.pixel(0,0))==255&&qBlue(empty.pixel(0,0))==0);
    Site ap{1,{0,0},{24,6,20},15,.10,true,true,1,800,true};
    Site other{2,{170,15},{24,8,20},2,.45,true,true,1,800,true};
    std::vector<Wall> panels{{3,{0,-80},{170,-80},28,36,39,Material::Metal,0.,1},
                             {4,{50,-40},{50,100},9,13,16,Material::Brick,0.,1}};
    QElapsedTimer timer;timer.start();
    auto actual=render(view+source+peer+room);
    std::cout<<"field "<<shape.width()<<"x"<<shape.height()/RadioImage::layers<<": "<<timer.elapsed()<<"ms\n";
    EXPECT(!actual.isNull()&&actual.size()==shape&&shape.height()%RadioImage::layers==0);
    int h=shape.height()/RadioImage::layers,w=shape.width();
    int opaque=0,bounces=0,bends=0;
    for(int y=0;y<h;y+=11)for(int x=0;x<w;x+=11){
        Point p{-200+(x+.5)*400./w,-150+(y+.5)*300./h};
        auto reading=measure(p,{ap,other},panels,1).at(0);
        auto layer=actual.pixel(x,y);
        auto echo=actual.pixel(x,y+h);
        auto up=actual.pixel(x,y+3*h);
        auto down=reading.path.freeLevel-(qRed(layer)-64)*.5;
        auto loss=127.-std::hypot(qGreen(layer)-128,qGreen(up)-128);
        EXPECT(std::abs(down-reading.path.signal)<.251);
        EXPECT(std::abs(loss-std::min(127.,reading.path.wallLoss))<.75);
        EXPECT(std::abs((qRed(up)*.5-130)-dbm(mw(reading.returnNoise)-mw(reading.floor)))<.251);
        EXPECT(qBlue(up)==(reading.interference>0?130:128));
        if(dbm(reading.interference)>-129.5)EXPECT(std::abs(qBlue(layer)*.5-130.-dbm(reading.interference))<.251);
        for(auto& ray:reading.path.edges)if(ray.dbm>-110.){
            auto tile=actual.pixel(x,y+(4+ray.side)*h);
            EXPECT(qRed(tile)!=128||qGreen(tile)!=128);
            auto lossDb=155.-120.*std::hypot(qRed(tile)-128,qGreen(tile)-128)/127.;
            EXPECT(std::abs(ap.power-lossDb-ray.dbm)<.70);
            ++bends;
        }
        if(reading.path.wallLoss>2)++opaque;
        if(!reading.path.echoes.empty()&&reading.path.echoes[0].dbm>-110){
            EXPECT(qRed(echo)!=128||qGreen(echo)!=128);
            ++bounces;
        }
    }
    EXPECT(opaque>10&&bounces>10&&bends>10);
    // The animation's feathered envelopes must never replace measured
    // loss, complex phase or noise in the diagnostic tiles.
    const auto heat=render(QString(view).replace("10,-","14,-")+source+peer+room);
    EXPECT(heat.size()==actual.size());
    EXPECT(heat.copy(0,0,w,h*4)==actual.copy(0,0,w,h*4));
    int penumbra=0,transmission=0,reflection=0,diffraction=0;
    bool samePhase=true;
    auto partial=[](int v){return v>5&&v<250;};
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        const auto mask=actual.pixel(x,y+7*h);
        const auto light=actual.pixel(x,y+6*h);
        if(qGreen(light)>16&&qRed(light)!=qRed(actual.pixel(x,y)))++penumbra;
        if(partial(qRed(mask)))++transmission;
        if(partial(qGreen(mask))||partial(qBlue(mask)))++reflection;
        for(int i:{4,5}){
            const auto v=actual.pixel(x,y+i*h);
            if(partial(qBlue(v)))++diffraction;
            samePhase&=((v^heat.pixel(x,y+i*h))&0xffff00u)==0;
        }
    }
    EXPECT(samePhase);
    EXPECT(penumbra>50&&transmission>50&&reflection>50&&diffraction>10);
    EXPECT(qRed(actual.pixel(w/2,h/2+7*h))==255);
    EXPECT(qRgb(255,255,255)==heat.pixel(w/2,h/2+7*h));
    std::cout<<"transition texels: "<<penumbra<<" base, "<<transmission<<" direct, "
             <<reflection<<" reflected, "<<diffraction<<" diffracted\n";
    auto strong=QString(peer).replace("20,2,45","20,20,45");
    auto sense=render(view+source+strong+room);
    EXPECT(qBlue(sense.pixel(w/2,h/2))==0);
    auto observed=render(QString(view).replace("10,-","26,-")+source+strong+room);
    EXPECT(qBlue(observed.pixel(w/2,h/2))>0);
    auto shared=render(view+source+QString(peer).replace("24,8","24,6"));
    EXPECT(shape==QSize(4,4*RadioImage::layers)&&qBlue(shared.pixel(2,2))==0);
    auto otherBand=render(view+source+QString(peer).replace("24,8","50,36"));
    EXPECT(shape==QSize(4,4*RadioImage::layers)&&qBlue(otherBand.pixel(2,2))==0);
    auto software=render(QString(view).replace("10,-","11,-")+source+peer+room);
    EXPECT(software.width()==w&&software.height()==h);
    EXPECT(qAlpha(software.pixel(w/2,h/2))>0);
    bool premultiplied=true;
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        auto p=software.pixel(x,y);
        premultiplied&=std::max({qRed(p),qGreen(p),qBlue(p)})<=qAlpha(p);
    }
    EXPECT(premultiplied);
    QString crowded=source;
    for(int i=1;i<=200;++i)crowded+=QString("/w,%1,-60,%1,130,9,13,16,3,0,1").arg(i*2);
    timer.restart();
    auto dense=render(view+crowded);
    std::cout<<"200 walls "<<shape.width()<<"x"<<shape.height()/RadioImage::layers<<": "<<timer.elapsed()<<"ms\n";
    EXPECT(!dense.isNull()&&dense.width()<w/2);
    auto screens=QString(crowded).replace(",16,3,0,1",",16,5,0,1");
    timer.restart();
    auto steel=render(view+screens);
    std::cout<<"200 metal screens "<<shape.width()<<"x"<<shape.height()/RadioImage::layers<<": "<<timer.elapsed()<<"ms\n";
    EXPECT(!steel.isNull()&&steel.size()==dense.size());
    EXPECT(qRed(steel.pixel(steel.width()-2,steel.height()/(2*RadioImage::layers)))>qRed(steel.pixel(1,steel.height()/(2*RadioImage::layers))));
    QString mixed=source;
    for(int i=1;i<=200;++i){
        int x=(i%20)*20-194,y=(i/20)*28-140;
        mixed+=QString("/w,%1,%2,%3,%4,8,11,15,%5,%6,1").arg(x).arg(y).arg(x+9).arg(y+19).arg(i%6).arg(i%8);
    }
    timer.restart();
    auto office=render(view+mixed);
    std::cout<<"200 mixed panels "<<shape.width()<<"x"<<shape.height()/RadioImage::layers<<": "<<timer.elapsed()<<"ms\n";
    EXPECT(!office.isNull()&&office.size()==dense.size());
    std::cout<<checks<<" coverage checks, "<<failures<<" failures\n";
    return failures?1:0;
}
