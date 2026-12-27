#pragma once
#include <QQuickImageProvider>

// The image URL contains a complete, immutable radio plan. The scene graph
// worker never reads mutable state from the event engine or the QML thread.
class RadioImage final: public QQuickImageProvider {
public:
    static constexpr int layers=8; // same tile stride as radio.frag
    RadioImage():QQuickImageProvider(QQuickImageProvider::Image,QQmlImageProviderBase::ForceAsynchronousImageLoading){}
    QImage requestImage(const QString& path,QSize* size,const QSize&)override;
};
