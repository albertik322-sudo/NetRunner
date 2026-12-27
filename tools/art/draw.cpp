// Standalone asset compiler. Run from the repository root with Qt Core, Gui
// and Svg. The executable and contact sheet are not needed to build the app.
#include <QBuffer>
#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>
#include <array>
#include <cmath>

static QImage icon(int size){
    QImage out(512,512,QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#0e1930"));
    p.drawRoundedRect(QRectF(8,8,496,496),119,119);
    QSvgRenderer mark(QStringLiteral("src/ui/assets/runner.svg"));
    if(!mark.isValid())qFatal("missing runner.svg");
    mark.render(&p,QRectF(51,53,410,410));
    p.end();
    return out.scaled(size,size,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
}

static void icons(){
    const int sizes[]={16,20,24,32,40,48,64,96,128,256};
    QList<QByteArray> frames;
    for(int s:sizes){
        QImage img=icon(s);
        if(s==256&&!img.save("packaging/nettracer.png"))qFatal("icon output");
        QByteArray data;QBuffer buffer(&data);buffer.open(QIODevice::WriteOnly);
        if(!img.save(&buffer,"PNG"))qFatal("png");frames<<data;
    }
    QFile file(QStringLiteral("packaging/NetTracer.ico"));
    if(!file.open(QIODevice::WriteOnly))qFatal("ico");
    QDataStream out(&file);out.setByteOrder(QDataStream::LittleEndian);
    out<<quint16(0)<<quint16(1)<<quint16(frames.size());
    quint32 pos=6+16*frames.size();
    for(int i=0;i<frames.size();++i){
        out<<quint8(sizes[i])<<quint8(sizes[i])<<quint8(0)<<quint8(0)<<quint16(1)<<quint16(32)<<quint32(frames[i].size())<<pos;
        pos+=frames[i].size();
    }
    for(auto& data:frames)out.writeRawData(data.constData(),int(data.size()));
}

// NetCat. One unit is one pixel. Distinct body silhouettes and joints are
// drawn for the sitting and walking cycles. There is no texture warping.
constexpr int W=48,H=38;
struct Sprite {
    QImage im{W,H,QImage::Format_ARGB32};
    enum : QRgb {
        Ink=0xff0a1229, Dark=0xff172441, Mid=0xff334264, Rim=0xff53678d,
        Fur=0xffa4bdd2, Snow=0xffe6f4f4, Pale=0xffd0e0e8, White=0xffffffff,
        Deep=0xff00647b, Blue=0xff099bac, Mint=0xff32f5de, Light=0xffaafff4,
        Gold=0xffe1ff52, Amber=0xffa5c934, Rose=0xffff7492, Pink=0xffbd496d
    };
    Sprite(){im.fill(Qt::transparent);}
    void box(int x,int y,int w,int h,QRgb c){
        for(int i=y;i<y+h;++i)for(int j=x;j<x+w;++j)
            if(im.valid(j,i))im.setPixel(j,i,c);
    }
    void px(int x,int y,QRgb c){box(x,y,1,1,c);}
    // Ink and two-tone fill on a stepped path.
    void stroke(QList<QPoint> line,int radius,QRgb c){
        for(int i=1;i<line.size();++i){
            auto a=line[i-1],delta=line[i]-a;
            int length=qMax(qAbs(delta.x()),qAbs(delta.y()));
            for(int t=0;t<=length;++t){
                auto p=a+delta*(double(t)/qMax(1,length));
                box(p.x()-radius,p.y()-radius,2*radius+1,2*radius+1,c);
            }
        }
    }
    void head(int x,int y,int blink,int ear){
        auto r=[&](int a,int b,int w,int h,QRgb c){box(x+a,y+b,w,h,c);};
        auto dot=[&](int a,int b,QRgb c){r(a,b,1,1,c);};
        // Tufted ears, left ear flick.
        for(int i=0;i<2;++i){
            const int start=i?19:2,shift=i?0:ear;
            for(int k=0;k<8;++k){
                int dx=i?-k:k<3?-shift:0;
                r(start+dx,k+(i?0:shift),3+k,1,Ink);
            }
            for(int j=1;j<=6;++j){
                r(i?20-j:3,j+(i?0:shift),j+1,1,Mid);
                if(j>2)r(i?21-j:4,j+(i?0:shift),j-2,1,j<5?Rose:Pink);
            }
            dot(i?20:3,1+(i?0:shift),i?Fur:Mint);
        }
        // Charcoal cap, cheeks and a silver blaze.
        r(7,4,10,1,Ink);r(3,5,18,3,Ink);r(2,7,20,10,Ink);
        r(1,9,22,6,Ink);r(4,17,16,2,Ink);r(7,19,10,1,Ink);
        r(7,5,10,1,Rim);r(5,6,14,2,Mid);r(3,8,18,8,Mid);
        r(4,7,5,1,Rim);r(4,8,16,8,Dark);r(9,6,2,2,Dark);r(13,6,2,2,Dark);
        r(16,6,2,1,Fur);r(15,7,4,3,Pale);r(15,8,5,5,Snow);
        r(4,14,17,2,Fur);r(5,15,15,2,Pale);r(8,17,10,1,Fur);
        r(8,14,12,2,Snow);r(11,13,7,4,Snow);
        // Visor and two luminous eyes, the left socket has a scan line.
        r(5,10,17,4,Ink);r(7,9,5,6,Ink);r(16,9,5,6,Ink);
        r(6,10,7,1,Blue);r(17,9,3,1,Deep);r(13,11,3,1,Deep);
        if(blink){
            r(8,12,4,1,Mint);r(17,12,3,1,Gold);
        }else{
            r(8,10,4,4,Mint);r(17,10,3,4,Gold);
            r(10,11,1,3,Dark);r(19,11,1,3,Dark);
            dot(9,10,White);dot(17,10,White);dot(11,13,Blue);dot(17,13,Amber);
        }
        r(13,14,2,1,Pink);dot(14,15,Ink);dot(13,16,Mid);dot(15,16,Mid);
        // Receiver and whiskers.
        r(0,10,5,5,Ink);r(1,11,3,3,Deep);r(1,11,2,2,Mint);dot(1,11,White);
        r(3,14,2,1,Blue);dot(5,15,Mint);
        r(1,16,4,1,Ink);r(3,18,3,1,Ink);r(20,15,4,1,Ink);r(21,17,2,1,Ink);
        dot(7,15,Rose);dot(19,15,Rose);
    }
    void tail(bool walk,int swing){
        const int tip=walk?5:6,base=walk?13:18,h=walk?16:21;
        QList<QPoint> p={{base,30},{10,31},{7,30},{5,28},{4,25},{4,h+2},{tip+swing,h},{tip+swing+2,h}};
        stroke(p,2,Ink);stroke(p,1,Mid);stroke(p,0,Rim);
        box(3,h+4,3,1,Deep);box(3,h+5,3,1,Mint);
        box(tip+swing,h-1,4,2,Fur);box(tip+swing+1,h-1,3,2,Snow);px(tip+swing+2,h-1,White);
    }
    void leg(int x,int y,int dx,int lift,bool back){
        QList<QPoint> p={{x,y},{x+(back?-1:1),y+2},{x+dx,34-lift}};
        stroke(p,2,Ink);stroke(p,1,back?Dark:Mid);
        box(x+dx-1,33-lift,5,4,Ink);box(x+dx,34-lift,3,2,back?Fur:Snow);
        box(x+dx-1,32-lift,3,1,back?Deep:Mint);px(x+dx+2,35-lift,Rim);
    }
    void jacket(int x,int y){
        // High collar, harness, one luminous trim and a radio pack.
        box(x+2,y,16,7,Ink);box(x+4,y+1,12,6,Mid);box(x+12,y+2,4,5,Dark);
        box(x+14,y+3,1,4,Rim);box(x+2,y+2,14,2,Deep);box(x+4,y+2,13,1,Mint);
        box(x+12,y+3,4,3,Ink);box(x+13,y+3,2,2,Gold);
        box(x-1,y+2,8,7,Ink);box(x,y+3,6,5,Mid);box(x+1,y+4,4,3,Dark);
        box(x,y+3,5,1,Rim);box(x+1,y+5,2,1,Mint);px(x+4,y+5,Rose);
        box(x+6,y+7,5,1,Deep);box(x+7,y+7,3,1,Mint);
    }
    void sit(int f){
        const int twitch=f==4||f==5,blink=f==3;
        const int sways[]={0,1,1,0,0,-1,-1,0};
        const int up=f==1||f==2||f==3?1:0;
        tail(false,swings(f));
        box(14,26,19,10,Ink);box(12,30,21,5,Ink);
        box(15,27,17,7,Dark);box(14,31,9,4,Mid);
        box(15,29,6,3,Mid);box(16,28,5,1,Rim);box(13,32,1,2,Rim);
        box(16,34,8,2,Ink);box(18,34,4,1,Fur);
        leg(31,28,1,0,true);leg(23,28,-1,0,false);
        box(17,21-up,17,10,Ink);box(18,23-up,14,7,Dark);
        box(27,24-up,5,5,Mid);box(28,27-up,2,4,Fur);
        jacket(17,21-up);
        head(14+sways[f],3-up,blink,twitch);
    }
    static int swings(int f){return std::array<int,8>{0,1,1,0,0,-1,-1,0}[f];}
    void walk(int f){
        static const int x[]={-3,-2,-1,1,3,2,0,-2};
        static const int dy[]={0,1,3,2,0,0,0,0};
        int up=(f==1||f==2||f==5||f==6)?1:0;
        tail(true,swings(f));
        leg(14,28,x[(f+6)%8],dy[(f+6)%8],true);
        leg(30,28,x[(f+4)%8],dy[(f+4)%8],true);
        box(11,24-up,24,7,Ink);box(14,22-up,19,10,Ink);
        box(13,25-up,20,5,Dark);box(14,23-up,18,3,Mid);
        box(15,23-up,5,1,Rim);box(12,26-up,4,2,Mid);
        leg(16,28,x[(f+2)%8],dy[(f+2)%8],false);
        leg(27,28,x[f],dy[f],false);
        jacket(19,22-up);
        head(21,5-up,false,f==3);
    }
};
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    icons();
    QImage atlas(W*8,H*2,QImage::Format_ARGB32);
    atlas.fill(Qt::transparent);
    QPainter p(&atlas);
    for(int f=0;f<8;++f){
        Sprite a,b;a.sit(f);b.walk(f);
        p.drawImage(W*f,0,a.im);p.drawImage(W*f,H,b.im);
    }
    p.end();
    if(!atlas.save("src/ui/assets/netcat.png"))qFatal("sprite output");
    if(argc>1){
        QImage preview(1000,460,QImage::Format_ARGB32);preview.fill(QColor("#eef3f8"));
        QPainter q(&preview);
        q.fillRect(0,230,1000,230,QColor("#142138"));
        q.drawImage(13,11,icon(208));
        q.drawImage(63,277,icon(128));
        for(int i=0;i<3;++i)for(int j=0;j<2;++j){
            q.drawImage(QRect(244+248*i,20+230*j,5*W,5*H),atlas,QRect((3*i)*W,j*H,W,H));
        }
        q.end();preview.save(QString::fromLocal8Bit(argv[1]));
    }
}
