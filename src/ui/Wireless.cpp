#include "Network.h"
#include "RadioProbe.h"
#include "RadioLink.h"
#include "Wlan.h"
#include "Domains.h"
#include <QMessageAuthenticationCode>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <cmath>
#ifdef NETTRACER_WIREGUARD
extern "C" int nt_wlan_auth(uint32_t,const uint8_t*,const uint8_t*,const char*,size_t,
                            const char*,size_t,const char*,size_t,uint16_t*);
#endif

Map Radio::data(bool detail)const{
    Map config{{"enabled",enabled},{"ssid",ssid},{"secure",secure},{"key",key},{"channel",channel},{"radius",radius},{"band",band},{"width",width},{"powerDbm",power},{"load",load},
        {"streams",streams},{"guardNs",guardNs},{"wifi6",wifi6},{"auth",security()},{"reflections",reflections}};
    if(storey!=1||detail)config["storey"]=storey;
    if(band==60&&(!unsolicited||detail))config["unsolicited"]=unsolicited;
    if(band==24&&(mixed24||detail))config["mixed24"]=mixed24;
    if(measured)config["measured"]=true;
    if(!trustDscp)config["trustDscp"]=false;
    if(rtsThreshold!=2347)config["rtsThreshold"]=rtsThreshold;
    if(detail){
        config["hiddenPeers"]=hiddenPeers;
        if(medium){
            config["overlaps"]=qulonglong(medium->hiddenHits);
            config["sharedAir"]=bool(medium->spectrum);
            config["foreignWait"]=qulonglong(medium->deferred);
            config["foreignWaitMs"]=double(medium->externalWait)/MS;
            config["foreignOverlaps"]=qulonglong(medium->foreignOverlaps);
            config["foreignLosses"]=qulonglong(medium->foreignLosses);
            config["foreignCaptures"]=qulonglong(medium->foreignCaptures);
            config["foreignMs"]=double(medium->overlapTime)/MS;
            config["ackLoss"]=qulonglong(medium->ackLoss);config["duplicates"]=qulonglong(medium->duplicates);
            config["unconfirmed"]=qulonglong(medium->unconfirmed);
            if(medium->worst.ap){
                config["worstAp"]=medium->worst.ap;config["worstTx"]=medium->worst.transmitter;
                config["worstSinr"]=medium->worst.minSinr;
            }
            config["captures"]=qulonglong(medium->captures);
            config["rtsSent"]=qulonglong(medium->rtsSent);config["ctsSent"]=qulonglong(medium->ctsSent);
            config["rtsLost"]=qulonglong(medium->rtsLost);
        }
        config["association"]=association;config["mcs"]=mcs;
        config["joining"]=joining;config["management"]=joinTrace;config["aid"]=aid;
        config["bssid"]=bssid;config["previousBssid"]=previousBssid;
        config["beacons"]=beacons;config["missed"]=missed;
        config["noise"]=noise;config["snr"]=snr;config["phy"]=phy;config["loss"]=loss;
        config["frequency"]=ap?associatedFrequency:band?site(0,0,0).band.frequency():0;
        config["state"]=state;config["signal"]=signal;config["mbps"]=mbps;config["ap"]=ap;
    }
    return config;
}
QString Radio::set(const Map& config,bool accessPoint){
    const QString network=str(config,"ssid"),pass=config.value("key").toString();
    if(config.value("enabled").typeId()!=QMetaType::Bool||config.value("secure").typeId()!=QMetaType::Bool||
       config.value("ssid").typeId()!=QMetaType::QString||config.value("key").typeId()!=QMetaType::QString)
        return "Проверьте параметры Wi-Fi.";
    bool on=flag(config,"enabled"),lock=flag(config,"secure");
    const int level=config.contains("storey")?num(config,"storey",-1):storey;
    if(level<1||level>rf::topStorey)return "Укажите этаж от 1 до 16.";
    if(config.contains("unsolicited")&&config.value("unsolicited").typeId()!=QMetaType::Bool)
        return "Проверьте настройку объявлений точки доступа.";
    if(config.contains("mixed24")&&config.value("mixed24").typeId()!=QMetaType::Bool)
        return "Проверьте режим совместимости Wi-Fi на 2,4 ГГц.";
    int freq=num(config,"band",accessPoint?24:0);
    int bandwidth=num(config,"width",20),busy=num(config,"load",10);
    int ch=num(config,"channel",freq==60?5:freq==50?36:6),limit=num(config,"radius",300);
    if(!accessPoint){
        ch=freq==60?5:freq==50?36:6;bandwidth=20;busy=10;
        if(freq!=0&&freq!=24&&freq!=50&&freq!=60)return "Выберите диапазон Wi-Fi.";
    }
    rf::Band selected{freq,ch,bandwidth};
    bool he=config.value("wifi6",freq==60).toBool();
    int spatial=num(config,"streams",1),guard=num(config,"guardNs",800);
    QString protection=str(config,"auth");
    if(protection.isEmpty())protection=freq==60?(lock?"wpa3":"owe"):(lock?"wpa2":"open");
    if(!QStringList{"open","wpa2","wpa3","owe"}.contains(protection)||
        lock!=(protection=="wpa2"||protection=="wpa3"))return "Проверьте режим защиты сети.";
    if(freq==60&&(!he||(protection!="owe"&&protection!="wpa3")))
        return "Для 6 ГГц выберите Wi-Fi 6E и защиту WPA3 или Enhanced Open.";
    if(spatial<1||spatial>4||(guard!=800&&guard!=1600&&guard!=3200))return "Проверьте число потоков и защитный интервал Wi-Fi.";
    if(!he&&bandwidth>80)return "Для полосы 160 МГц выберите Wi-Fi 6 или 6E.";
#ifndef NETTRACER_WIREGUARD
    if(protection=="wpa3"||protection=="owe")return "Эта сборка не содержит модуля WPA3 и Enhanced Open.";
#endif
    if((on&&network.isEmpty())||network.toUtf8().size()>32||network.contains('\n')||network.contains('\r'))
        return "Имя Wi-Fi должно занимать от 1 до 32 байт.";
    if(on&&lock&&(pass.toUtf8().size()<8||pass.toUtf8().size()>63))return "Нужен учебный ключ длиной от 8 до 63 байт.";
    if((accessPoint&&!selected.valid())||busy<0||busy>95)
        return "Проверьте диапазон, ширину канала и фоновую нагрузку от 0 до 95%.";
    const auto rts=config.contains("rtsThreshold")?num(config,"rtsThreshold",-1):2347;
    if(rts<0||rts>2347)return "Порог RTS должен быть целым числом от 0 до 2347 байт.";
    double tx=15;
    if(config.contains("measured")&&config.value("measured").typeId()!=QMetaType::Bool)
        return "Неизвестная модель распространения Wi-Fi.";
    if(config.contains("trustDscp")&&config.value("trustDscp").typeId()!=QMetaType::Bool)
        return "Проверьте настройку приоритета Wi-Fi.";
    if(config.contains("powerDbm")){
        bool ok=false;tx=config["powerDbm"].toDouble(&ok);
        if(!ok||!std::isfinite(tx)||tx< -5||tx>32)return "Мощность в учебной модели от −5 до 32 дБм.";
    }else if(accessPoint){
        if(limit<100||limit>1000)return "Радиус старой схемы должен быть от 10 до 100 м.";
        tx=rf::Site::powerFromRadius(limit);
    }
    association.clear();auth=protection;wifi6=he;streams=spatial;guardNs=guard;
    reflections=config.value("reflections",true).toBool();
    measured=accessPoint&&flag(config,"measured");
    trustDscp=!accessPoint||config.value("trustDscp",true).toBool();rtsThreshold=rts;
    const bool wasAdvertising=band==60&&unsolicited;
    ssid=network;secure=lock;key=lock?pass:QString();channel=ch;band=freq;width=bandwidth;
    power=tx;load=busy;enabled=on;storey=level;
    unsolicited=!accessPoint||band!=60||config.value("unsolicited",true).toBool();
    // Reschedule on the new 20/100 TU grid. Otherwise the old slot can
    // emit an unsolicited response after the user has switched it off.
    if(accessPoint&&wasAdvertising!=(band==60&&unsolicited))nextBeacon=0;
    mixed24=accessPoint&&band==24&&flag(config,"mixed24");
    radius=accessPoint?int(std::lround(site(0,0,0).radius())):300;
    if(accessPoint)state=enabled?"Точка доступа":"Радио выключено";
    ++generation;return {};
}

namespace {
constexpr int RadioBase=0x1000000;
constexpr uint16_t EapolType=0x888e;
QByteArray randomNonce(){
    QByteArray v;
    for(int i=0;i<8;i++){
        auto number=QRandomGenerator::system()->generate();
        v.append(reinterpret_cast<const char*>(&number),4);
    }
    return v;
}
QByteArray rawMac(const Mac& mac){return QByteArray(reinterpret_cast<const char*>(mac.b.data()),6);}
QByteArray sign(const QByteArray& key,const QByteArray& message){
    return QMessageAuthenticationCode::hash(message,key,QCryptographicHash::Sha1).left(16);
}
// Only the confirmation key of the pairwise key hierarchy is needed for the
// teaching model. The bridge handles unencrypted MSDUs after association.
QByteArray confirmationKey(const Radio& radio,const Mac& ap,const Mac& sta,const QByteArray& first,const QByteArray& second){
    auto pmk=QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha1,radio.key.toUtf8(),radio.ssid.toUtf8(),4096,32);
    QByteArray context="Pairwise key expansion";context+='\0';
    context+=rawMac(std::min(ap,sta));context+=rawMac(std::max(ap,sta));
    context+=std::min(first,second);context+=std::max(first,second);context+='\0';
    return sign(pmk,context);
}
}
struct Wpa2Exchange {
    int stage=1;
    Mac bssid;
    uint32_t replay=0;
    QByteArray anonce=randomNonce(),snonce=randomNonce(),apKey,stationKey;
    static constexpr uint16_t flags[]={0,0x008a,0x010a,0x03ca,0x030a};
    Frame message(const Link& link)const{
        auto dir=(stage-1)%2;
        QByteArray payload(99,0);
        auto p=reinterpret_cast<uint8_t*>(payload.data());
        p[0]=2;p[1]=3;wr16(p+2,95);p[4]=2;wr16(p+5,flags[stage]);
        wr16(p+7,16);wr32(p+13,replay);
        if(stage!=4)std::memcpy(p+17,(stage==2?snonce:anonce).constData(),32);
        if(stage>1){
            auto mic=sign(dir?stationKey:apKey,payload);
            std::memcpy(p+81,mic.constData(),16);
        }
        return makeFrame(dir?bssid:link.end[1]->mac,dir?link.end[1]->mac:bssid,EapolType,{p,p+payload.size()});
    }
    bool check(int dir,const Frame& frame)const{
        if(stage<1||stage>4||dir!=(stage-1)%2||frame.size()!=113)return false;
        const uint8_t* p=frame.data()+14;
        if(rd16(p+5)!=flags[stage]||rd32(p+13)!=replay)return false;
        if(stage==1)return true;
        QByteArray bytes(reinterpret_cast<const char*>(p),99);
        auto mic=bytes.mid(81,16);bytes.replace(81,16,QByteArray(16,0));
        return sign(dir?apKey:stationKey,bytes)==mic;
    }
};
List Network::survey(int client,int band)const{
    List list;auto station=devices.find(client);
    if(station==devices.end()||!station->second.radioClient())return list;
    auto& host=station->second;
    if(band<0)band=host.radio.band;
    for(auto raw:measure(host.node->x,host.node->y,0,true,nullptr,nullptr,host.radio.power,client)){
        auto item=raw.toMap();
        if(band&&band!=num(item,"band"))continue;
        list<<item;
    }
    return list;
}
void Network::detachRadio(int id,bool roaming){
    auto it=cables.find(id);if(it==cables.end()||it->second.kind!="wifi")return;
    auto& cable=it->second;
    int a=cable.a,b=cable.b;
    if(auto ap=get(a))ap->radio.members.erase(id);
    flushLine(cable);engine.cancel(cable.link.get());
    for(auto p:cable.link->end){
        p->link=nullptr;p->linkEnd=-1;
    }
    if(auto station=get(b)){
        station->host()->nic().speed=100000000;
        auto& info=station->radio;
        info.joining=false;info.aid=0;info.missed=info.beacons=0;
        info.joinTrace.clear();info.bssid.clear();info.previousBssid.clear();
        if(roaming)station->host()->adapter(0).link=nullptr;
        info.association.clear();info.mcs=-1;
        station->radio.ap=station->radio.signal=station->radio.mbps=0;
        station->radio.snr=station->radio.phy=station->radio.loss=0;station->radio.noise=-94;
        station->radio.state=station->radio.enabled?"Нет связи":"Ethernet";
    }
    cables.erase(it);
    linksChanged(a);if(!roaming)linksChanged(b);
}
#include "WifiJoin.inc"

void Network::syncWireless(){
    const auto sources=radios();
    const auto obstacles=barriers();
    rf::Coordination plan(sources,obstacles);
    auto spectrum=std::make_shared<phy::AirSpectrum>(obstacles);
    // A changed channel, a removed client, or a battery-powered AP going
    // offline invalidates both directed paths. No spectrum owns the radios.
    for(auto& [id,d]:devices)if(d.type=="ap"){
        d.radio.hiddenPeers.clear();
        if(auto air=d.radio.medium){
            air->nearby.clear();air->atAP.clear();air->hidden.clear();air->spectrum.reset();
        }
    }
    std::vector<Device*> transmitters;
    for(const auto& site:sources){
        auto ap=get(site.id);transmitters.push_back(ap);
    }
    std::vector<bool> used(sources.size(),false);
    for(auto& [id,sta]:devices){
        if(!sta.radioClient())continue;
        int line=RadioBase+id;
        auto& radio=sta.radio;radio.hiddenPeers.clear();
        if(!radio.enabled||!sta.node->powered){
            detachRadio(line);radio.state=radio.enabled?"Питание выключено":"Ethernet";
            continue;
        }
        // Find eligible transmitters before doing the interference calculation.
        // Do not materialize lists of UI maps for every station and every radio.
        rf::RadioProbe probe({sta.node->x,sta.node->y,rf::elevation(radio.storey)},sources,obstacles,plan);
        std::vector<size_t> candidates;
        bool mismatch=false;
        for(size_t i=0;i<sources.size();++i){
            auto& peer=transmitters[i]->radio;
            if(peer.ssid!=radio.ssid||(radio.band&&radio.band!=peer.band)||
               probe.level(i,radio.clientMode())<radio.clientMode().link(sources[i]).threshold()-1e-6)continue;
            if(peer.security()!=radio.security()||(peer.band==60&&!radio.wifi6)){mismatch=true;continue;}
            candidates.push_back(i);
        }
        // Keep the current AP until another one is at least 8 dB stronger.
        auto score=[&](size_t i){return probe.level(i,radio.clientMode())+(sources[i].id==radio.ap?8.:0.);};
        std::stable_sort(candidates.begin(),candidates.end(),[&](size_t a,size_t b){return score(a)>score(b);});
        Device* target=nullptr;
        rf::Sample best;
        bool noSpace=false,jammed=false,weakReply=false;
        size_t chosen=0;
        for(auto i:candidates){
            auto result=probe.read(i,radio.power,radio.clientMode(),false);
            if(!result.reachable){
                if(result.downMargin>=0&&result.upMargin<0)weakReply=true;
                else jammed=true;
                continue;
            }
            auto ap=transmitters[i];
            if(ap->id!=radio.ap&&std::none_of(ap->node->ports.begin(),ap->node->ports.end(),
                [](const auto& p){return p->radio&&!p->link;})){noSpace=true;continue;}
            target=ap;best=std::move(result);chosen=i;break;
        }
        if(!target){
            detachRadio(line);
            radio.state=noSpace?"На точке доступа нет свободных мест":weakReply?"Точка не слышит ответ":jammed?"Помехи на канале":
                mismatch?"Другой режим защиты":"Сеть вне зоны покрытия";continue;
        }
        auto previous=cables.find(line);
        QString oldBssid;bool roaming=false;
        if(previous!=cables.end()&&(previous->second.a!=target->id||
           previous->second.generationA!=target->radio.generation||previous->second.generationB!=radio.generation)){
            auto& old=previous->second;
            if(old.a!=target->id&&old.link->authorized&&old.generationB==radio.generation&&
               get(old.a)->radio.ssid==radio.ssid){
                oldBssid=radio.bssid;
                // Keep the IP lease only when the two APs share a working
                // broadcast domain. Another SSID with the same spelling
                // behind a different VLAN still requires a network restart.
                planning::Domains view(*this,false);
                for(auto& row:view.segments)if(row.second.switches.count(old.a)&&
                    row.second.switches.count(target->id)){roaming=true;break;}
            }
            detachRadio(line,roaming);
        }
        auto& nic=sta.host()->nic();
        if(!nic.radio)continue;
        auto& ap=*target;
        if(!cables.count(line)){
            Port* slot=nullptr;
            for(auto& p:ap.node->ports)if(p->radio&&!p->link){slot=p.get();break;}
            if(!slot){radio.state="На точке доступа нет свободных мест";continue;}
            auto& cable=cables[line];cable.id=line;cable.kind="wifi";cable.a=ap.id;cable.b=id;
            cable.generationA=ap.radio.generation;cable.generationB=radio.generation;
            cable.link=net::connect(slot,&nic);cable.link->authorized=false;
            attachCapture(cable);
            radio.bssid=qs(ap.node->ports.at(1)->mac.str());
            radio.previousBssid=oldBssid;radio.joining=true;
            radio.state="Поиск и ассоциация";ap.radio.members.insert(line);
            if(roaming)sta.host()->adapter(0).link=cable.link.get();
            engine.scheduleFor(cable.link.get(),0,[this,line](){beginAssociation(line);});
        }
        auto& c=cables.at(line);
        radio.ap=ap.id;radio.associatedFrequency=sources[chosen].band.frequency();radio.signal=int(std::lround(best.path.signal));radio.mbps=best.mbps;
        radio.phy=best.phy;radio.mcs=best.mcs;radio.snr=int(std::lround(best.snr));radio.noise=int(std::lround(best.noise));radio.loss=int(std::lround(best.path.wallLoss));
        if(!ap.radio.medium)ap.radio.medium=std::make_shared<Link::Medium>();
        c.link->air=ap.radio.medium;
        if(!c.link->stationId)c.link->stationId=++c.link->air->stationIds;
        if(sources[chosen].measured&&!used[chosen])spectrum->attach(ap.radio.medium,sources[chosen]);
        tuneWirelessLink(*c.link,sources[chosen],ap.radio,sta,best,*spectrum);
        used[chosen]=true;
    }
    // Keep old saved labs with their original power calibration and pairwise
    // sensing. Measured radios share a floor, including client transmitters.
    spectrum->connect();
    for(size_t i=0;i<sources.size();++i)if(used[i]){
        auto& bss=transmitters[i]->radio;
        auto& a=bss.medium;
        // A scanner at the AP cannot tell whether two clients can hear
        // each other. Compare the direct paths through the actual floor plan.
        if(sources[i].measured&&bss.members.size()>1){
            auto endpoint=[&](Device& d){
                auto s=d.radio.clientMode().link(sources[i]);
                s.id=d.id;s.power=d.radio.power;s.at={d.node->x,d.node->y,rf::elevation(d.radio.storey)};
                return s;
            };
            for(auto rxId:bss.members){
                auto& rx=cables.at(rxId);auto& listener=*get(rx.b);
                auto here=endpoint(listener);
                for(auto txId:bss.members){
                    if(txId==rxId)continue;
                    auto& tx=cables.at(txId);auto& sender=*get(tx.b);
                    auto there=endpoint(sender);
                    auto gate=rf::ccaGate(here,there);
                    auto path=rf::receive(there,here.at,obstacles);
                    if(path.signal+1.e-6>=gate)continue;
                    a->hidden.insert({rx.link->stationId,tx.link->stationId});
                    Map note{{"listener",listener.id},{"sender",sender.id},{"level",path.signal},
                             {"gate",gate},{"wallLoss",path.wallLoss}};
                    listener.radio.hiddenPeers<<note;bss.hiddenPeers<<note;
                }
            }
        }
        for(size_t j=0;j<i;++j)if(used[j]&&!(sources[i].measured&&sources[j].measured)&&plan.senses(i,j)){
            auto& b=transmitters[j]->radio.medium;
            a->nearby.push_back(b);b->nearby.push_back(a);
        }
    }
}
