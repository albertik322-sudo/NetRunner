#pragma once
#include "RoomScene.h"
#include "ChannelResponse.h"
#include <optional>

namespace room {
constexpr int allPaths=-1, directPath=0, firstEcho=1, firstEdge=9;

// The first Fresnel ellipsoid in metres. Its foci are the antennas.
// It is a geometrical overlay, never an additional wall loss.
struct Fresnel {
    struct Contact { double along=0., offset=0.; }; // position and radial distance in metres
    double major=0, radius=0;
    static Fresnel first(double metres, double frequencyMHz);
    std::optional<Contact> contact(const net::rf::Wall& wall, net::rf::Point from, net::rf::Point to)const;
    bool touches(const net::rf::Wall& wall, net::rf::Point from, net::rf::Point to)const{
        return contact(wall,from,to).has_value();
    }
};

void describePaths(QVariantMap& reading, const Scene& scene, const net::rf::Path& path,
                   const net::rf::Point& target);
} // namespace room
