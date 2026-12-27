// Classroom direct SIP/UDP dialog RFC 3261. No registrar, proxy or microphone.
// The two directions carry independent 8 kHz, 20 ms G.711 test tones (RTP PT 0).
namespace {
std::string sipUri(Ipv4 ip){return "sip:desk@"+ip.str();}
std::string voiceSdp(Ipv4 ip,uint32_t id){
    auto local=ip.str();
    return "v=0\r\no=desk "+std::to_string(id)+" 1 IN IP4 "+local+"\r\ns=NetRunner\r\nc=IN IP4 "+local+
        "\r\nt=0 0\r\nm=audio 4000 RTP/AVP 0\r\na=rtpmap:0 PCMU/8000\r\na=sendrecv\r\n";
}
std::string sipRequest(const Peripherals::Voice& v,std::string method,std::string body={}){
    bool bye=method=="BYE",cancel=method=="CANCEL";
    auto via=v.via;
    if(bye||method=="ACK")via="SIP/2.0/UDP "+v.local.str()+":5060;branch=z9hG4bK"+std::to_string(v.epoch)+method;
    return method+" "+sipUri(v.peer)+" SIP/2.0\r\nVia: "+via+"\r\nMax-Forwards: 70\r\nFrom: "+
        (bye&&!v.caller?v.to:v.from)+"\r\nTo: "+(bye&&!v.caller?v.from:cancel?"<"+sipUri(v.peer)+">":v.to)+"\r\nCall-ID: "+v.id+
        "\r\nCSeq: "+(bye?"2 ":"1 ")+method+"\r\nContact: <"+sipUri(v.local)+">\r\n"+
        mediaBody(body,body.empty()?"":"application/sdp");
}
std::string sipReply(const std::string& msg,Ipv4 local,std::string code,std::string tag,const std::string& content={}){
    auto to=field(msg,"To");
    if(to.find(";tag=")==std::string::npos)to+=";tag="+tag;
    return "SIP/2.0 "+code+"\r\nVia: "+field(msg,"Via")+"\r\nFrom: "+field(msg,"From")+
        "\r\nTo: "+to+"\r\nCall-ID: "+field(msg,"Call-ID")+"\r\nCSeq: "+field(msg,"CSeq")+
        "\r\nContact: <"+sipUri(local)+">\r\n"+mediaBody(content,content.empty()?"":"application/sdp");
}
uint8_t pcmu(int value){
    int sign=value<0?0x80:0;
    int x=std::min(32635,std::abs(value))+132;
    int exp=0;for(int y=x>>8;y;y>>=1)++exp;
    return uint8_t(~(sign|exp<<4|((x>>(exp+3))&15)));
}
}
void Peripherals::invite(Ipv4 ip){
    phone={};auto& v=phone;
    v.local=host.sourceFor(ip);v.peer=ip;v.caller=true;
    v.epoch=++sequence;auto tag=std::to_string(v.epoch);
    v.id=tag+"@"+v.local.str();v.via="SIP/2.0/UDP "+v.local.str()+":5060;branch=z9hG4bK"+tag;
    v.from="<"+sipUri(v.local)+">;tag=out"+tag;v.to="<"+sipUri(ip)+">";
    v.invite=sipRequest(v,"INVITE",voiceSdp(v.local,v.epoch));
    send(ip,5060,5060,Bytes(v.invite.begin(),v.invite.end()));
    message("SIP · вызов "+ip.str()+"…");
    for(int ms:{500,1500,3500,7500,11500,15500,19500})host.eng->scheduleFor(&host,ms*MS,[this,n=v.epoch]{
        if(phone.epoch==n&&phone.peer.v&&!phone.ringing&&!phone.established)
            send(phone.peer,5060,5060,Bytes(phone.invite.begin(),phone.invite.end()));
    });
    host.eng->scheduleFor(&host,24*SEC,[this,n=v.epoch]{
        if(phone.epoch==n&&phone.peer.v&&!phone.established){finish(true);message("SIP · абонент не ответил.");}
    });
}
void Peripherals::accept(){
    auto& v=phone;
    if(!v.peer.v||v.caller||!v.ringing||v.established)return;
    v.accepted=sipReply(v.invite,v.local,"200 OK","in"+std::to_string(v.epoch),voiceSdp(v.local,v.epoch));
    v.to=field(v.accepted,"To");
    send(v.peer,5060,5060,Bytes(v.accepted.begin(),v.accepted.end()));
    v.ringing=false;
    message("SIP · ответ отправлен, ждём ACK.");
    for(int ms:{500,1500,3500,7500})host.eng->scheduleFor(&host,MS*ms,[this,n=v.epoch]{
        if(phone.epoch==n&&!phone.established&&phone.peer.v)
            send(phone.peer,5060,5060,Bytes(phone.accepted.begin(),phone.accepted.end()));
    });
}
void Peripherals::finish(bool notify){
    auto& v=phone;
    if(!v.peer.v)return;
    if(notify){
        auto end=v.established?sipRequest(v,"BYE"):v.caller?sipRequest(v,"CANCEL"):
            sipReply(v.invite,v.local,"486 Busy Here","in"+std::to_string(v.epoch));
        send(v.peer,5060,5060,Bytes(end.begin(),end.end()));
    }
    message("SIP · сеанс завершён. Принято пакетов RTP "+std::to_string(v.received)+".");
    v.epoch=++sequence;v.established=v.ringing=false;v.peer={};v.accepted.clear();v.invite.clear();
}
void Peripherals::onSip(const Datagram& d){
    if(d.srcPort!=5060||d.data.empty()||d.data.size()>1400)return;
    auto msg=text(d.data);auto request=first(msg);auto id=field(msg,"Call-ID");
    if(id.empty()||id.size()>96||field(msg,"CSeq").empty())return;
    auto sendBack=[&](std::string reply){send(d.srcIp,5060,5060,Bytes(reply.begin(),reply.end()));};
    auto& v=phone;
    if(request.rfind("INVITE ",0)==0&&field(msg,"CSeq")=="1 INVITE"){
        if(v.peer.v){
            if(!v.caller&&v.id==id&&v.peer==d.srcIp)
                sendBack(v.accepted.empty()?sipReply(v.invite,v.local,"180 Ringing","in"+std::to_string(v.epoch)):v.accepted);
            else sendBack(sipReply(msg,d.dstIp,"486 Busy Here","busy"));
            return;
        }
        if(msg.find("m=audio 4000 RTP/AVP 0")==std::string::npos){sendBack(sipReply(msg,d.dstIp,"488 Not Acceptable Here","codec"));return;}
        v={};v.epoch=++sequence;v.local=d.dstIp;v.peer=d.srcIp;v.id=id;v.invite=msg;
        v.from=field(msg,"From");v.to=field(msg,"To");v.ringing=true;
        sendBack(sipReply(msg,d.dstIp,"180 Ringing","in"+std::to_string(v.epoch)));
        message("SIP · входящий вызов от "+d.srcIp.str()+".");
        if(settings.autoAnswer)host.eng->scheduleFor(&host,280*MS,[this,n=v.epoch]{if(phone.epoch==n)accept();});
        host.eng->scheduleFor(&host,25*SEC,[this,n=v.epoch]{if(phone.epoch==n&&phone.peer.v&&!phone.established)finish(true);});
        return;
    }
    if(v.peer!=d.srcIp||v.id!=id)return;
    if(request.rfind("BYE ",0)==0||request.rfind("CANCEL ",0)==0){
        sendBack(sipReply(msg,d.dstIp,"200 OK","end"));
        if(request.rfind("CANCEL ",0)==0&&!v.established)sendBack(sipReply(v.invite,d.dstIp,"487 Request Terminated","end"));
        finish(false);return;
    }
    if(v.caller&&request.rfind("SIP/2.0 180",0)==0){
        if(!v.established){v.ringing=true;message("SIP · у абонента звонит телефон.");}
        return;
    }
    if(v.caller&&request.rfind("SIP/2.0 200",0)==0&&field(msg,"CSeq")=="1 INVITE"){
        v.to=field(msg,"To");sendBack(sipRequest(v,"ACK"));
    }else if(!v.caller&&request.rfind("ACK ",0)==0&&!v.accepted.empty()){
        // ACK completes the callee's side of the dialog.
    }else{
        if(v.caller&&request.rfind("SIP/2.0 ",0)==0&&request.size()>8&&request[8]>='4'){
            v.to=field(msg,"To");sendBack(sipRequest(v,"ACK"));finish(false);message("Абонент отклонил вызов. "+request);
        }
        return;
    }
    if(v.established)return;
    v.ringing=false;v.established=true;v.started=host.eng->now();v.txSeq=uint16_t(v.epoch*17);
    message("SIP · соединение установлено. Идёт обмен RTP с тестовым тоном.");
    sendAudio(v.epoch);
}
void Peripherals::sendAudio(uint32_t epoch){
    auto& v=phone;
    if(!v.established||v.epoch!=epoch)return;
    if(v.sent>=400){
        if(v.caller)finish(true);
        else host.eng->scheduleFor(&host,SEC,[this,epoch]{if(phone.epoch==epoch)finish(false);});
        return;
    }
    Bytes b{0x80,uint8_t(v.sent==0?0x80:0)};
    put16(b,v.txSeq++);put32(b,v.sent*160);put32(b,v.local.v^0x7d1b3201);
    for(int i=0;i<160;++i)b.push_back(pcmu(int(7200*std::sin((i+160*v.sent)*(v.caller?440.:660.)*6.28318530718/8000.))));
    send(v.peer,4000,4000,b);++v.sent;
    host.eng->scheduleFor(&host,20*MS,[this,epoch]{sendAudio(epoch);});
}
void Peripherals::onAudio(const Datagram& d){
    auto& p=d.data;
    if(!phone.established||d.srcIp!=phone.peer||d.srcPort!=4000||p.size()!=172||p[0]!=0x80||(p[1]&127)!=0)return;
    ++phone.received;
}
