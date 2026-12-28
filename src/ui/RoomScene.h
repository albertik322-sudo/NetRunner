#pragma once
#include "RadioModel.h"
#include <QLineF>
#include <QMatrix4x4>
#include <QVariantMap>
#include <QRectF>

namespace room {
struct Device {
    int id;
    QString type,name;
    QPointF at;
    bool power;
};

// An immutable snapshot in canvas coordinates. Heights passed to path() are
// above the current floor. GPU coordinates use the storey's mid-plane as zero.
struct Scene {
    int storey=1;
    bool bounces=false;
    QRectF bounds;
    std::vector<Device> nodes;
    std::vector<net::rf::Site> sites;
    std::vector<net::rf::Wall> walls;
    QHash<int,QString> names;
    static Scene read(const QVariantMap& layout);
    const net::rf::Site* find(int id)const;
    net::rf::Path path(int id,QPointF xy,double metres)const;
    QString title(int id)const;
};

struct Camera {
    QSizeF viewport;
    QPointF center,offset;
    double ca=1,sa=0,cp=0,sp=1,scale=1,depth=1;
    static Camera fit(QRectF bounds,QSizeF size,double yaw,double pitch,double mag,QPointF pan);
    QMatrix4x4 matrix()const;
    QPointF project(QPointF xy,double z=0)const;
    QPointF pick(QPointF point,double z=0)const;
};
} // namespace room
