// IEEE 802.11 management plane for an infrastructure BSS. The DCF deals
// with retries, airtime and FCS outside this codec. No real adapter is used.
#pragma once
#include "Types.h"
#include <vector>

namespace net::wlan {
constexpr Ns BeaconPeriod=100*1024*US;
constexpr Ns AdvertPeriod=20*1024*US;
constexpr Ns ProbeWait=50*MS;
constexpr Ns ListenWait=120*MS; // Allow a 100 TU beacon interval, plus contention.
constexpr Ns AssociationWait=500*MS;
constexpr unsigned BeaconLimit=10;
enum class Scan:uint8_t { Wildcard, Listen, NamedAfterDelay };
Scan scanMode(int band,int primary);
enum class Kind:uint8_t {
    AssocRequest=0,AssocResponse=1,ReassocRequest=2,ReassocResponse=3,
    ProbeRequest=4,ProbeResponse=5,Beacon=8,Authentication=11
};
enum class Security:uint8_t { Open=0,Wpa2=2,Wpa3=8,Owe=18 };
using Octets=std::vector<uint8_t>;
struct Frame {
    Kind kind=Kind::Beacon;
    Security security=Security::Open;
    Mac to,from,bssid,previous;
    std::string ssid;
    uint64_t tsf=0;
    uint16_t sequence=0,capabilities=0,interval=100,listen=3,aid=0,status=0;
    uint16_t algorithm=0,transaction=1,duration=0;
    bool retry=false,pmf=false,he=false,mixed24=false;
    int primary=0,band=24,width=20,center=0,streams=1;
    Octets bytes()const;
    // Optional output contains the transmitted rate octets (including basic bits).
    static std::optional<Frame> read(const Octets& bytes,int tunedBand=0,Octets* rates=nullptr);
    bool probes(Mac ap,int channel,const std::string& network)const;
    bool response()const{return kind==Kind::AssocResponse||kind==Kind::ReassocResponse;}
    bool request()const{return kind==Kind::AssocRequest||kind==Kind::ReassocRequest;}
    bool discovery()const{return kind==Kind::Beacon||kind==Kind::ProbeResponse;}
};
} // namespace net::wlan
