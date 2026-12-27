#pragma once
#include <QQuickImageProvider>

class HardwareArt final:public QQuickImageProvider {
public:
    HardwareArt():QQuickImageProvider(QQuickImageProvider::Image){}
    QImage requestImage(const QString& id,QSize* size,const QSize& requested)override;
};
