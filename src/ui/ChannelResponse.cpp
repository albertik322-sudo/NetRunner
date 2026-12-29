#include "ChannelResponse.h"

namespace room {
using namespace net::rf;
QVariantMap channelResponse(const Site& ap,const Path& path){
    const auto tones=tonePlan(ap);
    const int count=tones.count();
    if(!count||!path.id||path.id!=ap.id)return {};
    const auto levels=subcarrierLevels(path,tones);
    if(levels.empty())return {};
    // Keep the true sample indices for the cursor. Reduce the drawn line
    // independently and never bridge a guard band or a DC notch.
    const auto extremes=std::minmax_element(levels.begin(),levels.end());
    QVariantList db,offset,segments;
    db.reserve(count);
    offset.reserve(count);
    int start=0;
    const int stride=std::max(1,(count+157)/158);
    for(int i=0;i<count;++i){
        db<<levels[i];
        offset<<tones.offsetMHz(i);
        if(i+1<count&&tones.offsetMHz(i+1)-tones.offsetMHz(i)<1.5*tones.stepMHz)continue;
        QVariantList indices;
        indices<<start;
        for(int p=start;p<=i;p+=stride){
            const auto mm=std::minmax_element(levels.begin()+p,levels.begin()+std::min(i+1,p+stride));
            const int a=int(mm.first-levels.begin()),b=int(mm.second-levels.begin());
            for(int j:{std::min(a,b),std::max(a,b)})if(indices.last().toInt()!=j)indices<<j;
        }
        if(indices.last().toInt()!=i)indices<<i;
        segments<<QVariant::fromValue(indices);
        start=i+1;
    }
    return {{"levels",db},{"offsets",offset},{"lines",segments},{"center",ap.band.frequency()},
            {"width",ap.band.width},{"spacing",tones.stepMHz},{"mean",path.pointLevel},
            {"weakest",int(extremes.first-levels.begin())},{"strongest",int(extremes.second-levels.begin())}};
}
} // namespace room
