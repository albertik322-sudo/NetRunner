#include "Bridge.h"
#include <QBuffer>
#include <QImage>

bool Device::accessory()const{
    return type=="phone"||type=="iot"||type=="camera"||type=="printer";
}
void Device::attachStation(){
    if(!host()||station)return;
    using K=Peripherals::Kind;
    auto role=type=="phone"?K::Phone:type=="iot"?K::Sensor:type=="camera"?K::Camera:type=="printer"?K::Printer:K::Station;
    station=std::make_unique<Peripherals>(*host(),role);
}
Map Device::stationInfo(bool detail)const{
    if(!station)return {};
    auto& a=*station;auto& c=a.settings;
    Map m{{"enabled",c.enabled}};
    if(type=="printer"&&(detail||c.pagesPerMinute!=20))m["ppm"]=c.pagesPerMinute;
    if(type=="phone")m["answer"]=c.autoAnswer;
    if(type=="iot"){
        m["temperature"]=c.temperature;
        m["lamp"]=c.lamp;
    }
    if(!detail)return m;
    auto& v=a.video;auto& call=a.phone;
    m["result"]=qs(a.result);m["received"]=a.total;m["response"]=qs(a.remoteValue);
    m["observers"]=int(a.observerCount());m["duplicates"]=a.duplicateMessages;m["retries"]=a.repeatedMessages;
    m["coap"]=Map{{"active",bool(a.following.token)},{"peer",ipText(a.following.peer)},{"path",qs(a.following.path)},
        {"reading",qs(a.following.value)},{"changes",a.following.changes},{"serial",a.following.serial}};
    auto quality=[](const media::Session& stats){
        return Map{{"lost",stats.missing()},{"late",stats.late},{"duplicates",stats.duplicates},{"reordered",stats.reordered},
            {"jitter",stats.jitterMs()},{"reports",stats.reportsIn},{"sentReports",stats.reportsOut},
            {"remoteLoss",stats.peerLoss},{"remoteJitter",1000.*stats.peerJitter/stats.rate},
            {"measuredRtt",stats.hasRtt},{"rtt",double(stats.rtt)/MS},{"buffer",int(stats.buffer/MS)}};
    };
    auto sound=quality(call.stats);
    if(auto& pl=call.stats.playout;pl.enabled){
        sound["adaptive"]=pl.adaptive;sound["buffer"]=int((pl.delay+MS/2)/MS);
        sound["peak"]=int((pl.peak+MS/2)/MS);
        sound["played"]=pl.played;sound["gaps"]=pl.missed;sound["longest"]=pl.longest;
        sound["early"]=pl.early;
        auto& xr=call.stats.peerBuffer;
        sound["remoteXr"]=xr.valid&&xr.nominal<65534;sound["remoteAuto"]=xr.adaptive;sound["remoteBuffer"]=xr.nominal;
        QString timeline;
        for(size_t t=pl.silence.size();t>0;--t)
            timeline+=QLatin1Char(t>pl.next?'0':pl.tardy[t-1]?'3':pl.silence[t-1]?'2':'1');
        sound["sound"]=timeline;
    }
    m["call"]=Map{{"active",call.peer.v!=0},{"target",ipText(call.peer)},{"incoming",!call.caller&&call.ringing},
        {"talk",call.established},{"sent",call.sent},{"received",call.received},{"retries",call.retries},{"quality",sound}};
    auto camera=Map{{"active",v.active},{"target",ipText(v.peer)},{"frames",v.frames},{"sent",v.sent},{"received",v.received},
        {"ready",v.established&&!v.waiting},{"paused",v.paused},{"badFrames",v.badFrames},{"quality",quality(v.stats)}};
    if(v.frame.size()==Peripherals::width*Peripherals::height*3){
        QByteArray payload;
        QBuffer buffer(&payload);
        buffer.open(QIODevice::WriteOnly);
        QImage img(v.frame.data(),Peripherals::width,Peripherals::height,Peripherals::width*3,QImage::Format_RGB888);
        if(img.save(&buffer,"PNG"))camera["image"]="data:image/png;base64,"+QString::fromLatin1(payload.toBase64());
    }
    m["video"]=camera;
    List jobs;
    for(auto it=a.jobs.rbegin();it!=a.jobs.rend();++it)jobs<<Map{{"id",it->id},{"from",ipText(it->source)},
        {"title",qs(it->title)},{"done",it->done},{"state",it->state},{"printed",it->printed},{"pages",it->pages},{"body",qs(it->data)}};
    const auto& job=a.lastPrint;
    m["print"]=Map{{"id",job.id},{"peer",ipText(job.peer)},{"state",job.state},{"pages",job.pages},
        {"printed",job.printed},{"busy",job.busy},{"queued",job.queued},{"ppm",job.ppm}};
    m["jobs"]=jobs;
    return m;
}
Map Bridge::stationInfo(int id)const{
    auto d=net_->get(id);
    return d?d->stationInfo(true):Map{};
}
QString Device::stationAction(const Map& args){
    if(!host())return "Выберите конечное устройство.";
    auto mode=str(args,"action");
    if(mode=="settings"){
        if(!accessory())return "У этого устройства нет такого режима.";
        int t=num(args,"temperature",220);
        for(auto key:{"enabled","answer","lamp"})if(args.contains(key)&&args[key].typeId()!=QMetaType::Bool)return "Укажите состояние устройства.";
        if(!args.contains("enabled")||t< -500||t>1250||(args.contains("temperature")&&num(args,"temperature",-5000)!=t))
            return "Проверьте температуру от −50,0 до 125,0 °C.";
        auto ppm=args.contains("ppm")?num(args,"ppm",-1):20;
        if(type=="printer"&&(ppm<5||ppm>120))return "Укажите от 5 до 120 страниц в минуту.";
        attachStation();auto& s=station->settings;
        if(type=="printer")s.pagesPerMinute=ppm;
        s.enabled=flag(args,"enabled");
        if(type=="iot"){s.temperature=t;s.lamp=flag(args,"lamp");}
        if(type=="phone")s.autoAnswer=args.value("answer",true).toBool();
        station->configure();return {};
    }
    if(!node->powered)return "Сначала включите питание.";
    auto ip=Ipv4::parse(str(args,"target").toStdString());
    auto data=args.value("value").toString();
    if(data.toUtf8().size()>8192)return "Сообщение превышает 8192 байта.";
    attachStation();
    auto seconds=args.contains("seconds")?num(args,"seconds",-1):8;
    auto buffer=args.contains("buffer")?num(args,"buffer",-1):60;
    if(seconds<1||seconds>60||buffer<0||buffer>250)return "Длительность от 1 до 60 секунд, буфер до 250 мс.";
    return qs(station->request(mode.toStdString(),ip.value_or(Ipv4()),data.toStdString(),unsigned(seconds),unsigned(buffer),flag(args,"adaptive")));
}
