// Direct SIP/UDP dialogs, no registrar, microphone or OS networking.
// RFC 3261 / RFC 6026 transactions are kept after the visible call ends so
// that duplicates, late responses and retransmitted BYE can be answered.
namespace {
std::string sipUri(Ipv4 ip){return "sip:desk@"+ip.str();}
std::string voiceSdp(Ipv4 ip,uint32_t id,bool xr){
    auto local=ip.str();
    return "v=0\r\no=desk "+std::to_string(id)+" 1 IN IP4 "+local+"\r\ns=NetRunner\r\nc=IN IP4 "+local+
        "\r\nt=0 0\r\nm=audio 4000 RTP/AVP 0\r\na=rtpmap:0 PCMU/8000\r\na=ptime:20\r\na=sendrecv\r\n"+(xr?"a=rtcp-xr:de-jitter-buffer\r\n":"");
}
bool bufferMetric(const std::string& msg){
    auto start=msg.find("\r\n\r\n");if(start==std::string::npos)return false;
    auto audio=msg.find("\r\nm=audio ",start+2);if(audio==std::string::npos)return false;
    auto next=msg.find("\r\nm=",audio+2);
    auto attr=msg.find("\r\na=rtcp-xr:",audio);
    if(attr==std::string::npos||attr>=next)return false;
    attr+=12;
    std::istringstream blocks(msg.substr(attr,msg.find("\r\n",attr)-attr));
    std::string block;
    while(blocks>>block)if(block=="de-jitter-buffer")return true;
    return false;
}
uint16_t offeredAudio(const std::string& msg,Ipv4 peer){
    if(field(msg,"Content-Type")!="application/sdp")return 0;
    auto sep=msg.find("\r\n\r\n");if(sep==std::string::npos)return 0;
    auto body=msg.substr(sep+4);
    if(body.rfind("v=0\r\n",0)!=0||body.find("\r\nc=IN IP4 "+peer.str()+"\r\n")==std::string::npos||
       body.find("\r\na=inactive")!=std::string::npos||body.find("\r\na=sendonly")!=std::string::npos||
       body.find("\r\na=recvonly")!=std::string::npos)return 0;
    auto pos=body.find("\r\nm=audio ");if(pos==std::string::npos)return 0;
    pos+=10;
    std::istringstream mediaLine(body.substr(pos,body.find("\r\n",pos)-pos));
    unsigned port;std::string protocol,format;
    if(!(mediaLine>>port>>protocol)||!port||port>=65535||protocol!="RTP/AVP")return 0;
    if(body.find("\r\na=rtpmap:0 ")!=std::string::npos&&body.find("\r\na=rtpmap:0 PCMU/8000\r\n")==std::string::npos)return 0;
    while(mediaLine>>format)if(format=="0")return uint16_t(port);
    return 0;
}
std::string sipRequest(const Peripherals::Voice& v,std::string method,std::string body={},bool non2xx=false){
    bool bye=method=="BYE",cancel=method=="CANCEL";
    auto via=v.via;
    if(bye||(method=="ACK"&&!non2xx))via="SIP/2.0/UDP "+v.local.str()+":5060;branch=z9hG4bK"+std::to_string(v.epoch)+method;
    return method+" "+sipUri(v.peer)+" SIP/2.0\r\nVia: "+via+"\r\nMax-Forwards: 70\r\nFrom: "+
        (bye&&!v.caller?v.to:v.from)+"\r\nTo: "+(bye&&!v.caller?v.from:cancel?"<"+sipUri(v.peer)+">":v.to)+"\r\nCall-ID: "+v.id+
        "\r\nCSeq: "+(bye?"2 ":"1 ")+method+"\r\nContact: <"+sipUri(v.local)+">\r\n"+
        mediaBody(body,body.empty()?"":"application/sdp");
}
std::string sipReply(const std::string& msg,Ipv4 local,std::string code,std::string tag,const std::string& content={}){
    auto to=field(msg,"To");
    if(!tag.empty()&&to.find(";tag=")==std::string::npos)to+=";tag="+tag;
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
void Peripherals::sipSend(Ipv4 peer,const std::string& data,bool wait){
    send(peer,5060,5060,Bytes(data.begin(),data.end()));
    auto now=host.eng->now();
    while(!transactions.empty()&&(transactions.size()>=64||transactions.front().deadline<=now))transactions.pop_front();
    auto id=++transactionId;
    transactions.push_back({peer,field(data,"Call-ID"),field(data,"CSeq"),field(data,"Via"),data,id,
        now+32*SEC,data.rfind("SIP/2.0 ",0)==0,!wait});
    if(wait)sipRetry(id,500*MS);
}
void Peripherals::sipRetry(uint32_t serial,Ns delay){
    host.eng->scheduleFor(&io,delay,[this,serial,delay]{
        for(auto& t:transactions){
            if(t.serial!=serial||t.acked)continue;
            auto at=host.eng->now();
            if(t.deadline<=at){
                t.acked=true;
                if(t.reply&&t.dialog==phone.id&&phone.peer.v&&!phone.caller&&!phone.established){
                    finish(false);message("SIP · нет подтверждения ACK за 32 секунды.");
                }
                return;
            }
            send(t.peer,5060,5060,Bytes(t.wire.begin(),t.wire.end()));
            if(t.dialog==phone.id)++phone.retries;
            sipRetry(serial,std::min(t.deadline-at,std::min(4*SEC,delay*2)));return;
        }
    });
}
void Peripherals::invite(Ipv4 ip,unsigned seconds,Ns playout,bool adaptive){
    phone={};auto& v=phone;
    v.local=host.sourceFor(ip);v.peer=ip;v.caller=true;v.duration=seconds;v.playout=playout;v.adaptive=adaptive;
    v.epoch=++sequence;auto tag=std::to_string(v.epoch);
    v.id=tag+"@"+v.local.str();v.via="SIP/2.0/UDP "+v.local.str()+":5060;branch=z9hG4bK"+tag;
    v.from="<"+sipUri(v.local)+">;tag=out"+tag;v.to="<"+sipUri(ip)+">";
    v.invite=sipRequest(v,"INVITE",voiceSdp(v.local,v.epoch,true));
    send(ip,5060,5060,Bytes(v.invite.begin(),v.invite.end()));
    message("SIP · вызов "+ip.str()+"…");
    // T1=500 ms, timer A doubles until a provisional response. Timer B=64*T1.
    for(int ms:{500,1500,3500,7500,15500,31500})host.eng->scheduleFor(&io,ms*MS,[this,n=v.epoch]{
        if(phone.epoch==n&&phone.peer.v&&!phone.provisional&&!phone.established){
            send(phone.peer,5060,5060,Bytes(phone.invite.begin(),phone.invite.end()));++phone.retries;
        }
    });
    host.eng->scheduleFor(&io,32*SEC,[this,n=v.epoch]{
        if(phone.epoch==n&&phone.peer.v&&!phone.provisional&&!phone.established){
            finish(false);message("SIP · нет ответа на INVITE за 32 секунды. Проверьте UDP 5060.");
        }
    });
    host.eng->scheduleFor(&io,60*SEC,[this,n=v.epoch]{
        if(phone.epoch==n&&phone.peer.v&&!phone.established)finish(true);
    });
}
void Peripherals::accept(){
    auto& v=phone;
    if(!v.peer.v||v.caller||!v.ringing||v.established)return;
    v.accepted=sipReply(v.invite,v.local,"200 OK","in"+std::to_string(v.epoch),voiceSdp(v.local,v.epoch,v.xr));
    v.to=field(v.accepted,"To");
    sipSend(v.peer,v.accepted,true);
    v.ringing=false;
    message("SIP · ответ отправлен, ждём ACK.");
}
void Peripherals::finish(bool notify){
    auto& v=phone;
    if(!v.peer.v)return;
    if(v.established)sendReport(false,true);
    if(notify){
        if(v.established||(!v.caller&&!v.accepted.empty()))sipSend(v.peer,sipRequest(v,"BYE"),true);
        else if(v.caller){
            // A CANCEL may not precede the provisional response. A racing
            // 200 OK is acknowledged and followed by a BYE instead.
            if(v.cancelled)return;
            v.cancelled=true;
            if(v.provisional)sipSend(v.peer,sipRequest(v,"CANCEL"),true);
            message("SIP · отменяем вызов.");
            host.eng->scheduleFor(&io,32*SEC,[this,n=v.epoch]{if(phone.epoch==n&&!phone.established)finish(false);});
            return;
        }else sipSend(v.peer,sipReply(v.invite,v.local,"486 Busy Here","in"+std::to_string(v.epoch)),true);
    }
    message("SIP · сеанс завершён. Принято пакетов RTP "+std::to_string(v.received)+".");
    v.epoch=++sequence;v.established=v.ringing=false;v.peer={};v.accepted.clear();v.invite.clear();
    playAudio(v.epoch);
}
void Peripherals::onSip(const Datagram& d){
    if(d.srcPort!=5060||d.data.empty()||d.data.size()>1400)return;
    auto msg=text(d.data);auto request=first(msg);auto id=field(msg,"Call-ID");
    auto via=field(msg,"Via"),cseq=field(msg,"CSeq"),to=field(msg,"To"),from=field(msg,"From");
    auto split=msg.find("\r\n\r\n");
    if(id.empty()||id.size()>96||cseq.empty()||to.empty()||from.empty()||split==std::string::npos||
       via.find("branch=z9hG4bK")==std::string::npos||field(msg,"Content-Length")!=std::to_string(msg.size()-split-4))return;
    bool reply=request.rfind("SIP/2.0 ",0)==0;
    int status=0;
    if(reply){
        if(request.size()<11)return;
        auto code=std::from_chars(request.data()+8,request.data()+11,status);
        if(code.ec!=std::errc{}||code.ptr!=request.data()+11||status<100||status>=700)return;
    }else if(cseq.substr(cseq.find(' ')+1)!=request.substr(0,request.find(' ')))return;
    auto sendBack=[&](const std::string& data){send(d.srcIp,5060,5060,Bytes(data.begin(),data.end()));};
    auto& v=phone;
    for(auto& t:transactions){
        if(t.dialog!=id||d.srcIp!=t.peer||t.deadline<=host.eng->now())continue;
        if(!reply&&t.reply&&t.cseq==cseq&&t.branch==via){sendBack(t.wire);return;}
        if(!reply&&cseq=="1 ACK"&&t.reply&&t.cseq=="1 INVITE"&&to==field(t.wire,"To")&&
           from==field(t.wire,"From")&&(t.branch==via||t.wire.rfind("SIP/2.0 200 ",0)==0)){
            t.acked=true;break;
        }
        if(reply&&status>=200&&!t.reply){
            if(t.cseq=="1 ACK"&&cseq=="1 INVITE"&&to==field(t.wire,"To")&&from==field(t.wire,"From")){
                sendBack(t.wire);return;
            }
            if(t.cseq==cseq&&t.branch==via){t.acked=true;return;}
        }
    }
    if(!reply&&cseq=="1 INVITE"){
        auto refuse=[&](const std::string& code){sipSend(d.srcIp,sipReply(msg,d.dstIp,code,"refused"+std::to_string(++sequence)),true);};
        if(v.peer.v){
            if(!v.caller&&v.id==id&&v.peer==d.srcIp&&v.via==via)
                sendBack(v.accepted.empty()?sipReply(v.invite,v.local,"180 Ringing","in"+std::to_string(v.epoch)):v.accepted);
            else refuse("486 Busy Here");
            return;
        }
        if(field(msg,"Max-Forwards")=="0"){refuse("483 Too Many Hops");return;}
        auto port=offeredAudio(msg,d.srcIp);if(!port){refuse("488 Not Acceptable Here");return;}
        v={};v.epoch=++sequence;v.local=d.dstIp;v.peer=d.srcIp;v.id=id;v.invite=msg;v.via=via;
        v.from=from;v.to=to;v.ringing=true;v.mediaPort=port;v.duration=65;v.xr=bufferMetric(msg);
        sendBack(sipReply(msg,d.dstIp,"100 Trying",""));
        sendBack(sipReply(msg,d.dstIp,"180 Ringing","in"+std::to_string(v.epoch)));
        message("SIP · входящий вызов от "+d.srcIp.str()+".");
        if(settings.autoAnswer)host.eng->scheduleFor(&io,280*MS,[this,n=v.epoch]{if(phone.epoch==n)accept();});
        host.eng->scheduleFor(&io,60*SEC,[this,n=v.epoch]{if(phone.epoch==n&&phone.peer.v&&phone.ringing){
            sipSend(phone.peer,sipReply(phone.invite,phone.local,"480 Temporarily Unavailable","in"+std::to_string(n)),true);
            finish(false);
        }});
        return;
    }
    if(v.peer!=d.srcIp||v.id!=id){
        if(!reply&&(cseq=="2 BYE"||cseq=="1 CANCEL"))sipSend(d.srcIp,sipReply(msg,d.dstIp,"481 Call/Transaction Does Not Exist","unknown"));
        return;
    }
    if(!reply&&cseq=="1 CANCEL"&&!v.caller&&via==v.via){
        auto tag="in"+std::to_string(v.epoch);
        sipSend(d.srcIp,sipReply(msg,d.dstIp,"200 OK",tag));
        if(v.accepted.empty()){
            sipSend(d.srcIp,sipReply(v.invite,d.dstIp,"487 Request Terminated",tag),true);finish(false);
        }
        return;
    }
    if(!reply&&cseq=="2 BYE"&&to==(v.caller?v.from:v.to)&&from==(v.caller?v.to:v.from)){
        sipSend(d.srcIp,sipReply(msg,d.dstIp,"200 OK","end"));finish(false);return;
    }
    if(reply&&v.caller&&cseq=="1 INVITE"&&via==v.via&&from==v.from){
        if(status<200){
            if(v.established)return;
            if(v.cancelled&&!v.provisional)sipSend(v.peer,sipRequest(v,"CANCEL"),true);
            v.provisional=true;
            if(status==180&&!v.cancelled){v.ringing=true;message("SIP · у абонента звонит телефон.");}
            return;
        }
        if(to.find(";tag=")==std::string::npos||v.established)return;
        v.to=to;
        sipSend(d.srcIp,sipRequest(v,"ACK","",status>=300));
        if(status>=300){
            finish(false);
            message(status==487?"SIP · вызов отменён.":"Абонент отклонил вызов. "+request);return;
        }
        auto port=offeredAudio(msg,d.srcIp);
        if(!port||v.cancelled){
            sipSend(v.peer,sipRequest(v,"BYE"),true);finish(false);
            if(!port)message("SIP · в ответе нет подходящего канала PCMU.");
            return;
        }
        v.mediaPort=port;v.xr=bufferMetric(msg);
    }else if(reply||v.caller||cseq!="1 ACK"||v.accepted.empty()||to!=v.to||from!=v.from)return;
    if(v.established)return;
    v.ringing=false;v.established=true;v.started=host.eng->now();
    v.stats.start(v.epoch^v.local.v^uint32_t(v.started),v.started,8000,v.playout);
    v.stats.playout.start(v.playout,v.adaptive,v.xr);
    v.txSeq=v.stats.startSequence;reportTimer(false,v.epoch);
    message("SIP · соединение установлено. Идёт обмен RTP с тестовым тоном.");
    sendAudio(v.epoch);
}
void Peripherals::sendAudio(uint32_t epoch){
    auto& v=phone;
    if(!v.established||v.epoch!=epoch)return;
    if(v.sent>=v.duration*50){
        finish(true);return;
    }
    Bytes b{0x80,uint8_t(v.sent==0?0x80:0)};
    put16(b,v.txSeq++);put32(b,v.stats.origin+v.sent*160);put32(b,v.stats.source);
    for(int i=0;i<160;++i)b.push_back(pcmu(int(7200*std::sin((i+160*v.sent)*(v.caller?440.:660.)*6.28318530718/8000.))));
    send(v.peer,4000,v.mediaPort,b);++v.sent;++v.stats.sent;v.stats.octets+=160;
    host.eng->scheduleFor(&io,20*MS,[this,epoch]{sendAudio(epoch);});
}
void Peripherals::onAudio(const Datagram& d){
    auto& p=d.data;
    if(!phone.established||d.srcIp!=phone.peer||d.srcPort!=phone.mediaPort||p.size()!=172||p[0]!=0x80||(p[1]&127)!=0)return;
    auto& q=phone.stats;
    bool first=!q.unique;
    q.receive(rd32(p.data()+8),rd16(p.data()+2),rd32(p.data()+4),host.eng->now());
    phone.received=q.unique;
    if(first&&q.unique)playAudio(phone.epoch);
}
void Peripherals::playAudio(uint32_t epoch){
    auto& q=phone.stats.playout;
    if(phone.epoch!=epoch||!q.end||q.next>=media::Playout::limit)return;
    auto now=host.eng->now();
    if(!phone.established&&q.next>=q.end)return;
    q.advance(now);
    if((!phone.established&&q.next>=q.end)||q.next>=media::Playout::limit)return;
    host.eng->scheduleFor(&io,q.deadline-now+1,[this,epoch]{playAudio(epoch);});
}
