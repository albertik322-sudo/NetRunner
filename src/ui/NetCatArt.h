#pragma once

#include <QQuickImageProvider>

// Use the very same pixels for hit testing and rendering. The provider belongs
// to the QML engine. No per-frame decoding, GPU readback or separate masks.
class NetCatArt final : public QQuickImageProvider {
    Q_OBJECT
public:
    NetCatArt():QQuickImageProvider(QQuickImageProvider::Image){}

    QImage requestImage(const QString& id,QSize* size,const QSize&) override {
        const bool classic=id=="classic"||id=="classic-preview";
        if(!classic&&id!="atlas"&&id!="atlas-preview")return {};
        auto pixels=sheet(classic);
        if(id.endsWith("-preview")){
            // Only upload the first sitting frame for the settings thumbnails.
            const int width=pixels.width()/12;
            pixels=pixels.copy(0,0,width,width*7/8);
        }
        if(size)*size=pixels.size();
        return pixels;
    }

    Q_INVOKABLE bool hit(double u,double v,bool classic,bool mirror) const {
        if(!(u>=0&&u<1&&v>=0&&v<1))return false;
        const auto& pixels=sheet(classic);
        if(pixels.isNull())return false;
        // Reflect whole texels so presses on exact pixel boundaries agree
        // with Qt's nearest-neighbour rendering of the classic sprite.
        const int x=int(u*pixels.width());
        return qAlpha(pixels.pixel(mirror?pixels.width()-1-x:x,int(v*pixels.height())))>0;
    }

private:
    static const QImage& sheet(bool classic){
        if(classic){
            static const QImage original=QImage(":/art/netcat-classic.png").convertToFormat(QImage::Format_ARGB32_Premultiplied);
            return original;
        }
        static const QImage image=QImage(":/art/netcat.png").convertToFormat(QImage::Format_ARGB32_Premultiplied);
        return image;
    }
};
