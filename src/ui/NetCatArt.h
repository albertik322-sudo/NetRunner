#pragma once

#include <QQuickImageProvider>

// Use the very same pixels for hit testing and rendering. The provider belongs
// to the QML engine. No per-frame decoding, GPU readback or separate masks.
class NetCatArt final : public QQuickImageProvider {
    Q_OBJECT
public:
    NetCatArt():QQuickImageProvider(QQuickImageProvider::Image){}

    QImage requestImage(const QString& id,QSize* size,const QSize&) override {
        if(id!="atlas")return {};
        const auto& pixels=sheet();
        if(size)*size=pixels.size();
        return pixels;
    }

    Q_INVOKABLE bool hit(double u,double v) const {
        if(!(u>=0&&u<1&&v>=0&&v<1))return false;
        const auto& pixels=sheet();
        return !pixels.isNull()&&qAlpha(pixels.pixel(int(u*pixels.width()),int(v*pixels.height())))>0;
    }

private:
    static const QImage& sheet(){
        static const QImage image=QImage(":/art/netcat.png").convertToFormat(QImage::Format_ARGB32_Premultiplied);
        return image;
    }
};
