// RTSP/1.0, single unicast presentation. The RTP payload (RFC 4175) has
// 6 complete 48-pixel scanlines per packet, RGB, 8 bits per component.
namespace {
struct RtspConnection {
    unsigned seq=0;
    std::string last,answer;
};
std::string sessionName(const std::string& header){
    auto value=field(header,"Session");return value.substr(0,value.find(';'));
}
uint16_t rtspPort(const std::string& transport,const std::string& key){
    if(transport.rfind("RTP/AVP;",0)!=0||transport.find(";unicast")==std::string::npos||
       transport.find(";multicast")!=std::string::npos||transport.find(";destination=")!=std::string::npos)return 0;
    auto start=transport.find(";"+key+"=");if(start==std::string::npos)return 0;
    start+=key.size()+2;
    auto end=transport.find(';',start);
    auto pair=transport.substr(start,end-start);
    unsigned port=0;
    auto parsed=std::from_chars(pair.data(),pair.data()+pair.size(),port);
    if(parsed.ec!=std::errc{}||port<1024||port>=65535||(port&1)||
       pair!=std::to_string(port)+"-"+std::to_string(port+1))return 0;
    return uint16_t(port);
}
}
void Peripherals::serveCamera(Stream& s,Stream::Event e){
    auto& v=video;
    if(e==Stream::Ready){s.tag=std::make_shared<RtspConnection>();s.timeout=60*SEC;return;}
    if(e!=Stream::Data){
        if(v.control.lock().get()==&s)closeVideo(false);
        return;
    }
    auto session=std::static_pointer_cast<RtspConnection>(s.tag);
    std::string h,body;
    while(popMessage(s,h,body)){
        auto request=first(h);auto seq=field(h,"CSeq");unsigned id=0;
        auto parsed=std::from_chars(seq.data(),seq.data()+seq.size(),id);
        if(seq.empty()||!id||parsed.ec!=std::errc{}||parsed.ptr!=seq.data()+seq.size()){s.close(true);return;}
        auto url="rtsp://"+s.local.str()+"/live";
        if(id<=session->seq){
            if(id==session->seq&&session->last==h+body)s.write(session->answer);
            else s.write("RTSP/1.0 400 Bad Request\r\nCSeq: "+seq+"\r\n\r\n");
            continue;
        }
        session->seq=id;session->last=h+body;
        auto reply=[&](std::string code,std::string more="",std::string out=""){
            session->answer="RTSP/1.0 "+code+"\r\nCSeq: "+seq+"\r\n"+more+mediaBody(out,out.empty()?"":"application/sdp");
            s.write(session->answer);
        };
        if(request.rfind("OPTIONS ",0)==0)reply("200 OK","Public: OPTIONS, DESCRIBE, SETUP, PLAY, PAUSE, GET_PARAMETER, TEARDOWN\r\n");
        else if(request=="DESCRIBE "+url+" RTSP/1.0"){
            reply("200 OK","Content-Base: "+url+"/\r\n",
                  "v=0\r\no=camera 1 1 IN IP4 "+s.local.str()+"\r\ns=Test card\r\nc=IN IP4 "+s.local.str()+
                  "\r\nt=0 0\r\na=control:*\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 raw/90000\r\n"
                  "a=fmtp:96 sampling=RGB; width=48; height=30; depth=8; colorimetry=BT709-2\r\n"
                  "a=framerate:5\r\na=control:track1\r\n");
        }else if(request=="SETUP "+url+"/track1 RTSP/1.0"){
            if(v.active||!v.control.expired()){reply("453 Not Enough Bandwidth");continue;}
            auto transport=field(h,"Transport");
            auto port=rtspPort(transport,"client_port");if(!port){reply("461 Unsupported Transport");continue;}
            v={};v.generation=++sequence;v.session=std::to_string(310000+v.generation);
            v.peer=s.peer;v.mediaPort=port;v.control=s.shared_from_this();
            v.stats.start(s.local.v^v.generation^uint32_t(host.eng->now()),host.eng->now(),90000,100*MS);
            v.source=v.stats.source;
            reply("200 OK","Session: "+v.session+";timeout=60\r\nTransport: RTP/AVP;unicast;client_port="+
                std::to_string(port)+"-"+std::to_string(port+1)+";server_port=5006-5007\r\n");
        }else if(v.control.lock().get()!=&s||sessionName(h)!=v.session)reply("454 Session Not Found");
        else if(request=="PLAY "+url+" RTSP/1.0"){
            if(v.active&&!v.paused){reply("455 Method Not Valid in This State");continue;}
            reply("200 OK","Session: "+v.session+"\r\nRTP-Info: url="+url+"/track1;seq="+
                std::to_string(uint16_t(v.stats.startSequence+v.sent))+";rtptime="+std::to_string(v.stats.stampAt(host.eng->now()+20*MS))+"\r\n");
            if(!v.established){v.established=true;reportTimer(true,v.generation);}
            v.active=true;v.paused=false;message("RTSP · передача таблицы на "+s.peer.str()+".");
            host.eng->scheduleFor(&io,20*MS,[this,n=v.epoch=++sequence]{sendVideo(n);});
        }else if(request=="PAUSE "+url+" RTSP/1.0"){
            if(!v.active||v.paused){reply("455 Method Not Valid in This State");continue;}
            v.paused=true;v.epoch=++sequence;reply("200 OK","Session: "+v.session+"\r\n");
        }else if(request=="GET_PARAMETER "+url+" RTSP/1.0"){
            reply("200 OK","Session: "+v.session+"\r\n");
        }else if(request=="TEARDOWN "+url+" RTSP/1.0"){
            reply("200 OK","Session: "+v.session+"\r\n");s.close();
            closeVideo(false);return;
        }else reply("400 Bad Request");
    }
}
void Peripherals::videoCommand(const std::string& method){
    auto& v=video;
    auto s=v.control.lock();
    if(!s||s->finished)return;
    auto url="rtsp://"+v.peer.str()+"/live";
    v.action=method;v.waiting=true;
    std::string extra;
    if(method=="DESCRIBE")extra="Accept: application/sdp\r\n";
    else if(method=="SETUP"){
        url+="/track1";extra="Transport: RTP/AVP;unicast;client_port=5004-5005\r\n";
    }else if(!v.session.empty())extra="Session: "+v.session+"\r\n";
    s->write(method+" "+url+" RTSP/1.0\r\nCSeq: "+std::to_string(++v.cseq)+"\r\n"+extra+"\r\n");
}
void Peripherals::videoPlayback(){
    auto& v=video;
    v.resumed=host.eng->now();v.paused=false;
    if(!v.established){
        v.established=true;reportTimer(true,v.generation);
        host.eng->scheduleFor(&io,2*SEC,[this,rev=v.generation]{
            if(video.generation==rev&&video.active&&!video.paused&&!video.frames)
                message("Камера ответила, но нет целых кадров. Проверьте путь RTP на UDP 5004.");
        });
    }
    host.eng->scheduleFor(&io,v.remaining,[this,n=v.epoch=++sequence]{if(video.active&&video.epoch==n)closeVideo(true);});
}
bool Peripherals::watch(Ipv4 target,unsigned seconds){
    video={};auto& v=video;
    v.generation=++sequence;auto rev=v.generation;v.duration=seconds;v.remaining=seconds*SEC;
    auto conn=io.connect(target,554,[this,rev](Stream& s,Stream::Event e){
        if(video.generation!=rev){s.close();return;}
        if(e==Stream::Ready){s.timeout=60*SEC;videoCommand("OPTIONS");return;}
        if(e!=Stream::Data){
            if(video.active){closeVideo(false);message("RTSP · связь с камерой потеряна. Проверьте адрес и TCP 554.");}
            return;
        }
        auto& v=video;
        std::string h,body;
        while(popMessage(s,h,body)){
            if(!v.waiting||field(h,"CSeq")!=std::to_string(v.cseq))continue;
            v.waiting=false;
            if(first(h)!="RTSP/1.0 200 OK"){closeVideo(false);message("RTSP · камера ответила "+first(h));return;}
            if(!v.session.empty()&&sessionName(h)!=v.session){closeVideo(false);message("RTSP · изменился идентификатор сеанса.");return;}
            if(v.action=="OPTIONS")videoCommand("DESCRIBE");
            else if(v.action=="DESCRIBE"&&field(h,"Content-Type")=="application/sdp"&&
                    body.find("a=control:track1\r\n")!=std::string::npos&&body.find("a=rtpmap:96 raw/90000\r\n")!=std::string::npos){
                videoCommand("SETUP");
            }else if(v.action=="SETUP"&&!sessionName(h).empty()){
                auto transport=field(h,"Transport");
                v.mediaPort=rtspPort(transport,"server_port");
                if(!v.mediaPort||rtspPort(transport,"client_port")!=5004){
                    closeVideo(false);message("RTSP · не согласованы порты RTP.");return;
                }
                v.session=sessionName(h);
                v.stats.start(s.local.v^v.generation^uint32_t(host.eng->now()),host.eng->now(),90000,100*MS);
                videoCommand("PLAY");
            }else if(v.action=="PLAY"){
                message("RTSP · ждём кадры камеры на UDP 5004.");
                videoPlayback();
                if(v.remaining>45*SEC)host.eng->scheduleFor(&io,30*SEC,[this,rev,n=v.epoch]{
                    if(video.generation==rev&&video.epoch==n&&!video.waiting)videoCommand("GET_PARAMETER");
                });
            }else if(v.action=="PAUSE"){
                v.paused=true;v.epoch=++sequence;
                v.remaining-=std::min(v.remaining,host.eng->now()-v.resumed);
                message("RTSP · передача приостановлена. Камера ждёт до 60 секунд.");
            }else if(v.action!="GET_PARAMETER"){closeVideo(false);message("Неизвестный ответ RTSP.");return;}
        }
        if(s.finished&&v.active)closeVideo(false);
    });
    if(conn){v.control=conn;v.peer=target;v.active=true;message("RTSP · подключение к "+target.str()+"…");}
    return bool(conn);
}
void Peripherals::closeVideo(bool notify){
    auto& v=video;
    if(v.established)sendReport(true,true);
    if(auto s=v.control.lock()){
        if(notify&&!v.session.empty()&&kind!=Kind::Camera)videoCommand("TEARDOWN");
        else s->close(!s->ready);
    }
    if(v.active||!v.session.empty())message(kind==Kind::Camera?"Передача завершена.":"Просмотр завершён. Целых кадров "+std::to_string(v.frames)+".");
    v.active=v.established=v.paused=v.waiting=false;v.peer={};v.control.reset();v.session.clear();v.generation=++sequence;v.epoch=0;
}
void Peripherals::sendVideo(uint32_t rev){
    auto& v=video;
    if(v.epoch!=rev||!v.active||v.paused)return;
    static const std::array<std::array<uint8_t,3>,8> bars{{
        {{214,224,225}},{{238,201,81}},{{56,183,202}},{{67,183,118}},
        {{166,99,162}},{{203,83,56}},{{59,101,176}},{{33,47,63}}
    }};
    uint32_t frame=v.sent/5;
    for(int y=0;y<height;y+=6){
        Bytes b{0x80,uint8_t(96|(y+6==height?128:0))};
        auto extended=v.stats.startSequence+v.sent;
        put16(b,uint16_t(extended));put32(b,v.stats.stampAt(host.eng->now()));put32(b,v.source);
        put16(b,uint16_t(extended>>16));
        for(int j=0;j<6;++j){put16(b,width*3);put16(b,uint16_t(y+j));put16(b,uint16_t(j==5?0:0x8000));}
        for(int j=0;j<6;++j)for(int x=0;x<width;++x){
            int row=y+j;auto rgb=bars[x/6];
            if(row>=22)rgb=bars[7];
            if(row>=25&&row<27&&x<2+int(frame*3%45))rgb=bars[2];
            if(row>=8&&row<14&&std::abs(x-int(4+frame%40))<=2)rgb=bars[(x/6==7)?0:7];
            b.insert(b.end(),rgb.begin(),rgb.end());
        }
        send(v.peer,5006,v.mediaPort,b);++v.sent;++v.stats.sent;v.stats.octets+=uint32_t(b.size()-12);
    }
    host.eng->scheduleFor(&io,200*MS,[this,rev]{sendVideo(rev);});
}
void Peripherals::onVideo(const Datagram& d){
    auto& v=video;auto& b=d.data;
    if(!v.established||v.paused||v.peer!=d.srcIp||d.srcPort!=v.mediaPort||b.size()!=14+6*(6+width*3)||b[0]!=128||(b[1]&127)!=96)return;
    auto p=b.data();auto stamp=rd32(p+4);auto source=rd32(p+8);
    int line=rd16(p+16);
    if(line%6||line+6>height||bool(b[1]&128)!=(line+6==height)){++v.stats.invalid;return;}
    for(int j=0;j<6;++j){
        auto h=p+14+j*6;
        if(rd16(h)!=width*3||rd16(h+2)!=line+j||rd16(h+4)!=(j==5?0:0x8000)){++v.stats.invalid;return;}
    }
    auto outcome=v.stats.receive(source,rd16(p+2),stamp,host.eng->now());
    v.received=v.stats.unique;
    if(outcome!=media::Outcome::Fresh)return;
    if(!v.block.empty()&&stamp!=v.stamp&&(stamp-v.stamp)>0x7fffffffu)return;
    constexpr uint32_t complete=(1u<<height)-1;
    if(v.block.empty()||stamp!=v.stamp){
        if(v.rows&&v.rows!=complete)++v.badFrames;
        v.stamp=stamp;v.source=source;v.rows=0;v.block.resize(width*height*3);
    }
    if(v.rows==complete)return;
    std::copy_n(p+50,6*width*3,v.block.begin()+line*width*3);v.rows|=63u<<line;
    if(v.rows==complete){
        v.frame=v.block;++v.frames;
        if(v.frames==1)message("RTP · получен первый кадр. Идёт просмотр.");
    }
}
