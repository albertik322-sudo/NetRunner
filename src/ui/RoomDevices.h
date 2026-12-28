#pragma once

#include <QString>
#include <vector>

namespace room {

// Unindexed triangles in local coordinates. X runs right, +Y faces the
// viewer and Z points up. Normals are per face. Colours are sRGB in [0,1].
struct DeviceVertex {
    float x,y,z;
    float nx,ny,nz;
    float r,g,b;
};

// The footprint is centred on the origin, the base rests on z=0 and the
// longest axis spans one unit. Unknown types have no mesh.
std::vector<DeviceVertex> deviceMesh(const QString& type, bool powered);

} // namespace room
