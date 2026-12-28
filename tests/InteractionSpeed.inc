// Real pointer and keyboard events on the secondary QA screen.
if(QCoreApplication::arguments().contains("--speed-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto shot=[&](QString name){
        if(!QCoreApplication::arguments().contains("--speed-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/netcat");
        expect(w->grabWindow().save(".work/netcat/speed-"+name+QString::number(w->width())+".png"),"capture "+name);
    };
    expect(b->example(-1),"empty document");settle(150);
    b->add("pc",-120,0);b->add("server",120,0);
    for(int id:{1,2})expect(b->configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}}),"address");
    auto line=b->connectPorts(1,"",2,"","auto",8);
    expect(line>0&&b->configure(line,{{"op","physical"},{"queueLimit",96},{"checkReach",true},{"speedMbps",10},{"queuePolicy",2},{"berExponent",0}}),"bottleneck");
    b->play(false,1);settle(250);
    auto selectTool=[&](QString device){
        click(device);settle(140);click("networkTools");settle(130);
        click("utilityChooser");settle(190);
        key(Qt::Key_End,"");key(Qt::Key_Return,"\r");settle(280);
        expect(item("perfListener")&&prop("section")=="tools","open iPerf3");
        return item("perfListener")!=nullptr;
    };
    if(!selectTool("node2")){shot("error");return 7;}
    click("perfListener");settle(160);
    expect(flag(b->speedInfo(2),"enabled"),"enable listener");
    shot("accept");
    if(!selectTool("node1")){shot("error");return 7;}
    auto peer=item("perfTarget");
    expect(peer&&peer->property("text")=="192.0.2.2","discover target");
    shot("input");
    click("perfStart");settle(150);
    expect(flag(b->speedInfo(1),"active")&&item("perfStop"),"start TCP");
    b->advance(450*MS);settle(170);shot("live");
    expect(b->speedInfo(1)["progress"].toDouble()>.2,"in progress");
    b->advance(SEC);settle(205);
    expect(flag(b->speedInfo(1),"complete")&&item("perfFigures")&&item("perfResult"),"TCP goodput");
    center("perfFigures");settle(90);shot("tcp");
    auto info=b->speedInfo(1);
    expect(item("perfChart1")&&item("perfChart2")&&num(info,"cwnd")>0&&str(info,"algorithm")=="CUBIC","select graph");
    click("perfChart1");settle(180);center("perfFigures");settle(180);shot("window");
    expect(item("perfChart1")&&item("perfChart1")->property("active").toBool(),"CWND chart");
    click("perfChart2");settle(180);shot("rtt");
    expect(item("perfChart2")&&item("perfChart2")->property("active").toBool(),"RTT chart");
    click("perfAlgorithm");settle(180);key(Qt::Key_End,"");key(Qt::Key_Return,"\r");settle(190);
    click("perfStart");b->advance(2*SEC);settle(200);
    expect(flag(b->speedInfo(1),"complete")&&str(b->speedInfo(1),"algorithm")=="NewReno","repeat with NewReno");
    click("perfTransport");settle(180);key(Qt::Key_End,"");key(Qt::Key_Return,"\r");settle(190);
    expect(item("perfRate")&&item("perfDuration")&&item("perfPriority"),"UDP parameters");
    click("perfRate");key(Qt::Key_A,"",Qt::ControlModifier);type("15");
    click("perfReverse");settle(100);shot("udp");
    click("perfStart");b->advance(500*MS);settle(200);
    expect(flag(b->speedInfo(1),"reverse")&&flag(b->speedInfo(1),"udp"),"reverse UDP");
    click("perfStop");b->advance(150*MS);settle(140);
    expect(!flag(b->speedInfo(1),"active")&&!flag(b->speedInfo(2),"active"),"stop");
    click("perfStart");
    for(int i=0;i<8;++i)b->advance(500*MS);
    settle(220);
    expect(flag(b->speedInfo(1),"complete")&&b->speedInfo(1)["loss"].toDouble()>0,"observe UDP loss");
    center("perfFigures");settle(130);shot("result");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"speed checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
