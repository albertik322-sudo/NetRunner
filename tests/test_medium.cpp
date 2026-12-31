// End-to-end timing on the event clock. No wall clock, network adapters or RNG state.
#include "SwitchL2.h"
#include "Wlan.h"
#include <iostream>
using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<16)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
struct Station final:Node {
    Engine& clock;
    std::vector<Ns> arrivals;
    Station(Engine& e,int id):Node(Kind::Pc),clock(e){
        addPort("eth0",1'000'000'000)->mac=Mac{{2,0,0,0,0,uint8_t(id)}};
    }
    Port* eth(){return ports[0].get();}
    void onFrame(Port&,const Frame&)override{arrivals.push_back(clock.now());}
    void send(size_t n=60,Mac dst=Mac::broadcast()){
        Frame f;f.bytes.resize(n);
        EthHdr{dst,eth()->mac,0x88b5}.write(f.data());
        sendFrame(clock,*eth(),std::move(f));
    }
};
static void copper(){
    EXPECT(phy::fcs(reinterpret_cast<const uint8_t*>("123456789"),9)==0xcbf43926);
    EXPECT(std::abs(phy::insertion100(25)-4.825)<1.e-9);
    EXPECT(std::abs(phy::frameError(1.e-6,1518)-(1.-std::pow(1.-1.e-6,12144.)))<1.e-11);
    EXPECT(phy::frameError(0,1518)==0&&phy::frameError(1,1518)==1);
    Engine e;Station a(e,1),b(e,2);
    auto l=connect(a.eth(),b.eth());
    auto& p=l->profile;
    EXPECT(p.valid()&&a.eth()->negotiated()==1'000'000'000);
    l->lengthM=100.1;
    EXPECT(a.carrier(*a.eth()));
    p.checkReach=true;
    a.send();
    EXPECT(!e.pending()&&!a.carrier(*a.eth())&&!b.carrier(*b.eth()));
    l->lengthM=100;p.queueLimit=2;p.speedMbps=10;
    EXPECT(p.valid()&&a.carrier(*a.eth())&&b.eth()->negotiated()==10'000'000);
    p.speedMbps=1000;b.eth()->speed=100'000'000;
    EXPECT(a.eth()->negotiated()==100'000'000);
    p.speedMbps=10;
    for(int k=0;k<8;++k)a.send();
    b.send();
    EXPECT(a.eth()->queuePeak==2&&a.eth()->txDrops==5&&a.eth()->txFrames==1);
    EXPECT(l->egress[0].waiting(e.now())==2&&l->egress[1].waiting(e.now())==0);
    e.runUntil(67200);
    EXPECT(l->egress[0].waiting(e.now())==1&&a.eth()->txFrames==2);
    a.send();e.runIdle();
    EXPECT(a.eth()->txFrames==4&&b.eth()->rxFrames==4&&a.eth()->txDrops==5);
    EXPECT(b.arrivals==std::vector<Ns>({58100,125300,192500,259700}));
    EXPECT(a.arrivals==std::vector<Ns>({58100}));
    EXPECT(e.now()<l->busyUntil[0]); // IFG remains after the last bit arrived
    e.runUntil(l->busyUntil[0]);
    for(int i=0;i<3;++i)a.send();
    l->flush();e.runIdle();
    EXPECT(a.eth()->txFrames==5&&b.eth()->rxFrames==4&&l->egress[0].waiting(e.now())==0);
    p.speedMbps=20;EXPECT(!p.valid());p.speedMbps=0;
    p.berExponent=3;EXPECT(!p.valid());p.berExponent=12;EXPECT(p.valid());
    p.queueLimit=2049;EXPECT(!p.valid());p.queueLimit=0;EXPECT(!p.valid());
}
static int errors(bool watch,int size){
    Engine e;Station a(e,3),b(e,4);
    auto l=connect(a.eth(),b.eth());l->profile.berExponent=4;
    unsigned seen=0,rejected=0;
    if(watch)l->observe=[&](const FrameSight& s){++seen;if(s.lost)++rejected;};
    for(int i=0;i<10000;++i){a.send(size);e.runIdle();}
    EXPECT(b.eth()->rxFrames+b.eth()->rxErrors==a.eth()->txFrames&&a.eth()->txFrames==10000);
    EXPECT(!watch||(seen==10000&&b.eth()->rxErrors==rejected));
    EXPECT(std::abs(int(b.eth()->rxErrors)-10000*phy::frameError(.0001,size+4))<170);
    return int(b.eth()->rxErrors);
}
using Air=phy::AirMedium;
struct Dcf {
    Engine e;
    std::shared_ptr<unsigned> life=std::make_shared<unsigned>();
    std::vector<std::pair<Ns,phy::AirResult>> done;
    Air::Job job(uint64_t seed,double per=0,bool group=false){
        Air::Job j;j.difs=34*US;j.duration=120*US;j.ack=group?0:44*US;
        j.seed=seed;j.group=group;
        j.recipients.push_back({life,seed,per,[this](auto result){
            EXPECT(e.now()==result.start+result.duration||result.noData);
            done.emplace_back(result.start,result);
        }});
        return j;
    }
    static uint64_t choose(unsigned slots,uint64_t i=0){
        while(Air::draw(i,0)!=slots)++i;
        return i;
    }
    void test(){
        EXPECT(std::abs(phy::AirFormat::per(4096,0)-.1)<1.e-9);
        EXPECT(phy::AirFormat::per(1500,0)<.1&&phy::AirFormat::per(1500,1)<phy::AirFormat::per(1500,0));
        EXPECT(phy::AirFormat::per(1500,-5)>.9&&phy::AirFormat::per(1500,20)==0);
        phy::AirFormat radio;
        EXPECT(radio.difs()==34*US&&radio.response(true,false,0)==0);
        radio.band=24;EXPECT(radio.difs()==28*US);radio.phyMbps=24;
        EXPECT(radio.response(false,false,100)==44*US+200);
        EXPECT(radio.duration(512,1'000'000,false,false)<radio.duration(512,1'000'000,true,false));
        // A 4096-octet HT20 PSDU at MCS 0 uses 26 data bits per 4 us
        // symbol. Rounding 6.5 to 7 Mbit/s on screen must not speed it up.
        radio.phyMbps=7;
        radio.width=20;radio.mcs=0;
        EXPECT(radio.bits6()==156&&phy::rateMbps(false,20,1,0,800)==6.5);
        EXPECT(radio.psduBytes(4072,false)==4096);
        EXPECT(radio.duration(4072,7'000'000,false,false)==5090*US);
        // HE SU, 2x LTF + 0.8 us GI, a single symbol at MCS 11.
        radio.he=true;radio.band=60;radio.phyMbps=143;radio.guardNs=800;
        radio.mcs=11;
        EXPECT(radio.duration(40,143'000'000,false,false)==56800);
        EXPECT(radio.preamble()==43200);
        radio.guardNs=1600;EXPECT(radio.preamble()==44000);
        radio.guardNs=3200;EXPECT(radio.preamble()==52000);
        radio.streams=3;EXPECT(radio.preamble()==100000);
        EXPECT(!phy::dataSixths(true,20,1,-1)&&!phy::dataSixths(false,20,1,10));
        auto ap=std::make_shared<Air>(),peer=std::make_shared<Air>();
        peer->nearby.push_back(ap);ap->nearby.push_back(peer);
        EXPECT(ap->submit(e,1,job(choose(3)),1));
        EXPECT(!ap->submit(e,1,job(choose(2)),1));
        EXPECT(peer->submit(e,2,job(choose(10)),1));
        e.runIdle(100);
        EXPECT(!e.pending()&&done.size()==2&&ap->sent==1&&peer->sent==1);
        // The loser has seven slots left, not ten. The ACK occupies the medium.
        if(done.size()==2)EXPECT(done[0].first==61*US&&done[1].first==(61+164+34+7*9)*US);
        done.clear();
        uint64_t a=choose(5),b=choose(5,a+1);
        while(Air::draw(b,1)==Air::draw(a,1))b=choose(5,b+1);
        ap->submit(e,1,job(a),1);peer->submit(e,1,job(b),1);
        e.runIdle(100);
        EXPECT(!e.pending()&&done.size()==2&&ap->collisions==1&&peer->collisions==1);
        EXPECT(ap->retries==1&&peer->retries==1&&ap->sent==3&&peer->sent==3);
        for(auto& d:done)EXPECT(d.second.attempt==2&&d.second.collisions==1&&!d.second.lost);
        done.clear();
        ap->submit(e,1,job(0,1.),2);ap->submit(e,1,job(1,1.,true),2);e.runIdle();
        EXPECT(done.size()==2&&ap->groups==1&&ap->sent==11&&ap->drops==3);
        if(done.size()==2){
            EXPECT(done[0].second.lost&&done[0].second.attempt==7);
            EXPECT(done[1].second.lost&&done[1].second.attempt==1&&done[1].second.ack==0);
        }
        done.clear();
        ap->submit(e,1,job(2),2);
        life.reset();e.runIdle();
        EXPECT(done.empty()&&!ap->pending());
        life=std::make_shared<unsigned>();
        ap->submit(e,1,job(3),2);ap.reset();e.runIdle();EXPECT(done.empty());
    }
};
static void vhtSymbolBoundaries(){
    // VHT SU, one stream, 160 MHz. Check the last PSDU that fits and
    // its next two lengths. A second BCC encoder contributes six tail bits.
    struct Boundary {int mcs;size_t last;Ns symbols;};
    constexpr Boundary cases[]={{6,260,1},{7,581,2},{8,347,1},{9,386,1}};
    constexpr bool group=false,management=false;
    phy::AirFormat mac;
    mac.band=50;
    for(auto c:cases){
        mac.width=160;mac.mcs=c.mcs;
        for(bool secured:{false,true}){
            mac.protectedData=secured;
            const auto eth=c.last-28-(secured?16:0);
            EXPECT(mac.psduBytes(eth,management)==c.last);
            const auto last=(40+4*c.symbols)*US;
            EXPECT(mac.duration(eth,0,group,management)==last);
            EXPECT(mac.duration(eth+1,0,group,management)==last+4*US);
            EXPECT(mac.duration(eth+2,0,group,management)==last+4*US);
        }
    }
    // At 80 MHz, MCS 9 still uses one encoder. Crossing the same
    // bit boundary must not add another symbol to this 192-byte PSDU.
    mac.protectedData=false;
    mac.width=80;mac.mcs=9;
    EXPECT(mac.duration(192-28,0,group,management)==44*US);
    // Independent WLAN Toolbox field offsets for VHT SU at MCS 5.
    mac.mcs=5;
    EXPECT(mac.preamble()==40*US);
    EXPECT(mac.duration(3200-28,0,group,management)==152*US);
    // HE SU, 4x HE-LTF and 3.2 us GI, one stream at MCS 7.
    mac.he=true;mac.guardNs=3200;
    mac.width=20;mac.mcs=7;
    EXPECT(mac.duration(1536-28,0,group,management)==228*US);
}
static void singleMpdu(){
    Engine clock;
    Station ap(clock,1),client(clock,2);
    auto line=connect(ap.eth(),client.eth());line->air=std::make_shared<Air>();
    auto& mac=line->wifi;
    mac.band=50;mac.phyMbps=390;mac.width=80;mac.mcs=9;
    mac.rtsThreshold[0]=mac.rtsThreshold[1]=192;
    EXPECT(mac.mpduBytes(168,false)==192&&mac.psduBytes(168,false)==196);
    EXPECT(mac.psduBytes(168,true)==192&&mac.psduBytes(168,false,true)==192);
    mac.protectedData=true;
    EXPECT(mac.mpduBytes(168,false)==208&&mac.psduBytes(168,false)==212);
    EXPECT(mac.psduBytes(168,true)==192&&mac.psduBytes(168,false,true)==208);
    mac.protectedData=false;
    std::vector<FrameSight> seen;
    line->observe=[&](FrameSight e){
        EXPECT(e.frame&&e.frame->size()==(seen.size()==1?169u:168u));
        e.frame=nullptr;seen.push_back(e);
    };
    // VHT80 MCS 9: 168 B Ethernet -> 192 B QoS MPDU -> 196 B PSDU.
    // The four-octet delimiter costs a second symbol, but does not trigger RTS.
    Frame voice;voice.bytes.resize(168);
    EthHdr{client.eth()->mac,ap.eth()->mac,ETH_IPV4}.write(voice.data());
    voice.data()[14]=0x45;voice.data()[15]=46<<2;
    ap.sendFrame(clock,*ap.eth(),std::move(voice));clock.runIdle();
    ap.send(169,client.eth()->mac);clock.runIdle();
    ap.send(168);clock.runIdle();
    // The same group destination in the uplink is sent to one AP.
    client.send(168);clock.runIdle();
    EXPECT(seen.size()==4&&client.arrivals.size()==3&&ap.arrivals.size()==1);
    if(seen.size()==4){
        EXPECT(seen[0].access==phy::Access::Voice&&!seen[0].requests);
        EXPECT(seen[0].serialization==48*US&&seen[0].ack==44*US+2*seen[0].propagation);
        EXPECT(seen[1].requests==1&&seen[1].serialization==48*US);
        EXPECT(seen[2].group&&!seen[2].ack&&!seen[2].requests&&seen[2].serialization==280*US);
        EXPECT(!seen[3].group&&!seen[3].requests&&seen[3].serialization==48*US);
    }
    // HE20 MCS 0 carries 117 data bits/symbol. Six symbols would fit
    // 84 bytes, seven are needed for 88 bytes (including the delimiter).
    mac.band=60;mac.he=true;mac.phyMbps=9;mac.width=20;mac.mcs=0;
    EXPECT(mac.duration(60,0,false,false)==138400);
    // HE160 MCS 0's 72 Mbps needs an ACK at the 6 Mbps BPSK reference.
    mac.phyMbps=72;mac.width=160;
    EXPECT(mac.response(false,false,0)==60*US);
    for(int width:{20,40,80,160})for(int streams:{1,2,3,4})for(int mcs=0;mcs<=11;++mcs){
        mac.width=width;mac.streams=streams;mac.mcs=mcs;
        mac.phyMbps=unsigned(std::lround(phy::rateMbps(true,width,streams,mcs,800)));
        const Ns exchange=(mcs==0?60:mcs<=2?48:44)*US;
        EXPECT(mac.response(false,false,120)==exchange+240);
    }
    // Dropping back to non-aggregated HT removes the delimiter. The ERP
    // extension offsets the shorter SIFS in the OFDM ACK exchange.
    mac.he=false;mac.band=24;mac.width=40;mac.streams=1;mac.mcs=0;
    mac.phyMbps=14;
    EXPECT(mac.psduBytes(168,false)==192&&mac.response(false,false,0)==60*US);
    mac.mcs=-1;
    EXPECT(mac.response(false,false,0)==48*US); // synthetic bitrate only
}
static void priority(){
    using phy::Access;
    using phy::classify;
    EXPECT(classify(1)==Access::Background&&classify(8)==Access::Background);
    EXPECT(classify(10)==Access::Best&&classify(14)==Access::Best&&classify(0)==Access::Best);
    EXPECT(classify(46)==Access::Voice&&classify(44)==Access::Voice);
    EXPECT(classify(26)==Access::Video&&classify(32)==Access::Video&&classify(40)==Access::Video);
    EXPECT(classify(48)==Access::Best&&classify(56)==Access::Best);
    uint8_t raw[20]={};
    raw[12]=0x86;raw[13]=0xdd;raw[14]=0x6b;raw[15]=0x80;
    EXPECT(phy::category(raw,20)==Access::Voice&&phy::category(raw,15)==Access::Best);
    raw[12]=0x81;raw[13]=0;raw[14]=0xa0;
    EXPECT(phy::category(raw,20)==Access::Video);
    raw[12]=0x88;raw[13]=0x47;raw[16]=12;
    EXPECT(phy::category(raw,20)==Access::Voice&&phy::category(raw,20,false)==Access::Best);
    Dcf f;auto ap=std::make_shared<Air>();
    phy::AirFormat format;
    auto submit=[&](Access ac,uint64_t seed){
        auto j=f.job(seed);j.access=ac;j.difs=format.aifs(ac);
        EXPECT(ap->submit(f.e,42,std::move(j),1));
    };
    EXPECT(format.aifs(Access::Best)==43*US&&format.aifs(Access::Background)==79*US);
    EXPECT(Air::draw(181,50,Access::Voice)<8&&Air::draw(219,50,Access::Video)<16);
    submit(Access::Voice,Dcf::choose(1));submit(Access::Video,Dcf::choose(1));
    submit(Access::Best,Dcf::choose(0));submit(Access::Background,Dcf::choose(14));
    f.e.runIdle();
    EXPECT(f.done.size()==4&&ap->sent==4&&!ap->collisions&&!ap->retries);
    EXPECT(!f.done.empty()&&f.done.front().second.access==Access::Voice);
    EXPECT(ap->internalCollisions>=2&&!ap->drops&&ap->pending()==0);
    for(auto& d:f.done)EXPECT(d.second.attempt==1&&d.second.collisions==0&&!d.second.lost);
}
static void txop(){
    using phy::Access;
    const auto zero=Dcf::choose(0);
    // At 5 GHz the first packet starts after AIFS. 4 * (320 + 44)
    // + 3 * 16 = 1504 us for voice, 9 * (276 + 44) + 8 * 16 = 3008 us
    // for video. Each new opportunity starts a fresh contention window.
    for(auto ac:{Access::Dcf,Access::Background,Access::Best,Access::Management,Access::Voice,Access::Video}){
        Dcf f;auto ap=std::make_shared<Air>();
        auto j=f.job(zero);j.access=ac;j.difs=phy::AirFormat{}.aifs(ac);
        j.duration=(ac==Access::Video?276:320)*US;
        const unsigned count=ac==Access::Video?9:ac==Access::Voice?4:1;
        for(unsigned n=0;n<2*count+1;++n)EXPECT(ap->submit(f.e,1,j,32));
        f.e.runIdle();
        EXPECT(f.done.size()==2*count+1&&ap->sent==f.done.size()&&!ap->pending());
        Ns prev=0;
        for(size_t n=0;n<f.done.size();++n){
            EXPECT(f.done[n].first==prev+(n%count?j.sifs:j.difs));
            prev=f.done[n].first+j.duration+j.ack;
        }
    }
    // Every RTS, CTS, propagation leg and ACK must fit. One extra
    // nanosecond forces a new contention, even when the data alone fits.
    for(bool protect:{false,true})for(unsigned extra:{0,1}){
        Dcf f;auto ap=std::make_shared<Air>();
        auto j=f.job(zero);j.access=Access::Voice;j.duration=700*US;
        EXPECT(ap->submit(f.e,1,j,2));
        if(protect)j.protect({},125);
        j.duration-=j.protection;
        j.duration-=2*j.propagation;j.ack+=2*j.propagation+extra;
        EXPECT(ap->submit(f.e,1,j,2));f.e.runIdle();
        EXPECT(f.done.size()==2&&ap->rtsSent==unsigned(protect)&&ap->ctsSent==unsigned(protect));
        // A truncated grant also fits SIFS + CF-End (6 Mb/s, 20 octets).
        if(f.done.size()==2)EXPECT(f.done[1].first==(34+744+(extra?16+52+34:16))*US+j.protection);
    }
    // The second frame is received but unconfirmed. Retries must back
    // off, the receiver discards duplicates and the next job recontends.
    Dcf f;auto ap=std::make_shared<Air>();
    auto j=f.job(zero);j.access=Access::Voice;
    EXPECT(ap->submit(f.e,1,j,3));j.ackLoss=1.;
    EXPECT(ap->submit(f.e,1,j,3));j.ackLoss=0.;
    EXPECT(ap->submit(f.e,1,j,3));f.e.runIdle();
    Ns last=(34+164+16)*US;
    EXPECT(f.done.size()==3&&f.done[1].first==last);
    for(unsigned retry=1;retry<7;++retry)
        last+=j.duration+j.ack+j.difs+Air::draw(zero,retry,j.access)*9*US;
    EXPECT(f.done.size()==3&&f.done[2].first==last+j.duration+j.ack+j.difs);
    EXPECT(ap->unconfirmed==1&&ap->ackLoss==7&&ap->duplicates==6&&ap->retries==6);
}
static void downlinkTxop(){
    using phy::Access;
    const auto zero=Dcf::choose(0);
    // ns-3.43, 5 GHz, 24 Mb/s OFDM, QoS AP alternating two stations.
    // A one-byte increase at a symbol boundary reduces each burst.
    for(auto ac:{Access::Voice,Access::Video})for(unsigned extra:{0,1}){
        Dcf f;auto ap=std::make_shared<Air>();
        auto j=f.job(zero);j.access=ac;
        const auto payload=(ac==Access::Voice?859:727)+extra;
        j.duration=phy::AirFormat::basic(payload+26+8+4,24);
        const unsigned count=(ac==Access::Voice?4:9)-extra;
        for(unsigned n=0;n<2*count+1;++n){
            j.recipients.front().station=1+n%2;
            EXPECT(ap->submit(f.e,0,j,20));
        }
        f.e.runIdle();
        EXPECT(f.done.size()==2*count+1&&!ap->pending()&&!ap->retries);
        for(size_t n=1;n<f.done.size();++n){
            const auto gap=f.done[n].first-(f.done[n-1].first+j.duration+j.ack);
            EXPECT(gap==(n%count?16:extra?16+52+34:34)*US);
        }
    }
    // A different AC, another transmitter or an unacknowledged group
    // frame cannot borrow the grant. Queue the contender during DATA.
    for(int mode=0;mode<3;++mode){
        Dcf f;auto ap=std::make_shared<Air>();
        auto j=f.job(zero);j.access=Access::Video;j.recipients.front().station=1;
        EXPECT(ap->submit(f.e,0,j,2));
        f.e.runUntil(35*US);
        if(mode==0){j.group=true;j.ack=0;}
        if(mode==1)j.access=Access::Voice;
        if(mode==2)j.recipients.front().station=0;
        EXPECT(ap->submit(f.e,mode==2?1:0,j,2));f.e.runIdle();
        EXPECT(f.done.size()==2&&f.done[1].first==(34+164+16+52+34)*US);
    }
    // A departing client invalidates its SIFS continuation. Another
    // client may still transmit, but must first contend in its own right.
    for(bool replace:{false,true}){
        Dcf f;auto ap=std::make_shared<Air>();auto peer=std::make_shared<unsigned>();
        auto j=f.job(zero);j.access=Access::Voice;j.recipients.front().station=1;
        auto next=j;next.recipients.front().station=2;next.recipients.front().lifetime=peer;
        EXPECT(ap->submit(f.e,0,j,3)&&ap->submit(f.e,0,next,3));
        if(!replace)EXPECT(ap->submit(f.e,0,j,3));
        f.e.runUntil((34+164+8)*US);
        peer.reset();
        if(replace)EXPECT(ap->submit(f.e,0,j,3));
        f.e.runIdle();
        EXPECT(!ap->pending()&&ap->sent==2&&f.done.size()==2);
        EXPECT(f.done.size()==2&&f.done[1].first>=(34+164+34)*US);
    }
}
static void txopQueue(){
    // ns-3.43 checks the queue at SIFS, so an arrival halfway through the
    // gap can use the grant unless the link or the waiting head was flushed.
    for(int cancel=0;cancel<3;++cancel){
        Dcf f;auto ap=std::make_shared<Air>();
        auto j=f.job(Dcf::choose(0));j.access=phy::Access::Voice;
        EXPECT(ap->submit(f.e,1,j,3));
        auto token=std::make_shared<unsigned>();
        if(cancel){
            auto next=j;
            if(cancel==2)next.recipients.front().lifetime=token;
            EXPECT(ap->submit(f.e,1,next,3));
        }
        f.e.runUntil((34+164+8)*US);
        if(cancel==1){f.life=std::make_shared<unsigned>();j.recipients.front().lifetime=f.life;}
        if(cancel==2)token.reset(); // only the queued frame is cancelled
        EXPECT(ap->submit(f.e,1,j,3));f.e.runIdle();
        EXPECT(f.done.size()==2&&ap->sent==2&&!ap->pending());
        if(f.done.size()==2)EXPECT(f.done[1].first==(34+164+16+(cancel?34:0))*US);
    }
    // An actual DSCP EF Ethernet stream uses the same scheduler. The
    // planner's background load is charged after the burst, not in SIFS.
    Engine e;Station a(e,1),b(e,2);
    auto line=connect(a.eth(),b.eth());line->air=std::make_shared<Air>();
    auto& mac=line->wifi;mac.width=80;mac.mcs=9;mac.phyMbps=390;mac.share=.5;
    std::vector<Ns> starts;
    line->observe=[&](const FrameSight& s){
        EXPECT(s.access==phy::Access::Voice&&s.serialization==48*US);starts.push_back(s.time);
    };
    for(int n=0;n<3;++n){
        Frame frame;frame.bytes.resize(168);
        EthHdr{b.eth()->mac,a.eth()->mac,ETH_IPV4}.write(frame.data());
        frame.data()[14]=0x45;frame.data()[15]=46<<2;
        a.sendFrame(e,*a.eth(),std::move(frame));
    }
    e.runIdle();
    const auto exchange=92*US+2*line->propDelay();
    EXPECT(starts.size()==3&&b.arrivals.size()==3);
    if(starts.size()==3){
        EXPECT(starts[1]-starts[0]==exchange+16*US&&starts[2]-starts[1]==exchange+16*US);
        EXPECT(line->air->airtime==3*exchange+(32+16+52)*US);
        EXPECT(line->air->busy-starts[0]==2*line->air->airtime);
    }
}
static void truncation(){
    // ns-3.43 SendCfEndIfNeeded compares strictly after SIFS. Probe
    // one ns below / at / above that boundary, with and without RTS.
    for(unsigned room:{0,1,2})for(bool rts:{false,true}){
        Dcf f;auto ap=std::make_shared<Air>();
        auto j=f.job(Dcf::choose(0));j.access=phy::Access::Voice;
        if(rts)j.protect({},25);
        j.ack+=2*j.propagation;
        const Ns remaining=(16+52)*US-1+room;
        const Ns exchange=1504*US-remaining;
        j.duration=exchange-j.ack-j.protection;
        EXPECT(ap->submit(f.e,1,j,2)&&ap->submit(f.e,1,j,2));f.e.runIdle();
        const auto period=exchange+(room==2?(16+52)*US:0);
        EXPECT(f.done.size()==2&&ap->sent==2&&ap->rtsSent==2*unsigned(rts));
        if(f.done.size()==2)EXPECT(f.done[1].first-f.done[0].first==period+34*US);
        EXPECT(!ap->pending()&&ap->airtime==2*period&&ap->busy==2*(period+34*US));
    }
    // A short DATA + ACK fits even when the mixed-mode 1 Mb/s CF-End
    // does not. Re-evaluate the head at SIFS, not at ACK completion.
    {
        Dcf f;auto ap=std::make_shared<Air>();
        phy::AirFormat mixed;mixed.band=24;mixed.mixed24=true;mixed.phyMbps=24;
        auto j=f.job(Dcf::choose(0));j.access=phy::Access::Voice;
        j.sifs=mixed.sifs();j.difs=mixed.aifs(j.access);j.cfEnd=mixed.cfEndDuration();
        j.ack=mixed.response(false,false,0);j.duration=1250*US;
        EXPECT(ap->submit(f.e,1,j,2));
        const Ns end=j.difs+j.duration+j.ack;f.e.runUntil(end+5*US);
        j.duration=120*US;EXPECT(ap->submit(f.e,1,j,2));f.e.runIdle();
        EXPECT(f.done.size()==2&&f.done[1].first==end+10*US);
        EXPECT(ap->busy==end+10*US+j.duration+j.ack&&!ap->pending());
    }
    // A hidden uplink cannot sense the closing PPDU, but the AP hears
    // both signals. The control frame gets no ACK and is never retried.
    {
        Dcf f;auto ap=std::make_shared<Air>();ap->hidden.emplace(2,1);
        auto j=f.job(Dcf::choose(0));j.access=phy::Access::Voice;
        EXPECT(ap->submit(f.e,1,j,2));
        f.e.runUntil((34+164+1)*US);
        EXPECT(ap->submit(f.e,2,f.job(Dcf::choose(0)),1));f.e.runIdle();
        EXPECT(f.done.size()==2&&ap->sent==3&&ap->hiddenHits==1&&ap->retries==1);
        EXPECT(f.done.size()==2&&f.done.back().second.attempt==2&&!ap->pending());
    }
}
static void broadcast(){
    Engine e;Station lan(e,1),a(e,2),b(e,3),c(e,4);
    SwitchL2 ap;ap.eng=&e;ap.stpEnabled=false;
    auto cable=connect(lan.eth(),ap.addSwitchPort("eth0"));
    auto medium=std::make_shared<Air>();
    std::vector<std::unique_ptr<Link>> links;
    std::vector<FrameSight> trace;
    for(auto client:{&a,&b,&c}){
        auto link=connect(ap.addSwitchPort("radio"),client->eth());
        link->air=medium;link->observe=[&](FrameSight s){s.frame=nullptr;trace.push_back(s);};
        links.push_back(std::move(link));
    }
    lan.send();e.runIdle();
    EXPECT(a.arrivals.size()==1&&a.arrivals==b.arrivals&&b.arrivals==c.arrivals);
    EXPECT(medium->sent==1&&medium->groups==1&&trace.size()==3);
    for(auto& r:trace)EXPECT(r.group&&!r.dir&&!r.ack&&!r.lost);
    trace.clear();
    a.send();e.runIdle();
    EXPECT(a.arrivals.size()==1&&b.arrivals.size()==2&&b.arrivals==c.arrivals);
    EXPECT(medium->sent==3&&medium->groups==2&&trace.size()==3);
    if(!trace.empty())EXPECT(trace[0].dir==1&&!trace[0].group&&trace[0].ack);
    EXPECT(lan.arrivals.size()==1);
    lan.send(120,a.eth()->mac);e.runIdle();
    EXPECT(medium->sent==4&&medium->groups==2&&a.arrivals.size()==2&&b.arrivals.size()==2);
    a.send();links[0]->flush();e.runIdle();
    EXPECT(medium->sent==4&&!medium->pending());
    // Drop one of the receivers after the group PPDU has started.
    trace.clear();lan.send();
    while(medium->groups<3&&e.step()){}
    links[0]->detach(1);e.runIdle();
    EXPECT(medium->groups==3&&trace.size()==2&&!medium->pending());
    EXPECT(a.arrivals.size()==2&&b.arrivals.size()==3&&b.arrivals==c.arrivals);
}
static void detachRadio(){
    // Detaching either receiver invalidates the active PPDU and the
    // queued frame. Another station on the same medium must still work.
    for(int receiver:{0,1}){
        Engine e;Station ap(e,1),a(e,2),b(e,3);
        auto medium=std::make_shared<Air>();
        auto cut=connect(ap.eth(),a.eth()),live=connect(ap.addPort("radio2"),b.eth());
        cut->air=live->air=medium;
        int stale=0;
        cut->observe=[&](const FrameSight&){++stale;};
        for(unsigned size:{1514,60}){
            if(receiver)ap.send(size,a.eth()->mac);else a.send(size);
        }
        EXPECT(e.step()&&medium->sent==1&&medium->pending()==2);
        b.send();cut->detach(receiver);e.runIdle();
        EXPECT(!stale&&a.arrivals.empty()&&ap.arrivals.size()==1);
        EXPECT(!e.pending()&&!medium->pending()&&medium->sent==2);
    }
}
static std::vector<Ns> crowd(){
    Dcf f;auto ap=std::make_shared<Air>();
    for(int station=1;station<=32;++station)
        for(unsigned n=0;n<16;++n)EXPECT(ap->submit(f.e,station,f.job(station*1000+n),16));
    f.e.runIdle(20000);
    EXPECT(!f.e.pending()&&!ap->pending()&&f.done.size()==512);
    EXPECT(ap->collisions>0&&ap->retries>0&&ap->sent==ap->retries+512);
    std::vector<Ns> ok;
    for(auto& item:f.done)if(!item.second.lost){
        if(!ok.empty())EXPECT(item.first>=ok.back()+(120+44+34)*US);
        ok.push_back(item.first);
    }
    EXPECT(ok.size()+ap->drops==512&&ok.size()>440);
    return ok;
}
static void hiddenStations(){
    // The second sender's backoff ends 108 us into the first 120 us
    // transmission. It can hear CTS from the AP, but not the other sender.
    phy::AirFormat format;
    for(int mode=0;mode<5;++mode){
        Dcf f;auto ap=std::make_shared<Air>();
        auto a=f.job(Dcf::choose(0)),b=f.job(Dcf::choose(12));
        if(mode)ap->hidden={{1,2},{2,1}};
        ap->atAP[1]={-60,5};ap->atAP[2]={-60,5};
        if(mode==2){a.protect(format,0);b.protect(format,0);}
        if(mode==3)ap->atAP[1].level=-44;  // already locked, stronger frame
        if(mode==4)ap->atAP[2].level=-43;  // too late to replace the first
        EXPECT(ap->submit(f.e,1,std::move(a),2));EXPECT(ap->submit(f.e,2,std::move(b),2));
        EXPECT(f.e.runUntil(143*US));EXPECT(f.done.empty());
        EXPECT(ap->sent==(mode==2?1u:mode==0?1u:2u));
        f.e.runIdle(2000);
        EXPECT(ap->pending()==0&&f.done.size()==2);
        if(mode==0){
            EXPECT(!ap->hiddenHits&&!ap->retries&&!ap->collisions);
            EXPECT(f.done[0].first==34*US&&f.done[1].first==(34+164+34+108)*US);
        }else if(mode==2){
            EXPECT(ap->rtsSent==2&&ap->ctsSent==2&&!ap->rtsLost);
            EXPECT(!ap->collisions&&!ap->retries);
            EXPECT(f.done[0].second.rts==(52+16+44+16)*US&&f.done[0].first==162*US);
            EXPECT(f.done[1].first>=f.done[0].first+(164+34+128)*US);
        }else{
            EXPECT(ap->hiddenHits>=2&&ap->collisions>=2);
            if(mode==3){
                EXPECT(f.done[0].first==34*US&&f.done[0].second.captured&&f.done[0].second.hidden==1&&ap->captures==1);
            }else{
                EXPECT(f.done[0].first>=154*US&&ap->retries>=2);
                for(auto& d:f.done)EXPECT(d.second.attempt>1);
            }
        }
    }
    {
        Dcf f;auto ap=std::make_shared<Air>();
        auto a=f.job(1);a.protect(format,0,1.);ap->submit(f.e,1,std::move(a),2);
        f.e.runIdle();
        EXPECT(ap->rtsSent==7&&ap->rtsLost==7&&!ap->ctsSent&&ap->drops==1&&!ap->sent);
        EXPECT(f.done.size()==1&&f.done[0].second.noData&&f.done[0].second.lost);
        auto b=f.job(2,1.);b.protect(format,0);ap->submit(f.e,2,std::move(b),2);
        f.e.runIdle();
        EXPECT(ap->rtsSent==11&&ap->ctsSent==4&&ap->sent==4&&ap->drops==2);
        EXPECT(f.done.size()==2&&f.done[1].second.requests==4&&!f.done[1].second.noData);
    }
    {
        // Cancel while DATA is already on air. Reusing the radio must
        // never call a destroyed link, release another job or strand a timer.
        Dcf f;auto ap=std::make_shared<Air>();ap->submit(f.e,1,f.job(Dcf::choose(0)),1);
        f.e.runUntil(50*US);EXPECT(ap->pending()==1&&ap->sent==1);
        f.life=std::make_shared<unsigned>();
        ap->submit(f.e,1,f.job(Dcf::choose(3)),1);
        f.e.runIdle();EXPECT(f.done.size()==1&&ap->sent==2&&!ap->pending());
    }
    auto pair=[](bool masked,bool rts){
        Dcf f;auto ap=std::make_shared<Air>();phy::AirFormat format;
        ap->atAP[1]={-59,10};ap->atAP[2]={-60,10};
        if(masked)ap->hidden={{1,2},{2,1}};
        for(int sta=1;sta<=2;++sta)for(int k=0;k<100;++k){
            auto j=f.job(sta*1000+k);
            j.duration=format.duration(1500,6'000'000,false,false);
            if(rts)j.protect(format,0);
            EXPECT(ap->submit(f.e,sta,std::move(j),100));
        }
        f.e.runIdle(30000);
        EXPECT(!ap->pending()&&f.done.size()==200&&!f.e.pending());
        std::cout<<"two uplinks, hidden="<<masked<<", RTS="<<rts<<", delivered "<<200-ap->drops
                 <<"/200, overlaps "<<ap->collisions<<", attempts repeated "<<ap->retries<<", time "<<f.e.now()/US<<" us\n";
        return std::pair<Ns,uint64_t>{f.e.now(),ap->drops};
    };
    auto clear=pair(false,false),reserved=pair(false,true);
    auto hidden=pair(true,false),protectedPair=pair(true,true);
    EXPECT(clear.first<reserved.first);
    EXPECT(protectedPair.first<hidden.first&&protectedPair.second<hidden.second);
}
static void discovery(){
    using wlan::Frame;
    const Mac ap{{2,0,0,9,1,1}};
    Frame q;
    q.kind=wlan::Kind::ProbeRequest;
    q.from=Mac{{2,0,0,9,2,1}};
    q.to=q.bssid=Mac::broadcast();
    q.band=24;q.primary=6;
    auto packet=q.bytes();
    auto read=Frame::read(packet);
    EXPECT(packet.size()>=26&&packet[24]==0&&packet[25]==0);
    const std::vector<uint8_t> supported{1,8,12,18,24,36,48,72,96,108};
    EXPECT(packet.size()>=36&&std::equal(supported.begin(),supported.end(),packet.begin()+26));
    EXPECT(read&&read->ssid.empty()&&read->band==24&&read->primary==6);
    EXPECT(read&&read->probes(ap,6,"Cafe")&&!read->probes(ap,1,"Cafe"));
    EXPECT(!Frame::read(packet,50));
    packet.insert(packet.end(),{3,1,1}); // Conflicting DS Parameter Set.
    EXPECT(!Frame::read(packet));
    q.band=50;q.primary=36;
    read=Frame::read(q.bytes());
    EXPECT(read&&read->ssid.empty()&&read->band==50&&!read->primary);
    EXPECT(!Frame::read(q.bytes(),60));
    // mac80211 advertises 6 GHz capabilities in lower-band probes as well.
    q.he=true;
    packet=q.bytes();packet.insert(packet.end(),{255,3,59,0,0});
    read=Frame::read(packet,50);
    EXPECT(read&&read->band==50&&read->probes(ap,36,"Cafe"));

    q.band=60;q.primary=5;q.he=true;
    EXPECT(q.bytes().empty()); // No wildcard DA + BSSID + SSID on 6 GHz.
    EXPECT(!q.probes(ap,5,"Cafe"));
    q.bssid=ap;
    packet=q.bytes();read=Frame::read(packet);
    EXPECT(read&&read->ssid.empty()&&read->bssid==ap&&read->band==60);
    EXPECT(read&&read->probes(ap,5,"Cafe")&&!read->probes(q.from,5,"Cafe"));
    // A captured wildcard request can still be decoded, but the AP must
    // not respond to a blind broadcast on a 6 GHz PSC.
    if(packet.size()>=24){
        std::fill(packet.begin()+16,packet.begin()+22,0xff);
        read=Frame::read(packet,60);
        EXPECT(read&&read->ssid.empty()&&!read->probes(ap,5,"Cafe"));
    }
    q.bssid=Mac::broadcast();q.ssid="Cafe";
    packet=q.bytes();read=Frame::read(packet);
    EXPECT(read&&read->ssid=="Cafe"&&read->band==60&&read->bssid.isBroadcast());
    EXPECT(packet.size()>=40&&std::equal(supported.begin(),supported.end(),packet.begin()+30));
    EXPECT(read&&read->probes(ap,5,"Cafe")&&!read->probes(ap,5,"Else"));
    q.to=q.from;
    EXPECT(!q.probes(ap,5,"Cafe"));
    EXPECT(wlan::scanMode(60,1)==wlan::Scan::Listen&&wlan::scanMode(60,233)==wlan::Scan::Listen);
    for(int primary=5;primary<=229;primary+=16)
        EXPECT(wlan::scanMode(60,primary)==wlan::Scan::NamedAfterDelay);
}
static void mixedBasicRates(){
    using phy::AirFormat;
    // ns-3.43, 14-octet ACK and a non-integral payload duration.
    EXPECT(AirFormat::dsss(14,2)==304*US);
    EXPECT(AirFormat::dsss(14,2,true)==304*US);
    EXPECT(AirFormat::dsss(14,4,true)==152*US);
    EXPECT(AirFormat::dsss(14,11)==213*US);
    EXPECT(AirFormat::dsss(137,11,true)==296*US);
    EXPECT(AirFormat::dsss(137,22)==292*US);
    EXPECT(AirFormat::dsss(137,22,true)==196*US);
    EXPECT(!AirFormat::dsss(14,0)&&!AirFormat::dsss(14,12));
    AirFormat radio;
    radio.band=24;radio.phyMbps=24;
    constexpr bool individual=false,group=true,data=false,management=true;
    const auto unicast=radio.duration(94,24'000'000,individual,data);
    EXPECT(radio.service(118)==190*US);
    EXPECT(radio.response(individual,management,0)==60*US);
    radio.mixed24=true;
    EXPECT(radio.service(118)==1136*US);
    EXPECT(radio.duration(94,24'000'000,individual,management)==1136*US);
    EXPECT(radio.duration(94,24'000'000,group,data)==1136*US);
    EXPECT(radio.response(group,management,999)==0);
    EXPECT(radio.response(individual,management,999)==314*US+1998);
    EXPECT(radio.response(individual,data,999)==44*US+1998);
    EXPECT(radio.duration(94,24'000'000,individual,data)==unicast);
    for(int band:{50,60}){
        radio.band=band;
        EXPECT(radio.service(118)==184*US);
        EXPECT(radio.response(individual,management,0)==60*US);
    }

    // Verify that the medium consumes the longer PPDU, not only the codec.
    // An AP sends the group frame once. Uplink EAPOL has a unicast ACK.
    Engine clock;
    Station point(clock,1),client(clock,2);
    auto link=connect(point.eth(),client.eth());
    link->air=std::make_shared<Air>();
    link->wifi.band=24;link->wifi.mixed24=true;
    std::vector<FrameSight> seen;
    link->observe=[&](FrameSight e){e.frame=nullptr;seen.push_back(e);};
    int messages=0;
    link->control=[&](int direction,const Frame&){EXPECT(direction==1);++messages;};
    point.send(94);clock.runIdle();
    Frame key;key.bytes.resize(113);
    EthHdr{point.eth()->mac,client.eth()->mac,0x888e}.write(key.data());
    link->transmit(clock,client.eth(),std::move(key),true);clock.runIdle();
    EXPECT(seen.size()==2&&messages==1&&client.arrivals.size()==1);
    if(seen.size()==2){
        EXPECT(seen[0].group&&!seen[0].ack&&seen[0].serialization==1136*US);
        EXPECT(!seen[1].group&&seen[1].serialization==1288*US);
        EXPECT(seen[1].ack==314*US+2*seen[1].propagation);
    }

    wlan::Frame frame;
    frame.from=frame.bssid=Mac{{2,0,0,0,1,1}};
    frame.to=Mac::broadcast();frame.ssid="Cafe";frame.primary=6;
    frame.mixed24=true;
    const wlan::Octets ap{130,132,139,150,12,18,24,36,48,72,96,108};
    const wlan::Octets sta{2,4,11,22,12,18,24,36,48,72,96,108};
    wlan::Octets rates;
    auto packet=frame.bytes();
    EXPECT(wlan::Frame::read(packet,24,&rates)&&rates==ap);
    // AC_VI and AC_VO TXOP limits in the AP's WMM parameter element.
    const wlan::Octets grants{0x42,0x43,94,0,0x62,0x32,47,0};
    EXPECT(std::search(packet.begin(),packet.end(),grants.begin(),grants.end())!=packet.end());
    const wlan::Octets erp{42,1,4,50,4,48,72,96,108};
    EXPECT(std::search(packet.begin(),packet.end(),erp.begin(),erp.end())!=packet.end());
    packet.insert(packet.end(),{50,1,108});
    EXPECT(!wlan::Frame::read(packet,24));
    frame.kind=wlan::Kind::ProbeRequest;frame.bssid=Mac::broadcast();frame.ssid.clear();
    EXPECT(wlan::Frame::read(frame.bytes(),24,&rates)&&rates==sta);
    frame.primary=0;
    EXPECT(!wlan::Frame::read(frame.bytes(),50));
    packet=frame.bytes();
    if(packet.size()>=42){
        std::swap(packet[28],packet[38]); // DSSS 1 Mb/s now resides in IE 50.
        auto reordered=wlan::Frame::read(packet,24);
        EXPECT(reordered&&reordered->mixed24);
    }else EXPECT(false);
    frame.band=50;frame.primary=36;
    EXPECT(wlan::Frame::read(frame.bytes(),50,&rates)&&rates.size()==8&&rates.front()==12);
}
static void management(){
    using wlan::Kind;
    wlan::Frame m;
    Mac ap{{2,0,0,9,1,1}}, client{{2,0,0,9,2,1}};
    m.from=ap;m.to=client;m.bssid=ap;m.ssid="Аудитория";m.sequence=4095;m.tsf=0x456789ab01234567ull;
    m.primary=6;m.security=wlan::Security::Wpa2;m.he=true;m.streams=2;m.aid=17;
    for(auto kind:{Kind::ProbeRequest,Kind::ProbeResponse,Kind::Beacon,Kind::Authentication,
          Kind::AssocRequest,Kind::AssocResponse,Kind::ReassocRequest,Kind::ReassocResponse}){
        m.kind=kind;m.previous=Mac{{2,0,0,9,3,1}};m.retry=true;
        bool up=m.request()||kind==Kind::ProbeRequest||kind==Kind::Authentication;
        m.to=kind==Kind::Beacon||kind==Kind::ProbeRequest?Mac::broadcast():up?ap:client;
        m.bssid=kind==Kind::ProbeRequest?Mac::broadcast():ap;m.from=up?client:ap;
        auto raw=m.bytes();
        auto got=wlan::Frame::read(raw);EXPECT(got);
        if(!got)continue;
        EXPECT(got->to==m.to&&got->from==m.from&&got->kind==kind&&got->bssid==m.bssid);
        EXPECT(got->sequence==4095&&got->retry&&raw[22]==240&&raw[23]==255);
        if(m.discovery())EXPECT(got->tsf==m.tsf&&got->interval==100&&got->primary==6);
        if(m.discovery()||m.request())EXPECT(got->ssid==m.ssid&&got->security==m.security&&!got->pmf);
        if(kind==Kind::ReassocRequest)EXPECT(got->previous==m.previous);
        if(m.response())EXPECT(got->aid==17&&raw[29]==0xc0);
        if(kind!=Kind::Authentication)EXPECT(got->he&&got->streams==2);
        for(unsigned n=0;n<24;n++)EXPECT(!wlan::Frame::read({raw.begin(),raw.begin()+n}));
        raw.resize(raw.size()-1);EXPECT(!wlan::Frame::read(raw));
    }
    m.kind=Kind::Beacon;m.to=Mac::broadcast();m.primary=5;m.center=15;m.width=160;m.band=60;
    for(auto s:{wlan::Security::Wpa3,wlan::Security::Owe}){
        m.security=s;
        auto raw=m.bytes();
        auto got=wlan::Frame::read(raw);
        EXPECT(got&&got->pmf&&got->security==s&&got->band==60&&got->primary==5&&got->width==160&&got->center==15);
        raw[37]=33;EXPECT(!wlan::Frame::read(raw));
        raw=m.bytes();raw.insert(raw.end(),{0,1,65});EXPECT(!wlan::Frame::read(raw));
        raw=m.bytes();raw[1]|=1;EXPECT(!wlan::Frame::read(raw));
        raw=m.bytes();raw[22]|=3;EXPECT(!wlan::Frame::read(raw));
    }
    m.security=wlan::Security::Wpa2;EXPECT(!wlan::Frame::read(m.bytes()));
    m.ssid=std::string(33,'a');EXPECT(m.bytes().empty());
    m.kind=Kind::AssocResponse;m.ssid="ok";m.aid=2008;EXPECT(m.bytes().empty());
}
int main(){
    discovery();management();mixedBasicRates();vhtSymbolBoundaries();copper();priority();hiddenStations();
    auto shortFrame=errors(true,60),full=errors(false,1514);
    EXPECT(shortFrame==errors(false,60)&&full==errors(true,1514)&&full>shortFrame);
    Dcf{}.test();broadcast();detachRadio();singleMpdu();txop();downlinkTxop();txopQueue();truncation();EXPECT(crowd()==crowd());
    std::cout<<"BER 1e-4, lost "<<shortFrame<<"/10000 short, "<<full<<"/10000 full\n";
    std::cout<<"Medium: "<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
