#pragma once
#include <cstdint>

namespace net::phy {
// Data subcarriers times modulation order and code rate for one OFDM
// symbol. Keep sixths of a bit to represent 5/6 codes at all widths.
constexpr uint32_t dataSixths(bool he,int width,int streams,int mcs){
    constexpr uint32_t perTone[]={3,6,9,12,18,24,27,30,36,40,45,50};
    if(mcs<0||mcs>(he?11:9)||streams<1||streams>4)return 0;
    uint32_t tones=0;
    switch(width){
        case 20:tones=he?234:52;break;
        case 40:tones=he?468:108;break;
        case 80:tones=he?980:234;break;
        case 160:tones=he?1960:468;break;
    }
    return perTone[mcs]*tones*unsigned(streams);
}
constexpr int symbolNs(bool he,int guardNs){return he?12800+guardNs:4000;}
constexpr double rateMbps(bool he,int width,int streams,int mcs,int guardNs){
    return dataSixths(he,width,streams,mcs)*1000./(6*symbolNs(he,guardNs));
}
}
