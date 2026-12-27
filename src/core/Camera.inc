// RTSP/1.0, single unicast presentation. The RTP payload (RFC 4175) has
// 6 complete 48-pixel scanlines per packet, RGB, 8 bits per component.
void Peripherals::serveCamera(Stream& s,Stream::Event e){
    auto& v=video;
    if(e!=Stream::Data){
        if(e!=Stream::Ready&&v.control.lock().get()==&s)closeVideo(false);
        return;
    }
    std::string h,body;
    while(popMessage(s,h,body)){
        auto request=first(h);auto seq=field(h,"CSeq");
        if(seq.empty()||seq.size()>10){s.close(true);return;}
        auto url="rtsp://"+s.local.str()+"/live";
        auto reply=[&](std::string code,std::string more="",std::string out=""){
            s.write("RTSP/1.0 "+code+"\r\nCSeq: "+seq+"\r\n"+more+mediaBody(out,out.empty()?"":"application/sdp"));
        };
        if(request.rfind("OPTIONS ",0)==0)reply("200 OK","Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN\r\n");
        else if(request=="DESCRIBE "+url+" RTSP/1.0"){
            reply("200 OK","Content-Base: "+url+"/\r\n",
                  "v=0\r\no=camera 1 1 IN IP4 "+s.local.str()+"\r\ns=Test card\r\nc=IN IP4 "+s.local.str()+
                  "\r\nt=0 0\r\na=control:*\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 raw/90000\r\n"
                  "a=fmtp:96 sampling=RGB; width=48; height=30; depth=8; colorimetry=BT709-2\r\n"
                  "a=framerate:5\r\na=control:track1\r\n");
        }else if(request=="SETUP "+url+"/track1 RTSP/1.0"){
            if(v.active||!v.control.expired()){reply("453 Not Enough Bandwidth");continue;}
            if(field(h,"Transport")!="RTP/AVP;unicast;client_port=5004-5005"){reply("461 Unsupported Transport");continue;}
            v.generation=++sequence;v.session=std::to_string(310000+v.generation);
            v.peer=s.peer;v.control=std::weak_ptr<Stream>{};
            v.source=s.local.v^0x66881102u;v.sent=0;
            v.control=s.shared_from_this();
            reply("200 OK","Session: "+v.session+"\r\nTransport: RTP/AVP;unicast;client_port=5004-5005;server_port=5006-5007\r\n");
        }else if(v.control.lock().get()!=&s||field(h,"Session")!=v.session)reply("454 Session Not Found");
        else if(request=="PLAY "+url+" RTSP/1.0"){
            if(v.active){reply("455 Method Not Valid in This State");continue;}
            reply("200 OK","Session: "+v.session+"\r\nRTP-Info: url="+url+"/track1;seq=1;rtptime=0\r\n");
            v.active=true;message("RTSP · передача таблицы на "+s.peer.str()+".");
            host.eng->scheduleFor(&host,20*MS,[this,n=v.generation]{sendVideo(n);});
        }else if(request=="TEARDOWN "+url+" RTSP/1.0"){
            reply("200 OK","Session: "+v.session+"\r\n");v.active=false;s.close();
            closeVideo(false);return;
        }else reply("400 Bad Request");
    }
}
bool Peripherals::watch(Ipv4 target){
    video={};auto& v=video;
    v.generation=++sequence;auto rev=v.generation;
    auto conn=io.connect(target,554,[this,rev](Stream& s,Stream::Event e){
        if(video.generation!=rev){s.close();return;}
        auto url="rtsp://"+s.peer.str()+"/live";
        if(e==Stream::Ready){s.write("DESCRIBE "+url+" RTSP/1.0\r\nCSeq: 1\r\nAccept: application/sdp\r\n\r\n");return;}
        if(e!=Stream::Data){
            if(video.active){closeVideo(false);message("RTSP · связь с камерой потеряна. Проверьте адрес и TCP 554.");}
            return;
        }
        std::string h,body;
        while(popMessage(s,h,body)){
            auto seq=field(h,"CSeq");
            if(first(h)!="RTSP/1.0 200 OK"){closeVideo(false);message("RTSP · камера ответила "+first(h));return;}
            if(seq=="1"&&body.find("a=control:track1")!=std::string::npos){
                s.write("SETUP "+url+"/track1 RTSP/1.0\r\nCSeq: 2\r\nTransport: RTP/AVP;unicast;client_port=5004-5005\r\n\r\n");
            }else if(seq=="2"&&!field(h,"Session").empty()){
                video.session=field(h,"Session");
                s.write("PLAY "+url+" RTSP/1.0\r\nCSeq: 3\r\nSession: "+video.session+"\r\n\r\n");
            }else if(seq=="3"){
                message("RTSP · ждём кадры камеры на UDP 5004.");
                host.eng->scheduleFor(&host,2*SEC,[this,rev]{
                    if(video.generation==rev&&video.active&&!video.frames)message("Камера ответила, но нет целых кадров. Проверьте путь RTP на UDP 5004.");
                });
                host.eng->scheduleFor(&host,8*SEC,[this,rev]{if(video.generation==rev)closeVideo(true);});
            }else if(seq=="4"){s.close();return;}
            else {s.close(true);video.active=false;message("Неизвестный ответ RTSP.");return;}
        }
    });
    if(conn){v.control=conn;v.peer=target;v.active=true;message("RTSP · подключение к "+target.str()+"…");}
    return bool(conn);
}
void Peripherals::closeVideo(bool notify){
    auto& v=video;
    if(auto s=v.control.lock()){
        if(notify&&!v.session.empty()&&kind!=Kind::Camera){
            s->write("TEARDOWN rtsp://"+v.peer.str()+"/live RTSP/1.0\r\nCSeq: 4\r\nSession: "+v.session+"\r\n\r\n");
        }else s->close(!s->ready);
    }
    if(v.active||!v.session.empty())message(kind==Kind::Camera?"Передача завершена.":"Просмотр завершён. Целых кадров "+std::to_string(v.frames)+".");
    v.active=false;v.peer={};v.control.reset();v.session.clear();v.generation=++sequence;
}
void Peripherals::sendVideo(uint32_t rev){
    auto& v=video;
    if(v.generation!=rev||!v.active)return;
    if(v.sent>=225){closeVideo(false);return;} // a missing TEARDOWN cannot leak a periodic event
    static const std::array<std::array<uint8_t,3>,8> bars{{
        {{214,224,225}},{{238,201,81}},{{56,183,202}},{{67,183,118}},
        {{166,99,162}},{{203,83,56}},{{59,101,176}},{{33,47,63}}
    }};
    uint32_t frame=v.sent/5;
    for(int y=0;y<height;y+=6){
        Bytes b{0x80,uint8_t(96|(y+6==height?128:0))};
        put16(b,uint16_t(v.sent+1));put32(b,frame*18000);put32(b,v.source);
        put16(b,0);
        for(int j=0;j<6;++j){put16(b,width*3);put16(b,uint16_t(y+j));put16(b,uint16_t(j==5?0:0x8000));}
        for(int j=0;j<6;++j)for(int x=0;x<width;++x){
            int row=y+j;auto rgb=bars[x/6];
            if(row>=22)rgb=bars[7];
            if(row>=25&&row<27&&x<2+int(frame*3%45))rgb=bars[2];
            if(row>=8&&row<14&&std::abs(x-int(4+frame%40))<=2)rgb=bars[(x/6==7)?0:7];
            b.insert(b.end(),rgb.begin(),rgb.end());
        }
        send(v.peer,5006,5004,b);++v.sent;
    }
    host.eng->scheduleFor(&host,200*MS,[this,rev]{sendVideo(rev);});
}
void Peripherals::onVideo(const Datagram& d){
    auto& v=video;auto& b=d.data;
    if(!v.active||v.peer!=d.srcIp||d.srcPort!=5006||b.size()!=14+6*(6+width*3)||b[0]!=128||(b[1]&127)!=96)return;
    auto p=b.data();auto stamp=rd32(p+4);auto source=rd32(p+8);
    if(v.received&&(stamp<v.stamp||source!=v.source))return;
    if(!v.received||stamp!=v.stamp){v.stamp=stamp;v.source=source;v.rows=0;v.block.resize(width*height*3);}
    if(v.rows==((1u<<height)-1))return;
    for(int j=0;j<6;++j){
        auto h=p+14+j*6;
        int line=rd16(h+2);
        if(rd16(h)!=width*3||line>=height||rd16(h+4)!=(j==5?0:0x8000))return;
        std::copy_n(p+50+j*width*3,width*3,v.block.begin()+line*width*3);v.rows|=1u<<line;
    }
    ++v.received;
    if(v.rows==((1u<<height)-1)){
        v.frame=v.block;++v.frames;
        if(v.frames==1)message("RTP · получен первый кадр. Идёт просмотр.");
    }
}
