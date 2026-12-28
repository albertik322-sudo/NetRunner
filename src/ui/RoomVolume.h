#pragma once
#include <QByteArray>
#include <QRectF>
#include <atomic>
#include <vector>

namespace net::rf {
struct Site;
struct Wall;
}

namespace room {
// Three raw RGBA8 textures of size nx by (ny*nz). Slices run bottom to top
// from 0.1 m to 2.9 m on the selected storey. Rows follow bounds.top() to
// bounds.bottom(). All three axes include both endpoints and the midpoint.
struct Volume {
    int nx=0,ny=0,nz=0;
    QByteArray wave;   // RG total, BA without echoes. Decode (byte-128)/127.
    QByteArray levels; // signal, direct, strongest echo and edge. Decode byte/1.5-140 dBm.
    // RGB excess metres for echoes 1, 2 and edge 1, ordered by power.
    // Zero hides a path. Codes 1..255 decode as (exp2((byte-1)*10/254)-1)/4.
    // A is echo 2 power, as in levels. Fetch pulses and powers at the same
    // nearest node. Only mix intensities after testing each path's validity.
    QByteArray pulses;
    // Last visible arrivals in metres, before the envelope fades.
    double pulseReach=0,echoReach=0;
};

// The shader restores the common phase 2*pi*directMetres/(40*wavelength).
// Call on a worker. Cancellation and invalid input return an empty volume.
Volume buildVolume(const net::rf::Site& ap,const std::vector<net::rf::Wall>& walls,
                   QRectF bounds,int storey,bool roomBounces,
                   const std::atomic_bool* cancel=nullptr,int activeSources=1);
} // namespace room
