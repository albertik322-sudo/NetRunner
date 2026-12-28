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
        radio.bits6=phy::dataSixths(false,20,1,0);
        EXPECT(radio.bits6==156&&phy::rateMbps(false,20,1,0,800)==6.5);
        EXPECT(radio.psduBytes(4072,false)==4096);
        EXPECT(radio.duration(4072,7'000'000,false,false)==5090*US);
        // HE SU, 2x LTF + 0.8 us GI, a single symbol at MCS 11.
        radio.he=true;radio.band=60;radio.phyMbps=143;radio.guardNs=800;
        radio.bits6=phy::dataSixths(true,20,1,11);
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
    management();copper();priority();hiddenStations();
    auto shortFrame=errors(true,60),full=errors(false,1514);
    EXPECT(shortFrame==errors(false,60)&&full==errors(true,1514)&&full>shortFrame);
    Dcf{}.test();broadcast();EXPECT(crowd()==crowd());
    std::cout<<"BER 1e-4, lost "<<shortFrame<<"/10000 short, "<<full<<"/10000 full\n";
    std::cout<<"Medium: "<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}
