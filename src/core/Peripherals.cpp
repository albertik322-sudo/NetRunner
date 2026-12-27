#include "Peripherals.h"
#include <charconv>
#include <cmath>

namespace net {
namespace {
using Bytes=Peripherals::Bytes;
void put16(Bytes& b,uint16_t x){b.push_back(x>>8);b.push_back(uint8_t(x));}
void put32(Bytes& b,uint32_t x){put16(b,x>>16);put16(b,uint16_t(x));}
void append(Bytes& b,const std::string& s){b.insert(b.end(),s.begin(),s.end());}
std::string text(const Bytes& data){return {data.begin(),data.end()};}
std::string field(const std::string& msg,const std::string& key){
    auto start=msg.find("\r\n"+key+":");if(start==std::string::npos)return {};
    start+=key.size()+3;auto end=msg.find("\r\n",start);
    if(end==std::string::npos)return {};
    while(start<end&&msg[start]==' ')++start;
    return msg.substr(start,end-start);
}
std::string first(const std::string& msg){return msg.substr(0,msg.find("\r\n"));}
std::string mediaBody(const std::string& content,const std::string& type={}){
    return (type.empty()?"":"Content-Type: "+type+"\r\n")+"Content-Length: "+std::to_string(content.size())+"\r\n\r\n"+content;
}
// Extract one bounded message. Keep the rest of the TCP byte stream for later.
bool popMessage(Stream& s,std::string& header,std::string& body){
    auto sep=s.input.find("\r\n\r\n");
    if(sep==std::string::npos){if(s.input.size()>16384)s.close(true);return false;}
    header=s.input.substr(0,sep+2);
    size_t length=0;
    auto size=field(header,"Content-Length");
    if(!size.empty()){
        auto parsed=std::from_chars(size.data(),size.data()+size.size(),length);
        if(parsed.ec!=std::errc{}||parsed.ptr!=size.data()+size.size()||length>65536){s.close(true);return false;}
    }
    if(s.input.size()<sep+4+length)return false;
    body=s.input.substr(sep+4,length);s.input.erase(0,sep+4+length);return true;
}
}

void Peripherals::message(const std::string& value){
    result=value;
    if(host.log)host.log(result);
}
bool Peripherals::send(Ipv4 target,uint16_t sport,uint16_t dport,const Bytes& data){
    auto src=host.sourceFor(target);
    if(!host.powered||!src.v||!target.v||data.empty()||data.size()>1400)return false;
    host.udp.sendTo(src,sport,target,dport,data.data(),data.size());
    return true;
}
void Peripherals::configure(){
    if(!host.powered||!host.eng)return;
    host.wireStacks();
    auto bind=[&](uint16_t port,auto fn){
        host.udp.bind(port);
        host.udp.socks[port].onReceive=[this,fn](const Datagram& d){(this->*fn)(d);};
    };
    if(kind==Kind::Station||kind==Kind::Phone){
        bind(49110,&Peripherals::onCoap);bind(5004,&Peripherals::onVideo);
    }
    if(kind==Kind::Station||(kind==Kind::Phone&&settings.enabled)){
        bind(5060,&Peripherals::onSip);bind(4000,&Peripherals::onAudio);
    }else if(kind==Kind::Phone){
        finish(true);host.udp.close(5060);host.udp.close(4000);
    }
    if(kind==Kind::Camera){
        if(settings.enabled)io.listen(554,[this](Stream& s,Stream::Event e){serveCamera(s,e);});
        else {closeVideo(false);io.stop(554);}
    }
    if(kind==Kind::Printer){
        if(settings.enabled)io.listen(631,[this](Stream& s,Stream::Event e){servePrint(s,e);});
        else io.stop(631);
    }
    if(kind==Kind::Sensor){
        if(settings.enabled)bind(5683,&Peripherals::onCoap);else host.udp.close(5683);
    }
}
void Peripherals::reset(){
    io.reset();jobs.clear();result.clear();remoteValue.clear();
    pending=0;video={};phone={};total=0;jobId=0;
    if(host.powered)configure();
}
std::string Peripherals::request(const std::string& action,Ipv4 target,const std::string& data){
    if(!host.powered||!host.eng)return "Сначала включите питание.";
    if(!settings.enabled)return "Сначала включите службу устройства.";
    if(action=="accept"&&phone.ringing&&!phone.caller){accept();return {};}
    if(action=="end"&&phone.peer.v){finish(true);return {};}
    if(action=="stop"&&video.active){closeVideo(true);return {};}
    if(action=="clear"&&kind==Kind::Printer){jobs.clear();result.clear();return {};}
    if(kind!=Kind::Station&&kind!=Kind::Phone)return "Выберите принимающее устройство на другой стороне.";
    if(!target.v||target.octet(0)==127||target.octet(0)>=224)return "Задайте IPv4 получателя.";
    for(int i=0;i<host.adapterCount();++i)if(target==host.adapter(i).ip)return "Нужен адрес другого устройства.";
    if(!host.sourceFor(target).v)return "Проверьте адрес сетевой карты и путь к получателю.";
    if(action=="print"){
        if(data.empty()||data.size()>8192)return "Введите текст объёмом от 1 до 8192 байт.";
        if(!print(target,data))return "Не удалось открыть TCP-сеанс печати.";
    }else if(action=="call"){
        if(phone.peer.v)return "Сначала завершите текущий звонок.";
        invite(target);
    }else if(action=="watch"){
        if(video.active)return "Сначала остановите поток.";
        if(!watch(target))return "Не удалось открыть сеанс камеры.";
    }else if(action=="measure"||action=="lamp"){
        if(action=="lamp"&&data!="0"&&data!="1"&&!data.empty())return "Значение лампы должно быть 0 или 1.";
        coap(target,action=="measure"?"temperature":"lamp",action=="measure"?"":data);
    }else return "Действие сейчас недоступно.";
    return {};
}

#include "Printing.inc"
#include "Constrained.inc"
#include "Telephony.inc"
#include "Camera.inc"
}
