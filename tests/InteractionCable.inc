// End-to-end measurement: only mouse events delivered to the isolated QA window.
if(QCoreApplication::arguments().contains("--cable-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto snap=[&](QString name){
        if(!QCoreApplication::arguments().contains("--cable-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/netcat");
        expect(w->grabWindow().save(".work/netcat/"+name+QString::number(w->width())+".png"),"capture "+name);
    };
    expect(b->example(-1),"empty document");settle(170);
    auto board=item("board");if(!board)return 7;
    b->add("pc",-125,0);b->add("pc",125,0);
    for(int id:{1,2})expect(b->configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}}),"address");
    settle(220);
    click("Кабель");click("node1");click("node2");settle(260);
    expect(b->links().size()==1,"quick connect");
    if(b->links().size()!=1)return 7;
    int line=num(b->links().first().toMap(),"id");
    auto wire="wire"+QString::number(line),reading="wireMeasure"+QString::number(line);
    expect(num(b->info(line),"length")==25&&!flag(b->info(line),"fixed"),"automatic 25 m");
    auto selectWire=[&](){click(wire);settle(175);};
    selectWire();
    auto delay=[&](){auto obj=item("lineDelay");return obj?obj->property("text").toString():QString();};
    expect(item("editCableLength")&&item(reading)&&delay().contains("125 нс"),"distance and signal time");
    snap("cable");
    click("editCableLength");settle(125);
    if(auto input=item("editMetres"))input->setProperty("text","5");
    click("pinLength");settle(140);
    expect(flag(b->info(line),"fixed")&&delay().contains("25 нс"),"pin exactly 5 m");
    click("editCableLength");click("measureLength");settle(160);
    expect(!flag(b->info(line),"fixed")&&delay().contains("125 нс"),"measure again");
    board->setProperty("fitted",false);
    auto oldZoom=board->property("zoom").toDouble();
    board->setProperty("zoom",oldZoom*.86);settle(90);
    expect(num(b->info(line),"length")==25,"zoom has no effect on length");
    auto dragStart=center("node2"),to=dragStart+QPointF(110,90)*workspace->scale();
    mouse(dragStart,QEvent::MouseMove,Qt::NoButton);
    mouse(dragStart,QEvent::MouseButtonPress,Qt::LeftButton);
    mouse(to,QEvent::MouseMove,Qt::LeftButton);settle(200);
    expect(item(reading)&&num(b->info(line),"length")==25,"preview precedes commit");snap("distance");
    mouse(to,QEvent::MouseButtonRelease,Qt::NoButton);settle(220);
    auto updated=b->info(line);
    expect(updated["length"].toDouble()>32&&num(updated,"propagationNs")>160,"drag changes delay");
    auto send=[&](){
        selectWire();click("pingCable");settle(45);b->advance(20*MS);settle(110);
        expect(num(b->probeStatus(),"received")==1,"received");
        return b->probeStatus()["rttNs"].toULongLong();
    };
    auto cold=send();settle(1870);
    auto warm=send();
    expect(cold>warm&&prop("pane")=="guide","warm ping");
    auto packet=item("flight");
    expect(packet&&packet->property("delay").toInt()>240,"visible packet duration");snap("signal");
    if(packet){
        b->play(false,1);settle(55);auto t=packet->property("progress").toDouble();settle(1250);
        expect(packet->property("progress").toDouble()==t,"pause freezes flight");b->play(true,1);
    }
    settle(1850);snap("echo");
    auto active=board->property("active");
    auto last=active.canConvert<QJSValue>()?active.value<QJSValue>().toVariant().toMap():active.toMap();
    expect(!item("flight")&&!last.contains("serial"),"highlight expires after long pause");
    int id=0;for(auto event:b->events("ICMP",line))id=qMax(id,num(event.toMap(),"serial"));
    expect(id&&QMetaObject::invokeMethod(w,"showPacket",Qt::DirectConnection,Q_ARG(QVariant,id)),"open OSI");
    settle(265);expect(prop("modal")=="packet"&&item("physicalTiming"),"show timing outside decoded headers");snap("packet");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"cable checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
