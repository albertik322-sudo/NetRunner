// Drives the public gallery, inspector and editor. Included by QA only.
if(QCoreApplication::arguments().contains("--gre-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
    auto frame=[&](QString label){
        if(!QCoreApplication::arguments().contains("--gre-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/netcat");
        expect(w->grabWindow().save(".work/netcat/gre-"+label+QString::number(w->width())+".png"),"capture "+label);
    };
    auto fill=[&](QString label,QString value){click("field"+label);key(Qt::Key_A,"",Qt::ControlModifier);type(value);};
    auto settings=[&](int id,int slot=0){return b->info(id)["tunnels"].toMap()["profiles"].toList().value(slot).toMap();};
    auto open=[&](){expect(b->openPreset("48-gre"),"GRE gallery");b->advance(10*SEC);settle(310);};
    open();click("sampleStep0");settle(420);
    expect(action("greOspf")&&action("greInspect")&&flag(settings(3),"line"),"tunnel panel");
    if(!action("greInspect"))return 7;
    frame("status");click("greOspf");settle(270);
    expect(action("igpOverview")&&num(b->routingInfo(3,"ospf",true),"count")>=1,"open OSPF");
    open();click("sampleStep3");settle(400);
    expect(action("bindAcl")&&prop("selected")=="4","open ACL binding directly");
    if(!action("bindAcl"))return 7;
    click("bindAcl");b->advance(6*SEC);settle(400);frame("gate");
    expect(!flag(settings(3),"line")&&flag(settings(3,1),"line")&&num(settings(3),"outages")==1,"GRE down, reserve up");
    click("bindAcl");b->advance(8*SEC);settle(380);
    expect(flag(settings(3),"line")&&num(b->ipv6Info(3)["ospf"].toMap(),"full")==2,"dual stack recovery");
    open();click("sampleStep0");settle(400);click("editTunnel");settle(250);
    expect(action("greRouted")&&item("greRouted")->property("checked").toBool(),"routed mode selected");
    frame("form");click("tunnelAdvanced");settle(200);
    expect(action("fieldПроверка, с")&&action("fieldПропусков подряд")&&action("fieldВнешний DSCP"),"GRE options");
    fill("Проверка, с","2");fill("Пропусков подряд","5");fill("Внешний DSCP","ef");frame("timers");click("saveTunnel");b->advance(8*SEC);settle(475);
    expect(num(settings(3),"keepalive")==2&&num(settings(3),"checks")==5&&str(settings(3),"outerDscp")=="ef"&&flag(settings(3),"line"),"GRE edited");
    click("greInspect");settle(410);
    expect(prop("protocol")=="GRE"&&w->property("simulation").toBool(),"GRE capture");
    frame("packet");
    // Leave the inspector as a user would before loading another example.
    if(prop("modal")=="packet"){key(Qt::Key_Escape,"");settle(230);}
    expect(prop("modal").isEmpty(),"leave frame inspector before reopening gallery");
    for(int step:{9,10}){
        open();click("sampleStep"+QString::number(step));
        for(int i=0;i<200&&b->analyzing();++i)settle(25);
        settle(230);
        auto route=[&](){auto path=item("faultPath");return path?path->property("text").toString():QString();};
        expect(prop("pane")=="reserve"&&prop("probeIndex")=="35"&&action("faultReply"),"focus 500 ms after cut");
        expect(route().contains("R5")&&route().endsWith("Архив"),"backup carries request");
        click("faultReply");settle(175);frame(step==9?"reply6":"reply4");
        expect(step==9?route().contains("R5")&&route().endsWith("Редакция"):route().endsWith("R4"),"different backlink during convergence");
    }
    qInfo()<<"GRE checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
