// CoAP over UDP (RFC 7252), Observe (RFC 7641). The client has one
// outstanding CON request and an independent relation to a single resource.
namespace {
Ns coapWait(uint32_t src,uint32_t key,int n){
    uint32_t mix=(key*0x85ebca6bU)^src;
    mix^=mix>>16;mix*=0x7feb352dU;mix^=mix>>15;
    return (2000+mix%1001)*MS*(1U<<n);
}
}
std::string Peripherals::sensorValue(const std::string& path)const{
    if(path=="temperature"){
        auto t=settings.temperature;
        return std::string(t<0?"-":"")+std::to_string(std::abs(t)/10)+"."+std::to_string(std::abs(t)%10);
    }
    return settings.lamp?"1":"0";
}
void Peripherals::resource(Ipv4 target,const std::string& path,const std::string& value,int observe){
    coapPeer=target;resourcePath=path;observeAction=observe;
    if(!++sequence)++sequence;
    coapId=uint16_t(sequence);
    pending=observe>=0&&following.token?following.token:sequence;
    std::optional<uint32_t> flag;if(observe>=0)flag=uint32_t(observe);
    if(!following.token||observe<0)remoteValue.clear();
    auto b=coap::encode(coap::Con,value.empty()?1:3,coapId,coap::token(pending),path,value,flag);
    if(observe!=0||!following.token)
        message("CoAP · "+std::string(observe==0?"Observe /":observe==1?"Отписка /":value.empty()?"GET /":"PUT /")+path+" → "+target.str());
    retryCoap(pending,std::move(b),0);
}
void Peripherals::retryCoap(uint32_t token,Bytes payload,int retry){
    if(!pending||pending!=token||coapId!=rd16(payload.data()+2))return;
    if(retry>4){
        pending=0;if(observeAction>=0)following={};
        message("CoAP · нет подтверждения после повторных запросов.");return;
    }
    if(retry)++repeatedMessages;
    send(coapPeer,49110,5683,payload);
    auto wait=coapWait(host.ip.v,coapId,retry);
    host.eng->scheduleFor(&io,wait,[this,token,payload=std::move(payload),retry]{retryCoap(token,payload,retry+1);});
}
void Peripherals::refreshSubscription(uint32_t token,Ns updated){
    if(!token||following.token!=token||following.updated!=updated)return;
    if(pending){
        host.eng->scheduleFor(&io,2*SEC,[this,token,updated]{refreshSubscription(token,updated);});
        return;
    }
    resource(following.peer,following.path,"",0);
}
void Peripherals::updateSensors(){
    // A changed resource supersedes an unacknowledged notification. Invalidate
    // the old retry timer by its generation, even when the 16-bit MID wraps.
    for(auto& o:observers){
        auto v=sensorValue(o.path);if(v==o.value)continue;
        o.value=v;o.id=uint16_t(++sequence);o.epoch=++subscriptionEpoch;
        resourceVersion=(resourceVersion+1)&0xffffffU;
        o.packet=coap::encode(coap::Con,69,o.id,o.key,"",v,resourceVersion);
        notifyObserver(o.epoch,0);
    }
}
void Peripherals::notifyObserver(uint32_t epoch,int retry){
    auto it=std::find_if(observers.begin(),observers.end(),[&](const Observer& o){return o.epoch==epoch;});
    if(it==observers.end()||it->packet.empty())return;
    if(retry>4){observers.erase(it);return;}
    if(retry)++repeatedMessages;
    send(it->peer,5683,it->port,it->packet);
    auto wait=coapWait(host.ip.v,it->id,retry);
    host.eng->scheduleFor(&io,wait,[this,epoch,retry]{notifyObserver(epoch,retry+1);});
}
void Peripherals::onCoap(const Datagram& d){
    auto m=coap::read(d.data.data(),d.data.size());
    if(!m)return;
    auto& p=*m;auto now=host.eng->now();
    if(kind==Kind::Sensor&&settings.enabled){
        if(p.type==coap::Ack||p.type==coap::Reset){
            if(p.code)return;
            for(auto it=observers.begin();it!=observers.end();++it){
                if(it->peer!=d.srcIp||it->port!=d.srcPort||it->id!=p.id||it->packet.empty())continue;
                if(p.type==coap::Reset)observers.erase(it);else it->packet.clear();
                return;
            }
            return;
        }
        if(!p.code||p.code>=64){
            if(p.type==coap::Con)send(d.srcIp,5683,d.srcPort,coap::encode(coap::Reset,0,p.id));
            return;
        }
        while(!exchanges.empty()&&exchanges.front().until<=now)exchanges.pop_front();
        for(auto& e:exchanges){
            if(e.peer!=d.srcIp||e.port!=d.srcPort||e.id!=p.id)continue;
            ++duplicateMessages;
            if(p.type==coap::Con&&!e.response.empty())send(d.srcIp,5683,d.srcPort,e.response);
            return;
        }
        uint8_t code=69;std::string out;
        std::optional<uint32_t> version;
        if(p.badOption||(p.observe&&(p.code!=1||*p.observe>1)))code=130; // Bad Option
        else if(p.path!="temperature"&&p.path!="lamp")code=132;
        else if(p.code==1){
            if(p.accept.value_or(0)!=0)code=134; // Not Acceptable
            else{
                out=sensorValue(p.path);
                if(p.observe){
                    auto it=std::find_if(observers.begin(),observers.end(),[&](const Observer& o){
                        return o.peer==d.srcIp&&o.port==d.srcPort&&o.key==p.token;
                    });
                    if(it!=observers.end())observers.erase(it);
                    if(*p.observe==0&&observers.size()<64){
                        Observer sub;sub.peer=d.srcIp;sub.port=d.srcPort;
                        sub.key=p.token;sub.path=p.path;sub.value=out;
                        observers.push_back(std::move(sub));
                        version=resourceVersion;
                    }
                }
            }
        }else if(p.path=="lamp"&&p.code==3){
            if(p.format.value_or(0)!=0)code=143; // Unsupported Content-Format
            else if(p.payload!="1"&&p.payload!="0")code=128;
            else{
                if(settings.lamp!=(p.payload=="1"))++revision;
                settings.lamp=p.payload=="1";code=68;
            }
        }else code=133;
        bool con=p.type==coap::Con;
        auto reply=coap::encode(con?coap::Ack:coap::Non,code,con?p.id:uint16_t(++sequence),p.token,"",out,version);
        send(d.srcIp,5683,d.srcPort,reply);
        if(exchanges.size()>=256)exchanges.pop_front();
        exchanges.push_back({d.srcIp,d.srcPort,p.id,now+247*SEC,con?std::move(reply):Bytes{}});
        ++total;message("CoAP · /"+p.path+" · запрос от "+d.srcIp.str()+".");
        if(code==68)updateSensors();
        return;
    }
    if(d.srcPort!=5683)return;
    const bool match=pending&&d.srcIp==coapPeer&&p.id==coapId;
    if(p.type==coap::Reset){
        if(match){
            if(observeAction>=0)following={};
            pending=0;message("CoAP · узел прервал обмен.");
        }
        return;
    }
    const bool ack=p.type==coap::Ack&&match&&p.token==coap::token(pending);
    const bool notification=p.type==coap::Con||p.type==coap::Non;
    bool subscribed=following.token&&d.srcIp==following.peer&&p.token==coap::token(following.token);
    if(notification){
        if(p.type==coap::Con)
            send(d.srcIp,49110,5683,coap::encode(subscribed&&!p.badOption?coap::Ack:coap::Reset,0,p.id));
        if(!subscribed||p.badOption)return;
    }else if(!ack||p.badOption)return;
    auto token=pending;
    if(ack)pending=0;
    if(ack&&observeAction==1){
        following={};message("CoAP · подписка завершена.");return;
    }
    if(p.code==69&&p.format.value_or(0)==0&&!p.payload.empty()&&p.payload.size()<=64){
        if(p.observe&&(notification||(ack&&observeAction==0))){
            if(!following.token){
                following.token=token;following.path=resourcePath;following.peer=coapPeer;
            }else if(notification&&!coap::newer(*p.observe,following.serial)&&now-following.updated<=128*SEC){
                ++duplicateMessages;return;
            }
            if(following.value!=p.payload)++following.changes;
            following.serial=*p.observe;following.value=p.payload;following.updated=now;
            host.eng->scheduleFor(&io,65*SEC,[this,id=following.token,now]{refreshSubscription(id,now);});
        }else if(notification||observeAction==0)following={};
        remoteValue=p.payload;
        message(std::string("CoAP · ")+(p.observe?"Observe":"2.05 Content")+" · "+remoteValue+
                (remoteValue.find('.')!=std::string::npos?" °C":remoteValue=="1"?" · лампа включена":" · лампа выключена"));
    }else if(p.code==68)message("CoAP · 2.04 Changed · датчик подтвердил изменение.");
    else{
        if(notification||observeAction>=0)following={};
        message("CoAP · узел отклонил запрос.");
    }
}
