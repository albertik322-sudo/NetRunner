#pragma once
#include "Network.h"
#include "AirSpectrum.h"

// Use identical thresholds on the live canvas and when comparing two
// hypothetical settings. airtime is charged once, never as a PHY rate.
inline void tuneWirelessLink(Link& link,const rf::Site& site,const Radio& access,
                             const Device& station,const rf::Sample& best,phy::AirSpectrum& spectrum){
    const auto& local=station.radio;
    auto mode=local.clientMode().link(site);
    auto& mac=link.wifi;
    mac.band=mode.band.ghz;mac.guardNs=mode.guardNs;mac.phyMbps=unsigned(best.phy);
    mac.streams=best.usedStreams;mac.he=mode.wifi6;
    mac.mixed24=access.mixed24&&mac.band==24;
    mac.bits6=phy::dataSixths(mac.he,mode.band.width,mac.streams,best.mcs);
    mac.protectedData=access.security()!="open";
    mac.share=best.airtime;mac.trustDscp=access.trustDscp;
    mac.rtsThreshold[0]=unsigned(access.rtsThreshold);mac.rtsThreshold[1]=unsigned(local.rtsThreshold);
    const double offset=mode.measured?rf::sensitivity(mode.band,best.mcs,mode.wifi6)-mode.threshold()
                             +10.*std::log10(double(best.usedStreams)):0;
    mac.margin[0]=mode.measured?best.downMargin-offset:100.;
    mac.margin[1]=mode.measured?best.upMargin-offset:100.;
    link.wifiBasicMargin=mode.measured?best.downMargin:100.;
    link.wifiBasicUpMargin=mode.measured?best.upMargin:100.;
    if(mode.measured){
        auto required=mode.threshold()+offset-mode.floorDbm();
        link.air->atAP[link.stationId]={best.returnLevel,std::max(1.,required)};
        auto client=mode;client.id=station.id;
        client.at={station.node->x,station.node->y,rf::elevation(local.storey)};client.power=local.power;
        spectrum.station(site.id,link.stationId,{client,best.path.signal,best.returnLevel,best.noise,
            best.returnNoise,mac.margin[0],mac.margin[1],best.downMargin,best.upMargin});
    }
    link.lengthM=best.path.metres;
    link.end[0]->speed=link.end[1]->speed=uint64_t(best.mbps)*1000000;
}
