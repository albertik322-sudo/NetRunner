#include "Cli.h"
#include <iostream>

using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
struct Lab {
    Engine engine;
    Host a,b{Node::Kind::Server};
    std::unique_ptr<Link> cable;
    Lab(){
        a.eng=b.eng=&engine;
        a.ip=Ipv4::bytes(10,82,3,111);b.ip=Ipv4::bytes(10,82,3,5);
        a.nic().mac=Mac{{2,1,2,3,1,1}};b.nic().mac=Mac{{2,1,2,3,2,2}};
        cable=connect(&a.nic(),&b.nic());
        a.wireStacks();b.wireStacks();
    }
    void run(Ns d){EXPECT(engine.runUntil(engine.now()+d,250000));}
    void lease(){
        a.ip=Ipv4();
        b.dhcpServerOn=true;
        auto& server=b.dhcpServer;
        server.leaseTime=80*SEC;server.serverIp=b.ip;
        server.poolStart=Ipv4::bytes(10,82,3,40);
        server.poolEnd=Ipv4::bytes(10,82,3,55);
        server.mask=Ipv4(0xffffff00);server.prefixLen=24;server.dns=b.ip;
        a.dhcpStart();run(8*SEC);
        EXPECT(a.dhcpClient.state==DhcpClient::State::Bound);
        EXPECT(a.ip==server.poolStart);
    }
};
static void idleAndDhcp(){
    {
        Lab l;l.a.ip={};l.a.dhcpStart();l.run(31*SEC);
        EXPECT(!l.a.ip.v&&l.a.dhcpClient.attempts==4);
        auto& pool=l.b.dhcpServer;pool.serverIp=l.b.ip;pool.poolStart=Ipv4::bytes(10,82,3,121);
        pool.poolEnd=Ipv4::bytes(10,82,3,124);pool.mask=Ipv4(maskBits(24));pool.prefixLen=24;
        l.b.dhcpServerOn=true;l.run(l.a.dhcpClient.retryAt-l.engine.now()+8*SEC);EXPECT(l.a.ip==pool.poolStart);
    }
    {
        Engine e;
        std::vector<std::unique_ptr<Host>> machines;
        for(int i=0;i<1200;++i){
            auto& host=machines.emplace_back(std::make_unique<Host>());
            host->eng=&e;host->wireStacks();
        }
        EXPECT(!e.pending());EXPECT(e.runUntil(10*3600*SEC,1));EXPECT(e.steps()==0);
    }
    {
        Lab l;l.lease();auto old=l.a.dhcpClient.leaseExpiry;
        auto expected=l.a.ip;l.run(l.a.dhcpClient.t1-l.engine.now()+100*MS);
        EXPECT(l.a.dhcpClient.state==DhcpClient::State::Bound);
        EXPECT(l.a.ip==expected);EXPECT(l.a.dhcpClient.leaseExpiry>old);
        EXPECT(l.a.dnsServerAddr==l.b.ip);
        l.b.dhcpServerOn=false;
        l.run(l.a.dhcpClient.t1-l.engine.now()+100*MS);EXPECT(l.a.dhcpClient.state==DhcpClient::State::Renewing);
        l.run(l.a.dhcpClient.t2-l.engine.now()+100*MS);EXPECT(l.a.dhcpClient.state==DhcpClient::State::Rebinding);
        EXPECT(l.a.ip==expected);
        l.run(l.a.dhcpClient.leaseExpiry-l.engine.now()+100*MS);EXPECT(l.a.ip.isZero()&&l.a.dnsServerAddr.isZero());
        EXPECT(l.a.dhcpClient.state==DhcpClient::State::Selecting);
        l.b.dhcpServerOn=true;l.run(l.a.dhcpClient.retryAt-l.engine.now()+8*SEC);
        EXPECT(l.a.ip==expected&&l.a.dhcpClient.state==DhcpClient::State::Bound);
    }
    {
        Lab l;l.lease();l.b.dhcpServerOn=false;
        l.run(l.a.dhcpClient.t2-l.engine.now()-500*MS);
        EXPECT(l.a.dhcpClient.state==DhcpClient::State::Renewing);
        l.b.dhcpServerOn=true;l.run(600*MS);
        EXPECT(l.a.dhcpClient.state==DhcpClient::State::Bound);
        EXPECT(l.a.dhcpClient.leaseExpiry>l.engine.now()+79*SEC);
    }
}
static void largeHttp(){
    Lab l;
    l.a.nic().speed=l.b.nic().speed=256000;
    auto& page=l.b.httpServer.pages["/large"];
    for(int i=0;i<32000;++i)page+=char('a'+i%23);
    l.b.httpServerOn=true;
    int success=0,called=0;
    HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/large",[&](bool ok,const std::string& response){
        ++called;
        auto pos=response.find("\r\n\r\n");
        if(ok&&pos!=std::string::npos&&response.substr(pos+4)==page)++success;
    });
    l.run(9*SEC);EXPECT(success==1&&called==1);
    l.run(120*SEC);
    EXPECT(l.a.tcp.conns.empty());EXPECT(l.b.tcp.conns.empty());
    EXPECT(l.b.httpServer.conns.empty());EXPECT(!l.engine.pending());
}
static void webSessions(){
    Lab l;l.b.httpServerOn=true;
    int received=0;
    for(int i=0;i<180;++i){
        HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/",[&](bool ok,const std::string& response){
            if(ok&&response.find("200 OK")!=std::string::npos)++received;
        });
        l.run(400*MS);
    }
    EXPECT(received==180);EXPECT(l.a.tcp.callbacks.empty());
    EXPECT(l.a.tcp.conns.size()<18);
    EXPECT(l.b.tcp.conns.size()<170);
    l.run(90*SEC);
    EXPECT(l.a.tcp.conns.empty());EXPECT(l.b.tcp.conns.empty());
    EXPECT(!l.engine.pending());
    l.b.httpServerOn=false;l.b.tcp.unlisten(80);
    int refused=0;
    HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/",[&](bool ok,const std::string&){refused+=!ok;});
    l.run(10*SEC);EXPECT(refused==1);EXPECT(l.a.tcp.conns.empty());
}
static void closeInFlight(){
    Lab l;
    l.b.tcp.cfg.rxWindow=4096;
    EXPECT(l.b.tcp.listen(4455));
    auto source=l.a.tcp.connect(l.a.ip,l.b.ip,4455);
    l.run(10*MS);
    auto dest=l.b.tcp.accept(4455);EXPECT(dest);if(!dest)return;
    std::vector<uint8_t> data(196608);
    for(size_t i=0;i<data.size();++i)data[i]=uint8_t(i*17);
    EXPECT(l.a.tcp.send(source,data.data(),data.size()));
    l.a.tcp.closeConn(source);
    EXPECT(!l.a.tcp.send(source,data.data(),10));
    l.run(2*SEC);
    EXPECT(l.b.tcp.conns.at(*dest).recvBuf.size()==4096);
    std::vector<uint8_t> result;
    bool closed=false;
    for(int i=0;i<300&&!closed;++i){
        auto part=l.b.tcp.recv(*dest,1024);
        result.insert(result.end(),part.begin(),part.end());
        if(result.size()==data.size()&&l.b.tcp.conns.at(*dest).state==TcpState::CloseWait)closed=true;
        l.run(5*MS);
    }
    EXPECT(data==result);EXPECT(closed);
    l.b.tcp.closeConn(*dest);l.run(90*SEC);
    EXPECT(l.a.tcp.conns.empty());EXPECT(l.b.tcp.conns.empty());EXPECT(!l.engine.pending());
}
// Use production timers and serialized segments, with a precise link schedule.
// There is no real socket, OS clock or random packet loss in this test.
static void recovery(bool negotiate,bool cubic){
    // Fixed 1460-byte vectors model a peer without timestamp options.
    Lab lab;lab.b.tcp.cfg.timestamps=false;auto& a=lab.a.tcp;auto& b=lab.b.tcp;auto& e=lab.engine;
    a.cfg.cubic=cubic;b.cfg.sack=negotiate;EXPECT(b.listen(5500));
    int ordinal=0;uint32_t base=0;int blocks=0;std::vector<uint32_t> retries;
    a.output=[&](Ipv4 dst,Ipv4 src,const auto& bytes,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        auto h=TcpHdr::parse(bytes.data(),bytes.size());EXPECT(h);
        EXPECT(tcpChecksum(src,dst,bytes.data(),bytes.size())==0);
        if(h->flags&TCP_SYN){EXPECT(h->mssOption()==1460&&h->sackPermitted());base=h->seq+1;}
        if(bytes.size()>h->headerLen()){
            ++ordinal;
            if(ordinal==2||ordinal==5)return;
            if(ordinal>10)retries.push_back(h->seq-base);
        }
        e.schedule(5*MS,[&,src,dst,bytes,code]{EXPECT(b.input(src,dst,bytes.data(),bytes.size(),code));});
    };
    b.output=[&](Ipv4 dst,Ipv4 src,const auto& bytes,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        auto h=TcpHdr::parse(bytes.data(),bytes.size());EXPECT(h);
        if(h->flags&TCP_SYN)EXPECT(h->sackPermitted()==negotiate);
        blocks=std::max(blocks,int(h->sacks().size()));
        e.schedule(5*MS,[&,src,dst,bytes,code]{EXPECT(a.input(src,dst,bytes.data(),bytes.size(),code));});
    };
    auto tx=a.connect(lab.a.ip,lab.b.ip,5500);lab.run(20*MS);
    auto rx=b.accept(5500);EXPECT(rx);if(!rx)return;
    auto& t=a.conns.at(tx);auto& r=b.conns.at(*rx);
    EXPECT(t.srtt==10&&r.srtt==10&&t.rttvar==5&&t.rto==200);
    EXPECT(t.sack==negotiate&&r.sack==negotiate);
    std::vector<uint8_t> data(14600);for(unsigned i=0;i<data.size();++i)data[i]=uint8_t(i*177);
    EXPECT(a.send(tx,data.data(),data.size()));EXPECT(ordinal==10);lab.run(45*MS);
    EXPECT(t.sndUna==t.sndNxt&&t.unacked.empty()&&!t.rtoDeadline&&!t.inRecovery);
    EXPECT(a.fastRetransmits==1&&a.partialAcks==1&&a.retransmitted==2&&!a.timeouts);
    EXPECT(t.ssthresh==(cubic?9198u:6570u)&&t.cwnd==t.ssthresh);
    EXPECT(retries==std::vector<uint32_t>({1460,5840}));
    EXPECT(blocks==(negotiate?2:0)&&a.sacked==(negotiate?7:0));
    EXPECT(b.outOfOrder==7&&r.oooSegs.empty()&&b.recv(*rx,30000)==data);
}
static void clusteredLoss(bool sack,bool timeout){
    Lab lab;lab.b.tcp.cfg.timestamps=false;auto& a=lab.a.tcp;auto& b=lab.b.tcp;auto& e=lab.engine;
    b.cfg.sack=sack;EXPECT(b.listen(5532));
    std::vector<std::pair<Ns,int>> repeats;
    int ordinal=0;uint32_t base=0;size_t reports=0;
    a.output=[&](Ipv4 dst,Ipv4 src,const auto& bytes,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        auto h=TcpHdr::parse(bytes.data(),bytes.size());EXPECT(h);
        if(h->flags&TCP_SYN)base=h->seq+1;
        if(bytes.size()>h->headerLen()){
            ++ordinal;auto segment=int((h->seq-base)/1460)+1;
            // Lose the complete first window or four adjacent segments.
            if(ordinal<=10&&(timeout||(segment>=3&&segment<=6)))return;
            if(ordinal>10)repeats.emplace_back(e.now(),segment);
        }
        e.schedule(5*MS,[&,src,dst,bytes,code]{EXPECT(b.input(src,dst,bytes.data(),bytes.size(),code));});
    };
    b.output=[&](Ipv4 dst,Ipv4 src,const auto& bytes,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        auto h=TcpHdr::parse(bytes.data(),bytes.size());EXPECT(h);
        // Only one SACK survives. It covers four full segments, which is
        // enough evidence even without three separate duplicate ACKs.
        if(!h->sacks().empty()&&++reports<4)return;
        e.schedule(5*MS,[&,src,dst,bytes,code]{EXPECT(a.input(src,dst,bytes.data(),bytes.size(),code));});
    };
    auto tx=a.connect(lab.a.ip,lab.b.ip,5532);lab.run(20*MS);
    auto rx=b.accept(5532);EXPECT(rx);if(!rx)return;
    std::vector<uint8_t> data(14600);
    for(unsigned i=0;i<data.size();++i)data[i]=uint8_t(i*177);
    EXPECT(a.send(tx,data.data(),data.size()));EXPECT(ordinal==10);
    auto& t=a.conns.at(tx);
    if(timeout){
        lab.run(201*MS);EXPECT(t.timedOut&&t.cwnd==1460&&repeats.size()==1);
        lab.run(400*MS);
        EXPECT(a.timeouts==1&&a.fastRetransmits==0&&repeats.size()==10);
        if(repeats.size()==10)for(int i=0;i<10;++i)EXPECT(repeats[i].second==i+1);
    }else{
        lab.run(90*MS);
        EXPECT(a.timeouts==0&&a.fastRetransmits==1&&repeats.size()==4);
        if(repeats.size()==4){
            for(int i=0;i<4;++i)EXPECT(repeats[i].second==i+3);
            // In SACK recovery several holes fit into the same window.
            EXPECT((repeats[0].first==repeats[2].first)==sack);
        }
    }
    EXPECT(!t.timedOut&&!t.inRecovery&&t.sndUna==t.sndNxt&&t.unacked.empty()&&!t.rtoDeadline);
    EXPECT(b.recv(*rx,30000)==data);
}
static void slowReader(){
    Lab l;auto& a=l.a.tcp;auto& b=l.b.tcp;
    b.cfg.quickAcks=0;b.cfg.rxWindow=512;EXPECT(b.listen(5001));
    auto tx=a.connect(l.a.ip,l.b.ip,5001);l.run(3*MS);
    auto rx=b.accept(5001);EXPECT(rx);if(!rx)return;
    std::vector<uint8_t> data(768,45);
    EXPECT(a.send(tx,data.data(),data.size()));l.run(50*MS);
    auto& t=a.conns.at(tx);auto& r=b.conns.at(*rx);
    EXPECT(!t.sndWnd&&r.recvBuf.size()==512);
    auto sent=b.segsOut;
    for(int i=1;i<256;++i)EXPECT(b.recv(*rx,1)==std::vector<uint8_t>{45});
    l.run(5*MS);
    EXPECT(b.segsOut==sent&&!t.sndWnd&&!r.rcvWnd);
    EXPECT(b.recv(*rx,1).size()==1&&b.segsOut==sent+1);
    l.run(50*MS);
    EXPECT(r.recvBuf.size()==512&&!r.rcvWnd&&!t.sndWnd&&t.sendBuf.empty());
    EXPECT(b.recv(*rx,512).size()==512);l.run(3*MS);
    EXPECT(t.sndWnd==512);
    // An unusually small advertisement from another implementation
    // must not stall a connection indefinitely.
    t.sndWnd=9;t.maxWnd=512;
    EXPECT(a.send(tx,data.data(),data.size()));l.run(199*MS);
    EXPECT(r.recvBuf.empty()&&t.swsDeadline&&t.sendBuf.size()==768);
    l.run(2*MS);
    EXPECT(r.recvBuf.size()==9&&t.sendBuf.size()==759&&!t.swsDeadline);
    l.run(125*MS);
    EXPECT(r.recvBuf.size()==512&&!t.sndWnd&&!a.timeouts);
}

static void extensions(){
    Lab lab;auto& a=lab.a.tcp;auto& b=lab.b.tcp;
    a.cfg.rxWindow=65535u<<4;b.cfg.rxWindow=65535u<<1;
    EXPECT(b.listen(5534));
    auto left=a.output,right=b.output;
    std::vector<TcpHdr> up,down;
    a.output=[&](auto dst,auto src,const auto& bytes,auto code,[[maybe_unused]] uint8_t dscp){
        auto h=TcpHdr::parse(bytes.data(),bytes.size());
        EXPECT(h&&h->timestamp()&&h->headerLen()<=60&&bytes.size()<=1480);
        EXPECT(tcpChecksum(src,dst,bytes.data(),bytes.size())==0);
        if(h)up.push_back(*h);
        left(dst,src,bytes,code,dscp);
    };
    b.output=[&](auto dst,auto src,const auto& bytes,auto code,[[maybe_unused]] uint8_t dscp){
        auto h=TcpHdr::parse(bytes.data(),bytes.size());
        EXPECT(h&&h->timestamp()&&h->headerLen()<=60&&bytes.size()<=1480);
        EXPECT(tcpChecksum(src,dst,bytes.data(),bytes.size())==0);
        if(h)down.push_back(*h);
        right(dst,src,bytes,code,dscp);
    };
    auto tx=a.connect(lab.a.ip,lab.b.ip,5534);lab.run(20*MS);
    auto rx=b.accept(5534);
    EXPECT(rx&&up.size()==2&&down.size()==1);
    if(!rx||up.size()!=2||down.size()!=1)return;
    auto& t=a.conns.at(tx);auto& r=b.conns.at(*rx);
    EXPECT(t.sndShift==1&&r.sndShift==4&&r.rcvShift==1&&t.rcvShift==4);
    EXPECT(t.sndWnd==65535&&r.sndWnd==1048560);
    EXPECT(t.rcvMss==1460&&t.sndMss==1448&&t.scaled&&r.timestamps);
    EXPECT(up.front().headerLen()==40&&up.front().mssOption()==1460);
    EXPECT(up.front().windowScale()==4&&down.front().windowScale()==1);
    EXPECT(up.front().window==65535&&down.front().window==65535);
    EXPECT(up[1].headerLen()==32&&!up[1].windowScale()&&!up[1].sackPermitted());
    EXPECT(!up.front().timestamp()->second);
    EXPECT(up.front().timestamp()->first==down.front().timestamp()->second);
    EXPECT(up[1].timestamp()->second==down.front().timestamp()->first);
    // Let the reader stall until the scaled window closes.
    std::vector<uint8_t> data(200000);
    for(size_t i=0;i<data.size();++i)data[i]=uint8_t(i*97);
    EXPECT(a.send(tx,data.data(),data.size()));lab.run(500*MS);
    EXPECT(!t.sndWnd&&r.recvBuf.size()==b.cfg.rxWindow&&a.zeroProbes>=1);
    auto received=b.recv(*rx,300000);lab.run(500*MS);
    auto second=b.recv(*rx,300000);received.insert(received.end(),second.begin(),second.end());
    lab.run(100*MS);EXPECT(t.unacked.empty()&&data==received&&t.sndWnd==b.cfg.rxWindow);
    EXPECT(a.timestampSamples>20&&a.pawsDrops==0&&b.pawsDrops==0);

    // Check echo selection, PAWS and wrap with synthetic ordered timestamps.
    b.output=[&](auto,auto,const auto& bytes,auto,[[maybe_unused]] uint8_t dscp){down.push_back(TcpHdr::parse(bytes.data(),bytes.size()).value());};
    auto base=r.rcvNxt;auto time=r.recent;
    auto put=[&](uint32_t pos,std::optional<uint32_t> stamp,uint8_t flags=TCP_ACK){
        TcpHdr h;h.seq=base+pos;h.ack=r.sndNxt;h.flags=flags;h.window=32;
        if(stamp){h.options={1,1,8,10,0,0,0,0,0,0,0,0};wr32(h.options.data()+4,*stamp);}
        uint8_t x=uint8_t(pos);
        b.processSegment(r,h,&x,flags==TCP_ACK?1:0);
    };
    auto n=down.size();
    put(0,std::nullopt);
    EXPECT(down.size()==n&&r.rcvNxt==base&&b.missingTimestamp==1);
    put(0,time-1);
    EXPECT(down.size()==n+1&&r.rcvNxt==base&&b.pawsDrops==1);
    put(0,time+1);put(1,time+2);
    EXPECT(down.back().timestamp()->second==time+1&&r.rcvNxt==base+2);
    for(unsigned i:{4,6,8,10})put(i,time+i+4);
    EXPECT(down.back().headerLen()==60&&down.back().sacks().size()==3);
    EXPECT(down.back().sacks().front().first==base+10);
    EXPECT(r.recent==time+1&&r.sndWnd==(32u<<4));
    put(2,time+3);put(3,time+4);
    EXPECT(r.rcvNxt==base+5&&r.recent==time+4);
    r.recent=0xfffffff0u;
    put(5,12);EXPECT(r.recent==12&&r.rcvNxt==base+7);
    put(7,11);EXPECT(b.pawsDrops==2&&r.rcvNxt==base+7);
    lab.run(25*86400*SEC);
    put(7,11);EXPECT(r.recent==11&&r.rcvNxt==base+9);
    put(9,std::nullopt,TCP_RST);
    EXPECT(r.state==TcpState::Closed&&b.missingTimestamp==1);
}
static void initialReceiveWindows(){
    // SYN and SYN-ACK values captured from the unmodified Linux 6.12 guest
    // at multiple interface MTUs and with timestamps both enabled and disabled.
    struct Profile{unsigned mtu;bool timestamps,scale;int syn,synack;};
    for(auto profile:{Profile{1500,true,true,64240,65160},Profile{1500,false,false,64240,64240},
                      Profile{1280,false,false,64480,64480},Profile{900,true,true,65360,65296},
                      Profile{1064,false,false,65535,65535},Profile{1076,true,false,65268,65535},
                      Profile{552,false,false,65535,65535},Profile{564,true,false,65500,65535},
                      Profile{1064,false,true,65535,65535},Profile{1076,true,true,65268,65535},
                      Profile{552,false,true,65535,65535},Profile{564,true,true,65500,65535}}){
        Lab lab;auto& a=lab.a.tcp;auto& b=lab.b.tcp;
        // The server first opens a connection. Its peer has the desktop profile.
        a.cfg.timestamps=b.cfg.timestamps=profile.timestamps;
        a.cfg.scaling=b.cfg.scaling=profile.scale;
        a.routeMtu=b.routeMtu=[profile](Ipv4,Ipv4){return profile.mtu;};
        std::vector<TcpHdr> frames;
        auto out=b.output;
        b.output=[&](auto dst,auto src,const auto& bytes,auto code,uint8_t dscp){
            auto h=TcpHdr::parse(bytes.data(),bytes.size());
            if(h)frames.push_back(*h);
            out(dst,src,bytes,code,dscp);
        };
        EXPECT(a.listen(4555)&&b.listen(4666));
        auto tx=b.connect(lab.b.ip,lab.a.ip,4555);lab.run(20*MS);
        auto first=a.accept(4555);EXPECT(first&&frames.size()==2);
        if(!first||frames.size()!=2)continue;
        auto shift=profile.scale?std::optional<uint8_t>(7):std::nullopt;
        EXPECT(frames.front().window==profile.syn&&frames.front().windowScale()==shift);
        EXPECT(frames[1].window==((profile.syn+(profile.scale?127:0))>>(profile.scale?7:0)));
        EXPECT(a.conns.at(*first).sndWnd==b.conns.at(tx).rcvWnd);
        frames.clear();
        a.connect(lab.a.ip,lab.b.ip,4666);lab.run(20*MS);
        auto rx=b.accept(4666);EXPECT(rx&&frames.size()==1);
        if(rx&&frames.size()==1){
            EXPECT(frames.front().window==profile.synack&&frames.front().windowScale()==shift);
            EXPECT(b.conns.at(*rx).rcvCapacity>=b.conns.at(*rx).rcvWnd);
        }
    }
}
static void receiveWindowGrowth(){
    // Let the sender fill the advertised window. A blocked application
    // cannot increase it. A fast reader can, within the server's budget.
    struct Profile{bool scale,fixed,loss,timestamps;};
    for(auto profile:{Profile{true,false,false,true},Profile{false,false,false,true},
                      Profile{true,true,false,true},Profile{true,false,true,false},
                      Profile{true,false,true,true}}){
        Lab lab;auto& a=lab.a.tcp;auto& b=lab.b.tcp;
        bool grow=profile.scale&&!profile.fixed;
        a.cfg.scaling=profile.scale;
        a.cfg.timestamps=profile.timestamps;
        if(profile.fixed)b.cfg.rxWindow=96*1024;
        // A retransmitted SYN-ACK cannot be used to time the sender.
        // Without any reverse data, the receiver needs its own RTT estimate.
        auto out=b.output;bool dropped=false;
        b.output=[&](auto dst,auto src,const auto& bytes,auto code,uint8_t dscp){
            auto h=TcpHdr::parse(bytes.data(),bytes.size());
            if(profile.loss&&!dropped&&h&&(h->flags&TCP_SYN)){dropped=true;return;}
            out(dst,src,bytes,code,dscp);
        };
        EXPECT(b.listen(4667));
        auto tx=a.connect(lab.a.ip,lab.b.ip,4667);lab.run(2500*MS);
        EXPECT(dropped==profile.loss);
        auto rx=b.accept(4667);EXPECT(rx);if(!rx)continue;
        auto& receiver=b.conns.at(*rx);
        auto initial=receiver.rcvCapacity;
        EXPECT(initial==(grow?65536u:profile.fixed?96u*1024:65535u));
        std::vector<uint8_t> data(grow?1024*1024:256*1024),delivered;
        for(size_t i=0;i<data.size();++i)data[i]=uint8_t(i*7+(i>>9));
        EXPECT(a.send(tx,data.data(),data.size()));lab.run(300*MS);
        // A scaled ACK advertises zero when less than one unit remains.
        EXPECT(receiver.rcvCapacity==initial&&receiver.rcvWnd<(1u<<receiver.rcvShift));
        EXPECT(a.conns.at(tx).sndWnd==0&&receiver.recvBuf.size()<=initial);
        for(unsigned i=0;i<12&&delivered.size()<data.size();++i){
            auto bytes=b.recv(*rx,data.size());
            delivered.insert(delivered.end(),bytes.begin(),bytes.end());
            EXPECT(grow?receiver.rcvCapacity>initial:receiver.rcvCapacity==initial);
            EXPECT(receiver.rcvCapacity<=TcpCfg::rmemMax/2);
            lab.run(300*MS);
        }
        EXPECT(delivered==data);
        if(grow)EXPECT(receiver.rcvCapacity==TcpCfg::rmemMax/2);
        if(profile.loss)EXPECT(receiver.srtt<0);
        EXPECT(a.conns.at(tx).sendBuf.empty()&&receiver.recvBuf.empty());
    }
}

static void optionsMatrix(){
    for(int modes=0;modes<16;++modes){
        Lab lab;auto& a=lab.a.tcp;auto& b=lab.b.tcp;
        a.cfg.timestamps=modes&1;b.cfg.timestamps=modes&2;
        a.cfg.scaling=modes&4;b.cfg.scaling=modes&8;
        EXPECT(b.listen(9933));
        auto tx=a.connect(lab.a.ip,lab.b.ip,9933);lab.run(20*MS);
        auto rx=b.accept(9933);EXPECT(rx);if(!rx)continue;
        auto& t=a.conns.at(tx);auto& r=b.conns.at(*rx);
        bool timestamps=(modes&3)==3,scaled=(modes&12)==12;
        EXPECT(t.timestamps==timestamps&&r.timestamps==timestamps);
        EXPECT(t.scaled==scaled&&r.scaled==scaled);
        EXPECT(t.sndMss==(timestamps?1448:1460));
        EXPECT(r.sndWnd==(scaled?131070u:65535u));
        auto sent=a.output;int calls=0;
        a.output=[&](auto dst,auto src,const auto& bytes,auto code,[[maybe_unused]] uint8_t dscp){
            if(!calls++)return;
            sent(dst,src,bytes,code,dscp);
        };
        std::vector<uint8_t> data(125,77);
        EXPECT(a.send(tx,data.data(),data.size()));lab.run(360*MS);
        EXPECT(b.recv(*rx,1024)==data&&a.timeouts==1&&a.retransmitted==1);
        EXPECT(a.timestampSamples==unsigned(timestamps));
        EXPECT(t.rto==(timestamps?200:400));
    }
    TcpHdr h;h.options={3,2,8,1};EXPECT(!h.windowScale()&&!h.timestamp());
    h.options={3,3,99};EXPECT(h.windowScale()==99);
    TcpStack peer;Tcb t;peer.offerExtensions(t);peer.negotiateExtensions(t,h);
    EXPECT(t.sndShift==14&&!t.timestamps);
}
static void mixedSequences(){
    Lab lab;lab.a.tcp.cfg.timestamps=lab.b.tcp.cfg.timestamps=false;auto& a=lab.a.tcp;auto& b=lab.b.tcp;
    uint32_t first=a.connect(lab.a.ip,lab.b.ip,6200,6201);
    uint32_t second=b.connect(lab.b.ip,lab.a.ip,6201,6200);
    lab.run(5*MS);
    auto& left=a.conns.at(first);auto& right=b.conns.at(second);
    EXPECT(left.state==TcpState::Established&&right.state==TcpState::Established);
    EXPECT(!a.connect(lab.a.ip,lab.b.ip,6200,6201));
    EXPECT(!a.connect(lab.a.ip,lab.b.ip,0));
    EXPECT(left.sndNxt==right.rcvNxt&&right.sndNxt==left.rcvNxt);
    EXPECT(left.sack&&right.sack&&a.retransmitted==0&&b.retransmitted==0);
    std::vector<TcpHdr> seen;
    b.output=[&](Ipv4,Ipv4,const auto& bytes,ecn::Code,[[maybe_unused]] uint8_t dscp){seen.push_back(*TcpHdr::parse(bytes.data(),bytes.size()));};
    const uint32_t origin=0xfffffff8u;right.rcvNxt=origin;
    auto put=[&](uint32_t pos,std::string bytes,uint8_t flags=TCP_ACK){
        TcpHdr h;h.seq=origin+pos;h.ack=right.sndNxt;h.flags=flags;h.window=64240;
        b.processSegment(right,h,reinterpret_cast<const uint8_t*>(bytes.data()),bytes.size());
    };
    put(9,"jklm");put(5,"fghixx");put(12,"xno");put(15,"",TCP_ACK|TCP_FIN);
    EXPECT(right.oooSegs.size()==1&&right.pendingFin&&right.state==TcpState::Established);
    auto ranges=seen.back().sacks();
    EXPECT(ranges.size()==1&&ranges[0].first==origin+5&&ranges[0].second==origin+15);
    put(0,"abc");put(1,"xxdex");
    auto result=b.recv(second,100);
    EXPECT(std::string(result.begin(),result.end())=="abcdefghijklmno");
    EXPECT(!right.pendingFin&&right.rcvNxt==8&&right.state==TcpState::CloseWait);
    EXPECT(right.oooSegs.empty());
    put(22,"",TCP_RST);EXPECT(b.challengeAcks==1&&right.state==TcpState::CloseWait);
    put(16,"",TCP_RST);EXPECT(right.state==TcpState::Closed);
    auto opts=TcpHdr::sackOptions({{2,4},{7,12},{15,18},{22,23},{29,31}});
    TcpHdr h;h.options=opts;EXPECT(h.headerLen()<=60&&h.sacks().size()==4);
}
static void timers(){
    // Exercise Karn's fallback where TSecr cannot resolve the ambiguity.
    Lab lab;lab.a.tcp.cfg.timestamps=false;auto& a=lab.a.tcp;auto& b=lab.b.tcp;EXPECT(b.listen(6520));
    auto normal=a.output;int syn=0;
    a.output=[&](Ipv4 dst,Ipv4 src,const auto& bytes,ecn::Code code,[[maybe_unused]] uint8_t dscp){
        if((bytes[13]&TCP_SYN)&&!syn++)return;
        normal(dst,src,bytes,code,dscp);
    };
    auto tx=a.connect(lab.a.ip,lab.b.ip,6520);
    lab.run(999*MS);EXPECT(a.timeouts==0);lab.run(2*MS);
    auto& t=a.conns.at(tx);
    EXPECT(syn==2&&a.timeouts==1&&a.retransmitted==1);
    EXPECT(t.state==TcpState::Established&&t.srtt<0&&t.rto==3000);
    auto rx=b.accept(6520);EXPECT(rx);if(!rx)return;
    a.output={};
    std::vector<uint8_t> data(1460,0x33);
    EXPECT(a.send(tx,data.data(),data.size()));auto first=t.rtoDeadline;
    lab.run(900*MS);EXPECT(a.send(tx,data.data(),data.size()));EXPECT(t.rtoDeadline==first);
    lab.run(2101*MS);
    EXPECT(t.cwnd==t.sndMss&&a.timeouts==2&&t.rto==6000);
    a.output=normal;lab.run(7*SEC);
    EXPECT(b.recv(*rx,1460)==data);
    // Karn's rule preserves the backed-off timer. The ACK for the first
    // repair makes room for the second repair before the next RTO.
    EXPECT(t.rto==12000&&b.recv(*rx,1460)==data);
    EXPECT(!t.rtoDeadline&&!t.timedOut&&a.timeouts==3);
    a.output={};EXPECT(a.send(tx,data.data(),data.size()));
    lab.run(11999*MS);EXPECT(a.timeouts==3);
    a.output=normal;lab.run(2*MS);EXPECT(a.timeouts==4&&b.recv(*rx,1460)==data);
    Lab dead;auto& no=dead.a.tcp;no.output={};no.cfg.synRetries=2;
    auto open=no.connect(dead.a.ip,dead.b.ip,199);
    dead.run(6999*MS);EXPECT(no.conns.at(open).state==TcpState::SynSent&&no.timeouts==2);
    dead.run(2*MS);EXPECT(!no.conns.count(open)||no.conns.at(open).state==TcpState::Closed);
    Lab zero;zero.b.tcp.cfg.rxWindow=512;EXPECT(zero.b.tcp.listen(3005));
    auto id=zero.a.tcp.connect(zero.a.ip,zero.b.ip,3005);zero.run(2*MS);
    auto dest=zero.b.tcp.accept(3005);EXPECT(dest);if(!dest)return;
    EXPECT(zero.a.tcp.send(id,data.data(),data.size()));zero.run(350*MS);
    EXPECT(zero.a.tcp.zeroProbes==1&&zero.a.tcp.conns.at(id).sndWnd==0);
    zero.run(200*MS);EXPECT(zero.a.tcp.zeroProbes==1);
    zero.run(160*MS);EXPECT(zero.a.tcp.zeroProbes==2&&zero.a.tcp.conns.at(id).rto==200);
    EXPECT(zero.b.tcp.recv(*dest,1024).size()==512);zero.run(120*MS);
    EXPECT(zero.b.tcp.recv(*dest,1024).size()==512);zero.run(120*MS);
    EXPECT(zero.b.tcp.recv(*dest,1024).size()==436);
}
static void datagrams(){
    Lab lab;auto& a=lab.a.udp;auto& b=lab.b.udp;
    std::vector<uint8_t> sample;
    a.output=[&](Ipv4,Ipv4,const auto& d){sample=d;};
    auto accept=[&](){return b.input(lab.a.ip,lab.b.ip,sample.data(),sample.size());};
    a.sendTo(lab.a.ip,35100,lab.b.ip,5100,nullptr,0);
    EXPECT(a.out==1&&sample.size()==8&&!accept()&&b.noPort==1);
    EXPECT(b.bind(5100));EXPECT(accept()&&b.in==1&&b.socks.at(5100).inbox.front().data.empty());
    sample[7]^=4;EXPECT(accept()&&b.badChecksums==1&&b.in==1);
    wr16(sample.data()+6,0);EXPECT(accept()&&b.in==2);
    for(int i=0;i<514;++i)accept();
    EXPECT(b.overflows==4&&b.in==512);
    b.close(5100);
    sample[5]=20;EXPECT(accept());sample.resize(5);EXPECT(accept());
    EXPECT(b.lengthErrors==2&&b.noPort==1);
    std::vector<uint8_t> top(65507,0xdd);
    a.sendTo(lab.a.ip,35100,lab.b.ip,5100,top.data(),top.size());EXPECT(sample.size()==65515);
    a.sendTo(lab.a.ip,35100,lab.b.ip,5100,top.data(),top.size()+1);EXPECT(a.out==2);
}
static void webProfile(){
    Lab l;l.b.httpServerOn=true;
    auto& pages=l.b.httpServer.pages;pages["/"]="0123456789";pages["/a"]="next";
    auto reply=[&](std::string input){
        bool keep=true;return http::reply(input+"\r\n\r\n",pages,0,keep);
    };
    for(auto line:{"GET / HTTP/1.1","GET / HTTP/1.1\r\nHost: test\r\nHost: second","GET / HTTP/1.1\r\nHost : x",
                   "GET / HTTP/1.1\r\nHost: a\r\nContent-Length: 1","GET / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked"})
        EXPECT(http::inspect(reply(line)).code==400);
    EXPECT(http::inspect(reply("GET / HTTP/1.0")).code==200);
    EXPECT(http::inspect(reply("GET / HTTP/1.1\r\nhoST: example")).keep);
    EXPECT(http::inspect(reply("POST / HTTP/1.1\r\nHost: demo.test")).code==405);
    EXPECT(http::inspect(reply("GET / HTTP/1.2\r\nHost: demo.test")).code==505);
    EXPECT(http::inspect("HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\n12").invalid);
    EXPECT(!http::inspect("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\n12").ready);
    EXPECT(http::inspect("HTTP/1.1 200 OK\r\ncOntent-LENgTH: 2\r\n\r\n12").ready);
    auto get=[&](http::Options opts={},std::string path="/"){
        std::string text;int done=0;
        l.a.webGet(l.b.ip,"site.local",path,[&](bool ok,const std::string& data){
            ++done;EXPECT(ok);text=data;
        },80,opts,true);
        l.run(100*MS);EXPECT(done==1&&http::inspect(text,opts.head).ready);
        return text;
    };
    auto full=get();auto first=http::inspect(full);
    EXPECT(first.code==200&&first.bytes==10&&first.keep&&!first.tag.empty()&&full.substr(first.body)==pages["/"]);
    // RFC 9110 §§13.1–13.2, 14.2. Check representation identity before slicing it.
    const std::string start="GET / HTTP/1.1\r\nHost: demo.test\r\n";
    auto select=[&](std::string fields){return reply(start+fields);};
    auto part=select("Range: Bytes=2-4");
    EXPECT(http::inspect(part).code==206&&part.substr(http::inspect(part).body)=="234");
    EXPECT(http::inspect(select("Range: records=2-4")).code==200);
    EXPECT(http::inspect(select("If-Match: *")).code==200);
    EXPECT(http::inspect(select("If-Match: \"old,tag\", "+first.tag+"\r\nRange: bytes=2-4")).code==206);
    EXPECT(http::inspect(select("If-Match: W/"+first.tag)).code==412);
    EXPECT(http::inspect(select("If-Match: \"earlier\"\r\nRange: bytes=2-4")).code==412);
    EXPECT(http::inspect(select("If-Match: \"earlier\"\r\nIf-None-Match: "+first.tag)).code==412);
    EXPECT(http::inspect(select("If-None-Match: \"old,tag\", W/"+first.tag+"\r\nRange: bytes=2-4")).code==304);
    EXPECT(http::inspect(reply("GET /missing HTTP/1.1\r\nHost: demo.test\r\nIf-Match: *")).code==404);
    auto precondition=reply("HEAD / HTTP/1.1\r\nHost: demo.test\r\nIf-Match: \"earlier\"");
    EXPECT(http::inspect(precondition,true).code==412&&http::inspect(precondition,true).ready);
    auto rangedHead=http::request("demo.test","/",{true,"2-4",{}},false);
    EXPECT(rangedHead.find("\r\nRange: bytes=2-4\r\n")!=std::string::npos);
    bool keep=false;
    auto headers=http::reply(rangedHead,pages,0,keep);
    EXPECT(http::inspect(headers,true).code==200&&http::inspect(headers,true).ready);
    EXPECT(headers.find("Content-Length: 10\r\n")!=std::string::npos&&headers.find("Content-Range:")==std::string::npos);
    EXPECT(full.find("Thu, 01 Jan 2026 00:00:00 GMT")!=std::string::npos);
    auto validate=http::inspect(get({false,"","W/"+first.tag}));
    EXPECT(validate.code==304&&validate.ready&&validate.bytes==0&&validate.tag==first.tag);
    auto bodyOnly=get({true,"",""});auto head=http::inspect(bodyOnly,true);
    EXPECT(head.code==200&&head.bytes==0&&head.body==bodyOnly.size()&&bodyOnly.find("Content-Length: 10")!=std::string::npos);
    for(auto& row:std::map<std::string,std::string>{{"1-2","12"},{"0-0","0"},{"-3","789"},{"8-","89"},{"7-123","789"}}){
        auto raw=get({false,row.first,{}});auto part=http::inspect(raw);
        EXPECT(part.code==206&&raw.substr(part.body)==row.second&&raw.find("Content-Range: bytes ")!=std::string::npos);
    }
    EXPECT(http::inspect(get({false,"10-",{}}, "/")).code==416);
    EXPECT(http::inspect(get({false,"3-1",{}})).code==200);
    EXPECT(http::inspect(get({},"/missing")).code==404);
    EXPECT(http::inspect(get({},"/a?lang=ru")).code==200);
    pages["/"]="abcdefghij";
    auto resumed=select("If-Range: "+first.tag+"\r\nRange: bytes=2-4");
    EXPECT(http::inspect(resumed).code==200&&resumed.substr(http::inspect(resumed).body)=="abcdefghij");
    EXPECT(http::inspect(select("If-Match: "+first.tag+"\r\nRange: bytes=2-4")).code==412);
    auto changed=http::inspect(get({false,{},first.tag}));
    EXPECT(changed.code==200&&changed.tag!=first.tag);
    EXPECT(l.b.httpServer.connections==1&&l.a.browser.reused==12&&l.b.httpServer.requests==13);
    l.run(6*SEC);EXPECT(l.a.browser.idle.empty()&&l.a.tcp.callbacks.empty());
    get();EXPECT(l.b.httpServer.connections==2);
    l.a.browser.clear(l.a.tcp);l.run(90*SEC);
    EXPECT(l.b.httpServer.conns.empty()&&l.a.tcp.conns.empty()&&l.b.tcp.conns.empty());
    std::string logged;l.a.log=[&](auto& line){logged+=line;};
    l.b.dnsServerOn=true;l.b.dnsServer.addA("site.local",l.b.ip);l.a.dnsServerAddr=l.b.ip;
    EXPECT(hostCommand(l.a,"curl -I http://site.local/").empty());l.run(SEC);
    EXPECT(logged.find("ETag: ")!=std::string::npos&&logged.find("abcdefghij")==std::string::npos);
    logged.clear();EXPECT(hostCommand(l.a,"curl -I -r 4-6 site.local").empty());l.run(SEC);
    EXPECT(logged.find("HTTP/1.1 200")!=std::string::npos&&logged.find("Content-Length: 10")!=std::string::npos);
    EXPECT(logged.find("Content-Range:")==std::string::npos&&logged.find("abcdefghij")==std::string::npos);
    logged.clear();EXPECT(hostCommand(l.a,"curl -r 4-6 site.local").empty());l.run(SEC);
    EXPECT(logged=="efg");
    auto id=l.a.tcp.connect(l.a.ip,l.b.ip,80);l.run(5*MS);
    auto two=http::request("site.local","/",{},true)+http::request("site.local","/a",{},false);
    EXPECT(l.a.tcp.send(id,(const uint8_t*)two.data(),two.size()));l.run(SEC);
    auto data=l.a.tcp.recv(id,65535);std::string stream(data.begin(),data.end());
    EXPECT(stream.find("abcdefghijHTTP/1.1 200 OK")!=std::string::npos&&stream.substr(stream.size()-4)=="next");
}
int main(){
    webProfile();for(bool cubic:{false,true}){recovery(true,cubic);recovery(false,cubic);}
    for(bool sack:{false,true})for(bool timeout:{false,true})clusteredLoss(sack,timeout);
    slowReader();extensions();optionsMatrix();initialReceiveWindows();receiveWindowGrowth();mixedSequences();timers();datagrams();
    idleAndDhcp();largeHttp();webSessions();closeInFlight();
    {
        Lab l;l.b.httpServerOn=true;
        int replies=0;
        HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/",[&](bool ok,const auto&){replies+=ok;});
        l.run(5*MS);EXPECT(replies==1);EXPECT(l.a.tcp.callbacks.empty());
        auto other=l.a.tcp.connect(l.a.ip,l.b.ip,80);
        l.run(100*MS);EXPECT(l.b.httpServer.conns.size()>=1);
        l.run(12*SEC);EXPECT(!l.a.tcp.conns.count(other));EXPECT(l.b.httpServer.conns.size()<=1);
        l.run(60*SEC);EXPECT(l.b.httpServer.conns.empty());
        Lab same;
        // Recreate the same OS state to check independence, wrap, exclusion
        // of a listening port, exhaustion and the last usable dynamic port.
        TcpStack first,again,secondHost;UdpStack datagrams;
        first.clientPorts.seed(l.a.nic().mac,6,0);
        again.clientPorts=same.a.tcp.clientPorts;secondHost.clientPorts=same.b.tcp.clientPorts;
        datagrams.clientPorts=same.a.udp.clientPorts;
        auto initial=first.nextEphemeralPort();
        EXPECT(initial>=49152&&initial!=secondHost.nextEphemeralPort());
        EXPECT(initial!=datagrams.ephemeralPort()&&initial==again.nextEphemeralPort());
        int scatter=0;
        for(int i=0;i<64;i++){
            auto chosen=first.nextEphemeralPort();
            EXPECT(chosen>=49152&&chosen==again.nextEphemeralPort());
            scatter+=chosen!=initial+1;initial=chosen;
        }
        EXPECT(scatter>58);
        auto used=first.nextEphemeralPort();again.listen(used);
        EXPECT(again.nextEphemeralPort()!=used);
        for(unsigned port=49152;port<=65535;++port)again.listen(uint16_t(port));
        EXPECT(again.nextEphemeralPort()==0);
        for(uint16_t only:{49152,65535,55555}){
            again.unlisten(only);EXPECT(again.nextEphemeralPort()==only);again.listen(only);
        }
        auto snapshot=datagrams.clientPorts;used=datagrams.ephemeralPort();
        datagrams.clientPorts=snapshot;EXPECT(datagrams.bind(used)&&datagrams.ephemeralPort()!=used);
    }
    {
        Lab l;l.cable->signal=false;
        int replies=0;
        HttpClient::get(l.a.tcp,&l.engine,l.a.ip,l.b.ip,"office.test","/",[&](bool ok,const auto&){replies+=!ok;});
        l.run(13*SEC);EXPECT(replies==1);EXPECT(l.a.tcp.conns.empty());EXPECT(l.a.tcp.callbacks.empty());
        EXPECT(l.engine.steps()<40);
    }
    {
        Lab l;
        for(int i=0;i<150;++i){l.a.ping(l.b.ip,1);l.a.traceroute(l.b.ip);l.run(10*MS);}
        l.run(5*SEC);
        EXPECT(l.a.traces.size()<49);
        EXPECT(l.a.pings.size()==150);
        l.a.ping(l.b.ip,1);l.run(4*SEC);EXPECT(l.a.pings.size()<=65);
        EXPECT(l.a.pings.rbegin()->second.received==1);
        EXPECT(!l.engine.pending());
    }
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
