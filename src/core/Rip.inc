// RIPv2 distance vector (RFC 2453). Advertise a directly connected
// network with 1 and increment the received hop count on subsequent export.
// Keep the advertising neighbor, advertised next hop, timer and tag separate.
struct RipVia {
    Route route;
    Ns refreshed;
    Ipv4 sender;
    uint16_t tag=0;
};
struct RipRoutes {
    // All usable offers have the same metric. One poison remains while
    // garbage collection runs, only after the last live offer is lost.
    std::vector<RipVia> paths;
    int previous=0;
    int metric()const{return paths.empty()?16:paths.front().route.metric;}
    bool returnsOn(int port)const{
        for(auto& path:paths)if(path.route.ifIndex==port)return true;
        return false;
    }
    void poison(Ns now){
        if(metric()==16)return;
        previous=metric();paths.resize(1);
        paths.front().route.metric=16;paths.front().refreshed=now;
    }
};
struct RipPolicy {
    // RFC timeout + garbage collection. A nonzero hold-down is optional.
    int paths=4,update=30,invalid=180,hold=0,flush=300;
    bool originate=false,summary=false;
    bool valid()const{
        return paths>=1&&paths<=16&&update>=1&&invalid>update&&flush>invalid&&
               flush<=65535&&hold>=0&&hold<=65535;
    }
    bool standard()const{return update==30&&invalid==180&&!hold&&flush==300;}
    Ns garbage()const{return (flush-invalid)*SEC;}
} ripPolicy;
enum RipHorizon { Poison,Split,Advertise };
std::map<int,RipHorizon> ripHorizon;
RipHorizon horizon(int port)const{
    auto it=ripHorizon.find(port);return it==ripHorizon.end()?Poison:it->second;
}
void setHorizon(int port,RipHorizon mode){
    if(mode==Poison)ripHorizon.erase(port);else ripHorizon[port]=mode;
    if(rip)ripResend=true;
}
struct RipSource {Ns last=0;uint64_t replies=0;};
using RipPeer=std::pair<int,Ipv4>;
std::map<RipPeer,RipSource> ripSources;
std::map<Prefix,RipRoutes> ripRib;
std::map<Prefix,int> ripConnected;
std::map<Prefix,Ns> ripWithdrawn;
std::set<Prefix> ripChanged;
std::map<int,Ipv4> ripEnabled;
using RipAd=std::pair<int,uint16_t>;
using RipOutput=std::map<Prefix,RipAd>;
std::map<int,RipOutput> ripLast;
Ns nextRip=0,ripCoolUntil=0;
bool ripResend=false;
Ns ripAlarm=0;
uint32_t ripAlarmEpoch=0;
// A response can arrive between whole-second control ticks. Arm just one
// earliest deadline per router, instead of a timer per advertised prefix.
void scheduleRip(Ns when){
    if(!eng||!rip||!powered||!when||(ripAlarm&&ripAlarm<=when))return;
    ripAlarm=when;++ripAlarmEpoch;
    eng->scheduleEpochFor(this,when>eng->now()?when-eng->now():0,&ripAlarmEpoch,ripAlarmEpoch,[this]{
        ripAlarm=0;
        if(eng&&rip&&powered)ripTick(false);
    });
}
uint64_t ripSerial=0,ripFull=0,ripTriggered=0,ripRequests=0,ripReplies=0;
static constexpr uint32_t ripGroup=0xe0000009;
static uint32_t ripMajor(uint32_t addr){
    return maskBits(addr<0x80000000u?8:addr<0xc0000000u?16:24);
}
void clearRip(){
    ripRib.clear();ripConnected.clear();ripWithdrawn.clear();ripChanged.clear();ripEnabled.clear();
    ripSources.clear();ripLast.clear();ripResend=false;++ripAlarmEpoch;ripAlarm=0;
    nextRip=lastRip=ripCoolUntil=ripSerial=0;
}
void disableRip(){
    rip=false;ripNetworks.clear();passiveRip.clear();ripPolicy={};
    updateIgp('R');
}
void installRip(){
    learned.erase(std::remove_if(learned.begin(),learned.end(),[](auto& rt){return rt.origin=='R';}),learned.end());
    for(auto& [_,entry]:ripRib){
        if(entry.metric()>=16)continue;
        // Two speakers may recommend the same third-party next hop.
        // Preserve both timers, without doubling that hop's traffic share.
        size_t first=learned.size();
        for(auto& path:entry.paths){
            const auto& rt=path.route;
            if(std::none_of(learned.begin()+first,learned.end(),[&](auto& picked){
                return picked.nextHop==rt.nextHop&&picked.ifIndex==rt.ifIndex;
            }))learned.push_back(rt);
        }
    }
}
bool setRipPolicy(RipPolicy next){
    if(!next.valid())return false;
    if(next.update!=ripPolicy.update)nextRip=0;
    if(next.summary!=ripPolicy.summary)ripResend=true;
    if(next.paths<ripPolicy.paths){
        for(auto& [key,entry]:ripRib)if(entry.paths.size()>size_t(next.paths)){
            entry.paths.resize(size_t(next.paths));ripChanged.insert(key);
        }
        installRip();
    }
    ripPolicy=next;updateIgp('R');return true;
}
void ripOutput(int i,const Bytes& data,Ipv4 recipient={},uint16_t port=520){
    if(recipient.v){
        ipSendLocal(recipient,17,udpPacket(ifaces[i].ip,recipient,520,port,data),ifaces[i].ip,1,false,false,ecn::NotEct,48);
        ++ripReplies;
    }else{
        auto dst=Ipv4(ripGroup);
        sendLocalFrame(i,dst,17,udpPacket(ifaces[i].ip,dst,520,520,data),Mac{{1,0,0x5e,0,0,9}},1,{},0xc0);
    }
}
void ripRequest(int i){
    Bytes data(24,0);data[0]=1;data[1]=2;wr32(data.data()+20,16);
    ripOutput(i,data);++ripRequests;
}
void sendRip(int i,bool changes=false,Ipv4 recipient={},uint16_t port=520){
    if(!areaFor(i,ripNetworks)||ifaces[i].loopback||passiveRip.count(i))return;
    const auto policy=horizon(i);
    RipOutput table;
    std::set<Prefix> changed;
    auto add=[&](Prefix key,int metric,uint16_t tag=0){
        auto original=key;
        if(ripPolicy.summary&&key.first){
            auto major=ripMajor(key.first);
            if(key.second>major&&((key.first^ifaces[i].ip.v)&major)!=0)
                key={key.first&major,major};
        }
        if(changes&&ripChanged.count(original))changed.insert(key);
        // Keep the summary reachable as long as any component is valid.
        auto ad=RipAd{metric,tag};
        auto [it,newPrefix]=table.emplace(key,ad);
        if(!newPrefix&&it->second>ad)it->second=ad;
    };
    for(auto& [net,portIndex]:ripConnected)if(portIndex!=i||policy==Advertise)add(net,1);
    for(auto& [net,entry]:ripRib){
        if(ripConnected.count(net)||entry.paths.empty())continue;
        bool reverse=entry.returnsOn(i);
        if(reverse&&policy==Split)continue;
        add(net,reverse&&policy==Poison?16:std::min(entry.metric()+1,16),entry.paths.front().tag);
    }
    for(auto& [net,_]:ripWithdrawn)if(!ripRib.count(net)&&!ripConnected.count(net))add(net,16);
    // When summary rules change, explicitly retract the old form once.
    // Diagnostic replies do not alter the regular multicast state.
    if(!recipient.v){
        auto& last=ripLast[i];
        if(ripResend)for(auto& [key,old]:last)if(old.first<16&&!table.count(key))
            table[key]={16,old.second};
        last=table;
    }
    Bytes data{2,2,0,0};
    auto flush=[&](){ripOutput(i,data,recipient,port);data.resize(4);};
    for(auto& [key,advertisement]:table){
        if(changes&&!changed.count(key))continue;
        auto [metric,tag]=advertisement;
        size_t k=data.size();data.resize(k+20);
        auto p=data.data()+k;wr16(p,2);wr16(p+2,tag);wr32(p+4,key.first);wr32(p+8,key.second);wr32(p+16,metric);
        if(data.size()==504)flush(); // at most 25 entries per Response
    }
    if(data.size()>4)flush();
}
bool ripOnLink(int i,Ipv4 ip)const{
    const auto& a=ifaces[i];
    return (ip.v>>24)&&ip.v<0xe0000000&&(ip.v>>24)!=127&&((ip.v^a.ip.v)&a.mask.v)==0&&
        (a.prefixLen>=31||((ip.v&~a.mask.v)&&!isDirectedBroadcast(ip,a.ip,a.prefixLen)));
}
bool ripLearn(Prefix key,int in,Ipv4 src,Ipv4 next,int metric,uint16_t tag,Ns now){
    RipVia offer{{Ipv4(key.first),Ipv4(key.second),next,in,false,120,metric,'R'},now,src,tag};
    auto it=ripRib.find(key);
    if(it==ripRib.end()){
        if(metric>=16||ripRib.size()>=4096)return false;
        ripRib[key].paths.push_back(offer);return true;
    }
    auto& entry=it->second;auto& paths=entry.paths;
    if(entry.metric()==16){
        if(metric>=16)return false; // repeated poison never extends garbage collection
        const auto& lost=paths.front();
        if(now-lost.refreshed<ripPolicy.hold*SEC&&metric>=entry.previous&&
             (src!=lost.sender||in!=lost.route.ifIndex))return false;
        entry.previous=0;paths.assign(1,offer);return true;
    }
    if(metric<entry.metric()){paths.assign(1,offer);return true;}
    auto old=std::find_if(paths.begin(),paths.end(),[&](const auto& v){
        return v.sender==src&&v.route.ifIndex==in;
    });
    if(old!=paths.end()){
        if(metric>entry.metric()){
            if(paths.size()>1)paths.erase(old);
            else if(metric==16)entry.poison(now);
            else *old=offer;
            return true;
        }
        bool changed=old->route.nextHop!=next||old->tag!=tag;
        *old=offer;return changed;
    }
    if(metric!=entry.metric())return false;
    if(ripPolicy.paths==1){
        // RFC 2453 3.9.2: an equal route can replace a stale one.
        if(2*(now-paths.front().refreshed)<ripPolicy.invalid*SEC)return false;
        paths.front()=offer;return true;
    }
    auto lower=[](const RipVia& a,const RipVia& b){
        return std::tie(a.sender,a.route.ifIndex)<std::tie(b.sender,b.route.ifIndex);
    };
    auto pos=std::lower_bound(paths.begin(),paths.end(),offer,lower);
    if(paths.size()>=size_t(ripPolicy.paths)&&pos==paths.end())return false;
    paths.insert(pos,offer);
    if(paths.size()>size_t(ripPolicy.paths))paths.pop_back();
    return true;
}
void receiveRip(int i,Ipv4 src,const uint8_t* p,size_t n,uint16_t port=520){
    if(!areaFor(i,ripNetworks)||!ripOnLink(i,src)||isOwnAddress(src)||!port||
       n<24||n>504||p[1]!=2||(n-4)%20)return;
    if(p[0]==1){
        if(passiveRip.count(i))return;
        if(n==24&&rd16(p+4)==0&&rd32(p+20)==16){
            sendRip(i,false,src,port);
            decision="RIPv2. По запросу соседа отправлена таблица с учётом правил порта.";
        }else{
            // A specific diagnostic Request is answered entry by entry,
            // without poison reverse. Never install a route from a Request.
            Bytes answer(p,p+n);answer[0]=2;
            for(size_t k=4;k<n;k+=20){
                if(rd16(p+k)!=2)return;
                Prefix net{rd32(p+k+4),rd32(p+k+8)};
                auto it=ripRib.find(net);
                int metric=ripConnected.count(net)?1:it==ripRib.end()?16:it->second.metric();
                wr32(answer.data()+k+16,metric);
            }
            ripOutput(i,answer,src,port);
            decision="RIPv2. Отправлены запрошенные метрики.";
        }
        return;
    }
    if(p[0]!=2||port!=520||rd16(p+4)==0xffff)return; // no authenticated instance configured
    decision="Обновление RIPv2 от "+src.str()+". Метрика 16 означает недоступную сеть.";
    const auto now=eng->now();bool changed=false,seen=false;
    for(size_t k=4;k<n;k+=20){
        if(rd16(p+k)!=2)continue;
        uint32_t net=rd32(p+k+4),mask=rd32(p+k+8),metric=rd32(p+k+16);
        // RFC 2453 §4.3: zero means that the sender omitted the mask.
        // Match FRR's classful fallback, keeping 0.0.0.0/0 distinct.
        if(!mask&&net){
            mask=ripMajor(net);
            if(!((net^ifaces[i].ip.v)&mask)&&ifaces[i].mask.v>mask){
                mask=ifaces[i].mask.v;
                if(net&~mask)mask=~uint32_t(0);
            }
        }
        if(metric<1||metric>16||(net&~mask)||((~mask)&(~mask+1))||net>=0xe0000000||
           (net>>24)==127||(!(net>>24)&&mask))continue;
        seen=true;
        Prefix prefix{net,mask};if(ripConnected.count(prefix))continue;
        Ipv4 via(rd32(p+k+12));
        if(!ripOnLink(i,via)||isOwnAddress(via))via=src;
        if(ripLearn(prefix,i,src,via,int(metric),rd16(p+k+2),now)){
            ripWithdrawn.erase(prefix);ripChanged.insert(prefix);changed=true;
        }
    }
    if(seen&&(ripSources.size()<512||ripSources.count({i,src}))){
        auto& peer=ripSources[{i,src}];peer.last=now;++peer.replies;
    }
    if(changed){
        installRip();
        // Queue one trigger after the incoming batch. A scheduled full
        // update supersedes it and an active holdoff coalesces changes.
        scheduleRip(std::max(now+1,ripCoolUntil));
    }
    if(seen)scheduleRip(now+ripPolicy.invalid*SEC);
}
void ripTick(bool restart){
    const auto now=eng->now();
    Ns earliest=now+65536*SEC;
    std::map<int,Ipv4> up;
    std::map<Prefix,int> connected;
    if(ripPolicy.originate)connected[{0,0}]=-1;
    for(int i=0;i<int(ifaces.size());++i)if(areaFor(i,ripNetworks)){
        auto& a=ifaces[i];connected[{a.ip.v&a.mask.v,a.mask.v}]=i;
        if(!a.loopback&&!passiveRip.count(i)){
            up[i]=a.ip;
            if(!ripEnabled.count(i)||ripEnabled[i]!=a.ip){ripLast.erase(i);ripRequest(i);}
        }
    }
    for(auto& [net,i]:ripConnected)if(!connected.count(net)){
        ripWithdrawn[net]=now+ripPolicy.garbage();ripChanged.insert(net);
    }
    for(auto& [net,i]:connected){
        if(!ripConnected.count(net)||ripConnected.at(net)!=i)ripChanged.insert(net);
        ripWithdrawn.erase(net);ripRib.erase(net);
    }
    ripConnected.swap(connected);
    const bool newInterface=up!=ripEnabled;ripEnabled.swap(up);
    for(auto it=ripLast.begin();it!=ripLast.end();){
        if(!ripEnabled.count(it->first))it=ripLast.erase(it);else ++it;
    }
    for(auto it=ripWithdrawn.begin();it!=ripWithdrawn.end();){
        if(now>=it->second)it=ripWithdrawn.erase(it);
        else{earliest=std::min(earliest,it->second);++it;}
    }
    auto expired=[&](int i,Ipv4 src,Ns last){
        return now-last>=ripPolicy.invalid*SEC||!areaFor(i,ripNetworks)||!ripOnLink(i,src)||isOwnAddress(src);
    };
    for(auto it=ripSources.begin();it!=ripSources.end();){
        if(expired(it->first.first,it->first.second,it->second.last))it=ripSources.erase(it);
        else{earliest=std::min(earliest,it->second.last+ripPolicy.invalid*SEC);++it;}
    }
    for(auto it=ripRib.begin();it!=ripRib.end();){
        auto& entry=it->second;auto& paths=entry.paths;
        if(entry.metric()<16){
            auto stale=[&](const RipVia& v){return expired(v.route.ifIndex,v.sender,v.refreshed);};
            if(std::any_of(paths.begin(),paths.end(),stale)){
                if(std::all_of(paths.begin(),paths.end(),stale))entry.poison(now);
                else paths.erase(std::remove_if(paths.begin(),paths.end(),stale),paths.end());
                ripChanged.insert(it->first);
            }
        }
        if(entry.metric()==16&&now-paths.front().refreshed>=ripPolicy.garbage())it=ripRib.erase(it);
        else{
            const Ns lifetime=entry.metric()==16?ripPolicy.garbage():ripPolicy.invalid*SEC;
            for(const auto& path:paths)earliest=std::min(earliest,path.refreshed+lifetime);
            ++it;
        }
    }
    // Timer jitter is deterministic for the same router and event sequence.
    // Triggered messages neither reset nor synchronise the regular period.
    auto jitter=[&](unsigned range){
        uint64_t key=ports.empty()?0:phy::macIndex(ports.front()->mac);
        return unsigned(phy::mix(key+ ++ripSerial)%range);
    };
    bool regular=!nextRip||now>=nextRip||newInterface;
    if(regular||!ripChanged.empty()||restart)installRip();
    if(regular||ripResend||(!ripChanged.empty()&&now>=ripCoolUntil)){
        for(auto& [i,_]:ripEnabled)sendRip(i,!regular&&!ripResend);
        if(regular){
            const unsigned delta=unsigned(ripPolicy.update/6);
            lastRip=now;nextRip=now+(ripPolicy.update-delta+jitter(2*delta+1))*SEC;++ripFull;
        }else{ripCoolUntil=now+(1+jitter(5))*SEC;++ripTriggered;}
        ripChanged.clear();ripResend=false;
    }
    if(!ripChanged.empty())earliest=std::min(earliest,ripCoolUntil);
    scheduleRip(std::min(earliest,nextRip));
}
