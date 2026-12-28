// A slow radio carries an ordinary call plus short bursts in the same
// direction. Compare queueing, holding path length and offered load fixed.
{
    using phy::Access;
    auto busy=[](bool trust){
        Engine engine;Host a,b;
        a.eng=b.eng=&engine;
        a.ip=Ipv4::bytes(10,4,0,1);b.ip=Ipv4::bytes(10,4,0,2);
        a.nic().mac=Mac{{2,1,1,1,1,1}};b.nic().mac=Mac{{2,1,1,1,1,2}};
        auto link=net::connect(&a.nic(),&b.nic());
        link->air=std::make_shared<phy::AirMedium>();link->wifi.phyMbps=6;link->wifi.trustDscp=trust;
        Peripherals caller(a),callee(b,Peripherals::Kind::Phone);
        unsigned voice=0,signaling=0,errors=0;
        Ns delay=0,peak=0;
        link->observe=[&](const FrameSight& s){
            auto& wire=*s.frame;
            if(wire.size()<42||rd16(wire.data()+12)!=ETH_IPV4||wire.data()[23]!=PROTO_UDP)return;
            auto src=rd16(wire.data()+34);
            int dscp=wire.data()[15]>>2;
            if(src==5060){
                ++signaling;
                if(dscp!=40||s.access!=(trust?Access::Video:Access::Best))++errors;
            }
            if(src==4000&&!s.dir){
                if(dscp!=46||s.access!=(trust?Access::Voice:Access::Best))++errors;
                ++voice;delay+=s.queued;peak=std::max(peak,s.queued);
            }
        };
        EXPECT(caller.request("call",b.ip,"",10,40).empty());
        EXPECT(engine.runUntil(500*MS,10000)&&caller.phone.established);
        for(unsigned j=0;j<90;j++){
            for(unsigned k=0;k<32;k++){
                auto f=makeFrame(b.nic().mac,a.nic().mac,0x88b5,std::vector<uint8_t>(1480));
                a.sendFrame(engine,a.nic(),std::move(f));
            }
            EXPECT(engine.runUntil(engine.now()+90*MS,20000));
        }
        EXPECT(caller.phone.established&&callee.phone.established&&voice>400&&signaling>=3);
        EXPECT(!errors&&peak>0&&!a.nic().txDrops);
        auto mean=voice?delay/voice:0;
        std::cout<<"WMM trust="<<trust<<" audio packets="<<voice<<" mean_us="<<mean/US
                 <<" max_us="<<peak/US<<" late="<<callee.phone.stats.late<<"\n";
        return std::pair<Ns,uint64_t>{mean,callee.phone.stats.late};
    };
    const auto enabled=busy(true),shared=busy(false);
    EXPECT(enabled.first<6*MS&&shared.first>15*MS&&enabled.second<shared.second);
}
// A 20 ms stream, exact deadline and finite early edge. Wrap both RTP
// counters, and do not play a frame a second time after the gap.
{
    using media::Outcome;
    media::Session a,b;
    a.start(103,0,8000,60*MS);b.start(159,0,8000,60*MS);
    a.playout.start(a.buffer,false,true);b.playout.start(b.buffer,true,true);
    auto step=[&](uint32_t slot,Ns at){return a.receive(b.source,uint16_t(65534+slot),uint32_t(0xffffff60U+slot*160),at);};
    EXPECT(step(0,0)==Outcome::Fresh&&step(2,40*MS)==Outcome::Fresh);
    EXPECT(step(1,80*MS)==Outcome::Fresh&&a.reordered==1);
    EXPECT(a.playout.next==1&&a.playout.played==1);
    EXPECT(step(3,120*MS+1)==Outcome::Late&&a.late==1&&!a.missing());
    EXPECT(step(3,121*MS)==Outcome::Duplicate&&a.duplicates==1);
    EXPECT(step(5,125*MS)==Outcome::Fresh&&a.missing()==1);
    EXPECT(step(25,126*MS)==Outcome::Early&&a.playout.early==1);
    EXPECT(a.receive(b.source,24,1,128*MS)==Outcome::Invalid);
    a.playout.advance(165*MS);
    EXPECT(a.playout.played==4&&a.playout.missed==2&&a.playout.longest==2);
    auto packet=a.report(170*MS,NetworkClock::stamp(170*MS),"receiver",true);
    EXPECT(packet.size()>64);
    size_t off=packet.size()-64;
    auto* p=packet.data()+off;
    EXPECT(p[0]==128&&p[1]==207&&rd16(p+2)==13&&rd32(p+4)==a.source);
    EXPECT(rd32(p+8)==0x0e000007U&&rd32(p+12)==b.source&&rd32(p+16)==65534);
    EXPECT(rd32(p+20)==65534&&rd32(p+24)==65559&&rd32(p+28)==11141);
    EXPECT(rd32(p+32)==0&&rd32(p+36)==730144440U);
    EXPECT(rd32(p+40)==0x17400003U&&rd32(p+44)==b.source);
    EXPECT(rd16(p+48)==60&&rd16(p+50)==320&&rd16(p+52)==320&&rd16(p+54)==320);
    EXPECT(b.listen(packet.data(),packet.size(),180*MS,0)&&b.peerBuffer.valid);
    EXPECT(!b.peerBuffer.adaptive&&b.peerBuffer.nominal==60&&b.peerBuffer.maximum==320&&b.bye);
    auto parse=[&]{return media::bufferReport(packet.data(),packet.size(),b.source).valid;};
    EXPECT(parse()&&!media::bufferReport(packet.data(),packet.size(),a.source).valid);
    for(size_t n=0;n<56;++n)EXPECT(!media::bufferReport(p,n,b.source).valid);
    for(int flags:{0,128,192}){p[41]=uint8_t(flags);EXPECT(!parse());}
    p[41]=95;EXPECT(parse()); // reserved bits ignored
    p[8]=16;EXPECT(!parse());p[8]=14;
    p[15]^=1;EXPECT(!parse());p[15]^=1;
    p[11]=250;EXPECT(!parse());p[11]=7;
    p[43]=4;EXPECT(!parse());p[43]=3;
    EXPECT(!media::bufferReport(p,56-4,b.source).valid);
    auto empty=a.report(185*MS,0,"receiver");
    EXPECT(!media::bufferReport(empty.data(),empty.size(),b.source).valid);
}
// The same speech and network delay series feed a fixed and a variable
// receiver. Network loss and jitter cannot depend on the receiver mode.
{
    media::Session fixed,adaptive;
    for(auto* q:{&fixed,&adaptive}){
        q->start(9,0,8000,60*MS);q->playout.start(60*MS,q==&adaptive,true);
        for(unsigned i=0;i<500;++i){
            unsigned delay=i<50?0:i<250?96:i<300?96-(i-250)*96/50:0;
            auto at=(i*20+delay)*MS+MS;
            auto outcome=q->receive(10,uint16_t(i),i*160,at);
            EXPECT(outcome==media::Outcome::Fresh||outcome==media::Outcome::Late);
            if(i==235){
                auto packet=q->report(at,0,"phone");
                auto r=media::bufferReport(packet.data(),packet.size(),10);
                EXPECT(r.valid&&r.adaptive==(q==&adaptive));
                if(q==&adaptive)EXPECT(r.nominal==116&&r.low<60&&r.high==116);
            }
        }
        q->playout.advance(10031*MS);
        EXPECT(q->playout.missed==q->late&&!q->missing()&&!q->playout.early);
        EXPECT(q->playout.played+q->playout.missed==q->playout.next);
    }
    EXPECT(fixed.late>210&&adaptive.late<55&&adaptive.late>0&&fixed.jitter==adaptive.jitter);
    EXPECT(adaptive.playout.peak==116*MS&&adaptive.playout.delay<95*MS);
    EXPECT(fixed.playout.delay==60*MS);
    std::cout<<"96 ms delay step: fixed late="<<fixed.late<<" adaptive="<<adaptive.late
             <<" peak="<<adaptive.playout.peak/MS<<" end="<<adaptive.playout.delay/MS<<" ms\n";
}
// Out-of-order packets, sequence and timestamp wrap and a two-way RTCP clock.
{
    using media::Outcome;
    media::Session a,b;
    a.start(7,0,8000,60*MS);b.start(13,0,8000,60*MS);
    EXPECT(a.nextInterval()>=SEC&&a.nextInterval()<=3100*MS);
    auto step=[&](uint16_t seq,uint32_t stamp,Ns t){return a.receive(b.source,seq,stamp,t);};
    EXPECT(step(65534,0xffffff60,MS)==Outcome::Fresh);
    EXPECT(step(0,160,41*MS)==Outcome::Fresh&&a.missing()==1&&a.highest==65536);
    EXPECT(step(65535,0,42*MS)==Outcome::Fresh&&a.reordered==1&&a.missing()==0);
    EXPECT(step(65535,0,43*MS)==Outcome::Duplicate&&a.duplicates==1);
    EXPECT(std::abs(a.jitter-10.5)<1e-8);
    EXPECT(step(1,320,125*MS)==Outcome::Late&&a.late==1);
    EXPECT(step(3,640,127*MS)==Outcome::Fresh&&a.missing()==1);
    EXPECT(step(4800,800,128*MS)==Outcome::Invalid);
    EXPECT(a.receive(b.source+1,4,800,129*MS)==Outcome::Invalid&&a.invalid==2);
    a.sent=12;a.octets=1920;
    auto sr=a.report(2*SEC,NetworkClock::stamp(2*SEC),"alice");
    EXPECT(sr[0]==0x81&&sr[1]==200&&rd16(sr.data()+2)==12&&rd32(sr.data()+20)==12);
    EXPECT(rd32(sr.data()+36)==65539&&rd32(sr.data()+32)==0); // RTP report includes duplicates
    EXPECT(b.listen(sr.data(),sr.size(),2*SEC+10*MS,NetworkClock::stamp(2*SEC+10*MS)));
    EXPECT(b.peerPackets==12&&b.peerOctets==1920&&b.reported==65539);
    EXPECT(b.receive(a.source,91,9,2*SEC+12*MS)==Outcome::Fresh);
    EXPECT(b.receive(a.source,93,329,2*SEC+52*MS)==Outcome::Fresh);
    auto rr=b.report(4*SEC,NetworkClock::stamp(4*SEC),"bob",true);
    EXPECT(rr[0]==0x81&&rr[1]==201&&rr[12]==85);
    for(size_t n=0;n<32;n++)EXPECT(!a.listen(rr.data(),n,4*SEC,NetworkClock::stamp(4*SEC)));
    EXPECT(a.listen(rr.data(),rr.size(),4*SEC+13*MS,NetworkClock::stamp(4*SEC+13*MS)));
    EXPECT(a.hasRtt&&a.rtt>=22970*US&&a.rtt<=23030*US&&a.bye&&a.peerLoss==1&&a.peerFraction==85);
    auto bad=rr;bad[3]=90;
    EXPECT(!a.listen(bad.data(),bad.size(),0,0)&&a.reportsIn==1);
}
{
    using Bytes=Peripherals::Bytes;
    auto lab=[&](auto experiment){
        Engine engine;
        Host a,b;
        a.eng=b.eng=&engine;
        a.ip=Ipv4::bytes(10,12,11,101);b.ip=Ipv4::bytes(10,12,11,111);
        a.nic().mac=Mac{{2,1,2,3,1,1}};b.nic().mac=Mac{{2,1,2,3,2,2}};
        auto cable=net::connect(&a.nic(),&b.nic());
        Peripherals caller(a),callee(b,Peripherals::Kind::Phone);
        auto run=[&](Ns d=50*MS){EXPECT(engine.runUntil(engine.now()+d,250000));};
        experiment(caller,callee,run);
    };
    lab([&](Peripherals& a,Peripherals& b,auto run){
        auto send=b.host.udp.output;int audio=0;
        b.host.udp.output=[&](Ipv4 src,Ipv4 dst,const Bytes& wire){
            if(wire.size()==180&&rd16(wire.data()+2)==4000){
                ++audio;
                if(audio==6)return;
                if(audio==8){
                    a.host.eng->scheduleFor(&b,85*MS,[=]{send(src,dst,wire);});return;
                }
                if(audio==10)send(src,dst,wire);
            }
            send(src,dst,wire);
        };
        EXPECT(a.request("call",b.host.ip,"",10,60).empty());run(9500*MS);
        EXPECT(a.phone.established&&b.phone.established);
        auto& q=a.phone.stats;
        EXPECT(q.duplicates==1&&q.missing()==1&&q.late==1&&q.reordered==1);
        EXPECT(q.reportsIn>0&&q.reportsOut>0&&(q.hasRtt||b.phone.stats.hasRtt));
        EXPECT(!b.phone.stats.missing()&&!b.phone.stats.late&&!b.phone.stats.duplicates);
        EXPECT(q.playout.missed==2&&q.playout.longest==1&&q.playout.played>=450&&!b.phone.stats.playout.missed);
        EXPECT(q.peerBuffer.valid&&q.peerBuffer.nominal==60&&q.peerBuffer.maximum==320);
        EXPECT(b.phone.stats.peerBuffer.valid&&b.phone.stats.peerBuffer.nominal==60);
        EXPECT(a.request("end",{}).empty());run(SEC);EXPECT(!a.phone.peer.v&&!b.phone.peer.v);
    });
    lab([&](Peripherals& a,Peripherals& b,auto run){
        EXPECT(a.request("call",b.host.ip,"",6,60,true).empty());run(6200*MS);
        auto& pl=a.phone.stats.playout;
        auto& xr=b.phone.stats.peerBuffer;
        EXPECT(pl.adaptive&&pl.delay==20*MS&&xr.valid&&xr.adaptive&&xr.nominal<=60);
        EXPECT(pl.played>=290&&!pl.missed&&!pl.early&&a.phone.stats.peerBuffer.nominal==60);
        run(2*SEC);
        EXPECT(pl.played==a.phone.received&&!pl.missed&&pl.played==300);
        EXPECT(!a.phone.peer.v&&!b.phone.peer.v&&!a.phone.established&&!b.phone.established);
        EXPECT(a.request("call",b.host.ip,"",2,0).empty());run(2700*MS);
        EXPECT(!pl.adaptive&&!pl.delay&&pl.played==100&&!pl.missed);
    });
    lab([&](Peripherals& a,Peripherals& b,auto run){
        auto send=a.host.udp.output;int invite=0,ack=0,bye=0;
        a.host.udp.output=[&](Ipv4 src,Ipv4 dst,const Bytes& wire){
            if(wire.size()>12&&rd16(wire.data()+2)==5060){
                std::string msg(wire.begin()+8,wire.end());
                if(msg.rfind("INVITE ",0)==0&&!invite++)return;
                if(msg.rfind("ACK ",0)==0&&!ack++)return;
                if(msg.rfind("BYE ",0)==0&&!bye++)return;
            }
            send(src,dst,wire);
        };
        EXPECT(a.request("call",b.host.ip).empty());
        run(450*MS);EXPECT(!b.phone.peer.v);
        run(550*MS);EXPECT(a.phone.established&&!b.phone.established);
        run(500*MS);EXPECT(invite==2&&ack==2&&b.phone.established&&a.phone.retries==1&&b.phone.retries==1);
        EXPECT(a.request("end",{}).empty());run(40*MS);EXPECT(b.phone.established);
        run(600*MS);EXPECT(bye==2&&!b.phone.peer.v);
        run(40*SEC);EXPECT(bye==2&&ack==2);
    });
    lab([&](Peripherals& a,Peripherals& b,auto run){
        auto send=a.host.udp.output;int cancel=0,bye=0;
        a.host.udp.output=[&](Ipv4 src,Ipv4 dst,const Bytes& wire){
            if(wire.size()>12&&rd16(wire.data()+2)==5060){
                std::string msg(wire.begin()+8,wire.end());
                if(msg.rfind("CANCEL ",0)==0){
                    ++cancel;a.host.eng->scheduleFor(&b,350*MS,[=]{send(src,dst,wire);});return;
                }
                if(msg.rfind("BYE ",0)==0)++bye;
            }
            send(src,dst,wire);
        };
        EXPECT(a.request("call",b.host.ip).empty());EXPECT(a.request("end",{}).empty());
        run(2*SEC);
        EXPECT(cancel==1&&bye==1&&!b.phone.peer.v&&!a.phone.peer.v);
    });
    lab([&](Peripherals& a,Peripherals& b,auto run){
        b.settings.autoAnswer=false;
        EXPECT(a.request("call",b.host.ip).empty());run(SEC);
        EXPECT(b.phone.ringing);EXPECT(a.request("end",{}).empty());run(SEC);
        EXPECT(!a.phone.peer.v&&!b.phone.peer.v&&a.result.find("отменён")!=std::string::npos);
        int tries=0;std::vector<Ns> timing;
        a.host.udp.output=[&](Ipv4,Ipv4,const Bytes& wire){
            if(rd16(wire.data()+2)==5060){++tries;timing.push_back(a.host.eng->now());}
        };
        EXPECT(a.request("call",b.host.ip).empty());run(33*SEC);
        EXPECT(tries==7&&timing.at(5)-timing.at(4)==8*SEC&&timing.at(6)-timing.at(5)==16*SEC);
        EXPECT(!a.phone.peer.v&&a.result.find("INVITE")!=std::string::npos);
    });
}
