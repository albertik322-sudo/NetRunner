// Try different geometry, channel plans and measurement order. No reference
// solution is replayed by the grader. Also try losing the actual RF path.
{
    auto place=[&](int n,double x,double y){
        b.moveItems({Map{{"id",n},{"x",x},{"y",y}}});
    };
    auto retune=[&](int n,Map change){
        auto settings=b.info(n)["radio"].toMap();
        settings.insert(change);settings["op"]="radio";
        EXPECT(b.configure(n,settings));
    };
    auto reading=[&](int index=0){return b.waveSurvey(1.5,false)["meters"].toList().value(index).toMap();};
    auto off=[&](int n){EXPECT(b.configure(n,{{"op","power"}}));fail();};
    auto wall=[&](){b.removeItems({num(b.walls().first().toMap(),"id")});fail();};
    start(45);fail(0);
    EXPECT(reading()["loss"].toDouble()>30);
    retune(3,{{"powerDbm",32}});fail(0);
    place(3,140,200);pass();
    place(1,180,200);fail(0);
    start(45);place(3,-80,160);EXPECT(reading()["loss"]==0);pass();wall();
    start(45);place(3,-75,140);
    retune(3,{{"measured",false}});fail();
    EXPECT(!b.observeWave("pulse",3,120,0,1.5,1,false));
    start(46);
    const auto fresh=b.snapshot();
    EXPECT(!b.observeWave("pulse",1,120,0,1.5,1,false));
    EXPECT(!b.observeWave("slice",3,120,0,1.5,1,false));
    EXPECT(!b.observeWave("slice",3,120,0,0,1,false));
    EXPECT(!b.observeWave("slice",3,120,0,3.,1,false));
    EXPECT(!b.observeWave("paths",3,120,0,1.5,0,false));
    EXPECT(!b.observeWave("paths",3,std::numeric_limits<double>::quiet_NaN(),0,1.5,1,false));
    EXPECT(!b.observeWave("other",3,120,0,1.5,1,false));
    EXPECT(!b.waveSurvey(-.1,false).size());
    EXPECT(!b.waveSurvey(std::numeric_limits<double>::infinity(),false).size());
    EXPECT(!b.waveSurvey(1.5,false)["meters"].toList().empty());
    EXPECT(b.snapshot()==fresh);
    EXPECT(b.observeWave("slice",3,120,0,2.7,1,true));
    EXPECT(!b.observeWave("slice",3,120,0,2.9,1,true));
    fail(0);fail(1);fail(2);
    EXPECT(b.observeWave("paths",3,120,0,2.7,1,true));fail(0);
    EXPECT(b.observeWave("pulse",3,120,0,2.7,1,true));fail(2);
    EXPECT(b.observeWave("slice",3,120,0,.8,1,true));pass();
    retune(3,{{"reflections",false}});fail(1);
    retune(3,{{"reflections",true}});pass();off(3);
    start(46);fail();
    EXPECT(b.lesson().value("inspected").toList().empty());
    retune(3,{{"reflections",false}});
    EXPECT(!b.observeWave("paths",3,120,0,1.5,1,false));
    start(47);fail(0);fail(1);
    retune(3,{{"band",50},{"channel",52},{"width",20}});fail(1);
    retune(3,{{"band",50},{"channel",52},{"width",80}});pass();
    EXPECT(reading()["wavelength"].toDouble()<6.);
    place(1,125,10);fail();
    if(vpn::wireAvailable){
        start(47);
        retune(1,{{"auth","wpa3"},{"secure",true},{"wifi6",true}});
        retune(3,{{"band",60},{"channel",5},{"auth","wpa3"},{"secure",true},{"wifi6",true},{"width",80}});
        pass();
    }
    start(48);fail(0);fail(1);
    EXPECT(reading()["sinr"].toDouble()<20&&reading(1)["sinr"].toDouble()<20);
    retune(4,{{"channel",13}});pass();
    retune(4,{{"load",0}});fail();
    start(48);retune(3,{{"band",50},{"channel",44}});pass();
    off(4);fail(0);
    start(49);fail(0);fail(1);
    retune(3,{{"powerDbm",32}});fail(1);
    retune(3,{{"powerDbm",18}});retune(1,{{"powerDbm",15}});fail(0);
    retune(1,{{"powerDbm",3}});place(3,170,170);pass();
    EXPECT(reading()["upMargin"].toDouble()>=14);
    place(3,-150,210);pass();wall();
    start(50);fail(1);
    place(3,150,155);fail(0); // Easier direct route misses the objective.
    place(3,-160,-90);pass();
    EXPECT(reading()["strongest"].toDouble()>reading()["direct"].toDouble()+30);
    retune(3,{{"reflections",false}});fail(1);
    retune(3,{{"reflections",true},{"band",50},{"channel",36}});pass();
    wall();
}
