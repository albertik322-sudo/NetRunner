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
    {
        auto across=render("14,-45,-45,90,90,1,1,v2,15,1,2/"+source+",1");
        EXPECT(!across.isNull()&&across.width()>4&&across.height()%RadioImage::layers==0);
        const auto w=across.width(),h=across.height()/RadioImage::layers;
        for(int y=0;y<h;y+=7)for(int x=0;x<w;x+=7){
            Point p{-45+(x+.5)*90./w,-45+(y+.5)*90./h,elevation(2)};
            const auto beam=receive(ap,p,{});
            EXPECT(beam.slabs==1&&std::abs((qRed(across.pixel(x,y))-64)*.5-beam.slabLoss)<.251);
        }
        EXPECT(render("14,-45,-45,90,90,1,1,v2,15,1,0/"+source).isNull());
        EXPECT(render(view+source+",17").isNull());
        EXPECT(render(view+source+room+",0").isNull());
        auto upstairs=render("14,-45,-45,90,90,1,1,v2,15,1,2/"+source+",2");
        EXPECT(upstairs.width()==4&&qRed(upstairs.pixel(0,0))==64);
    }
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
    {
        // The slow pulse reads path lengths from the atlas. It must not be
        // a phase animation wrapped at every wavelength.
        const auto timed=render("56,-200,-150,400,300,1,1,v2/"+source+room);
        const int tw=timed.width(),th=timed.height()/RadioImage::layers;
        int reflected=0,diffracted=0;
        for(int y=0;y<th;y+=7)for(int x=0;x<tw;x+=7){
            Point p{-200+(x+.5)*400./tw,-150+(y+.5)*300./th};
            const auto beam=receive(ap,p,panels,-130.,8);
            EXPECT(std::abs(qRed(timed.pixel(x,y))*.5-std::min(127.5,beam.wallLoss))<.251);
            auto matches=[&](int layer,const auto& ray){
                auto tile=timed.pixel(x,y+layer*th);
                const double scale=qBlue(tile);
                if(!scale)return false;
                const double extra=std::pow((qRed(tile)*256.+qGreen(tile))/scale,2.);
                return std::abs(extra+beam.metres-ray.metres)<.10&&
                       std::abs(scale*120./255.-155.+ap.power-ray.dbm)<.236;
            };
            // Slots follow wall identities for continuity. Verify a
            // one-to-one assignment, including both levels and lengths.
            if(beam.echoes.size()>=2&&beam.echoes[1].dbm>-105.){
                EXPECT((matches(1,beam.echoes[0])&&matches(2,beam.echoes[1]))||
                       (matches(2,beam.echoes[0])&&matches(1,beam.echoes[1])));
                reflected+=2;
            }else if(!beam.echoes.empty()&&beam.echoes[0].dbm>-105.){
                EXPECT(matches(1,beam.echoes[0])||(beam.echoes.size()>1&&matches(2,beam.echoes[0])));
                ++reflected;
            }
            if(beam.echoes.empty())EXPECT(!qBlue(timed.pixel(x,y+th)));
            if(!beam.edges.empty()&&beam.edges.front().dbm>-105.){
                EXPECT(matches(4+beam.edges.front().side,beam.edges.front()));++diffracted;
            }
        }
        EXPECT(reflected>10&&diffracted>10);
        EXPECT(render("60,-10,-10,20,20,1,1,v2/"+source).isNull());
        EXPECT(render("57,-10,-10,20,20,1,1,v2/"+source).isNull());
    }
    {
        // Three panels from 26-air. Adjacent texels may choose unrelated
        // paths for the same display slot. Blending their *times* creates
        // a phantom crest that no physical ray can reach.
        auto atlas=render("56,-350,-300,900,650,.95,1,v2/"+source+
                          "/w,155,-106,155,98,5,14,22,3,0,1/w,-49,-156,345,-156,80,80,80,5,0,1"
                          "/w,155,98,410,98,1,2,2,1,0,1");
        const int tw=atlas.width(),th=atlas.height()/RadioImage::layers;
        int seams=0,valid=0;
        for(int layer:{1,2,4,5}){
            auto gate=[&](int x,int y){
                auto p=atlas.pixel(x,y+(layer<3?7:3)*th);
                return layer==1||layer==5?qGreen(p):layer==2?qBlue(p):qRed(p);
            };
            for(int y=1;y<th;++y)for(int x=1;x<tw;++x){
                auto here=atlas.pixel(x,y+layer*th);
                if(qBlue(here)<68)continue;
                auto extra=[](QRgb p){return std::pow((256.*qRed(p)+qGreen(p))/qBlue(p),2.);};
                if(gate(x,y)>150)++valid;
                for(int dir:{0,1}){
                    const int u=x-dir,v=y-1+dir;
                    auto prev=atlas.pixel(u,v+layer*th);
                    if(qBlue(prev)<68)continue;
                    // A fixed image source has distance gradient at most
                    // one. Subtract the direct ray and allow for rounding.
                    const double step=dir?90./tw:65./th;
                    if(std::abs(extra(here)-extra(prev))>2*step+.34&&(gate(x,y)>8||gate(u,v)>8))
                        ++seams;
                }
            }
        }
        std::cout<<"visible delay discontinuities "<<seams<<", clear arrivals "<<valid<<"\n";
        EXPECT(seams==0&&valid>1000);
    }
    {
        // A ray entering the brick panel acquires a material phase. Interpolating
        // the two complex samples across a large jump can flash a false crest.
        auto atlas=render("24,-350,-300,900,650,.95,1,v2/"+source+
                          "/w,155,-106,155,98,5,14,22,3,0,1");
        const int tw=atlas.width(),th=atlas.height()/RadioImage::layers;
        int jumps=0,bright=0,whole=0;
        auto mask=[&](int x,int y){return qRed(atlas.pixel(x,y+7*th));};
        auto phase=[&](int x,int y){
            double a=qGreen(atlas.pixel(x,y))-128,b=qGreen(atlas.pixel(x,y+3*th))-128;
            return std::atan2(b,a);
        };
        for(int y=1;y<th;++y)for(int x=1;x<tw;++x){
            if(mask(x,y)==255)++whole;
            for(int k=0;k<2;++k){
                int u=x-k,v=y-1+k;
                if(std::abs(std::remainder(phase(x,y)-phase(u,v),2.*std::acos(-1.)))>.80){
                    ++jumps;
                    if(mask(u,v)>8||mask(x,y)>8)++bright;
                }
            }
        }
        std::cout<<"visible phase discontinuities "<<bright<<"/"<<jumps<<"\n";
        EXPECT(jumps>50&&bright==0&&whole>tw*th*.80);
    }
    {
        // At natural scale the carrier uses c/f. Compare the complex samples
        // with independent free-space phase and a finite mirror at y = -8 m.
        auto envelope=[](const QImage& image,int x,int y,bool reflected){
            int h=image.height()/4;
            auto voltage=[&](int layer){
                auto p=image.pixel(x,y+(layer+(reflected?0:2))*h);
                return (qRed(p)*256.+qGreen(p)-32768.)/32767.;
            };
            return std::complex<double>{voltage(0),voltage(1)};
        };
        // The 13-field room request uses height above the receiver's floor.
        // A glass panel on the source floor adds angle-dependent phase. It
        // cannot act as a mirror between terminals on opposite sides.
        const QString header="72,38,-2,4,4,1,1,v2,15,1,";
        const QString glass="/w,20,-40,20,40,0,0,0,1,0,1,2";
        const Wall pane{2,{20,-40},{20,40},0,0,0,Material::Glass,0.,1,2};
        auto checkPatch=[&](Band band,int floor,double height,bool bounces){
            const auto part=QString("/s,1,0,0,%1,%2,%3,15,10,7,1,2").arg(band.ghz)
                                .arg(band.channel).arg(band.width)+glass;
            const auto request=header+QString::number(floor)+","+QString::number(height)
                               +(bounces?",1":",0")+part;
            const auto tile=render(request);
            const int n=tile.width();
            EXPECT(n>=81&&tile.height()==n*4&&n%2==1);
            if(n<81||tile.height()!=n*4)return;
            if(height==1.5&&!bounces)EXPECT(tile==render(header+QString::number(floor)+part));
            const Site tx{1,{0,0,elevation(2)},band,15,.10,true,true,1,800,true};
            const double z=elevation(floor)+(height-1.5)*10.;
            for(int y:{0,n/2,n-1})for(int x:{0,n/2,n-1}){
                const Point at{38.+(x+.5)*4./n,-2.+(y+.5)*4./n,z};
                const auto p=receive(tx,at,{pane},-1.e9,8,nullptr,bounces);
                EXPECT(p.slabs==std::abs(floor-2)&&p.echoes.empty()==!bounces);
                const auto direct=envelope(tile,x,y,false);
                const auto total=envelope(tile,x,y,true);
                const auto phase=2.*pi*p.metres*band.frequency()*1.e6/c0-p.throughPhase;
                EXPECT(std::abs(direct)>.01&&std::abs(direct-std::polar(std::abs(direct),phase))<3.e-5);
                std::complex<double> ratio{1.,0.};
                for(const auto& ray:p.echoes)
                    ratio+=std::polar(std::sqrt(mw(ray.dbm-p.directLevel)),-ray.phase);
                EXPECT(std::abs(total-direct*ratio)<2.e-4);
            }
        };
        checkPatch({24,6,20},2,1.5,false);
        checkPatch({50,36,40},2,.1,false);
        checkPatch({50,36,40},2,.1,true);
        checkPatch({60,113,80},3,2.9,true);
        checkPatch({24,6,20},1,.8,true);
        for(const auto* fields:{"0,1.5,1","17,1.5,1","2,0.09,0","2,2.91,1","2,nan,0",
                                "2,inf,1","2,,0","2,1.5,2","2,1.5,-1","2,1.5,true",
                                "2,1.5,","2,1.5","2,1.5,1,0"})
            EXPECT(render(header+fields+"/"+source+",2").isNull());
        EXPECT(render("8,38,-2,4,4,1,1,v2,15,1,2,1.5,0/"+source+",2").isNull());
        for(auto band:{Band{24,6,20},Band{50,36,20},Band{60,113,20}}){
            const auto part=QString("s,1,0,0,%1,%2,20,15,10,7,1").arg(band.ghz).arg(band.channel);
            auto url="72,125,-2,4,4,1,1,v2/"+part;
            for(bool reflected:{false,true}){
                const auto tile=render(url+(reflected?"/w,-200,-80,250,-80,28,36,39,5,0,1":""));
                EXPECT(tile.width()>=81&&tile.height()==tile.width()*4&&tile.width()%2==1);
                if(tile.width()<81||tile.height()!=tile.width()*4)continue;
                int y=tile.width()/2;
                double maxPhase=0,mirror=0;
                for(int x=0;x<tile.width();++x){
                    const auto direct=envelope(tile,x,y,false);
                    const auto actual=envelope(tile,x,y,true);
                    const double metres=(125+(x+.5)*4./tile.width())*.1;
                    const double turns=metres*band.frequency()*1.e6/299792458.;
                    auto expected=std::polar(std::abs(direct),2*std::acos(-1.)*turns);
                    maxPhase=std::max(maxPhase,std::abs(direct-expected));
                    mirror=std::max(mirror,std::abs(actual-direct));
                }
                EXPECT(maxPhase<3.e-5);
                EXPECT(reflected?mirror>.15:mirror<1.e-7);
                EXPECT(std::abs(envelope(tile,y,y,false))>.26);
            }
        }
        // Four short partitions rank ahead of both long corridor walls in
        // the overview. At true scale keep the same paths as the RF meter.
        std::vector<Wall> corridor;
        auto url="72,125,-2,4,4,1,1,v2/"+source;
        auto partition=[&](int a,int b,int y){
            corridor.push_back({int(corridor.size())+2,{double(a),double(y)},{double(b),double(y)},
                                9,13,16,Material::Brick,0.,1});
            url+=QString("/w,%1,%3,%2,%3,9,13,16,3,0,1").arg(a).arg(b).arg(y);
        };
        for(int y:{19,22,25,28})partition(56,58,y);
        for(int y:{-80,80,-125,125})partition(-200,360,y);
        timer.restart();
        const auto tile=render(url);
        const int n=tile.width();
        std::cout<<"close-up, 8 walls "<<n<<"x"<<n<<": "<<timer.elapsed()<<"ms\n";
        EXPECT(n>=81&&tile.height()==n*4&&n%2==1);
        double worst=0.;
        bool paired=false;
        for(int x=0;x<n;x+=7){
            const auto path=receive(ap,{125.+(x+.5)*4./n,0.},corridor);
            std::complex<double> ratio{1.,0.};
            for(const auto& ray:path.echoes){
                ratio+=std::polar(std::sqrt(mw(ray.dbm-path.directLevel)),-ray.phase);
                paired|=ray.twice();
            }
            const auto total=envelope(tile,x,n/2,true);
            const auto direct=envelope(tile,x,n/2,false);
            worst=std::max(worst,std::abs(total-direct*ratio));
        }
        std::cout<<"close-up worst normalized voltage error "<<worst<<"\n";
        EXPECT(paired&&worst<2.e-4);
        EXPECT(render(url)==tile);
        EXPECT(render("96,0,0,4,4,1,1,v2/"+source).isNull());
        EXPECT(render("65,0,0,4,4,1,1,v2/"+source).isNull());
        EXPECT(render("64,0,0,60,60,1,1,v2/"+source).isNull());
    }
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
    timer.restart();
    auto patch=render("72,125,-2,4,4,1,1,v2/"+mixed);
    std::cout<<"close-up, 200 panels "<<patch.width()<<"x"<<patch.height()/4<<": "<<timer.elapsed()<<"ms\n";
    EXPECT(patch.width()>=81&&patch.height()==patch.width()*4);
    std::cout<<checks<<" coverage checks, "<<failures<<" failures\n";
    return failures?1:0;
}
