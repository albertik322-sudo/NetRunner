#include "AirSpectrum.h"
#include <tuple>

namespace net::phy {
namespace {
constexpr Ns lockWindow=16*US;
// A control frame in the model occupies the primary 20 MHz channel.
rf::Site primary(rf::Site s,bool basic){
    if(basic){
        s.band.width=20;
        s.legacyControl=s.band.ghz!=60;
    }
    return s;
}
}
double Reception::evaluate(double baseline,ForeignSignal& report)const{
    if(sources.empty()||end<=start||!bytes)return baseline;
    struct Boundary{Ns t;double mw;};
    std::vector<Boundary> changes;changes.reserve(2*sources.size()+1);
    const auto floor=rf::mw(noise);
    bool locked=false;
    for(const auto& source:sources){
        if(!source.power||source.end<=start||source.start>=end)continue;
        // A locked receiver does not abandon a decodable Wi-Fi preamble
        // for an arbitrarily late stronger packet in the same band.
        if(source.recognizable&&source.start+lockWindow<=start&&source.power>=rf::mw(4.)*floor)locked=true;
        changes.push_back({std::max(start,source.start),source.power});
        changes.push_back({std::min(end,source.end),-source.power});
    }
    if(changes.empty())return baseline;
    std::sort(changes.begin(),changes.end(),[](auto a,auto b){return a.t<b.t;});
    double power=0,logOk=0;
    bool missed=locked;
    Ns t=start,overlap=0;
    auto chunk=[&](Ns until){
        if(until<=t)return;
        double boost=10.*std::log10(1.+std::max(0.,power)/floor);
        if(boost>=.1){
            overlap+=until-t;
            auto sinr=level-noise-boost;
            if(sinr<report.minSinr)report.minSinr=sinr;
            // Acquisition on the first OFDM symbol and capture during
            // preamble lock. A late interferer corrupts only affected bits.
            if(t<start+4*US&&sinr<4.)missed=true;
            if(t<start+lockWindow&&level-rf::dbm(power)<10.)missed=true;
        }
        double bits=double(bytes)*8.*double(until-t)/double(end-start);
        auto bit=AirFormat::bitError(margin-boost);
        if(bit>=1.)missed=true;
        else logOk+=bits*std::log1p(-bit);
        t=until;
    };
    for(auto at:changes){chunk(at.t);power+=at.mw;}
    chunk(end);
    if(overlap){
        ++report.overlaps;report.time+=overlap;report.locked|=locked;
        for(auto& source:sources)if(source.start<end&&source.end>start&&source.power>report.peakMw){
            report.ap=source.ap;report.transmitter=source.tx;report.peakMw=source.power;
        }
    }
    return missed?1.:std::max(baseline,-std::expm1(logOk));
}
void AirSpectrum::attach(std::shared_ptr<AirMedium> ap,rf::Site site){
    auto& c=cells[site.id];c.radio=ap;c.nodes[0].tx=site;
}
void AirSpectrum::station(int cell,Key key,Endpoint client){
    if(key)cells.at(cell).nodes[key]=std::move(client);
}
bool AirSpectrum::linked(int cell)const{
    auto it=cells.find(cell);
    return it!=cells.end()&&!it->second.targets.empty();
}
void AirSpectrum::connect(){
    paths.clear();
    for(auto& [id,c]:cells){
        c.targets.clear();
        const auto& ap=c.nodes.at(0).tx;
        // Directed attenuation still requires an edge in both directions
        // for reception, control traffic and virtual carrier sensing.
        for(auto& [other,p]:cells){
            if(id==other)continue;
            const auto& peer=p.nodes.at(0).tx;
            if(ap.band.ghz!=peer.band.ghz)continue;
            auto a=primary(ap,true),b=primary(peer,true);
            if(ap.coupling(peer.band)>0||peer.coupling(ap.band)>0||a.coupling(b.band)>0||b.coupling(a.band)>0||
               ap.coupling(b.band)>0||peer.coupling(a.band)>0||a.coupling(peer.band)>0||b.coupling(ap.band)>0)
                c.targets.push_back(other);
        }
        if(auto radio=c.radio.lock()){
            radio->spectrum=c.targets.empty()?nullptr:shared_from_this();
            radio->cell=id;
        }
    }
}
AirSpectrum::Path AirSpectrum::path(int cell,Key rx,int other,Key tx,bool basic,bool basicRx)const{
    auto key=Pair{cell,rx,other,tx,basic,basicRx};
    if(auto it=paths.find(key);it!=paths.end())return it->second;
    auto a=cells.find(cell),b=cells.find(other);
    if(a==cells.end()||b==cells.end())return {};
    auto node=a->second.nodes.find(rx),source=b->second.nodes.find(tx);
    if(node==a->second.nodes.end()||source==b->second.nodes.end())return {};
    auto receiver=primary(node->second.tx,basicRx);
    auto emitter=primary(source->second.tx,basic);
    Path result;
    result.propagation=Ns(std::llround((emitter.at-receiver.at).length()*1.e8/rf::c0));
    double fraction=receiver.coupling(emitter.band);
    if(fraction>0.){
        auto level=rf::receive(emitter,receiver.at,walls,-140.).signal;
        const double total=rf::mw(level);
        result.received=level;result.inBand=fraction*total;
        // Only a primary-aligned Wi-Fi header can set NAV. Energy from
        // a staggered or adjacent carrier can still block a transmission.
        auto& listen=receiver.band;auto& signal=emitter.band;
        int rxLo=listen.frequency()-listen.width/2,txLo=signal.frequency()-signal.width/2;
        const bool aligned=(rxLo-txLo)%20==0;
        result.detectable=aligned&&level+1.e-6>=rf::ccaGate(receiver,emitter);
        result.recognized=result.detectable&&level+1.e-6>=rf::ccaGate(primary(receiver,true),emitter);
        for(int sub=0;sub<listen.width/20&&sub<8;++sub){
            int left=rxLo+sub*20;
            int width=std::min(left+20,txLo+signal.width)-std::max(left,txLo);
            if(width>0)result.energy[sub]=total*width/signal.width;
        }
    }
    // A dense moving project must not accumulate an unbounded pair table.
    if(paths.size()>=65536)paths.clear();
    paths.emplace(key,result);return result;
}
void AirSpectrum::affect(int cell,Reception& r,const Emission& e)const{
    if(e.start>=r.end)return;
    const auto p=path(cell,r.listener,e.cell,e.tx,e.basic,r.basic);
    if(!p.inBand||e.start+p.propagation>=r.end||e.end+p.propagation<=r.start)return;
    r.sources.push_back({e.cell,cells.at(e.cell).nodes.at(e.tx).tx.id,
                         e.start+p.propagation,e.end+p.propagation,p.inBand,p.recognized});
}
std::shared_ptr<Reception> AirSpectrum::watch(int cell,Key sender,Key listener,Ns start,Ns duration,size_t bytes,bool basic){
    auto& b=cells.at(cell);
    auto it=b.nodes.find(sender?sender:listener);
    if(it==b.nodes.end()||!duration||!bytes||sender==listener)return {};
    auto const& ap=b.nodes.at(0).tx;
    auto const& r=it->second;
    auto prop=Ns(std::llround((ap.at-r.tx.at).length()*1.e8/rf::c0));
    auto record=std::make_shared<Reception>();
    record->listener=listener;record->basic=basic;record->bytes=bytes;
    record->start=start+prop;record->end=record->start+duration;
    record->level=sender?r.up:r.down;
    record->noise=sender?r.upNoise:r.downNoise;
    record->margin=basic?(sender?r.basicUp:r.basicDown):(sender?r.upMargin:r.downMargin);
    for(auto& e:b.waves)affect(cell,*record,e);
    // Expired references can accumulate on a busy BSS whose neighbours
    // are silent. Bound cleanup cost without an event for every bit.
    if(b.listening.size()>64)b.listening.erase(std::remove_if(b.listening.begin(),b.listening.end(),
        [](auto& weak){return weak.expired();}),b.listening.end());
    b.listening.emplace_back(record);
    return record;
}
Ns AirSpectrum::available(int cell,Key listener,Ns now)const{
    Ns free=now;
    const auto& b=cells.at(cell);
    std::array<double,8> energy{};
    std::array<Ns,8> earliest{};
    bool needsEnergy=false;
    for(auto& e:b.waves){
        if(now<e.start+detect)continue;
        auto p=path(cell,listener,e.cell,e.tx,e.basic,false);
        if(now<e.start+p.propagation+detect)continue;
        // Decoded durations include SIFS and the expected response.
        // Energy alone neither decodes Duration nor reserves a silent gap.
        if(p.recognized)free=std::max(free,e.nav+p.propagation);
        if(now>=e.end+p.propagation)continue;
        if(p.detectable)free=std::max(free,e.end+p.propagation);
        if(!p.inBand)continue;
        for(size_t n=0;n<energy.size();++n)if(p.energy[n]>0.){
            energy[n]+=p.energy[n];needsEnergy=true;
            if(!earliest[n]||earliest[n]>e.end+p.propagation)earliest[n]=e.end+p.propagation;
        }
    }
    if(!needsEnergy)return free;
    auto sync=[&](size_t n,Ns until){
        // Energy can remain above threshold after the first short frame
        // ends. Find the first change that actually frees this subchannel.
        std::vector<std::pair<Ns,double>> changes;
        for(auto& e:b.waves){
            if(now<e.start+detect)continue;
            auto p=path(cell,listener,e.cell,e.tx,e.basic,false);
            if(p.energy[n]&&now>=e.start+p.propagation+detect&&now<e.end+p.propagation)
                changes.emplace_back(e.end+p.propagation,p.energy[n]);
        }
        std::sort(changes.begin(),changes.end());
        for(auto [at,remove]:changes){
            until=at;energy[n]-=remove;
            if(energy[n]<rf::mw(-62.))break;
        }
        return until;
    };
    for(size_t n=0;n<energy.size();++n)if(energy[n]>=rf::mw(-62.)&&earliest[n])
        free=std::max(free,sync(n,earliest[n]));
    return free;
}
void AirSpectrum::sense(Engine& clock,int cell,Key receiver){
    auto owner=cells.at(cell).radio.lock();
    if(!owner||owner->spectrum.get()!=this)return;
    const auto now=clock.now();
    auto until=available(cell,receiver,now);
    if(until<=now)return;
    bool waited=false;Ns delay=0;
    for(auto& [key,sta]:owner->stations){
        if(key.first!=receiver||sta.active||sta.jobs.empty()||sta.ready<now)continue;
        auto before=sta.ready;sta.freeze(now,until);
        if(sta.ready>before){waited=true;delay=std::max(delay,sta.ready-before);}
    }
    if(waited){++owner->deferred;owner->externalWait+=delay;owner->arm(clock);}
}
void AirSpectrum::send(Engine& clock,int cell,Key sender,Ns start,Ns duration,Ns nav,bool basic){
    auto& from=cells.at(cell);
    if(!duration||!from.nodes.count(sender))return;
    const auto now=clock.now();
    const Emission burst{cell,sender,start,start+duration,std::max(start+duration,nav),basic};
    for(int id:from.targets){
        auto& b=cells.at(id);
        auto other=b.radio.lock();
        if(!other||other->spectrum.get()!=this)continue;
        // Maximum diagonal of the editor is under 60 km. No earlier
        // emission can still arrive after this 250 us propagation allowance.
        auto& signals=b.waves;
        signals.erase(std::remove_if(signals.begin(),signals.end(),[now](const Emission& e){
            return e.nav+250*US<=now;
        }),signals.end());
        signals.push_back(burst);
        for(auto it=b.listening.begin();it!=b.listening.end();){
            if(auto r=it->lock()){
                affect(id,*r,burst);++it;
            }else it=b.listening.erase(it);
        }
        // Only waiting stations need a new event. Arrivals to an empty
        // queue will check the current carrier state at submission.
        Key previous=~Key(0);
        for(auto& [key,sta]:other->stations){
            if(sta.active||sta.jobs.empty()||key.first==previous)continue;
            previous=key.first;
            auto p=path(id,key.first,cell,sender,basic,false);
            if(!p.inBand)continue;
            auto when=start+p.propagation+detect;
            clock.schedule(when>now?when-now:0,[weak=weak_from_this(),&clock,id,rx=key.first]{
                if(auto spectrum=weak.lock())spectrum->sense(clock,id,rx);
            });
        }
    }
}
} // namespace net::phy
