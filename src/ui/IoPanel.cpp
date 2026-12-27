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
    if(type=="phone")m["answer"]=c.autoAnswer;
    if(type=="iot"){
        m["temperature"]=c.temperature;
        m["lamp"]=c.lamp;
    }
    if(!detail)return m;
    auto& v=a.video;auto& call=a.phone;
    m["result"]=qs(a.result);m["received"]=a.total;m["response"]=qs(a.remoteValue);
    m["call"]=Map{{"active",call.peer.v!=0},{"target",ipText(call.peer)},{"incoming",!call.caller&&call.ringing},
        {"talk",call.established},{"sent",call.sent},{"received",call.received}};
    auto camera=Map{{"active",v.active},{"target",ipText(v.peer)},{"frames",v.frames},{"sent",v.sent},{"received",v.received}};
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
        {"title",qs(it->title)},{"done",it->done},{"body",qs(it->data)}};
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
        attachStation();auto& s=station->settings;s.enabled=flag(args,"enabled");
        if(type=="iot"){s.temperature=t;s.lamp=flag(args,"lamp");}
        if(type=="phone")s.autoAnswer=args.value("answer",true).toBool();
        station->configure();return {};
    }
    if(!node->powered)return "Сначала включите питание.";
    auto ip=Ipv4::parse(str(args,"target").toStdString());
    auto data=args.value("value").toString();
    if(data.toUtf8().size()>8192)return "Сообщение превышает 8192 байта.";
    attachStation();
    return qs(station->request(mode.toStdString(),ip.value_or(Ipv4()),data.toStdString()));
}
