#include "Wlan.h"
#include <algorithm>
namespace net::wlan {
namespace {
uint16_t le(const uint8_t* v){return uint16_t(v[0]|(v[1]<<8));}
void word(Octets& v,unsigned x){v.push_back(uint8_t(x));v.push_back(uint8_t(x>>8));}
void addr(Octets& v,Mac m){v.insert(v.end(),m.b.begin(),m.b.end());}
void tagged(Octets& v,uint8_t kind,const Octets& data){
    v.push_back(kind);v.push_back(uint8_t(data.size()));v.insert(v.end(),data.begin(),data.end());
}
Mac address(const uint8_t* v){Mac m;std::copy_n(v,6,m.b.begin());return m;}
bool blindSixGhzProbe(const Frame& f){
    return f.kind==Kind::ProbeRequest&&f.band==60&&f.to.isBroadcast()&&f.bssid.isBroadcast()&&f.ssid.empty();
}
}
Scan scanMode(int band,int primary){
    // The selected AP is already operating. A client on a DFS primary
    // first listens for its beacon. This is not a simulation of AP radar/CAC.
    if(band==50&&((primary>=52&&primary<=64)||(primary>=100&&primary<=144)))
        return Scan::Listen;
    if(band==60)
        return primary>=5&&primary<=229&&primary%16==5?Scan::NamedAfterDelay:Scan::Listen;
    return band==24||band==50?Scan::Wildcard:Scan::Listen;
}
bool Frame::probes(Mac ap,int channel,const std::string& network)const{
    return kind==Kind::ProbeRequest&&!blindSixGhzProbe(*this)&&!ap.isMulticast()&&!ap.isZero()
        &&(to.isBroadcast()||to==ap)&&(bssid.isBroadcast()||bssid==ap)
        &&(!primary||primary==channel)&&(ssid.empty()||ssid==network);
}
Octets Frame::bytes()const{
    if(ssid.size()>32||sequence>4095||from.isMulticast()||from.isZero())return {};
    if(blindSixGhzProbe(*this))return {};
    Octets v;v.reserve(170);
    word(v,(uint16_t(kind)<<4)|(retry?0x800:0));
    word(v,to.isMulticast()?0:duration);addr(v,to);addr(v,from);addr(v,bssid);word(v,sequence<<4);
    if(kind==Kind::Authentication){
        // Only Open System. SAE is processed by the native WLAN module.
        if(algorithm||transaction<1||transaction>2)return {};
        word(v,0);word(v,transaction);word(v,status);return v;
    }
    const bool probe=kind==Kind::ProbeRequest;
    if(!probe&&!response()&&ssid.empty())return {};
    if(discovery()){
        for(int i=0;i<8;i++)v.push_back(uint8_t(tsf>>(8*i)));
        word(v,interval);
    }
    const bool secure=security!=Security::Open;
    if(!probe)word(v,1|(secure?16:0)|(band==24?0x400:0));
    if(request()){
        word(v,listen);
        if(kind==Kind::ReassocRequest){
            if(previous.isZero()||previous.isMulticast())return {};
            addr(v,previous);
        }
    }
    if(response()){
        if(!status&&(!aid||aid>2007))return {};
        word(v,status);word(v,status?0:aid|0xc000);
    }else tagged(v,0,Octets(ssid.begin(),ssid.end()));
    // The AP marks the BSS basic set. The station only announces support.
    // In a mixed ERP BSS the first four rates are DSSS / HR-DSSS.
    const bool erp=mixed24&&band==24;
    if(erp){
        if(probe||request())tagged(v,1,{2,4,11,22,12,18,24,36});
        else tagged(v,1,{0x82,0x84,0x8b,0x96,12,18,24,36});
    }else if(probe||request())tagged(v,1,{12,18,24,36,48,72,96,108});
    else tagged(v,1,{0x8c,18,0x98,36,0xb0,72,96,108});
    if(erp&&probe)tagged(v,50,{48,72,96,108});
    if(band==24&&(discovery()||(probe&&primary)))tagged(v,3,{uint8_t(primary)});
    if(kind==Kind::Beacon)tagged(v,5,{0,1,0,0}); // TIM, no buffered unicast
    // Long preamble. No non-ERP stations associated, no protection requested.
    if(erp&&discovery())tagged(v,42,{4});
    if(erp&&!probe)tagged(v,50,{48,72,96,108});
    if(secure&&!probe&&!response()){
        const bool required=security==Security::Wpa3||security==Security::Owe;
        Octets rsn={1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,uint8_t(security)};
        word(rsn,required?0xc0:0);
        if(required)rsn.insert(rsn.end(),{0,0,0,15,172,6});
        tagged(v,48,rsn);
    }
    if(he||band==60){
        // HE MAC/PHY capability subset, no PPE thresholds or 80+80.
        Octets cap(18);cap[0]=35;
        cap[7]=(width>20?(band==24?2:4):0)|(width>=160?8:0);
        const uint16_t map=uint16_t(0xffffu-(0x5555u&((1u<<(2*std::clamp(streams,1,4)))-1)));
        for(int i=0;i<(width>=160?4:2);i++)word(cap,map);
        tagged(v,255,cap);
        if(discovery()||response()){
            Octets op={36,0xf0,0x3f,uint8_t(band==60?2:0),0x80,0xfc,0xff};
            if(band==60){
                int code=width>=160?3:width>=80?2:width>=40?1:0;
                int mid=center?center:primary;
                int seg=code==3?mid+(primary<mid?-8:8):mid;
                op.insert(op.end(),{uint8_t(primary),uint8_t(code),uint8_t(seg),uint8_t(code==3?mid:0),6});
            }
            tagged(v,255,op);
        }
        if(band==60)tagged(v,255,{59,0,0});
    }
    if(security==Security::Wpa3&&!probe&&!response())tagged(v,244,{0x20});
    // WMM Information from the client, Parameters from the AP. Standard
    // OFDM AC_BE, AC_BK, AC_VI, AC_VO AIFSN, ECWmin/max and TXOP (32 us).
    if(request()||probe)tagged(v,221,{0,0x50,0xf2,2,0,1,0});
    else tagged(v,221,{0,0x50,0xf2,2,1,1,0,0,3,0xa4,0,0,0x27,0xa4,0,0,
                       0x42,0x43,94,0,0x62,0x32,47,0});
    return v;
}
std::optional<Frame> Frame::read(const Octets& v,int tunedBand,Octets* outRates){
    if(outRates)outRates->clear();
    if(v.size()<24||v.size()>4096)return {};
    auto p=v.data();auto end=p+v.size();
    uint16_t fc=le(p),sc=le(p+22);
    if((fc&0x470f)||(sc&15))return {}; // no DS, fragmented or protected frames
    Frame f;f.kind=Kind((fc>>4)&15);f.retry=fc&0x800;
    f.sequence=sc>>4;f.duration=le(p+2);f.to=address(p+4);f.from=address(p+10);f.bssid=address(p+16);
    if(f.from.isMulticast()||f.from.isZero()||f.to.isZero()||f.bssid.isZero())return {};
    p+=24;
    if(f.kind==Kind::Authentication){
        if(end-p!=6)return {};
        f.algorithm=le(p);f.transaction=le(p+2);f.status=le(p+4);
        if(f.algorithm||!f.transaction||f.transaction>2)return {};
        return f;
    }
    const bool probe=f.kind==Kind::ProbeRequest;
    if(!f.discovery()&&!probe&&!f.request()&&!f.response())return {};
    if(f.discovery()){
        if(end-p<12)return {};
        for(int i=0;i<8;i++)f.tsf|=uint64_t(p[i])<<(8*i);
        f.interval=le(p+8);p+=10;
        if(!f.interval)return {};
    }
    if(!probe){
        if(end-p<2)return {};
        f.capabilities=le(p);p+=2;
        if(!(f.capabilities&1))return {};
    }
    if(f.request()){
        if(end-p<2)return {};
        f.listen=le(p);p+=2;
        if(f.kind==Kind::ReassocRequest){
            if(end-p<6)return {};
            f.previous=address(p);p+=6;
            if(f.previous.isZero()||f.previous.isMulticast())return {};
        }
    }
    if(f.response()){
        if(end-p<4)return {};
        f.status=le(p);f.aid=le(p+2)&0x3fff;
        if(!f.status&&((p[3]&0xc0)!=0xc0||!f.aid||f.aid>2007))return {};
        p+=4;
    }
    bool named=false,rates=false,extended=false,six=false,advertised=false;
    Octets rateSet;
    unsigned legacy=0;
    f.band=50;
    while(p<end){
        if(end-p<2||p[1]>end-p-2)return {};
        uint8_t id=*p++,n=*p++;
        if(id==0){
            if(named||n>32)return {};
            named=true;f.ssid.assign(reinterpret_cast<const char*>(p),n);
        }else if(id==1||id==50){
            if(!n||(id==1?(rates||n>8):(!rates||extended)))return {};
            if(id==1)rates=true;
            else extended=true;
            // Basic bits and the order in Supported/Extended Supported Rates
            // may differ between the station and AP.
            for(unsigned i=0;i<n;++i)switch(p[i]&127){
            case 2: legacy|=1;break;
            case 4: legacy|=2;break;
            case 11:legacy|=4;break;
            case 22:legacy|=8;break;
            }
            if(outRates)rateSet.insert(rateSet.end(),p,p+n);
        }else if(id==3){
            if(f.primary||n!=1||!p[0]||p[0]>14)return {};
            f.primary=p[0];f.band=24;
        }else if(id==48){
            if(f.security!=Security::Open||n<20||le(p)!=1||le(p+6)!=1||le(p+12)!=1)return {};
            if(std::memcmp(p+2,"\x00\x0f\xac\x04",4)||std::memcmp(p+8,p+2,4)||std::memcmp(p+14,p+2,3))return {};
            if(p[17]!=2&&p[17]!=8&&p[17]!=18)return {};
            f.security=Security(p[17]);f.pmf=(le(p+18)&0xc0)==0xc0;
            if(f.security!=Security::Wpa2&&!f.pmf)return {};
        }else if(id==255){
            if(!n)return {};
            if(p[0]==35){
                if(n<22)return {};
                f.he=true;f.streams=0;
                for(uint16_t m=le(p+18);f.streams<8&&(m&3)!=3;m>>=2)++f.streams;
                if(!f.streams)return {};
            }else if(p[0]==36){
                if(n<7)return {};
                if(p[3]&2){
                    if(n!=12||!p[7])return {};
                    advertised=true;f.primary=p[7];f.width=20<<(p[8]&3);f.center=p[10]?p[10]:p[9];
                }
            }else if(p[0]==59){
                if(six||n!=3)return {};
                six=true;
            }
        }
        p+=n;
    }
    if(!f.response()&&(!named||(!probe&&f.ssid.empty())))return {};
    if(!probe&&!f.response()&&bool(f.capabilities&16)!=(f.security!=Security::Open))return {};
    // Multiband stations can include HE 6 GHz capabilities in a 2.4/5 GHz
    // probe. Its receive channel, when known, takes precedence over that IE.
    if(probe&&tunedBand){
        if((tunedBand!=24&&tunedBand!=50&&tunedBand!=60)||(f.primary&&tunedBand!=24)
           ||!rates||advertised||(tunedBand==60&&(!six||!f.he)))return {};
        f.band=tunedBand;
    }else if(six){
        if(!f.he||((f.response()||f.discovery())&&!advertised)||(!probe&&!f.response()&&!f.pmf))return {};
        f.band=60;
    }else if(!rates||advertised)return {};
    if(legacy==15){
        if((tunedBand&&tunedBand!=24)||advertised)return {};
        f.band=24;f.mixed24=true;
    }
    if(outRates)*outRates=std::move(rateSet);
    return f;
}
} // namespace net::wlan
