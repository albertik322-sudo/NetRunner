#pragma once

#include "RadioModel.h"

namespace net::rf {
// Geometry belongs to one receiver and one immutable plan. Trace only the
// candidates needed for roaming and the transmitters that can affect them.
// Even a peer with a different SSID can interfere. A peer yielding airtime
// is evaluated at the APs, not again at every station, unless the UI needs
// its exact level. No path survives moving a station, wall, or transmitter.
class RadioProbe {
    Point position;
    const std::vector<Site>& sites;
    const std::vector<Wall>& walls;
    Coordination& survey;
    std::vector<Path> paths;
    std::vector<uint8_t> known;
    int selected;
    bool includeSlabs;
public:
    RadioProbe(Point receiver,const std::vector<Site>& sources,
               const std::vector<Wall>& partitions,Coordination& plan,int only=0,
               bool roomBounces=false)
        :position(receiver),sites(sources),walls(partitions),survey(plan),
         paths(sites.size()),known(sites.size()),selected(only),includeSlabs(roomBounces){}

    const Path& path(size_t i){
        if(!known[i]){
            const auto& ap=sites[i];
            const double floor=ap.id==selected?-1e9:ap.measured?-130:-100;
            paths[i]=receive(ap,position,walls,floor,8,nullptr,includeSlabs);
            known[i]=1;
        }
        return paths[i];
    }
    double level(size_t i,ClientMode client){
        return clientLevel(path(i),sites[i],client);
    }
    Sample read(size_t i,double power,ClientMode client={},bool details=true){
        path(i);
        const Site ap=client.link(sites[i]);
        for(size_t j=0;j<sites.size();++j){
            if(i==j||known[j]||sites[j].utilization<=0.||ap.coupling(sites[j].band)<=0.)continue;
            if(!details&&ap.measured&&survey.senses(i,j))continue;
            path(j);
        }
        return sample(i,sites,paths,walls,&survey,details,power,client);
    }
};
} // namespace net::rf
