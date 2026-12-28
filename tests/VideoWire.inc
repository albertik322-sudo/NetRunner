{
    using Bytes=Peripherals::Bytes;
    Engine engine;
    Host a,b;
    a.eng=b.eng=&engine;
    a.ip=Ipv4::bytes(10,12,11,101);b.ip=Ipv4::bytes(10,12,11,111);
    a.nic().mac=Mac{{2,1,2,3,1,1}};b.nic().mac=Mac{{2,1,2,3,2,2}};
    auto cable=net::connect(&a.nic(),&b.nic());
    Peripherals pc(a),camera(b,Peripherals::Kind::Camera);
    auto run=[&](Ns d=50*MS){EXPECT(engine.runUntil(engine.now()+d,600000));};
    EXPECT(b.udp.socks.count(5006)&&b.udp.socks[5006].dscp==32);
    auto send=b.udp.output;int packets=0;
    b.udp.output=[&](Ipv4 src,Ipv4 dst,const Bytes& wire){
        if(wire.size()>12&&rd16(wire.data()+2)==5004){
            ++packets;
            if(packets==6)return;
            if(packets==13)send(src,dst,wire);
            if(packets==16){engine.scheduleFor(&camera,50*MS,[=]{send(src,dst,wire);});return;}
        }
        send(src,dst,wire);
    };
    EXPECT(pc.request("watch",b.ip,"",60).empty());
    run(SEC);EXPECT(pc.video.established&&pc.video.frames==4&&pc.video.badFrames==1);
    EXPECT(pc.video.stats.duplicates==1&&pc.video.stats.missing()==1&&pc.video.stats.reordered==1);
    EXPECT(pc.request("pause",{}).empty());run(2*SEC);
    EXPECT(camera.video.paused&&pc.video.paused&&camera.video.sent==25&&packets==25);
    EXPECT(pc.request("resume",{}).empty());run(55*SEC);
    EXPECT(pc.video.active&&camera.video.active&&pc.video.frames==279);
    EXPECT(pc.video.stats.reportsIn>=5&&camera.video.stats.reportsIn>=5&&camera.video.stats.hasRtt);
    run(6*SEC);EXPECT(!pc.video.active&&!camera.video.active&&packets==1500&&pc.video.frames==299);
    EXPECT(pc.request("watch",b.ip).empty());run(SEC);EXPECT(pc.request("pause",{}).empty());run(61*SEC);
    EXPECT(!pc.video.active&&!camera.video.active);

    // Independent RTSP controller, with different negotiated client ports.
    std::string answer;
    auto ctrl=pc.io.connect(b.ip,554,[&](Stream& s,Stream::Event e){
        if(e==Stream::Data)answer+=std::exchange(s.input,{});
    });
    run();EXPECT(ctrl&&ctrl->ready);
    auto cmd=[&](unsigned seq,std::string operation,std::string extra,std::string status){
        auto path=operation=="SETUP"?"/live/track1":"/live";
        answer.clear();EXPECT(ctrl->write(operation+" rtsp://"+b.ip.str()+path+" RTSP/1.0\r\nCSeq: "+std::to_string(seq)+"\r\n"+extra+"\r\n"));
        run(10*MS);EXPECT(answer.find("RTSP/1.0 "+status)==0);
    };
    cmd(1,"SETUP","Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n","461");
    EXPECT(a.udp.bind(7200));EXPECT(a.udp.bind(7201));
    cmd(2,"SETUP","Transport: RTP/AVP;unicast;client_port=7200-7201\r\n","200");
    auto ticket=camera.video.session;
    cmd(2,"SETUP","Transport: RTP/AVP;unicast;client_port=7200-7201\r\n","200");
    EXPECT(ticket==camera.video.session&&!ticket.empty());
    cmd(3,"PLAY","Session: invalid\r\n","454");
    auto session="Session: "+ticket+"\r\n";
    cmd(4,"PAUSE",session,"455");cmd(5,"PLAY",session,"200");run(SEC);
    EXPECT(a.udp.socks[7200].inbox.size()==25);
    if(!a.udp.socks[7200].inbox.empty()){
        auto& payload=a.udp.socks[7200].inbox.front().data;
        EXPECT(answer.find("seq="+std::to_string(rd16(payload.data()+2))+";rtptime="+std::to_string(rd32(payload.data()+4)))!=std::string::npos);
    }
    cmd(6,"TEARDOWN",session,"200");EXPECT(!camera.video.active);
}
