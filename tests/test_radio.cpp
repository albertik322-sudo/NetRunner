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
    auto launch=[&](){
        a.owner->sendFrame(n.engine,a,Frame{std::vector<uint8_t>(1500)});
        b.owner->sendFrame(n.engine,b,Frame{std::vector<uint8_t>(1500)});
    };
    launch();
    auto span=a.link->air->busy-SEC;
    EXPECT(span>112*US&&b.link->air->busy-SEC==span*2);
    n.engine.runUntil(2*SEC);
    n.get(3)->radio.channel=11;n.syncWireless();
    EXPECT(a.link->air->nearby.empty()&&b.link->air->nearby.empty());
    launch();EXPECT(a.link->air->busy==b.link->air->busy);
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
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);physics();sharing();topology();roomTest();clientLimits();
    std::cout<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}

