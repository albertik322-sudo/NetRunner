#pragma once
#include "RoomScene.h"
#include "RoomVolume.h"
#include <QColor>
#include <memory>

namespace room {
using Layer=std::shared_ptr<const Volume>;

// Only immutable snapshots cross to the render thread. A frame update never
// touches Network, and rotating the camera doesn't schedule any RF work.
struct Frame {
    std::shared_ptr<const Scene> scene=std::make_shared<Scene>();
    std::vector<Layer> layers;
    Camera camera;
    net::rf::Path path;
    QVector3D probe{0,0,1.5};
    int selected=0;
    int pathKey=-1; // -1 overview, 0 direct, 1..8 echoes, 9..10 edges
    bool fresnel=false;
    bool dark=false,echoes=true,section=false,paths=true,solid=false;
    float seconds=0,pulseMetres=-1;
    quint64 staticRevision=0,pathRevision=0;
    double z()const{return (probe.z()-1.5)*10.;}
    double size()const{
        const double base=scene->nodes.size()>80?17.:scene->nodes.size()>28?27.:49.;
        // A readable model at overview scale. Antenna coordinates do not move.
        return std::clamp(base/std::max(camera.scale,.00001),9.,60.);
    }
    QColor ink(size_t index)const{
        static const QRgb palette[]={0x2fe4f4,0xab8bff,0x32dd93,0xff755e,0xed82c1,0x428cff};
        static const QRgb light[]={0x008ca5,0x6944db,0x06885c,0xc64735,0xbd3379,0x255eda};
        return QColor::fromRgb((dark?palette:light)[index%6]);
    }
};
} // namespace room
class RoomData {
public:
    room::Frame frame;
    QVariantMap layout,presentation,reading;
    QVector3D orbit{-22,41,1};
    QPointF pan;
    QVariantList radios;
    std::shared_ptr<std::atomic_bool> cancelled;
    int loaded=0,failed=0,active=0;
    size_t next=0;
    bool graphicsError=false;
};
