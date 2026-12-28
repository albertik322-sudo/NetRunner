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
    auto bind=[&](uint16_t port,auto fn,uint8_t dscp=0){
        host.udp.bind(port);host.udp.socks[port].dscp=dscp;
        host.udp.socks[port].onReceive=[this,fn](const Datagram& d){(this->*fn)(d);};
    };
    if(kind==Kind::Station||kind==Kind::Phone){
        bind(49110,&Peripherals::onCoap);bind(5004,&Peripherals::onVideo);bind(5005,&Peripherals::videoReport,32);
    }
    if(kind==Kind::Station||(kind==Kind::Phone&&settings.enabled)){
        bind(5060,&Peripherals::onSip,40);bind(4000,&Peripherals::onAudio,46);bind(4001,&Peripherals::audioReport,46);
    }else if(kind==Kind::Phone){
        finish(true);transactions.clear();host.udp.close(5060);host.udp.close(4000);host.udp.close(4001);
    }
    if(kind==Kind::Camera){
        if(settings.enabled){
            bind(5007,&Peripherals::videoReport,32);
            host.udp.bind(5006);host.udp.socks[5006].dscp=32;
            host.udp.socks[5006].onReceive=[](const Datagram&){};
        }else{host.udp.close(5006);host.udp.close(5007);}
        if(settings.enabled)io.listen(554,[this](Stream& s,Stream::Event e){serveCamera(s,e);});
        else {closeVideo(false);io.stop(554);}
    }
    if(kind==Kind::Printer){
        if(settings.enabled){
            io.listen(631,[this](Stream& s,Stream::Event e){servePrint(s,e);});printNext();
        }else{
            io.stop(631);++printEpoch;
            for(auto& job:jobs)if(job.state==5)job.state=6;
        }
    }
    if(kind==Kind::Sensor){
        if(settings.enabled){bind(5683,&Peripherals::onCoap);updateSensors();}
        else{host.udp.close(5683);observers.clear();exchanges.clear();}
    }
}
void Peripherals::reset(){
    io.reset();jobs.clear();lastPrint={};++printEpoch;result.clear();remoteValue.clear();
    pending=0;video={};phone={};total=0;jobId=0;
    following={};exchanges.clear();observers.clear();transactions.clear();duplicateMessages=repeatedMessages=0;
    if(host.powered)configure();
}
std::string Peripherals::request(const std::string& action,Ipv4 target,const std::string& data,unsigned seconds,unsigned bufferMs,bool adaptive){
    if(!host.powered||!host.eng)return "Сначала включите питание.";
    if(!settings.enabled)return "Сначала включите службу устройства.";
    if(action=="accept"&&phone.ringing&&!phone.caller){accept();return {};}
    if(action=="end"&&phone.peer.v){finish(true);return {};}
    if(action=="pause"||action=="resume"){
        if(kind==Kind::Camera||!video.established||video.waiting||video.paused!=(action=="resume"))return "Дождитесь ответа камеры.";
        videoCommand(action=="pause"?"PAUSE":"PLAY");return {};
    }
    if(action=="stop"&&video.active){closeVideo(true);return {};}
    if(action=="unobserve"){
        if(!following.token)return "Подписка на датчик уже завершена.";
        if(pending)return "Дождитесь ответа на предыдущий запрос.";
        resource(following.peer,following.path,"",1);return {};
    }
    if(action=="clear"&&kind==Kind::Printer){
        jobs.erase(std::remove_if(jobs.begin(),jobs.end(),[](auto& job){return !job.active();}),jobs.end());
        result.clear();return {};
    }
    if(kind!=Kind::Station&&kind!=Kind::Phone)return "Выберите принимающее устройство на другой стороне.";
    if(!target.v||target.octet(0)==127||target.octet(0)>=224)return "Задайте IPv4 получателя.";
    for(int i=0;i<host.adapterCount();++i)if(target==host.adapter(i).ip)return "Нужен адрес другого устройства.";
    if(!host.sourceFor(target).v)return "Проверьте адрес сетевой карты и путь к получателю.";
    if((action=="call"||action=="watch")&&(seconds<1||seconds>60||bufferMs>250))return "Укажите от 1 до 60 секунд и буфер до 250 мс.";
    if(action=="print"||action=="printer"||action=="job"||action=="cancelJob"){
        if(lastPrint.busy)return "Дождитесь ответа принтера.";
        uint16_t op=action=="print"?2:action=="job"?9:action=="printer"?11:8;
        if(op==2&&(data.empty()||data.size()>8192))return "Введите текст объёмом от 1 до 8192 байт.";
        if((op==9||op==8)&&(lastPrint.peer!=target||!lastPrint.id))return "Сначала отправьте документ на этот принтер.";
        if(!print(target,data,op))return "Не удалось открыть TCP-сеанс печати.";
    }else if(action=="call"){
        if(phone.peer.v)return "Сначала завершите текущий звонок.";
        invite(target,seconds,bufferMs*MS,adaptive);
    }else if(action=="watch"){
        if(video.active)return "Сначала остановите поток.";
        if(!watch(target,seconds))return "Не удалось открыть сеанс камеры.";
    }else if(action=="measure"||action=="lamp"||action=="observe"){
        if(pending)return "Дождитесь ответа на предыдущий запрос к датчику.";
        if(action=="observe"){
            if(following.token)return "Сначала завершите текущую подписку.";
            resource(target,data=="lamp"?"lamp":"temperature","",0);return {};
        }
        if(action=="lamp"&&data!="0"&&data!="1"&&!data.empty())return "Значение лампы должно быть 0 или 1.";
        resource(target,action=="measure"?"temperature":"lamp",action=="measure"?"":data);
    }else return "Действие сейчас недоступно.";
    return {};
}

#include "Printing.inc"
#include "Constrained.inc"
#include "MediaSessions.inc"
#include "Telephony.inc"
#include "Camera.inc"
}
