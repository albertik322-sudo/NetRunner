#include "Bridge.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

using namespace net::rf;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
static void physics(){
    Site first{1,{0,0},{24,6,20},15,.10};
    auto second=first;second.id=2;second.at={180,80};
    EXPECT(std::abs(first.radius()-300)<.00001);
    EXPECT(std::abs(first.direct({300,0})+82)<.00001);
    EXPECT(first.direct({200,0})<first.direct({150,0}));
    std::vector<Wall> walls={{10,{50,-80},{50,10},3,5},{11,{100,-40},{100,30},9,13}};
    auto p=receive(first,{150,0},walls);
    EXPECT(p.hits.size()==2&&p.wallLoss==12&&p.hits[0].id==10&&p.hits[1].id==11);
    EXPECT(std::abs(p.signal+12-p.freeLevel)<.001);
    walls.push_back({12,{50,0},{50,80},4,7});
    EXPECT(receive(first,{150,0},walls).wallLoss==13);
    EXPECT(receive(first,{-100,0},walls).wallLoss==0);
    EXPECT(receive(first,{90,-200},walls).wallLoss==0);
    auto through=measure({140,0},{first},walls);
    EXPECT(!through[0].reachable);
    auto open=measure({140,0},{first},{});
    EXPECT(open[0].reachable&&open[0].mbps>0);
    auto shared=measure({140,0},{first,second},{});
    EXPECT(shared[0].neighbors[0].shared);EXPECT(shared[0].airtime<open[0].airtime);
    second.band.channel=8;second.utilization=.65;
    auto noise=measure({140,0},{first,second},{});
    EXPECT(!noise[0].neighbors[0].shared);EXPECT(noise[0].noise>open[0].noise);EXPECT(!noise[0].reachable);
    EXPECT(std::abs(first.band.overlap(second.band)-.5)<.0001);
    second.band.channel=11;
    auto clear=measure({140,0},{first,second},{});
    EXPECT(clear[0].neighbors.empty()&&clear[0].noise==open[0].noise);
    second.band={50,36,20};
    EXPECT(second.band.valid()&&second.band.frequency()==5180);
    EXPECT(second.radius()<first.radius());
    EXPECT((Band{50,44,80}.frequency()==5210));
    EXPECT((Band{50,44,80}.overlap(second.band)==1));
    EXPECT((Band{50,36,20}.overlap({50,44,80})==.25));
    EXPECT(receive({3,{0,0},second.band,15,0},{150,0},walls).wallLoss==20);
    EXPECT(!(Band{24,36,20}.valid())&&!(Band{50,1,80}.valid()));
    EXPECT(!(Band{24,1,80}.valid()));
    auto speed=measure({185,80},{second},{}).at(0).phy;
    second.band.width=80;
    EXPECT(measure({185,80},{second},{}).at(0).phy>speed);
    second.power=30;
    EXPECT(second.radius()>first.radius());
}
static Map active(int band=24,int channel=6){
    return {{"op","radio"},{"enabled",true},{"ssid","Laboratory"},{"secure",true},{"key","test-only"},
        {"channel",channel},{"band",band},{"width",20},{"load",10},{"powerDbm",15}};
}
static void reflectedCorridor(){
    Bridge b(nullptr,true);
    EXPECT(b.example(-1));
    int ap=b.add("ap",0,0);
    Map cfg=active(50,36);cfg["reflections"]=true;cfg["measured"]=true;
    EXPECT(b.configure(ap,cfg));
    for(int y:{-30,30}){
        auto wall=b.specimens().at(5).toMap();
        wall["x"]=-40;wall["x2"]=170;wall["y"]=wall["y2"]=y;
        EXPECT(b.wall(wall)>0);
    }
    const auto rays=b.measureFor(100,0,ap,15).at(0).toMap()["echoes"].toList();
    int pairs=0;
    for(const auto& item:rays){
        const auto ray=item.toMap();
        if(!ray.contains("secondId"))continue;
        ++pairs;
        EXPECT(num(ray,"secondId")!=num(ray,"id")&&!str(ray,"secondName").isEmpty());
        EXPECT(num(ray,"x")==25&&num(ray,"x2")==75);
        EXPECT(num(ray,"y")==-num(ray,"y2")&&std::abs(num(ray,"y"))==30);
        EXPECT(std::abs(ray["middle"].toDouble()-std::sqrt(61.))<1e-6);
        EXPECT(std::abs(ray["angle"].toDouble()-ray["angle2"].toDouble())<1e-6);
    }
    EXPECT(pairs==2);
}
static void storeyPlans(){
    Bridge b(nullptr,true);EXPECT(b.example(-1));b.play(false,1);
    int ap=b.add("ap",0,0),sta=b.add("laptop",40,0),server=b.add("server",-140,-30);
    EXPECT(b.connectPorts(server,"",ap,"","auto",8)>0);
    EXPECT(b.configure(server,{{"op","host"},{"ip","10.1.2.1"},{"prefix",24}}));
    EXPECT(b.configure(sta,{{"op","host"},{"ip","10.1.2.2"},{"prefix",24}}));
    auto cfg=active(50,36);cfg["measured"]=true;cfg["reflections"]=false;cfg["load"]=0;
    auto mobile=active(0);mobile["storey"]=3;
    EXPECT(b.configure(ap,cfg)&&b.configure(sta,mobile));b.advance(SEC);
    auto read=[&](){return b.measureFor(40,0,ap,15,sta).value(0).toMap();};
    auto at=read();EXPECT(num(at,"slabs")==2&&!flag(at,"available"));
    EXPECT(num(at,"txStorey")==1&&num(at,"rxStorey")==3);
    EXPECT(at["hits"].toList().size()==2&&b.survey(sta).empty());
    EXPECT(std::abs(at["metres"].toDouble()-std::sqrt(52.))<1e-8);
    auto before=b.snapshot();
    auto up=b.previewRadio(40,0,ap,{{QString::number(ap),Map{{"storey",3}}}},b.walls(),15,sta);
    EXPECT(num(up,"slabs")==0&&flag(up,"available")&&num(up,"txStorey")==3);
    EXPECT(b.measureFor(40,0,ap,15,sta,2).value(0).toMap()["slabs"].toInt()==1);
    EXPECT(b.measureFor(40,0,ap,15,sta,17).empty());
    EXPECT(before==b.snapshot());
    Map wall{{"x",10},{"y",-80},{"x2",10},{"y2",80},{"material","brick"},{"storey",2}};
    for(auto invalid:List{true,0,-1,17,1.5,"не этаж"}){
        auto bad=wall;bad["storey"]=invalid;
        EXPECT(b.wall(bad)<1&&b.snapshot()==before);
        bad=mobile;bad["storey"]=invalid;EXPECT(!b.configure(sta,bad)&&b.snapshot()==before);
    }
    int id=b.wall(wall);EXPECT(id>0);
    cfg["storey"]=3;EXPECT(b.configure(ap,cfg));b.advance(SEC);
    EXPECT(read()["hits"].toList().empty()&&b.survey(sta).size()==1);
    EXPECT(b.probe(sta,server));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    wall["id"]=id;wall["storey"]=3;EXPECT(b.wall(wall)==id);
    EXPECT(read()["hits"].toList().size()==1);
    auto same=b.fadingProfile(40,0,ap,{},3);
    auto below=b.fadingProfile(40,0,ap,{},1);
    EXPECT(below["high"].toDouble()<same["low"].toDouble()-45.);
    auto doc=b.snapshot();QTemporaryDir dir;auto url=QUrl::fromLocalFile(dir.filePath("levels.ntt"));
    EXPECT(b.save(url)&&b.open(url));b.advance(SEC);
    EXPECT(doc==b.snapshot()&&num(read(),"rxStorey")==3&&num(read(),"txStorey")==3);
    EXPECT(num(b.walls().at(0).toMap(),"storey")==3);
    EXPECT(b.applyAirPlan({{QString::number(ap),Map{{"storey",1}}}}));
    EXPECT(!flag(read(),"available")&&num(read(),"slabs")==2);
    b.undo(false);EXPECT(doc==b.snapshot());
}
static void sharing(){
    Network n;
    for(int i=1;i<=2;++i){
        int ap=n.add("ap",i*150,0);
        int pc=n.add("laptop",i*150,30);
        auto p=active(24,6);p["secure"]=false;p["load"]=0;p["ssid"]="campus-"+QString::number(i);
        EXPECT(n.get(ap)->radio.set(p,true).isEmpty());
        p["band"]=0;
        EXPECT(n.get(pc)->radio.set(p,false).isEmpty());n.get(pc)->host()->nic().radio=true;
    }
    n.syncWireless();n.engine.runUntil(SEC);
    auto& a=n.get(2)->host()->nic();auto& b=n.get(4)->host()->nic();
    EXPECT(a.link&&b.link&&a.link->authorized&&b.link->authorized);
    EXPECT(a.link->air->nearby.size()==1&&b.link->air->nearby.size()==1);
    const auto& station=n.get(4)->radio;
    EXPECT(station.associatedFrequency==2437&&station.mcs>=0);
    EXPECT(b.link->wifi.width==20&&b.link->wifi.mcs==station.mcs);
    auto launch=[&](){
        a.owner->sendFrame(n.engine,a,Frame{std::vector<uint8_t>(1500)});
        b.owner->sendFrame(n.engine,b,Frame{std::vector<uint8_t>(1500)});
    };
    auto left=a.link->air,right=b.link->air;
    std::vector<std::pair<Ns,Ns>> exchange;
    auto timing=[&](const FrameSight& s){exchange.push_back({s.time,s.time+s.serialization+s.ack});};
    a.link->observe=timing;b.link->observe=timing;
    launch();n.engine.runUntil(2*SEC);
    EXPECT(exchange.size()==2&&exchange[1].first>=exchange[0].second);
    EXPECT(left->sent&&right->sent&&left->busy>SEC&&right->busy>SEC);
    n.get(3)->radio.channel=11;n.syncWireless();
    EXPECT(a.link->air->nearby.empty()&&b.link->air->nearby.empty());
    EXPECT(station.associatedFrequency==2462&&b.link->wifi.mcs==station.mcs);
    exchange.clear();launch();n.engine.runUntil(3*SEC);
    EXPECT(exchange.size()==2&&exchange[1].first<exchange[0].second);
}
static void hiddenStations(){
    Bridge b(nullptr,true);EXPECT(b.example(-1));b.play(false,1);
    int ap=b.add("ap",0,-240),left=b.add("laptop",-160,0),right=b.add("laptop",160,0);
    int server=b.add("server",-220,-240);
    EXPECT(b.connectPorts(server,"",ap,"","auto",8)>0);
    auto cfg=active(50,36);cfg["measured"]=true;cfg["load"]=0;cfg["reflections"]=false;
    cfg["wifi6"]=true;
    EXPECT(b.configure(ap,cfg));
    auto client=cfg;client["powerDbm"]=5;
    for(int id:{left,right,server}){
        EXPECT(b.configure(id,{{"op","host"},{"ip","10.50.0."+QString::number(id)},{"prefix",24}}));
        if(id!=server)EXPECT(b.configure(id,client));
    }
    b.advance(SEC);
    auto read=[&](int id){return b.info(id)["radio"].toMap();};
    auto peers=[&](int id){return read(id)["hiddenPeers"].toList();};
    EXPECT(peers(ap).empty()&&peers(left).empty());
    int wall=b.wall({{"x",0},{"y",-95},{"x2",0},{"y2",185},{"material","concrete"}});
    b.advance(SEC);
    EXPECT(wall>0&&peers(ap).size()==2&&peers(left).size()==1&&peers(right).size()==1);
    for(auto raw:peers(ap)){
        Map s=raw.toMap();
        EXPECT(s["level"].toDouble()<s["gate"].toDouble()&&num(s,"wallLoss")==21);
        EXPECT((num(s,"sender")==right)==(num(s,"listener")==left));
    }
    EXPECT(num(read(left),"ap")==ap&&num(read(right),"ap")==ap);
    auto stable=b.snapshot();
    for(auto value:List{-1,2348,0.7,"","0x10",true}){
        auto bad=client;bad["rtsThreshold"]=value;
        EXPECT(!b.configure(left,bad)&&b.snapshot()==stable);
    }
    auto hiddenLoad=[&](){
        for(int id:{left,right})b.execute(id,"ping -n 2 -l 1400 10.50.0."+QString::number(server));
        b.advance(3*SEC);
    };
    hiddenLoad();EXPECT(num(read(ap),"overlaps")>0&&num(read(ap),"rtsSent")==0);
    client["rtsThreshold"]=512;
    for(auto id:{left,right}){
        auto before=read(id);
        EXPECT(b.configure(id,client));
        auto after=read(id);
        EXPECT(num(after,"rtsThreshold")==512&&!flag(after,"joining")&&num(after,"aid")==num(before,"aid"));
        EXPECT(after["management"]==before["management"]&&after["association"]==before["association"]);
    }
    hiddenLoad();
    EXPECT(num(read(ap),"rtsSent")>=4&&num(read(ap),"ctsSent")>=4);
    int guarded=0,unguarded=0;
    for(auto entry:b.events("ICMP",0)){
        auto item=entry.toMap();auto id=num(item,"serial");
        auto hop=b.hop(id),timing=b.details(id)["timing"].toMap();
        if(num(hop,"b")!=ap||!flag(timing,"radio"))continue;
        if(!num(timing,"rtsTries")){++unguarded;continue;}
        EXPECT(num(timing,"rtsNs")>100000&&num(timing,"rtsNs")<200000);
        EXPECT(num(timing,"queuedNs")>=0&&flag(timing,"received"));
        ++guarded;
    }
    EXPECT(guarded>=4&&unguarded>0);
    const auto atRest=b.snapshot();
    auto counters=read(ap);auto rows=b.events("",0).size();
    auto trial=b.compareUplinks(ap,left,right,1500);
    auto none=trial["off"].toMap(),every=trial["on"].toMap();
    EXPECT(!trial.isEmpty()&&!flag(trial,"leftHears")&&!flag(trial,"rightHears"));
    EXPECT(none["hidden"].toInt()>0&&num(none,"rts")==0);
    EXPECT(num(every,"cts")>=128&&num(every,"received")>num(none,"received"));
    EXPECT(trial["current"]==trial["on"]&&trial==b.compareUplinks(ap,left,right,1500));
    auto small=b.compareUplinks(ap,left,right,128);
    EXPECT(small["current"]==small["off"]&&small["current"]!=small["on"]);
    EXPECT(b.compareUplinks(ap,left,left,1500).isEmpty()&&b.compareUplinks(ap,left,server,1500).isEmpty());
    EXPECT(b.compareUplinks(ap,left,right,1501).isEmpty()&&b.compareUplinks(server,left,right,1500).isEmpty());
    EXPECT(b.snapshot()==atRest&&counters==read(ap)&&b.events("",0).size()==rows);
    std::cout<<"two offices "<<QJsonDocument::fromVariant(trial).toJson(QJsonDocument::Compact).toStdString()<<"\n";
    EXPECT(num(b.info(0x1000000+left),"rtsSent")==num(read(ap),"rtsSent"));
    QTemporaryDir dir;auto url=QUrl::fromLocalFile(dir.filePath("hidden.ntt"));
    auto protectedDoc=b.snapshot();
    EXPECT(!QJsonDocument::fromVariant(protectedDoc).toJson().contains("hiddenPeers"));
    EXPECT(b.save(url)&&b.open(url));b.advance(SEC);
    EXPECT(protectedDoc==b.snapshot()&&num(read(left),"rtsThreshold")==512&&peers(ap).size()==2);
    b.moveItems({Map{{"id",wall},{"x",320},{"y",-95}}});
    EXPECT(peers(ap).empty()&&peers(right).empty()&&peers(left).empty());
    auto clear=b.compareUplinks(ap,left,right,1500);
    EXPECT(flag(clear,"leftHears")&&flag(clear,"rightHears")&&!num(clear["off"].toMap(),"hidden"));
    EXPECT(clear["off"].toMap()["ms"].toDouble()<clear["on"].toMap()["ms"].toDouble());
    b.undo(false);b.advance(SEC);
    EXPECT(peers(ap).size()==2);
    b.removeItems({left});b.advance(SEC);EXPECT(peers(ap).empty()&&peers(right).empty());
    EXPECT(b.openPreset("28-hidden"));b.advance(2*SEC);
    auto sample=b.compareUplinks(1,2,3,1500);
    EXPECT(peers(1).size()==2&&sample["current"]==sample["off"]&&num(sample["on"].toMap(),"received")>num(sample["off"].toMap(),"received"));
    EXPECT(b.probe(2,4));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
}
static void topology(){
    Bridge b(nullptr,true);EXPECT(b.example(-1));b.play(false,1);
    int ap=b.add("ap",0,0),laptop=b.add("laptop",180,0),server=b.add("server",-140,-30);
    EXPECT(b.connectPorts(server,"",ap,"","auto",8)>0);
    EXPECT(b.configure(server,{{"op","host"},{"ip","10.1.2.1"},{"prefix",24}}));
    EXPECT(b.configure(laptop,{{"op","host"},{"ip","10.1.2.2"},{"prefix",24}}));
    EXPECT(b.configure(ap,active()));EXPECT(b.configure(laptop,active(0)));
    b.advance(SEC);
    auto connected=[&](){return b.info(laptop).value("radio").toMap().value("state")=="Подключено";};
    EXPECT(connected());EXPECT(b.survey(laptop).size()==1);
    auto signal=b.survey(laptop).at(0).toMap();
    EXPECT(b.probe(laptop,server));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
    EXPECT(b.events("EAPOL",0).size()==4);
    int id=b.wall({{"x",100},{"y",-80},{"x2",100},{"y2",80},{"material","brick"}});
    EXPECT(id>0);EXPECT(!connected());EXPECT(b.survey(laptop).isEmpty());
    auto report=b.measure(180,0,ap).at(0).toMap();
    EXPECT(num(signal,"signal")-num(report,"signal")==9);
    EXPECT(!flag(report,"available")&&num(report,"loss")==9);
    EXPECT(b.previewRadio(180,0,ap,{},b.walls())==report);
    auto improved=b.previewRadio(180,0,ap,{{QString::number(ap),Map{{"x",140},{"y",0}}}},b.walls());
    EXPECT(num(improved,"loss")==0&&flag(improved,"available"));
    EXPECT(num(improved,"signal")>num(report,"signal"));
    EXPECT(b.measure(180,0,ap).front().toMap()==report);
    EXPECT(num(b.previewRadio(180,0,ap,{},{}),"loss")==0);
    EXPECT(b.channelPlan(ap,50,80).size()==24);
    EXPECT(b.channelPlan(ap,24,80).isEmpty());
    EXPECT(b.surveyBand(laptop,50).isEmpty());
    EXPECT(report["hits"].toList().size()==1);
    auto wall=b.info(id);wall["db24"]=2;EXPECT(b.wall(wall)==id);
    b.advance(SEC);EXPECT(connected());EXPECT(b.survey(laptop).front().toMap()["loss"]==2);
    b.undo(false);b.advance(SEC);EXPECT(!connected());
    b.undo(true);b.advance(SEC);EXPECT(connected());
    auto count=b.walls().size();EXPECT(b.copySelection({id}));auto inserted=b.pasteSelection();EXPECT(inserted.size()==1);
    EXPECT(b.walls().size()==count+1);b.removeItems(inserted);EXPECT(b.walls().size()==count);
    b.moveItems({Map{{"id",id},{"x",280},{"y",-80}}});
    EXPECT(num(b.info(id),"x2")==280);
    EXPECT(b.measure(180,0,ap).front().toMap()["loss"]==0);
    EXPECT(b.configure(ap,active(50,36)));b.advance(SEC);EXPECT(connected());
    EXPECT(b.configure(laptop,active(24)));b.advance(SEC);EXPECT(!connected());
    EXPECT(b.configure(laptop,active(50,36)));b.advance(SEC);EXPECT(connected());
    auto doc=b.snapshot();QTemporaryDir dir;auto url=QUrl::fromLocalFile(dir.filePath("radio.ntt"));
    EXPECT(b.save(url));EXPECT(b.open(url));b.advance(SEC);EXPECT(connected());
    EXPECT(doc==b.snapshot());EXPECT(b.info(ap)["radio"].toMap()["frequency"]==5180);
    auto invalid=active(50,6);EXPECT(!b.configure(ap,invalid));EXPECT(doc==b.snapshot());
    invalid=active(24,6);invalid["width"]=80;EXPECT(!b.configure(ap,invalid));
    auto damaged=doc;wall["id"]=ap;damaged["walls"]=List{wall};EXPECT(!b.load(damaged));EXPECT(doc==b.snapshot());
    EXPECT(b.wall({{"x",0},{"y",1},{"x2",0},{"y2",1},{"material","brick"}})<0);
    EXPECT(!b.channels(ap).empty());EXPECT(b.channels(ap).at(0).toMap()["score"]==100);
    int competitor=b.add("ap",200,80);auto guest=active(50,36);guest["ssid"]="Guest";guest["load"]=80;
    EXPECT(b.configure(competitor,guest));EXPECT(num(b.channels(ap).at(0).toMap(),"score")<100);
    EXPECT(b.channels(ap).at(1).toMap()["score"]==100);
    auto twin=active(50,36);EXPECT(b.configure(competitor,twin));b.advance(SEC);
    EXPECT(b.info(laptop)["radio"].toMap()["ap"]==competitor);
    b.moveItems({Map{{"id",laptop},{"x",20},{"y",0}}});b.advance(SEC);
    EXPECT(b.info(laptop)["radio"].toMap()["ap"]==ap);
    EXPECT(b.probe(laptop,server));b.advance(SEC);EXPECT(b.probeStatus()["received"]==1);
}
static void clientLimits(){
    Bridge b(nullptr,true);
    EXPECT(b.example(-1));b.play(false,1);
    auto ap=b.add("ap",0,0),pc=b.add("laptop",40,0);
    auto cfg=active(50,36);
    cfg["measured"]=true;cfg["streams"]=4;cfg["wifi6"]=true;cfg["width"]=80;
    EXPECT(b.configure(ap,cfg));
    auto generic=b.measure(40,0,ap).front().toMap();
    EXPECT(num(generic,"usedStreams")==4);
    EXPECT(!str(b.measureFor(40,0,ap,15,pc).front().toMap(),"receiverHint").isEmpty());
    auto sta=active(0,6);sta["streams"]=1;sta["wifi6"]=true;
    auto compare=[&](){
        EXPECT(b.configure(pc,sta));b.advance(SEC);
        auto state=b.info(pc)["radio"].toMap();
        EXPECT(str(state,"state")=="Подключено");
        auto data=b.measureFor(40,0,ap,15,pc).front().toMap();
        EXPECT(num(data,"receiver")==pc&&str(data,"receiverHint").isEmpty());
        EXPECT(num(data,"mbps")==num(state,"mbps")&&num(data,"phy")==num(state,"phy"));
        EXPECT(num(data,"mcs")==num(state,"mcs")&&num(data,"phy")<num(generic,"phy"));
        EXPECT(b.previewRadio(40,0,ap,{},b.walls(),15,pc)==data);
        EXPECT(b.survey(pc).at(0).toMap()==data);
        return data;
    };
    auto narrow=compare();
    EXPECT(flag(narrow,"wifi6")&&num(narrow,"usedStreams")==1);
    sta["streams"]=2;
    auto wider=compare();
    EXPECT(num(wider,"usedStreams")==2&&num(wider,"phy")>num(narrow,"phy"));
    sta["wifi6"]=false;
    auto old=compare();
    EXPECT(!flag(old,"wifi6")&&num(old,"phy")<num(narrow,"phy"));
    auto plan=b.previewRadio(40,0,ap,{{QString::number(ap),Map{{"band",60},{"channel",113},{"rfWidth",20}}}},b.walls(),15,pc);
    EXPECT(flag(plan,"available")&&str(plan,"receiverHint").contains("6E"));
    EXPECT(b.measure(40,0,ap).front().toMap()==generic);
}
static void roomTest(){
    Bridge b(nullptr,true);
    EXPECT(b.example(-1));b.play(false,1);
    int ap=b.add("ap",0,0),neighbor=b.add("ap",165,0),pc=b.add("laptop",140,0);
    auto cfg=b.info(ap)["radio"].toMap();
    EXPECT(flag(cfg,"measured"));
    EXPECT(b.specimens().size()==7);
    auto wall=b.specimens().at(3).toMap();
    wall["x"]=50;wall["x2"]=50;wall["y"]=-100;wall["y2"]=100;
    int id=b.wall(wall);
    EXPECT(id>0&&num(b.info(id),"specimen")==1);
    auto saved=b.snapshot();
    auto at=[&](){return b.measure(140,0,ap).front().toMap();};
    auto base=at();
    EXPECT(flag(base,"measured")&&flag(base,"available")&&!flag(base,"hasInterference"));
    EXPECT(std::abs(base["loss"].toDouble()-4.81)<.02);
    EXPECT(num(base,"frequency")==2437);
    EXPECT(base["neighbors"].toList().at(0).toMap()["shared"]==true);
    const auto plan=b.channelPlan(ap,24,20);
    const auto same=plan[5].toMap();
    EXPECT(num(same,"defer")==1&&flag(same,"measured")&&num(same,"free")==80);
    EXPECT(same["rise"].toDouble()==0.&&num(same,"score")<100);
    auto none=b.channelPlan(ap,50,20).at(0).toMap();
    EXPECT(num(none,"others")==0&&num(none,"score")==100);
    auto k=QString::number(ap),n=QString::number(neighbor),p=QString::number(pc);
    Map change{{k,Map{{"dbm",18}}},{n,Map{{"load",60},{"channel",8},{"dbm",8}}}};
    auto expected=b.previewRadio(140,0,ap,change,b.walls());
    EXPECT(flag(expected,"hasInterference")&&!flag(expected,"available"));
    EXPECT(std::abs(expected["totalLevel"].toDouble()-base["totalLevel"].toDouble()-3.)<.01);
    EXPECT(base["background"]==expected["background"]);
    EXPECT(saved==b.snapshot());
    EXPECT(b.applyAirPlan(change));
    EXPECT(expected==at());
    auto testPlan=b.forecastChannels(ap,24,20,{}).at(5).toMap();
    EXPECT(testPlan["level"]==expected["returnNoise"]&&num(testPlan,"defer")==0);
    EXPECT(testPlan["rise"].toDouble()>10.&&num(testPlan,"score")<100);
    EXPECT(b.forecastChannels(ap,24,20,{{"measured",false}})[5].toMap().count("rise")==0);
    b.undo(false);EXPECT(at()==base&&saved==b.snapshot());
    b.undo(true);EXPECT(expected==at());
    saved=b.snapshot();
    for(auto invalid:std::vector<Map>{{{"dbm",33}},{{"channel",88}},{{"ssid","fake"}},
        {{"band",60},{"channel",5}},{{"load",500}},{{"measured",1}},{{"channel","foo"}}}){
        EXPECT(!b.applyAirPlan({{k,Map{{"dbm",22}}},{n,invalid}}));EXPECT(b.snapshot()==saved);
    }
    auto sensed=b.previewRadio(140,0,ap,{{n,Map{{"dbm",20}}}},b.walls());
    EXPECT(!flag(sensed,"hasInterference")&&sensed["neighbors"].toList().at(0).toMap()["shared"].toBool());
    EXPECT(num(sensed,"airtime")==30);
    EXPECT(!b.applyAirPlan({{p,Map{{"channel",1}}}}));
    EXPECT(!b.applyAirPlan({{QString::number(id),Map{{"dbm",1}}}}));
    EXPECT(b.applyAirPlan({{n,Map{{"channel",1},{"band",24},{"dbm",-5}}},{p,Map{{"dbm",8}}}}));
    auto auth=active(0,6);auth["ssid"]=cfg["ssid"];auth["secure"]=false;auth["key"]="";auth["powerDbm"]=8;
    EXPECT(b.configure(pc,auth));b.advance(SEC);
    auto state=[&](){return b.info(pc)["radio"].toMap();};
    EXPECT(state()["state"]=="Подключено");
    EXPECT(b.applyAirPlan({{k,Map{{"dbm",25}}}}));
    EXPECT(state()["state"]=="Подключено");
    EXPECT(b.applyAirPlan({{p,Map{{"dbm",-5}}}}));
    auto block=b.specimens().at(6).toMap();
    block["x"]=80;block["x2"]=80;block["y"]=-100;block["y2"]=100;
    EXPECT(b.wall(block)>0);
    auto view=b.measureFor(140,0,ap,-5).at(0).toMap();
    EXPECT(!flag(view,"available")&&view["upMargin"].toDouble()<0&&view["downMargin"].toDouble()>0);
    EXPECT(state()["state"]=="Точка не слышит ответ");
    auto nearby=b.survey(pc);
    EXPECT(nearby.size()==1&&num(nearby[0].toMap(),"id")==neighbor);
    auto file=b.snapshot();EXPECT(b.load(file));EXPECT(file==b.snapshot());
    EXPECT(b.measureFor(140,0,ap,-5).at(0).toMap()==view);
    EXPECT(flag(b.info(ap)["radio"].toMap(),"measured"));
    auto damage=file;auto walls=damage["walls"].toList();auto broken=walls[0].toMap();
    broken["specimen"]=2;walls[0]=broken;damage["walls"]=walls;
    EXPECT(!b.load(damage));EXPECT(file==b.snapshot());
    EXPECT(b.measureFor(1,1,ap,33).empty());
}
static bool hasStep(const Radio& r,const QString& name){
    for(auto raw:r.joinTrace)if(str(raw.toMap(),"frame").contains(name))return true;
    return false;
}
static void movement(){
    Network n;
    auto server=n.add("server",-10,100),edge=n.add("switch",260,120);
    auto a=n.add("ap",0,0),b=n.add("ap",480,0),laptop=n.add("laptop",20,0);
    auto bridge=n.get(edge)->sw();bridge->stpEnabled=false;
    EXPECT(n.link(edge,"Fa0/1",a,"")>0);
    EXPECT(n.link(edge,"Fa0/2",b,"")>0);
    EXPECT(n.link(edge,"Fa0/3",server,"")>0);
    auto h=n.get(laptop)->host();auto& r=n.get(laptop)->radio;
    auto srv=n.get(server);
    EXPECT(srv->configureHost({{"ip","10.9.4.1"},{"prefix",24}}).isEmpty());
    EXPECT(srv->services({{"dhcp",true},{"from","10.9.4.2"},{"to","10.9.4.220"},{"prefix",24}}).isEmpty());
    EXPECT(n.get(a)->radio.set(active(),true).isEmpty());
    EXPECT(n.get(b)->radio.set(active(24,11),true).isEmpty());
    EXPECT(r.set(active(0),false).isEmpty());
    h->nic().radio=true;h->nic().name="wlan0";
    EXPECT(n.get(laptop)->configureHost({{"dhcp",true}}).isEmpty());
    n.syncWireless();n.engine.runUntil(US*15);
    EXPECT(r.joining&&!h->carrier(h->nic())&&r.joinTrace.empty());
    n.engine.runUntil(20*SEC);
    auto key=SwitchL2::macKey(1,h->nic().mac);
    EXPECT(hasStep(r,"Probe")&&hasStep(r,"Open System")&&hasStep(r,"Association Response"));
    EXPECT(hasStep(r,"EAPOL-Key 4/4")&&!r.joining&&r.beacons>185&&r.aid==1);
    EXPECT(r.ap==a&&h->ip==address("10.9.4.2")&&h->dhcpClient.usable());
    EXPECT(bridge->macTable[key].port==bridge->port("Fa0/1"));
    auto original=h->dhcpClient.leaseExpiry;auto old=r.bssid;
    h->x=240;n.syncWireless();n.engine.runUntil(21*SEC);
    EXPECT(r.ap==a&&h->dhcpClient.leaseExpiry==original);
    h->x=460;n.syncWireless();
    EXPECT(r.ap==b&&r.previousBssid==old&&!h->carrier(h->nic()));
    n.engine.runUntil(21*SEC+80*MS);
    EXPECT(hasStep(r,"Reassociation Request")&&hasStep(r,"Reassociation Response"));
    EXPECT(h->carrier(h->nic())&&h->ip==address("10.9.4.2")&&h->dhcpClient.usable());
    EXPECT(h->dhcpClient.leaseExpiry==original&&r.aid==1&&r.bssid!=old);
    EXPECT(bridge->macTable[key].port==bridge->port("Fa0/2"));
    EXPECT(!r.data(false).contains("bssid")&&!r.data(false).contains("management"));
    // A client leaving the shared distribution system must renew even
    // when the next AP advertises an identical name and key.
    auto other=n.add("ap",940,0);
    EXPECT(n.get(other)->radio.set(active(24,1),true).isEmpty());
    h->x=945;n.syncWireless();
    n.engine.runUntil(23*SEC);
    EXPECT(r.ap==other&&h->carrier(h->nic())&&!h->ip.v&&!h->dhcpClient.usable());
    n.remove(other);n.engine.runUntil(25*SEC);EXPECT(!h->nic().link);
}
static void interruption(){
    Network n;
    int ap=n.add("ap",0,0),laptop=n.add("laptop",30,0);
    auto h=n.get(laptop)->host();auto& r=n.get(laptop)->radio;
    EXPECT(n.get(ap)->radio.set(active(),true).isEmpty());EXPECT(r.set(active(0),false).isEmpty());
    h->nic().radio=true;n.syncWireless();
    auto link=h->nic().link;
    int sends=0;
    link->observe=[&](const FrameSight& s){
        EXPECT(s.frame->size()==113&&s.access==phy::Access::Management);
        ++sends;
        if(sends==1){
            link->wifiBasicUpMargin=-50.;
            n.engine.scheduleFor(link,50*MS,[link]{link->wifiBasicUpMargin=100.;});
        }
    };
    n.engine.runUntil(75*MS);
    EXPECT(h->nic().retryDrops==1&&!link->authorized);
    n.engine.runUntil(SEC);
    EXPECT(sends==6&&link->authorized&&hasStep(r,"Нет ответа на EAPOL"));
    link->wifiBasicMargin=-50.;
    n.engine.runUntil(SEC+800*MS);
    EXPECT(link->authorized&&r.missed>=6);
    n.engine.runUntil(SEC+1140*MS);
    EXPECT(!link->authorized&&hasStep(r,"маяков"));
    link->wifiBasicMargin=100.;
    n.engine.runUntil(8*SEC);
    EXPECT(link->authorized&&r.missed<2);
    // Deletion during contention and while an authentication timeout is
    // pending must make old timers harmless, even if IDs get reused.
    auto medium=link->air;
    for(int i=0;i<24;i++){
        r.generation++;n.syncWireless();
        n.engine.runUntil(n.engine.now()+Ns(61+i*83)*US);
    }
    n.remove(laptop);n.remove(ap);n.engine.runUntil(12*SEC);
    EXPECT(medium->pending()==0&&n.cables.empty()&&n.devices.empty());
}
static void crowd(){
    Network n;
    int ap=n.add("ap",0,0);auto cfg=active();
    cfg["secure"]=false;cfg["load"]=80;
    EXPECT(n.get(ap)->radio.set(cfg,true).isEmpty());
    for(int j=0;j<17;j++){
        auto client=n.get(n.add("laptop",20+3*j,0));
        EXPECT(client->radio.set(cfg,false).isEmpty());client->host()->nic().radio=true;
    }
    n.syncWireless();EXPECT(n.cables.size()==16);
    n.engine.runUntil(3*SEC);
    std::set<int> ids;std::set<QString> bssids;
    for(int id=2;id<=17;id++){
        auto d=n.get(id);auto& r=d->radio;
        EXPECT(r.state=="Подключено"&&r.ap==ap&&r.aid&&r.beacons>10);
        EXPECT(r.joinTrace.size()>=5&&!r.association.size());
        ids.insert(r.aid);bssids.insert(r.bssid);
    }
    EXPECT(ids.size()==16&&bssids.size()==1);
    EXPECT(n.get(18)->radio.state.contains("свободных"));
    auto medium=n.get(ap)->radio.medium;
    auto groups=medium->groups;
    n.engine.runUntil(4*SEC);
    EXPECT(medium->groups>=groups+9&&medium->groups<=groups+10);
    n.remove(2);n.syncWireless();n.engine.runUntil(5*SEC);
    EXPECT(n.get(18)->radio.aid==1&&n.get(18)->radio.bssid==*bssids.begin());
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);physics();reflectedCorridor();storeyPlans();sharing();hiddenStations();topology();roomTest();clientLimits();movement();interruption();crowd();
    std::cout<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}

