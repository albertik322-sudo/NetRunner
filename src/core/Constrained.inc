// RFC 7252. Confirmable requests with token, piggybacked ACK response,
// one Uri-Path segment, text/plain payload. Both reads and writes are idempotent.
void Peripherals::coap(Ipv4 target,const std::string& path,const std::string& value){
    coapPeer=target;pending=coapToken=++sequence;coapId=uint16_t(sequence);
    remoteValue.clear();
    Bytes b{0x44,uint8_t(value.empty()?1:3)};
    put16(b,coapId);put32(b,coapToken);
    b.push_back(uint8_t(0xb0+path.size()));append(b,path);
    if(!value.empty()){b.push_back(0x10);b.push_back(0xff);append(b,value);}
    message("CoAP · "+std::string(value.empty()?"GET /":"PUT /")+path+" → "+target.str());
    retryCoap(pending,std::move(b),0);
}
void Peripherals::retryCoap(uint32_t token,Bytes payload,int retry){
    if(!pending||pending!=token)return;
    if(retry>4){pending=0;message("CoAP · нет подтверждения после повторных запросов.");return;}
    send(coapPeer,49110,5683,payload);
    auto wait=Ns(2000+token%1000)*MS*(1<<retry);
    host.eng->scheduleFor(&host,wait,[this,token,payload,retry]{retryCoap(token,payload,retry+1);});
}
void Peripherals::onCoap(const Datagram& d){
    auto& p=d.data;
    if(p.size()<8)return;
    auto id=rd16(p.data()+2);auto token=rd32(p.data()+4);
    if(kind==Kind::Sensor&&settings.enabled){
        if(p[0]!=0x44||p.size()<10||(p[8]>>4)!=11)return;
        size_t len=p[8]&15;if(len>12||p.size()<9+len)return;
        std::string path(p.begin()+9,p.begin()+9+len);
        auto val=p.begin()+9+len;
        if(val!=p.end()&&*val==0x10)++val;
        auto body=val!=p.end()&&*val==0xff?std::string(val+1,p.end()):"";
        uint8_t code=69;std::string out;
        if(path=="temperature"&&p[1]==1){
            auto t=settings.temperature;
            out=std::string(t<0?"-":"")+std::to_string(std::abs(t)/10)+"."+std::to_string(std::abs(t)%10);
        }else if(path=="lamp"&&p[1]==1)out=settings.lamp?"1":"0";
        else if(path=="lamp"&&p[1]==3&&(body=="1"||body=="0")){
            if(settings.lamp!=(body=="1"))++revision;
            settings.lamp=body=="1";code=68;
        }else code=(path=="temperature"||path=="lamp")?133:132;
        Bytes response{0x64,code};put16(response,id);put32(response,token);
        if(!out.empty()){response.push_back(0xc0);response.push_back(0xff);append(response,out);}
        send(d.srcIp,5683,d.srcPort,response);
        ++total;message("CoAP · /"+path+" · запрос от "+d.srcIp.str()+".");
    }else if(p[0]==0x64&&d.srcIp==coapPeer&&d.srcPort==5683&&id==coapId&&token==pending&&pending){
        pending=0;
        if(p[1]==69&&p.size()>10&&p[8]==0xc0&&p[9]==0xff){
            remoteValue=std::string(p.begin()+10,p.end());
            message("CoAP · 2.05 Content · "+remoteValue+(remoteValue.find('.')!=std::string::npos?" °C":remoteValue=="1"?" · лампа включена":" · лампа выключена"));
        }else if(p[1]==68)message("CoAP · 2.04 Changed · датчик подтвердил изменение.");
        else message("CoAP · сервер отклонил запрос.");
    }
}
