#include "Network.h"
#include "RadioProbe.h"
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
    if(measured)config["measured"]=true;
    if(detail){
        config["association"]=association;config["mcs"]=mcs;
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
    double tx=15;
    if(config.contains("measured")&&config.value("measured").typeId()!=QMetaType::Bool)
        return "Неизвестная модель распространения Wi-Fi.";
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
    ssid=network;secure=lock;key=lock?pass:QString();channel=ch;band=freq;width=bandwidth;
    power=tx;load=busy;enabled=on;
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
struct Association {
    int stage=1;
    QByteArray anonce=randomNonce(),snonce=randomNonce(),apKey,stationKey;
    static constexpr uint16_t flags[]={0,0x008a,0x010a,0x03ca,0x030a};
    Frame message(const Link& link)const{
        auto dir=(stage-1)%2;
        QByteArray payload(99,0);
        auto p=reinterpret_cast<uint8_t*>(payload.data());
        p[0]=2;p[1]=3;wr16(p+2,95);p[4]=2;wr16(p+5,flags[stage]);
        wr16(p+7,16);wr32(p+13,stage<3?1:2);
        if(stage!=4)std::memcpy(p+17,(stage==2?snonce:anonce).constData(),32);
        if(stage>1){
            auto mic=sign(dir?stationKey:apKey,payload);
            std::memcpy(p+81,mic.constData(),16);
        }
        return makeFrame(link.end[1-dir]->mac,link.end[dir]->mac,EapolType,{p,p+payload.size()});
    }
    bool check(int dir,const Frame& frame)const{
        if(stage<1||stage>4||dir!=(stage-1)%2||frame.size()!=113)return false;
        const uint8_t* p=frame.data()+14;
        if(rd16(p+5)!=flags[stage]||rd32(p+13)!=(stage<3?1u:2u))return false;
        if(stage==1)return true;
        QByteArray bytes(reinterpret_cast<const char*>(p),99);
        auto mic=bytes.mid(81,16);bytes.replace(81,16,QByteArray(16,0));
        return sign(dir?apKey:stationKey,bytes)==mic;
    }
};
}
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
void Network::detachRadio(int id){
    auto it=cables.find(id);if(it==cables.end()||it->second.kind!="wifi")return;
    auto& cable=it->second;
    int a=cable.a,b=cable.b;
    flushLine(cable);engine.cancel(cable.link.get());
    for(auto p:cable.link->end){
        p->link=nullptr;p->linkEnd=-1;
    }
    if(auto station=get(b)){
        station->host()->nic().speed=100000000;
        station->radio.association.clear();station->radio.mcs=-1;
        station->radio.ap=station->radio.signal=station->radio.mbps=0;
        station->radio.snr=station->radio.phy=station->radio.loss=0;station->radio.noise=-94;
        station->radio.state=station->radio.enabled?"Нет связи":"Ethernet";
    }
    cables.erase(it);
    linksChanged(a);linksChanged(b);
}
void Network::beginAssociation(int id){
    auto it=cables.find(id);if(it==cables.end())return;
    auto& cable=it->second;auto& ap=*get(cable.a);auto& sta=*get(cable.b);auto link=cable.link.get();
    auto accept=[this,id](){
        auto& current=cables.at(id);current.link->authorized=true;
        auto& d=*get(current.b);d.radio.state="Подключено";
        d.append("Wi-Fi: "+d.radio.ssid+" · "+QString::number(d.radio.mbps)+" Мбит/с");
        linksChanged(current.a);linksChanged(current.b);
    };
    QString auth=ap.radio.security();
    sta.radio.association.clear();
    if(auth=="wpa3"||auth=="owe"){
#ifdef NETTRACER_WIREGUARD
        auto ssid=ap.radio.ssid.toUtf8(),first=ap.radio.key.toUtf8(),second=sta.radio.key.toUtf8();
        uint16_t lengths[4]={};
        bool valid=nt_wlan_auth(auth=="owe"?1:2,link->end[0]->mac.b.data(),link->end[1]->mac.b.data(),
            ssid.constData(),size_t(ssid.size()),first.constData(),size_t(first.size()),second.constData(),size_t(second.size()),lengths);
        sta.radio.state=auth=="owe"?"Обмен ключами OWE":"Аутентификация SAE";
        auto& log=sta.radio.association;
        if(!valid){
            sta.radio.state=auth=="owe"?"Ошибка обмена OWE":"Неверный ключ WPA3";
            log<<sta.radio.state;
            sta.append(sta.radio.state);return;
        }
        if(auth=="owe"){
            log<<QString("OWE · запрос и ответ, по %1 байт в параметре группы 19").arg(lengths[0]);
            log<<"Ключ согласован. Для этой сети пароль не нужен.";
        }else{
            log<<QString("SAE Commit · клиент %1 Б, точка %2 Б").arg(lengths[0]).arg(lengths[1]);
            log<<QString("SAE Confirm · клиент %1 Б, точка %2 Б").arg(lengths[2]).arg(lengths[3]);
            log<<"Обе стороны подтвердили ключ.";
        }
        // Separate authentication time from the actual data path. As for
        // WPA2 the bridge observes Ethernet data after wireless processing.
        engine.scheduleFor(link,(auth=="owe"?10:24)*MS,accept);
#else
        sta.radio.state="Режим защиты недоступен";
#endif
        return;
    }
    if(!ap.radio.secure){accept();return;}
    auto exchange=std::make_shared<Association>();
    exchange->apKey=confirmationKey(ap.radio,link->end[0]->mac,link->end[1]->mac,exchange->anonce,exchange->snonce);
    exchange->stationKey=confirmationKey(sta.radio,link->end[0]->mac,link->end[1]->mac,exchange->anonce,exchange->snonce);
    sta.radio.state="Проверка ключа";
    link->control=[this,id,link,exchange,accept](int dir,const Frame& frame){
        auto& station=*get(cables.at(id).b);
        auto& result=link->end[1-dir]->owner->decision;
        if(!exchange->check(dir,frame)){
            station.radio.state="Неверный ключ WPA2";station.append(station.radio.state);
            result="Контрольный код не совпал. Передача данных запрещена.";return;
        }
        if(exchange->stage==4){
            accept();result="Обмен завершён. Открыта передача пользовательских данных.";return;
        }
        result=exchange->stage==1?"Ноутбук получил случайное значение точки доступа.":
            exchange->stage==2?"Точка доступа проверила ответ станции.":"Станция подтверждает установку ключа.";
        int side=exchange->stage++%2;
        link->transmit(engine,link->end[side],exchange->message(*link),true);
    };
    link->transmit(engine,link->end[0],exchange->message(*link),true);
}

void Network::syncWireless(){
    const auto sources=radios();
    const auto obstacles=barriers();
    rf::Coordination plan(sources,obstacles);
    std::vector<Device*> transmitters;
    for(const auto& site:sources){
        auto ap=get(site.id);transmitters.push_back(ap);
        if(ap->radio.medium)ap->radio.medium->nearby.clear();
    }
    std::vector<bool> used(sources.size(),false);
    for(auto& [id,sta]:devices){
        if(!sta.radioClient())continue;
        int line=RadioBase+id;
        auto& radio=sta.radio;
        if(!radio.enabled||!sta.node->powered){
            detachRadio(line);radio.state=radio.enabled?"Питание выключено":"Ethernet";
            continue;
        }
        // Find eligible transmitters before doing the interference calculation.
        // Do not materialize lists of UI maps for every station and every radio.
        rf::RadioProbe probe({sta.node->x,sta.node->y},sources,obstacles,plan);
        std::vector<size_t> candidates;
        bool mismatch=false;
        for(size_t i=0;i<sources.size();++i){
            auto& peer=transmitters[i]->radio;
            if(peer.ssid!=radio.ssid||(radio.band&&radio.band!=peer.band)||
               probe.path(i).signal<radio.clientMode().link(sources[i]).threshold()-1e-6)continue;
            if(peer.security()!=radio.security()||(peer.band==60&&!radio.wifi6)){mismatch=true;continue;}
            candidates.push_back(i);
        }
        // Keep the current AP until another one is at least 8 dB stronger.
        auto score=[&](size_t i){return probe.path(i).signal+(sources[i].id==radio.ap?8.:0.);};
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
        if(previous!=cables.end()&&(previous->second.a!=target->id||
           previous->second.generationA!=target->radio.generation||previous->second.generationB!=radio.generation))
            detachRadio(line);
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
            radio.state="Поиск и ассоциация";
            engine.scheduleFor(cable.link.get(),260*MS,[this,line](){beginAssociation(line);});
        }
        auto& c=cables.at(line);
        used[chosen]=true;
        radio.ap=ap.id;radio.associatedFrequency=sources[chosen].band.frequency();radio.signal=int(std::lround(best.path.signal));radio.mbps=best.mbps;
        radio.phy=best.phy;radio.mcs=best.mcs;radio.snr=int(std::lround(best.snr));radio.noise=int(std::lround(best.noise));radio.loss=int(std::lround(best.path.wallLoss));
        if(!ap.radio.medium)ap.radio.medium=std::make_shared<Link::Medium>();
        c.link->air=ap.radio.medium;
        c.link->lengthM=std::hypot(sta.node->x-ap.node->x,sta.node->y-ap.node->y)/10.;
        c.link->end[0]->speed=nic.speed=uint64_t(radio.mbps)*1000000;
    }
    // Two mutually audible co-channel cells also defer actual simulated
    // transmissions. Use pairwise relations so an unrelated third cell stays free.
    for(size_t i=0;i<sources.size();++i)if(used[i]){
        auto& a=transmitters[i]->radio.medium;
        for(size_t j=0;j<i;++j)if(used[j]&&plan.senses(i,j)){
            auto& b=transmitters[j]->radio.medium;
            a->nearby.push_back(b);b->nearby.push_back(a);
        }
    }
}
