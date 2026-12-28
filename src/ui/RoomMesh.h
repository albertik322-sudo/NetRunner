#pragma once
#include "RoomFrame.h"

namespace room {
struct Vertex {
    float x,y,z;
    float nx,ny,nz;
    float r,g,b,a;
    float s,t,kind,extra;
    float dx,dy,dz;
};
using Mesh=std::vector<Vertex>;
struct Architecture {
    Mesh solid,shadows,partitions;
};
Architecture buildRoom(const Frame& f);
Mesh buildRays(const Frame& f);
} // namespace room
