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
        if(!img.save(&buffer,"PNG"))qFatal("png");
        frames<<data;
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

#include "netcat.h"

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    using namespace kitten;
    if(!app.arguments().contains("--cat-only"))icons();
    auto sheet=atlas();
    if(!sheet.save("src/ui/assets/netcat.png"))qFatal("sprite output");
    auto options=app.arguments().mid(1);options.removeAll("--cat-only");
    if(!options.isEmpty()){
        QImage preview(6*W*3,Count*H*3,QImage::Format_ARGB32);
        QPainter p(&preview);
        for(int i=0;i<Count;++i){
            p.fillRect(0,i*H*3,preview.width(),H*3,i%2?QColor("#10192b"):QColor("#f3f6f9"));
            for(int j=0;j<6;++j)p.drawImage(QRect(j*W*3,i*H*3,W*3,H*3),sheet,QRect(2*j*W,i*H,W,H));
        }
        p.end();if(!preview.save(options.first()))qFatal("preview output");
    }
}
