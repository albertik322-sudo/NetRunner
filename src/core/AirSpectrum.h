// Time-dependent interference between independent Wi-Fi BSSs.
// Each receiver observes the transmitters through its own band and paths.
// The topology owns radios; the spectrum never owns a simulated device.
#pragma once
#include "AirMac.h"
#include "RadioModel.h"

namespace net::phy {
struct Reception {
    struct Interferer {
        int ap=0,tx=0;
        Ns start=0,end=0;
        double power=0;
        bool recognizable=false;
    };
    uint64_t listener=0;
    bool basic=false;
    Ns start=0,end=0;
    double level=-160,noise=-94,margin=-100;
    size_t bytes=0;
    std::vector<Interferer> sources;
    // Return the independent error probability for the *whole* frame.
    // The caller uses the same random draw as in a quiet channel.
    double evaluate(double baseline,ForeignSignal& report)const;
};

class AirSpectrum:public std::enable_shared_from_this<AirSpectrum>{
public:
    using Key=uint64_t;
    struct Endpoint {
        rf::Site tx;
        double down=0,up=0;              // useful dBm for this association
        double downNoise=-94,upNoise=-94;
        double downMargin=100,upMargin=100,basicDown=100,basicUp=100;
    };
    struct Path {
        Ns propagation=0;
        double received=-160,inBand=0;
        bool recognized=false,detectable=false;
        std::array<double,8> energy{};  // mW by 20 MHz receiver subchannel
    };
    explicit AirSpectrum(std::vector<rf::Wall> barriers={}):walls(std::move(barriers)){}
    void attach(std::shared_ptr<AirMedium> ap,rf::Site site);
    void station(int cell,Key key,Endpoint client);
    void connect();
    bool linked(int cell)const;
    // The caller supplies the real PPDU duration. NAV can extend beyond
    // this, but neither silent time nor planner load contributes energy.
    void send(Engine&,int cell,Key sender,Ns start,Ns duration,Ns nav,bool basic);
    std::shared_ptr<Reception> watch(int cell,Key sender,Key listener,Ns start,Ns duration,size_t bytes,bool basic);
    Ns available(int cell,Key listener,Ns now)const;
    Path path(int cell,Key rx,int other,Key tx,bool basic=false,bool basicRx=false)const;
private:
    struct Emission {
        int cell=0;Key tx=0;
        Ns start=0,end=0,nav=0;
        bool basic=false;
    };
    struct Base {
        AirMedium::Weak radio;
        std::map<Key,Endpoint> nodes;
        std::vector<int> targets;
        std::vector<Emission> waves;
        std::vector<std::weak_ptr<Reception>> listening;
    };
    using Pair=std::tuple<int,Key,int,Key,bool,bool>;
    static constexpr Ns detect=4*US;
    std::vector<rf::Wall> walls;
    std::map<int,Base> cells;
    mutable std::map<Pair,Path> paths;
    void affect(int cell,Reception&,const Emission&)const;
    void sense(Engine&,int cell,Key receiver);
};
} // namespace net::phy
