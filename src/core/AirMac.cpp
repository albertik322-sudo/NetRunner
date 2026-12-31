// Discrete-event Wi-Fi MAC. A transmission has a vulnerable interval.
// Detect overlap until reception completes, including stations whose backoff
// cannot freeze because the other client is below their local CCA threshold.
#include "AirMac.h"
#include "AirSpectrum.h"

namespace net::phy {
Ns AirFormat::preamble()const{
    const unsigned ltf=streams<=1?1:streams==2?2:4;
    // HT mixed on 2.4 GHz or VHT SU (including SIG-B) on 5 GHz.
    if(!he)return ((band==24?32:36)+4*ltf)*US;
    // HE SU: 2x HE-LTF with 0.8/1.6 us GI, 4x HE-LTF with 3.2 us GI.
    return 36*US+ltf*((guardNs==3200?12800:6400)+guardNs);
}
Ns AirFormat::duration(size_t octets,uint64_t bps,bool group,bool management)const{
    const auto psdu=psduBytes(octets,management,group);
    if(group||management)return service(psdu);
    const Ns extension=band==24?6*US:0;
    const Ns symbol=symbolNs(he,guardNs);
    const auto negotiated=bits6();
    uint64_t payload6=negotiated;
    if(!payload6){
        // A synthetic link can specify only its bit rate (no negotiated MCS).
        const uint64_t rate=phyMbps?uint64_t(phyMbps)*1'000'000:bps;
        payload6=std::max<uint64_t>(6,(6*rate*symbol+500'000'000)/1'000'000'000);
    }
    // At 5 GHz the negotiated VHT SU profile has one stream and long GI.
    // Above 540 Mb/s (2160 bits per 4 us symbol), VHT160 MCS 7-9 use
    // two BCC encoders, each with a six-bit tail. Compare the exact N_DBPS,
    // never a rounded display rate or the bit rate of a synthetic link.
    // HE retains an equivalent tail without LDPC codeword padding.
    constexpr uint32_t vhtSingleEncoderLimit6=6u*2160u;
    const unsigned tail=(!he&&band==50&&streams==1&&negotiated>vhtSingleEncoderLimit6)?12u:6u;
    const auto count=((16+psdu*8+tail)*6+payload6-1)/payload6;
    return preamble()+symbol*count+extension;
}

Ns AirMedium::available(Ns earliest,uint64_t listener)const{
    if(!listener||hidden.empty())earliest=std::max(earliest,busy);
    else for(auto [sender,until]:reservations)if(senses(listener,sender))earliest=std::max(earliest,until);
    for(const auto& peer:nearby)if(auto p=peer.lock())earliest=std::max(earliest,p->busy);
    if(spectrum)earliest=std::max(earliest,spectrum->available(cell,listener,earliest));
    return earliest;
}
size_t AirMedium::pending()const{
    size_t count=0;
    for(auto& row:stations)count+=row.second.jobs.size()+bool(row.second.active);
    return count;
}
bool AirMedium::submit(Engine& clock,uint64_t sender,Job job,unsigned limit){
    if(job.prune()||!job.duration||job.request>job.protection)return false;
    auto& sta=stations[{sender,job.access}];
    bool reset=false;
    while(!sta.jobs.empty()&&sta.jobs.front().prune()){sta.jobs.pop_front();reset=true;}
    // A replacement enqueued during SIFS cannot inherit the cancelled
    // frame's grant, even when it targets the same peer.
    if(reset&&sta.active&&sta.active->waitingNext)sta.active->txopEnd=0;
    if(job.group&&job.groupId&&!sta.jobs.empty()&&sta.jobs.back().groupId==job.groupId){
        sta.jobs.back().recipients.push_back(std::move(job.recipients.front()));
        return true;
    }
    if(sta.jobs.size()>=limit){++drops;return false;}
    sta.jobs.emplace_back(std::move(job));
    if(!sta.active&&(reset||sta.jobs.size()==1)){
        sta.fresh(available(clock.now(),sender));
        request(clock,sta.ready);
    }
    return true;
}
void AirMedium::request(Engine& clock,Ns at){
    if(next&&next<=at)return;
    next=at;
    // A station may roam and an AP may be deleted while work is pending.
    Weak weak=weak_from_this();
    clock.schedule(at-clock.now(),[weak,at,&clock]{
        if(auto p=weak.lock();p&&p->next==at){p->next=0;p->resolve(clock);}
    });
}
void AirMedium::arm(Engine& clock){
    Ns soon=0;
    for(auto i=stations.begin();i!=stations.end();){
        auto& s=i->second;
        if(s.active){++i;continue;}
        bool reset=false;
        while(!s.jobs.empty()&&s.jobs.front().prune()){s.jobs.pop_front();reset=true;}
        if(s.jobs.empty()){i=stations.erase(i);continue;}
        if(reset)s.fresh(available(clock.now(),i->first.first));
        if(!soon||s.ready<soon)soon=s.ready;
        ++i;
    }
    if(soon)request(clock,std::max(soon,clock.now()));
}
void AirMedium::cover(Ns start,Ns until){
    // Concurrent uplinks occupy the channel only once. The artificial
    // background load in the RF planner is not real on-air transmission.
    if(until>occupiedThrough){
        airtime+=until-std::max(start,occupiedThrough);
        occupiedThrough=until;
    }
}
void AirMedium::reserve(Engine& clock,uint64_t sender,Ns until){
    const auto now=clock.now();
    for(auto it=reservations.begin();it!=reservations.end();)
        if(it->second<=now)it=reservations.erase(it);else ++it;
    reservations[sender]=std::max(reservations[sender],until);
    busy=std::max(busy,until);
    for(auto& [key,sta]:stations)if(senses(key.first,sender))sta.freeze(now,until);
    // Between cells CCA is computed for each AP pair. A silent cell
    // in the middle must not block an unrelated third one.
    for(const auto& neighbor:nearby)if(auto p=neighbor.lock()){
        for(auto& kv:p->stations)kv.second.freeze(now,until);
        p->arm(clock);
    }
}
void AirMedium::interference(Ns now){
    // One receiver at the AP. A frame already locked to the preamble
    // cannot be replaced by a late stronger signal in this profile.
    for(auto& row:stations){
        auto a=row.second.active.get();
        if(!a||a->ending||a->waitingAck||a->waitingCts||a->start>now||a->check<=now)continue;
        const auto me=a->key.first;
        double otherPower=0;
        bool overlap=false;
        auto desired=atAP.find(me);
        for(auto& other:stations){
            auto b=other.second.active.get();
            if(!b||a==b||b->waitingAck||b->waitingCts||b->start>now||b->check<=now)continue;
            overlap=true;
            const auto rival=b->key.first;
            if(!senses(rival,me)||!senses(me,rival))a->blind=true;
            auto signal=atAP.find(rival);
            if(!me||!rival||signal==atAP.end()||b->start+16*US<=a->start)a->failed=true;
            else otherPower+=std::pow(10.,signal->second.level/10.);
        }
        if(!overlap)continue;
        a->overlap=true;
        if(desired==atAP.end()||!otherPower){a->failed=true;continue;}
        const bool basic=a->requesting||a->job.access==Access::Management;
        const double need=std::max(basic?1.:desired->second.required,now<a->start+16*US?10.:1.);
        if(desired->second.level-10.*std::log10(otherPower)<need)a->failed=true;
    }
}
void AirMedium::waitResult(Engine& clock,const std::shared_ptr<Attempt>& a){
    Weak weak=weak_from_this();
    std::weak_ptr<Attempt> attempt=a;
    clock.schedule(a->check-clock.now(),[weak,attempt,&clock]{
        if(auto ap=weak.lock())if(auto active=attempt.lock())ap->finish(clock,active);
    });
}
static Ns charged(Ns interval,double share){
    return Ns(std::ceil(interval/std::clamp(share,.01,1.)));
}
Ns AirMedium::Attempt::releaseAt(Ns period){
    auto cost=charged(period,job.share);
    if(!txopEnd)return start+cost;
    loadWait+=cost-period;
    return start+period;
}
// Same OFDM WMM parameters as the AP advertises in Wlan.cpp. No
// aggregation: every MPDU still gets its own PHY header and response.
static Ns txopLimit(const AirMedium::Job& j){
    if(j.group||j.recipients.size()!=1||!j.sifs||j.ack<=j.sifs+2*j.propagation)return 0;
    return (j.access==Access::Voice?47:j.access==Access::Video?94:0)*32*US;
}
bool AirMedium::fitsTxop(const Attempt& a,const Station& s,Ns start){
    if(start>=a.txopEnd||s.jobs.empty())return false;
    // IEEE 802.11-2012 9.19.2.4: the EDCAF owns the grant. The station
    // map fixes the transmitter and AC. An AP (sender 0) may address a
    // different client in the next separate, individually ACKed exchange.
    const auto& j=s.jobs.front();
    if(!txopLimit(j)||j.sifs!=a.job.sifs||j.recipients.front().lifetime.expired())return false;
    const auto previous=a.job.recipients.front().station,destination=j.recipients.front().station;
    if(previous!=destination&&(a.key.first||!previous||!destination))return false;
    return j.protection+j.duration+j.ack<=a.txopEnd-start;
}
void AirMedium::startAttempt(Engine& clock,Key key,Station& s,Ns txopEnd,Ns loadWait){
    const auto now=clock.now();
    s.active=std::make_shared<Attempt>();auto& a=*s.active;
    a.job=std::move(s.jobs.front());s.jobs.pop_front();a.key=key;
    auto& j=a.job;
    if(txopEnd){
        a.txopEnd=txopEnd;
        a.loadWait=loadWait+charged(j.sifs,j.share)-j.sifs;
        cover(now-j.sifs,now);
    }else if(const auto limit=txopLimit(j);limit>j.protection+j.duration+j.ack){
        a.txopEnd=now+limit;
    }
    if(j.tries++)++retries;
    a.requesting=!j.group&&j.request;
    a.start=now;
    if(a.requesting){
        ++rtsSent;++j.rtsTries;
        a.check=now+j.request;
        a.release=now+j.protection;
    }else{
        ++sent;++transmitted[unsigned(j.access)];
        if(j.group)++groups;
        a.check=now+j.duration;
        a.release=a.releaseAt(j.duration+j.ack);
    }
    beginRadio(clock,a);cover(now,a.check);
    if(spectrum&&!j.group&&!a.requesting)a.check+=j.propagation;
    waitResult(clock,s.active);
}
void AirMedium::resolve(Engine& clock){
    const Ns now=clock.now();
    // Gather all transmitters that selected this slot before freezing any
    // counters. Simultaneous events must not prefer the lowest device id.
    std::vector<AirMedium*> region{this};
    std::vector<std::shared_ptr<AirMedium>> keep;
    for(const auto& w:nearby)if(auto p=w.lock()){
        if(std::find(region.begin(),region.end(),p.get())!=region.end())continue;
        region.push_back(p.get());keep.emplace_back(std::move(p));
    }
    bool local=false;
    for(auto& kv:stations){
        auto& s=kv.second;
        if(!s.active&&s.ready<=now&&!s.jobs.empty()&&!s.jobs.front().prune()&&available(now,kv.first.first)<=now)local=true;
    }
    if(!local){
        for(auto& [key,s]:stations)if(!s.active&&s.ready<=now&&!s.jobs.empty()){
            auto t=available(now,key.first);
            if(t>now)s.ready=t+s.jobs.front().difs;
        }
        arm(clock);return;
    }
    struct Tx {AirMedium* ap;Key key;Station* sta;};
    std::vector<Tx> tx;
    for(auto m:region){
        for(auto& [key,s]:m->stations){
            if(s.active||s.ready>now||s.jobs.empty()||s.jobs.front().prune())continue;
            auto at=m->available(now,key.first);
            if(at>now){s.ready=at+s.jobs.front().difs;continue;}
            if(!tx.empty()&&tx.back().ap==m&&tx.back().key.first==key.first){
                // Higher EDCA priority wins inside the same radio. The
                // loser increases its window but never went on air.
                auto& lower=*tx.back().sta;++m->internalCollisions;
                ++lower.jobs.front().internal;lower.fresh(now);
                tx.pop_back();
            }
            tx.push_back({m,key,&s});
        }
    }
    for(auto& t:tx){
        auto& s=*t.sta;auto& m=*t.ap;
        m.startAttempt(clock,t.key,s);auto& a=*s.active;
        // Legacy cells retain the original mutual-carrier model. Two
        // calibrated cells instead exchange individually timed emissions.
        for(const auto& other:tx)if(other.ap!=t.ap){
            if(m.spectrum&&other.ap->spectrum==m.spectrum)continue;
            if(std::any_of(m.nearby.begin(),m.nearby.end(),[&](auto& p){return p.lock().get()==other.ap;})){
                a.failed=true;a.overlap=true;break;
            }
        }
    }
    for(auto m:region)m->interference(now);
    for(auto& t:tx)t.ap->reserve(clock,t.key.first,t.sta->active->release);
    for(auto m:region)m->arm(clock);
}
// The per-cell data plane is also a transmitter and a receiver in the
// floor's shared spectrum. No second offered load or synthetic collisions.
void AirMedium::beginRadio(Engine& clock,Attempt& a){
    auto& j=a.job;
    if(!spectrum||j.recipients.empty())return;
    if(a.requesting){
        const Ns bits=j.request>j.sifs+j.propagation?j.request-j.sifs-j.propagation:j.request;
        auto& dst=j.recipients.front();
        spectrum->send(clock,cell,a.key.first,a.start,bits,a.start+j.protection,true);
        a.control=spectrum->watch(cell,a.key.first,dst.station,a.start,bits,20,true);
    }else{
        const bool basic=j.group||j.access==Access::Management;
        spectrum->send(clock,cell,a.key.first,a.start,j.duration,a.start+j.duration+j.ack,basic);
        for(auto& dst:j.recipients)
            dst.listening=spectrum->watch(cell,a.key.first,dst.station,a.start,j.duration,j.bytes,basic);
    }
}
bool AirMedium::disrupted(const std::shared_ptr<Reception>& signal,Recipient& recipient,double per,double draw){
    if(!signal)return draw<per;
    ForeignSignal event;
    double chance=signal->evaluate(per,event);
    if(event.overlaps){
        auto& f=recipient.foreign;
        ++foreignOverlaps;++f.overlaps;overlapTime+=event.time;f.time+=event.time;
        if(draw>=per&&draw<chance){++foreignLosses;++f.failures;}
        else if(draw>=chance)++foreignCaptures;
        if(event.minSinr<worst.minSinr)worst=event;
        if(event.minSinr<f.minSinr){
            f.minSinr=event.minSinr;f.transmitter=event.transmitter;f.ap=event.ap;
            f.peakMw=event.peakMw;
        }
        f.locked|=event.locked;
    }
    return draw<chance;
}
void AirMedium::receive(Attempt& a,Recipient& r){
    r.missed=a.failed||disrupted(r.listening,r,r.per,sample(r.seed+0x9e3779b97f4a7c15ull*a.job.tries));
    r.listening.reset();
}
void AirMedium::deliver(Attempt& a,Recipient& r){
    auto& j=a.job;
    bool lost=a.requesting||r.missed;
    if(lost)++drops;
    AirResult result{j.duration,j.ack,j.tries,j.collisions,j.group,lost,j.access};
    result.start=a.start;result.rts=j.protection;
    result.requests=j.rtsTries;result.hidden=j.hidden;
    result.captured=a.overlap&&!lost;result.noData=a.requesting;
    result.foreign=r.foreign;
    if(r.finish)r.finish(result);
}
void AirMedium::notify(Attempt& a){
    auto& j=a.job;
    if(j.delivered)return;
    for(auto& r:j.recipients)if(!r.lifetime.expired())deliver(a,r);
    j.delivered=true;
}
void AirMedium::release(Engine& clock,Station& s,Attempt& a,bool retry,Ns idle){
    if(a.loadWait){
        a.release+=a.loadWait;
        if(a.release>clock.now())reserve(clock,a.job.delivered?0:a.key.first,a.release);
    }
    if(retry)s.jobs.emplace_front(std::move(a.job));
    s.active.reset();
    if(!s.jobs.empty())s.fresh(available(std::max(clock.now()-idle,a.release),a.key.first));
    arm(clock);
}
void AirMedium::finish(Engine& clock,const std::shared_ptr<Attempt>& a){
    auto it=stations.find(a->key);
    if(it==stations.end()||it->second.active!=a)return;
    auto& s=it->second;
    auto& j=a->job;
    const auto now=clock.now();
    if(a->ending||j.prune()){release(clock,s,*a,false);return;}
    auto& dst=j.recipients.front();
    auto& tx=a->key.first;
    // A discarded head cancels the planned exchange. Do not emit a
    // closing PPDU on its behalf or pass the slot to its replacement.
    if(a->txopEnd&&(a->waitingAck||a->waitingNext)&&!s.jobs.empty()&&s.jobs.front().prune())
        a->txopEnd=0;
    if(a->waitingNext){
        // No fictitious transmission or energy during SIFS. The link can
        // disappear, or a foreign PPDU can become detectable in this gap.
        if(!a->txopEnd||available(now,tx)>now){release(clock,s,*a,false);return;}
        if(!fitsTxop(*a,s,now)){
            // ns-3.43 QosFrameExchangeManager::SendCfEndIfNeeded checks
            // strict remaining time *after* SIFS. The holder broadcasts
            // CF-End without ACK. It occupies the primary channel but
            // delivers no Ethernet frame and announces zero further NAV.
            if(!j.cfEnd||a->txopEnd-now<=j.cfEnd){
                // Nothing transmitted: this silent SIFS already counts
                // towards the next AIFS, measured from the preceding ACK.
                release(clock,s,*a,false,j.sifs);return;
            }
            a->waitingNext=false;a->waitingAck=false;a->ending=true;
            a->start=now;
            a->check=a->release=now+j.cfEnd;
            const auto spent=j.sifs+j.cfEnd;
            a->loadWait+=charged(spent,j.share)-spent;
            cover(now-j.sifs,a->check);
            if(spectrum)spectrum->send(clock,cell,tx,now,j.cfEnd,a->check,true);
            interference(now);reserve(clock,tx,a->check);
            waitResult(clock,a);arm(clock);return;
        }
        startAttempt(clock,a->key,s,a->txopEnd,a->loadWait);
        interference(now);reserve(clock,tx,s.active->release);arm(clock);return;
    }
    if(a->waitingAck){
        // DATA may already have reached the upper layer. An ACK failure
        // changes the sender's attempts, never delivers a duplicate MSDU.
        const bool lost=disrupted(a->control,dst,j.ackLoss,sample(j.seed^mix(j.tries+137)));
        // Consult the queue after SIFS. Even when CF-End itself would
        // not fit, a short unicast can arrive during this idle interval.
        if(!lost&&a->txopEnd>now+j.sifs){
            a->waitingNext=true;a->check=now+j.sifs;
            waitResult(clock,a);return;
        }
        if(lost){++ackLoss;++j.longFailures;}
        bool retry=lost&&j.longFailures<(j.request?4u:7u);
        if(lost&&!retry)++unconfirmed;
        release(clock,s,*a,retry);return;
    }
    if(a->overlap&&!a->waitingCts){
        ++collisions;++j.collisions;
        if(a->blind){++j.hidden;++hiddenHits;}
    }
    if(a->requesting){
        if(!a->waitingCts){
            if(!a->failed)a->failed=disrupted(a->control,dst,j.handshakeLoss,sample(j.seed^mix(j.tries+13)));
            if(!a->failed){
                if(a->overlap)++captures;
                ++ctsSent;
                a->release=a->releaseAt(j.protection+j.duration+j.ack);
                reserve(clock,0,a->release);
                if((spectrum||j.ctsLoss>0.)&&j.protection>j.request+j.sifs+j.propagation){
                    auto cts=j.protection-j.request-j.sifs-j.propagation;
                    a->control.reset();
                    if(spectrum){
                        spectrum->send(clock,cell,dst.station,now,cts,a->start+j.protection+j.duration+j.ack,true);
                        a->control=spectrum->watch(cell,dst.station,tx,now,cts,14,true);
                    }
                    a->check=a->start+j.protection;a->waitingCts=true;
                    cover(now,a->check);waitResult(clock,a);arm(clock);return;
                }
            }
        }else a->failed=disrupted(a->control,dst,j.ctsLoss,sample(j.seed^mix(j.tries+59)));
        if(!a->failed){
            j.rtsFailures=0;
            a->start+=j.protection;
            a->check=a->start+j.duration;
            a->requesting=false;a->blind=false;a->overlap=false;a->waitingCts=false;
            a->control.reset();++sent;++transmitted[unsigned(j.access)];
            cover(now,a->check);beginRadio(clock,*a);
            if(spectrum)a->check+=j.propagation;
            waitResult(clock,a);arm(clock);return;
        }
        ++rtsLost;++j.rtsFailures;
    }else{
        if(j.group&&spectrum){
            // The transmitter is free while the last wavefront travels.
            // Keep each receiver listening until its own last bit arrives.
            release(clock,s,*a,false);
            for(size_t n=0;n<j.recipients.size();++n){
                auto& r=j.recipients[n];
                if(r.flight){
                    clock.schedule(r.flight,[weak=weak_from_this(),a,n]{
                        auto radio=weak.lock();
                        auto& target=a->job.recipients[n];
                        if(!radio||target.lifetime.expired())return;
                        radio->receive(*a,target);radio->deliver(*a,target);
                    });
                }else if(!r.lifetime.expired()){receive(*a,r);deliver(*a,r);}
            }
            return;
        }
        for(auto& r:j.recipients)receive(*a,r);
        if(!dst.missed&&!j.group){
            if(a->overlap)++captures;
            if(j.delivered)++duplicates;
            const auto sent=a->start+j.duration;
            cover(sent,sent+j.ack);reserve(clock,0,a->release);
            if((spectrum||j.ackLoss>0.||a->txopEnd)&&j.ack>j.sifs+2*j.propagation){
                auto at=sent+j.sifs+j.propagation;
                auto bits=j.ack-j.sifs-2*j.propagation;
                if(spectrum){
                    spectrum->send(clock,cell,dst.station,at,bits,at+bits,true);
                    a->control=spectrum->watch(cell,dst.station,tx,at,bits,14,true);
                }
                a->waitingAck=true;a->check=sent+j.ack;
                waitResult(clock,a);arm(clock);
                // Keep the original capture time and receive deadline.
                notify(*a);return;
            }
        }
        if(dst.missed)++j.longFailures;
    }
    bool missed=a->requesting||dst.missed;
    bool retry=missed&&!j.group&&(a->requesting?j.rtsFailures<7:j.longFailures<(j.request?4u:7u));
    if(!retry&&missed&&j.delivered)++unconfirmed;
    release(clock,s,*a,retry);
    if(!retry)notify(*a);
}
} // namespace net::phy
