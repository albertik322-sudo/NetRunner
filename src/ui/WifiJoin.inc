// Included from Wireless.cpp. The AP's virtual station slots share one
// BSSID, transmitter and sequence space. Join traffic occupies that same
// medium, but is never mixed into an Ethernet capture as fake EtherTypes.
namespace {
wlan::Frame header(Device& ap,wlan::Kind kind,Device* sta,bool up,Ns now){
    wlan::Frame m;m.kind=kind;
    auto& r=ap.radio;
    auto peer=sta?sta->host()->nic().mac:Mac::broadcast();
    auto& sender=up?sta->radio:r;
    m.bssid=ap.node->ports.at(1)->mac;m.from=up?peer:m.bssid;m.to=up?m.bssid:peer;
    m.ssid=sender.ssid.toStdString();m.primary=r.channel;m.band=r.band;m.width=r.width;
    if(kind==wlan::Kind::ProbeRequest){
        m.to=m.bssid=Mac::broadcast();
        if(r.band!=60)m.ssid.clear(); // Visible networks, no hidden-SSID profile.
    }
    m.he=sender.wifi6;m.streams=sender.streams;
    if(r.band==60)m.center=(r.site(0,0,0).band.frequency()-5950)/5;
    m.sequence=(sender.serial++)&0xfff;m.tsf=now/US;
    m.mixed24=r.mixed24;
    const auto auth=sender.security();
    m.security=auth=="owe"?wlan::Security::Owe:auth=="wpa3"?wlan::Security::Wpa3:
        auth=="wpa2"?wlan::Security::Wpa2:wlan::Security::Open;
    return m;
}
phy::AirMedium::Job serviceJob(Link& link,size_t bytes,bool group,uint64_t serial,bool up){
    auto& w=link.wifi;
    auto& air=link.air;
    if(!link.stationId)link.stationId=++air->stationIds;
    if(!link.radioLifetime)link.radioLifetime=std::make_shared<unsigned>();
    phy::AirMedium::Job j;
    j.duration=w.service(bytes+4);
    j.access=phy::Access::Management;
    j.group=group;j.ack=w.response(group,true,link.propDelay());j.difs=w.difs();
    j.share=w.share;
    j.bytes=bytes+4;j.sifs=w.sifs();j.propagation=link.propDelay();
    j.ackLoss=phy::AirFormat::per(14,up?link.wifiBasicMargin:link.wifiBasicUpMargin);
    j.seed=phy::mix(serial)^phy::mix(phy::macIndex(link.end[up]->mac));
    return j;
}
}
// Lifetime is bound to the virtual link. Deferred callbacks carry only
// weak references, including jobs queued before an AP is removed or rebooted.
struct WifiJoin:std::enable_shared_from_this<WifiJoin> {
    using Kind=wlan::Kind;
    using Done=std::function<void()>;
    Network& net;
    Cable& cable;
    Device& ap;
    Device& sta;
    Link& line;
    Engine& clock;
    Radio& r;
    Ns started=0,lastBeacon=0;
    uint64_t serial=0;
    unsigned token=0,timeouts=0,probes=0,attempt=0;
    bool scanning=false;
    int slot=0;
    std::array<uint16_t,4> lengths{};
    std::unique_ptr<Wpa2Exchange> exchange;
    WifiJoin(Network& n,Cable& c):net(n),cable(c),ap(*n.get(c.a)),sta(*n.get(c.b)),
        line(*c.link),clock(n.engine),r(sta.radio){
        for(auto& p:ap.node->ports)if(p->radio){
            ++slot;
            if(p.get()==line.end[0])break;
        }
    }
    void later(Ns delay,Done action){
        auto weak=weak_from_this();
        clock.scheduleFor(&line,delay,[weak,captured=token,action=std::move(action)]{
            if(auto self=weak.lock();self&&captured==self->token)action();
        });
    }
    void log(QString name,int dir=-1,int bytes=0,const phy::AirResult& result={},Ns queued=0,
             const Map& fields={}){
        if(r.joinTrace.size()==40)r.joinTrace.removeFirst();
        Map row = {{"frame",name},{"dir",dir},{"bytes",bytes},{"at",qs(durationRu(clock.now()-started))},
            {"elapsedUs",qulonglong((clock.now()-started)/US)},
            {"retry",int(result.attempt?result.attempt-1:0)},{"collisions",int(result.collisions)},
            {"queue",qs(durationRu(queued))},{"lost",result.lost}};
        if(result.duration)row["airUs"]=qulonglong(result.duration/US);
        row.insert(fields);
        r.joinTrace<<std::move(row);
    }
    void failed(QString why,bool retry){
        ++token;scanning=false;exchange.reset();r.aid=0;
        r.state=why;r.joining=false;log(why);sta.append(why);
        net.linksChanged(cable.b);
        if(retry){
            r.joining=true;
            const auto backoff=std::min(30u,++timeouts*5);
            later(backoff*SEC,[this]{start(false);});
        }
    }
    void start(bool first){
        ++token;exchange.reset();r.joining=true;scanning=false;
        if(first){started=clock.now();r.joinTrace.clear();}
        r.association.clear();r.aid=0;r.missed=0;
        r.state="Поиск и ассоциация";probes=0;
        if(!first)log("Повторный поиск сети");
        // Destination frequency is obtained from the virtual RF scan.
        // On this channel the client still needs an actual announcement.
        const auto jitter=50+phy::mix(phy::macIndex(line.end[1]->mac)+clock.now())%201;
        later(jitter*US,[this]{probe();});
    }
    void beat(const wlan::Frame& m,const phy::AirResult& result,size_t size,Ns wait){
        if(result.lost||m.bssid!=ap.node->ports[1]->mac||m.ssid!=r.ssid.toStdString())return;
        if(m.kind==Kind::Beacon){lastBeacon=clock.now();++r.beacons;r.missed=0;}
        if(!scanning)return;
        log(m.kind==Kind::Beacon?"Beacon":"Probe Response · 6 ГГц",0,int(size),result,wait,
            {{"navUs",m.duration},{"rate500",line.wifi.serviceRate500()}});
        authenticate();
    }
    void checkBeacon(){
        if(!line.authorized||clock.now()<=lastBeacon)return;
        r.missed=unsigned((clock.now()-lastBeacon)/wlan::BeaconPeriod);
        if(r.missed<wlan::BeaconLimit)return;
        log("Пропущено 10 маяков");
        line.authorized=false;net.flushLine(cable);
        net.linksChanged(cable.a);net.linksChanged(cable.b);
        start(false);
    }
    void transfer(QString name,bool up,size_t bytes,bool group,Done done,Map fields={}){
        const Ns now=clock.now(),prop=line.propDelay();
        auto job=serviceJob(line,bytes,group,++serial,up);
        fields["rate500"]=line.wifi.serviceRate500();
        const double per=phy::AirFormat::per(bytes+4,up?line.wifiBasicUpMargin:line.wifiBasicMargin);
        job.seed^=phy::mix(line.stationId);
        const auto seed=phy::mix(job.seed);
        auto weak=weak_from_this();
        job.recipients.push_back({line.radioLifetime,seed,per,
            [weak,id=token,name,up,bytes,now,prop,fields,done=std::move(done)](const phy::AirResult& result){
                auto self=weak.lock();if(!self||id!=self->token)return;
                const auto queued=result.start-now;
                const auto due=result.start+result.duration+std::max(result.ack,prop);
                self->later(due>self->clock.now()?due-self->clock.now():0,
                    [weak,name,up,bytes,result,queued,fields,done]{
                    auto s=weak.lock();if(!s)return;
                    s->log(name,up,int(bytes),result,queued,fields);
                    if(!result.lost)done();
                });
            }});
        job.recipients.back().station=up?0:line.stationId;
        job.recipients.back().flight=prop;
        if(!line.air->submit(clock,up?line.stationId:0,std::move(job),line.profile.queueLimit)){
            ++line.end[up]->txDrops;
            phy::AirResult drop;drop.lost=true;
            log(name+" · очередь заполнена",up,int(bytes),drop,0,fields);
        }
    }
    void send(Kind kind,QString name,bool up,Done done){
        auto m=header(ap,kind,&sta,up,clock.now());
        // The Duration/ID reserves SIFS + ACK, excluding propagation.
        m.duration=uint16_t(line.wifi.response(m.to.isMulticast(),true,0)/US);
        if(m.kind==Kind::Authentication)m.transaction=up?1:2;
        if(m.kind==Kind::ReassocRequest)m.previous=Mac::parse(r.previousBssid.toStdString()).value_or(Mac());
        if(m.response())m.aid=uint16_t(slot);
        auto raw=m.bytes();
        // OWE public element lengths come from the virtual peers. Private
        // material and the transcript never enter the editor or capture.
        const size_t extra=(m.request()||m.response())&&r.security()=="owe"?lengths[up?0:1]:0;
        const size_t size=raw.size()+extra;
        wlan::Octets rates;
        auto received=wlan::Frame::read(raw,m.band,&rates);
        // Keep only decoded radio fields, never SSIDs or MACs.
        Map fields;
        if(received)fields["navUs"]=received->duration;
        if(!rates.empty()){
            List values;
            for(auto rate:rates)values.append(int(rate));
            fields["rates"]=values;
        }
        if(received&&received->kind==Kind::ProbeRequest){
            fields["probe"]=Map{{"broadcast",received->to.isBroadcast()},{"anyBssid",received->bssid.isBroadcast()},
                                {"ssidBytes",int(received->ssid.size())},{"dsChannel",received->primary}};
        }
        transfer(name,up,size,m.to.isMulticast(),[this,received=std::move(received),m,done=std::move(done)]{
            if(!received||received->bssid!=m.bssid||received->to!=m.to||received->from!=m.from||
               received->kind!=m.kind||received->status)return;
            if(m.kind==Kind::ProbeRequest&&
               !received->probes(ap.node->ports.at(1)->mac,ap.radio.channel,ap.radio.ssid.toStdString()))return;
            const auto& expected=m.discovery()?r.ssid:ap.radio.ssid;
            if((m.request()||m.discovery())&&(received->security!=m.security||received->ssid!=expected.toStdString()))return;
            if(m.response()){
                if(received->aid!=slot)return;
                r.aid=received->aid;
            }
            if(m.kind==Kind::Authentication&&received->transaction!=m.transaction)return;
            done();
        },std::move(fields));
    }
    void askForSsid(){
        if(!scanning||r.ssid.isEmpty())return;
        send(Kind::ProbeRequest,"Probe Request",true,[this]{
            send(Kind::ProbeResponse,"Probe Response",false,[this]{authenticate();});
        });
    }
    void probe(){
        ++token;scanning=true;
        if(++probes>4){failed("Точка не ответила на поиск",true);return;}
        const auto mode=wlan::scanMode(ap.radio.band,ap.radio.channel);
        later(mode==wlan::Scan::Wildcard?wlan::ProbeWait:wlan::ListenWait,[this]{probe();});
        if(mode==wlan::Scan::Wildcard){askForSsid();return;}
        // 6 GHz PSC channels are 5, 21, ... 229. Listen for at least 20 TU
        // before a probe with the configured SSID. A received Beacon/UPR
        // advances the token, cancelling this action. Never probe blindly.
        if(mode==wlan::Scan::NamedAfterDelay)
            later(wlan::AdvertPeriod,[this]{askForSsid();});
    }
    void watchdog(Done resend){
        ++token;
        later(wlan::AssociationWait,[this,resend]{
            if(++attempt==4){failed("Нет подтверждения от точки",true);return;}
            log("Тайм-аут · повтор запроса");resend();
        });
    }
    bool nativeKeys(){
#ifdef NETTRACER_WIREGUARD
        auto ssid=ap.radio.ssid.toUtf8(),first=ap.radio.key.toUtf8(),second=r.key.toUtf8();
        return nt_wlan_auth(r.security()=="owe"?1:2,ap.node->ports[1]->mac.b.data(),line.end[1]->mac.b.data(),
            ssid.constData(),size_t(ssid.size()),first.constData(),size_t(first.size()),
            second.constData(),size_t(second.size()),lengths.data())==1;
#else
        return false;
#endif
    }
    void authenticate(){
        scanning=false;attempt=0;
        if(r.security()=="wpa3"||r.security()=="owe"){
            bool owe=r.security()=="owe";
            if(!nativeKeys()){
                auto reason=owe?"Ошибка обмена OWE":"Неверный ключ WPA3";
                r.association<<reason;failed(reason,false);return;
            }
        }
        tryAuth();
    }
    void tryAuth(){
        watchdog([this]{tryAuth();});
        if(r.security()=="wpa3"){
            r.state="Аутентификация SAE";
            later(10*MS,[this]{sae(0);});
        }else{
            send(Kind::Authentication,"Open System · запрос",true,[this]{
                send(Kind::Authentication,"Open System · ответ",false,[this]{associate();});
            });
        }
    }
    void sae(int index){
        if(index==4){
            r.association<<QString("SAE Commit · клиент %1 Б, точка %2 Б").arg(lengths[0]).arg(lengths[1]);
            r.association<<QString("SAE Confirm · клиент %1 Б, точка %2 Б").arg(lengths[2]).arg(lengths[3]);
            r.association<<"Обе стороны подтвердили ключ.";
            associate();return;
        }
        // The native API exposes the length of the variable authentication
        // body, without the 24-octet MAC and 6-octet authentication header.
        transfer(index<2?"SAE Commit":"SAE Confirm",!(index&1),30+lengths[index],false,
                 [this,index]{sae(index+1);});
    }
    void associate(){
        attempt=0;tryAssoc();
    }
    void tryAssoc(){
        watchdog([this]{tryAssoc();});
        if(r.security()=="owe")r.state="Обмен ключами OWE";
        const bool roam=!r.previousBssid.isEmpty();
        send(roam?Kind::ReassocRequest:Kind::AssocRequest,roam?"Reassociation Request":"Association Request",true,[this,roam]{
            send(roam?Kind::ReassocResponse:Kind::AssocResponse,roam?"Reassociation Response":"Association Response",
                 false,[this]{keys();});
        });
    }
    void keys(){
        ++token;
        auto auth=r.security();
        if(auth=="open"){accept();return;}
        if(auth=="owe"||auth=="wpa3"){
            if(auth=="owe"){
                r.association<<QString("OWE · запрос и ответ, по %1 байт в параметре группы 19").arg(lengths[0]);
                r.association<<"Ключ согласован. Для этой сети пароль не нужен.";
            }
            // Only account for four protected-network key messages on the
            // medium. Don't manufacture a transcript from the SAE/OWE API.
            later(SEC,[this]{failed("Тайм-аут согласования ключа",true);});
            handshakeAirtime(0);
            return;
        }
        r.state="Проверка ключа";
        exchange=std::make_unique<Wpa2Exchange>();
        exchange->bssid=ap.node->ports[1]->mac;
        auto confirmation=[this](const Radio& side){
            return confirmationKey(side,exchange->bssid,line.end[1]->mac,exchange->anonce,exchange->snonce);
        };
        exchange->apKey=confirmation(ap.radio);exchange->stationKey=confirmation(r);
        attempt=0;challenge(1);
    }
    void handshakeAirtime(int i){
        if(i==4){accept();return;}
        // Fixed part of EAPOL-Key (99), LLC/SNAP (8), QoS data header (26).
        transfer(QString("Обмен ключами %1/4 · оценка").arg(i+1),i%2,133,false,[this,i]{handshakeAirtime(i+1);});
    }
    void challenge(int stage){
        ++token;
        if(++attempt>4){failed("Тайм-аут EAPOL",true);return;}
        if(attempt>1)log("Нет ответа на EAPOL · повтор");
        ++exchange->replay;exchange->stage=stage;
        later(attempt==1&&stage==1?100*MS:SEC,[this,stage]{challenge(stage);});
        line.transmit(clock,line.end[0],exchange->message(line),true);
    }
    void keyPacket(int dir,const Frame& frame){
        if(!exchange||!r.joining||frame.size()!=113)return;
        auto& e=*exchange;
        auto& result=line.end[1-dir]->owner->decision;
        // An older queued response can arrive after a timeout.
        if(rd32(frame.data()+27)!=e.replay||dir!=(e.stage-1)%2){result="Предыдущий обмен уже завершён.";return;}
        log(QString("EAPOL-Key %1/4").arg(e.stage),dir);
        if(!e.check(dir,frame)){
            result="Контрольный код не совпал. Передача данных запрещена.";
            failed("Неверный ключ WPA2",false);return;
        }
        if(e.stage==4){
            result="Обмен завершён. Открыта передача пользовательских данных.";
            accept();return;
        }
        result=e.stage==1?"Ноутбук получил случайное значение точки доступа.":
            e.stage==2?"Точка доступа проверила ответ станции.":"Станция подтверждает установку ключа.";
        if(e.stage==2){attempt=0;challenge(3);return;}
        ++e.stage;line.transmit(clock,line.end[1],e.message(line),true);
    }
    void accept(){
        ++token;exchange.reset();lastBeacon=clock.now();timeouts=0;
        line.authorized=true;r.joining=false;r.state="Подключено";
        log("Открыта передача данных");
        sta.append("Wi-Fi: "+r.ssid+" · "+QString::number(r.mbps)+" Мбит/с");
        net.linksChanged(cable.a);net.linksChanged(cable.b);
        // An IAPP-style Layer 2 Update teaches the distribution system a
        // client's new port even when the station has no data to send yet.
        auto sw=ap.sw();
        for(auto& p:sw->ports)if(p->radio&&sw->carrier(*p)){
            auto peer=p->link->end[1]->mac;
            sw->macTable[SwitchL2::macKey(1,peer)]={p.get(),clock.now()};
        }
        auto* uplink=sw->port("Gi0/0");
        if(uplink&&sw->carrier(*uplink))
            sw->sendFrame(clock,*uplink,makeFrame(Mac::broadcast(),line.end[1]->mac,6,{0,1,0xaf,0x81,1,2}));
    }
};
void Network::beginAssociation(int id){
    auto it=cables.find(id);if(it==cables.end())return;
    auto& c=it->second;
    c.joining=std::make_shared<WifiJoin>(*this,c);
    c.link->control=[weak=c.joining->weak_from_this()](int dir,const Frame& f){
        if(auto a=weak.lock())a->keyPacket(dir,f);
    };
    c.joining->start(true);
    announce(c.a);
}
void Network::announce(int id){
    auto d=get(id);if(!d||!d->node->powered||!d->radio.enabled)return;
    auto& bss=d->radio;
    if(bss.members.empty())return;
    const auto period=bss.band==60&&bss.unsolicited?wlan::AdvertPeriod:wlan::BeaconPeriod;
    const auto now=engine.now();
    if(bss.nextBeacon&&bss.nextBeacon>now)return;
    const auto offset=phy::mix(phy::macIndex(d->node->ports[1]->mac))%wlan::BeaconPeriod;
    const bool transmit=bss.nextBeacon!=0;
    bss.nextBeacon=now+period-((now+offset)%period);
    engine.scheduleFor(d->node.get(),bss.nextBeacon-now,[this,id]{
        auto ap=get(id);if(!ap)return;
        if(ap->radio.members.empty()){ap->radio.nextBeacon=0;return;}
        announce(id);
    });
    if(!transmit)return;
    const bool beacon=bss.band!=60||(now+offset)%wlan::BeaconPeriod==0;
    auto m=header(*d,beacon?wlan::Kind::Beacon:wlan::Kind::ProbeResponse,nullptr,false,now);
    auto bytes=m.bytes();
    const auto decoded=wlan::Frame::read(bytes);
    if(!decoded)return;
    Link::Medium::Job j;
    Link* first=nullptr;
    for(int key:bss.members){
        auto& c=cables.at(key);auto& link=*c.link;
        if(!c.joining)continue;
        if(beacon)c.joining->checkBeacon();
        if(!first){first=&link;j=serviceJob(link,bytes.size(),true,now,false);}
        if(!link.radioLifetime)link.radioLifetime=std::make_shared<unsigned>();
        const auto seed=phy::mix(now)^phy::mix(link.stationId);
        auto per=phy::AirFormat::per(bytes.size()+4,link.wifiBasicMargin);
        auto weak=c.joining->weak_from_this();
        j.recipients.push_back({link.radioLifetime,seed,per,
            [weak,now,desc=*decoded,size=bytes.size(),prop=link.propDelay()](const phy::AirResult& result){
                auto s=weak.lock();if(!s)return;
                const auto wait=result.start-now;
                const auto due=result.start+result.duration+prop;
                s->later(due>s->clock.now()?due-s->clock.now():0,[weak,desc,result,size,wait]{
                    if(auto receiver=weak.lock())receiver->beat(desc,result,size,wait);
                });
            }});
        j.recipients.back().station=link.stationId;
        j.recipients.back().flight=link.propDelay();
    }
    if(first)first->air->submit(engine,0,std::move(j),first->profile.queueLimit);
}
