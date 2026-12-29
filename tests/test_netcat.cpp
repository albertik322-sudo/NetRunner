// The same sprite generator, Qt JS runtime and navigation functions used in
// the application. No window, desktop input or simulation clock required.
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QJSEngine>
#include <QSet>
#include <iostream>
#include "../tools/art/netcat.h"

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    int checks=0,failures=0;
    auto expect=[&](bool ok,QString note){
        ++checks;if(!ok){qWarning().noquote()<<"FAIL"<<note;++failures;}
    };
    using namespace kitten;
    // Classic is the original release asset. Only the neon sheet is regenerated.
    QFile classic(QString(UI_PATH)+"/assets/netcat-classic.png");
    const auto bytes=classic.open(QIODevice::ReadOnly)?classic.readAll():QByteArray{};
    expect(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()==
           "c3ef2e2a1d4692945eca95fb4d691b4c8601795adca3207ba4c470a614b79e78",
           "unmodified NetCat from 1.8.0");
    expect(QImage::fromData(bytes).size()==QSize(64*12,56*10),"classic has ten poses with twelve frames");
    QImage sprite(QString(UI_PATH)+"/assets/netcat.png");
    expect(W==128&&H==112&&steps==12&&Count==11,
           "one native pixel per unit, ten poses and separate leftward gait");
    expect(sprite.size()==QSize(steps*W,Count*H),"atlas dimensions");
    expect(sprite.convertToFormat(QImage::Format_ARGB32)==atlas(),"matches asset compiler");
    QSet<QByteArray> poses;
    for(int row=0;row<Count;row++){
        QSet<QByteArray> seen;
        for(int i=0;i<steps;i++){
            auto im=sprite.copy(i*W,row*H,W,H);
            if(im.isNull())return 2;
            int pixels=0;
            bool inset=true;
            for(int y=0;y<H;++y)for(int x=0;x<W;++x)if(qAlpha(im.pixel(x,y))){
                ++pixels;
                if(x==0||x==W-1||y==0||y==H-1)inset=false;
            }
            expect(pixels>W*H/5&&inset,QString("valid silhouette %1/%2, %3 pixels").arg(row).arg(i).arg(pixels));
            auto art=QByteArray(reinterpret_cast<const char*>(im.constBits()),im.sizeInBytes());
            seen.insert(art);poses.insert(art);
        }
        expect(seen.size()>=5,"variety in pose "+QString::number(row));
    }
    // Measure the two iris highlights separately from the ears, whiskers and hood.
    // Flipping a complete frame would move the implant to the other eye.
    auto eyes=[&](int row,int frame,int x,int y){
        int blue=0,pink=0;
        for(int dy=-5;dy<=5;++dy)for(int dx=6;dx<=17;++dx){
            QRgb l=sprite.pixel(frame*W+x-dx,row*H+y+dy);
            QRgb r=sprite.pixel(frame*W+x+dx,row*H+y+dy);
            if(qBlue(l)>175&&qGreen(l)>105&&qBlue(l)>qRed(l)+65)++blue;
            if(qRed(r)>180&&qBlue(r)>100&&qRed(r)>qGreen(r)+85)++pink;
        }
        return blue>=8&&pink>=8;
    };
    if(W==128&&H==112&&Count==11&&sprite.size()==QSize(steps*W,Count*H)){
        expect(eyes(Sit,0,59,36),"blue eye on the left, magenta implant on the right");
        for(int i=0;i<steps;++i){
            expect(eyes(Walk,i,82,44),"right-facing walk eyes "+QString::number(i));
            expect(eyes(Count-1,i,45,44),"left-facing walk eyes "+QString::number(i));
        }
    }
    QJSEngine js;
    QFile source(QString(UI_PATH)+"/qml/NetCatPath.js");
    if(!source.open(QIODevice::ReadOnly))return 3;
    auto loaded=js.evaluate(QString::fromUtf8(source.readAll()).replace(".pragma library",""),"NetCatPath.js");
    expect(!loaded.isError(),loaded.toString());
    auto check=[&](QString code){
        auto r=js.evaluate("(function(){"+code+"})()");
        expect(!r.isError()&&r.toBool(),code+" -> "+r.toString());
    };
    check("return map(100,50,12,52,128,112,[],[],[])===null");
    check("let a=map(600,400,0,20,128,112,[{x1:0,x2:600,y1:0,y2:400}],[],[]);"
          "return rest(a,{x:300,y:200})===null&&route(a,{x:300,y:100},{x:500,y:300}).length===0");
    check("let a=map(800,420,0,20,120,105,[],[{x1:-60000,y1:205,x2:80000,y2:205}],[]);"
          "let p=rest(a,{x:400,y:205});return Math.abs(p.y-205)>50&&free(a,p.x,p.y)");
    check("let a=map(900,600,0,40,120,100,[{x1:340,x2:490,y1:0,y2:300}],[],[]);"
          "let p={x:170,y:100},g={x:690,y:110},path=route(a,p,g);"
          "if(path.length<3||clear(a,p,g))return false;"
          "for(let q of path){if(!free(a,q.x,q.y)||!clear(a,p,q))return false;p=q}"
          "return Math.hypot(p.x-g.x,p.y-g.y)<20");
    check("let a=map(900,600,0,40,120,100,[{x1:340,x2:490,y1:0,y2:600}],[],[]);"
          "return route(a,{x:120,y:140},{x:710,y:110}).every(p=>p.x<280)");
    check("let a=map(684,518,10,58,128,112,[{x1:471,x2:619,y1:157,y2:311}],[],[]);"
          "let p=landing(a,{x:451,y:95},112);return p&&p.y>105&&free(a,p.x,p.y)");
    check("let a=map(7680,4320,0,55,128,112,[],[],[]);return a.grid.length<4400");
    // A long pan starts the walk at the corresponding corner, even if the
    // old location is kilometres off screen. The first step is outside the grid.
    check(R"JS(
        const a=map(830,570,10,58,128,112,[],[],[])
        for(let p of [{x:-4e6,y:360},{x:4e6,y:170},{x:600,y:-900},{x:200,y:900}]){
            const walk=approach(a,p)
            if(!walk||!walk.path.length)return false
            let q=walk.from
            if(p.x<0&&!(q.x<-64&&q.y>a.bottom-35))return false
            if(p.x>830&&!(q.x>894&&q.y<a.top+35))return false
            if(p.y<0&&!(q.y<-56&&q.x>a.right-35))return false
            if(p.y>570&&!(q.y>626&&q.x<a.left+35))return false
            for(let step of walk.path){
                if(!clear(a,q,step)||!free(a,step.x,step.y)||Math.hypot(step.x-q.x,step.y-q.y)>300)return false
                q=step
            }
        }
        return true
    )JS");
    check(R"JS(
        const a=map(800,500,10,58,128,112,[{x1:0,x2:22,y1:210,y2:500}],[],[])
        const walk=approach(a,{x:-500,y:450})
        return walk&&walk.from.x<-64&&walk.from.y<150&&clear(a,walk.from,walk.path[0])
    )JS");
    check("let a=map(700,500,10,58,128,112,[],[],[]),p={x:25,y:270},r=approach(a,p);"
          "return r&&r.from.x===p.x&&r.from.y===p.y&&free(a,r.path[0].x,r.path[0].y)");
    check("let a=map(1050,650,10,58,128,112,[{x1:0,x2:30,y1:130,y2:220}],[],[]),"
          "r=approach(a,{x:32,y:180});"
          "return r&&r.from.x<-64&&clear(a,r.from,r.path[0])&&free(a,r.path[0].x,r.path[0].y)");
    check(R"JS(
        const a=map(800,500,10,58,128,112,[
            {x1:0,x2:12,y1:0,y2:500},{x1:790,x2:800,y1:0,y2:500},
            {x1:0,x2:800,y1:0,y2:40},{x1:0,x2:800,y1:410,y2:500}],[],[])
        return rest(a,{x:400,y:220})!==null&&!approach(a,{x:5000,y:220})
    )JS");
    // Deterministic stress layouts. Include sparse holes, nearly touching
    // obstacles, unreachable destinations, diagonal shortcuts and edge drops.
    auto stress=js.evaluate(R"JS((function(k){
        let s=k+1
        function rand(){s=s*48271%2147483647;return s/2147483647}
        let width=380+rand()*1170,height=270+rand()*590,boxes=[],lines=[]
        for(let i=0;i<k%16;++i){
            let x=width*rand(),y=height*rand()
            boxes.push({x1:x-25,y1:y-28,x2:x+40,y2:y+54})
            lines.push({x1:x,y1:y,x2:width*rand(),y2:height*rand()})
        }
        let a=map(width,height,10,58,128,112,boxes,lines,[])
        for(let from of [{x:-100,y:height/3},{x:width+110,y:height},{x:width/4,y:-210},{x:width,y:height+90}]){
            const entry=approach(a,from)
            if(!entry)continue
            let p=entry.from
            if(!entry.path.length||!(p.x<-64||p.x>width+64||p.y<-56||p.y>height+56))return false
            for(let q of entry.path){
                if(!free(a,q.x,q.y)||!clear(a,p,q))return false
                p=q
            }
        }
        let p=rest(a,{x:width*.25,y:height*.8})
        if(!p)return true
        for(let trip=0;trip<3;++trip){
            if(!free(a,p.x,p.y))return false
            let path=route(a,p,destination(a,p,trip))
            for(let q of path){
                if(!clear(a,p,q))return false
                for(let step=0;step<=20;step++){
                    if(!free(a,p.x+(q.x-p.x)*step/20,p.y+(q.y-p.y)*step/20))return false
                }
                p=q
            }
        }
        return true
    }))JS");
    for(int i=0;i<100;++i){
        auto r=stress.call({i});
        expect(!r.isError()&&r.toBool(),QString("layout %1 -> %2").arg(i).arg(r.toString()));
    }
    std::cout<<checks<<" cat checks, "<<poses.size()<<" distinct frames, "<<failures<<" failures\n";
    return failures?1:0;
}
