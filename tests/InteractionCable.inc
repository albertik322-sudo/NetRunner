// End-to-end measurement: only mouse events delivered to the isolated QA window.
if(QCoreApplication::arguments().contains("--cable-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto snap=[&](const QString& name){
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
    click("Кабель");
    expect(!item("cablePayOut"),"no reel before selecting the source");
    click("node1");
    {
        const auto initial=b->snapshot();
        const auto end=QPointF(.81*board->width(),.75*board->height());
        const auto pull=[&](QPointF p){
            mouse(board->mapToScene(p),QEvent::MouseMove,Qt::NoButton);
            settle(85);
        };
        pull(end);
        auto lead=item("cablePayOut"),drum=item("cableDrum"),card=item("wireMeasure0");
        expect(lead&&drum&&item("cablePlug")&&card,"live spool, free plug and length");
        if(lead&&drum&&card){
            const auto corner=drum->mapRectToItem(board,drum->boundingRect());
            expect(board->boundingRect().contains(corner)&&
                   !card->mapRectToItem(board,card->boundingRect()).intersects(corner),
                   "reel clears the length label");
            const auto length=lead->property("metres").toDouble();
            const auto angle=drum->rotation();
            const auto zoom=board->property("zoom").toDouble();
            const auto source=QPointF(board->property("panX").toDouble()-125*zoom,board->property("panY").toDouble());
            expect(qAbs(length-QLineF(source,end).length()/(10*zoom))<.2,"cable reads the straight plan distance");
            snap("cable-reel");
            pull(end-QPointF(.15*board->width(),0));
            expect(lead->property("metres").toDouble()<length&&qAbs(drum->rotation()-angle)>12,"winding follows the pull");
            pull(end);
            expect(qAbs(angle-drum->rotation())<.1,"winding reverses at the same spot");
            const auto magnify=[&](int delta){
                const auto p=board->mapToScene(end);
                QWheelEvent ev(p,QPointF(w->mapToGlobal(p.toPoint())),{},QPoint(0,delta),Qt::NoButton,
                               Qt::NoModifier,Qt::NoScrollPhase,false);
                QCoreApplication::sendEvent(w,&ev);settle(85);
            };
            magnify(120);
            expect(board->property("zoom").toDouble()>zoom&&qAbs(lead->property("metres").toDouble()-length)<.2&&
                   qAbs(angle-drum->rotation())<8,"zoom at the free end does not unwind more cable");
            magnify(-120);
            pull({board->width()-2,board->height()*.68});
            expect(item("cablePlug")&&item("wireMeasure0"),"the free end reaches the edge");
            pull(board->mapFromScene(center("node1")));
            expect(qFuzzyIsNull(lead->property("metres").toDouble())&&!item("cablePlug")&&!item("wireMeasure0"),
                   "returning over the source fully rewinds the lead");
        }
        click("themeSwitch");settle(180);pull(end);snap("cable-reel-night");
        click("themeSwitch");settle(180);
        board->forceActiveFocus();
        key(Qt::Key_Escape,"");settle(85);
        expect(!item("cablePayOut")&&!item("wireMeasure0")&&prop("tool")=="select","escape removes live preview");
        expect(b->links().isEmpty()&&initial==b->snapshot(),"no side effects on the document");
    }
    click("Кабель");click("node1");
    const auto destination=item("node2");
    expect(item("cablePayOut")&&destination,"preview and destination ready for hover");
    if(!destination)return 7;
    // Hover bindings update inside sendEvent. A native Leave from another
    // test window can legitimately clear them once we run the event loop.
    mouse(destination->mapToScene(destination->boundingRect().center()+QPointF(14,0)),QEvent::MouseMove,Qt::NoButton);
    auto docked=item("cablePayOut");
    const auto target=board->property("cableTarget").toInt();
    const auto shown=docked?docked->property("metres").toDouble():-1.;
    const bool snapped=docked&&docked->property("docked").toBool()&&target==2&&
        destination->property("containsMouse").toBool()&&!item("cablePlug");
    if(!snapped||qAbs(shown-25)>=.001)qWarning()<<"Cable preview target"<<target<<"metres"<<shown
        <<"active"<<w->isActive()<<"pointer"<<board->property("pointer");
    expect(snapped&&qAbs(shown-25)<.001,"hovering the second device previews the exact committed length");
    settle(80);
    snap("cable-reel-dock");
    click("node2");
    expect(!item("cablePayOut")&&!item("wireMeasure0"),"successful latch removes the preview");
    expect(item("cableLatch3-0")&&item("cableLatch3-1"),"attach both plugs to the actual new cable");
    snap("cable-latch");settle(485);
    expect(!item("cableLatch3-0")&&!item("cableLatch3-1"),"release short-lived plug artwork");
    expect(b->links().size()==1,"quick connect");
    if(b->links().size()!=1)return 7;
    int line=num(b->links().first().toMap(),"id");
    auto wire="wire"+QString::number(line),reading="wireMeasure"+QString::number(line);
    auto endpoint=[&](int cable,int side,const QString& name,const QString& port){
        const auto key=QString::number(cable)+"-"+QString::number(side);
        auto host=item("wireHost"+key),jack=item("wireJack"+key);
        return host&&jack&&host->property("text").toString()==name&&jack->property("text").toString()==port&&
               !jack->property("truncated").toBool()&&!host->mapRectToScene(host->boundingRect()).intersects(jack->mapRectToScene(jack->boundingRect()));
    };
    expect(num(b->info(line),"length")==25&&!flag(b->info(line),"fixed"),"automatic 25 m");
    auto selectWire=[&](){click(wire);settle(175);};
    selectWire();
    auto delay=[&](){auto obj=item("lineDelay");return obj?obj->property("text").toString():QString();};
    expect(item("editCableLength")&&item(reading)&&delay().contains("125 нс"),"distance and signal time");
    expect(endpoint(line,0,str(b->info(1),"name"),"eth0")&&endpoint(line,1,str(b->info(2),"name"),"eth0"),
           "same port names still identify both PCs");
    snap("cable");
    click("editCableLength");settle(125);
    if(auto input=item("editMetres"))input->setProperty("text","5");
    click("pinLength");settle(140);
    expect(flag(b->info(line),"fixed")&&delay().contains("25 нс"),"pin exactly 5 m");
    click("editCableLength");click("measureLength");settle(160);
    expect(!flag(b->info(line),"fixed")&&delay().contains("125 нс"),"measure again");
    click("lineModel");settle(120);
    expect(item("lineQueue")&&item("lineRate")&&item("checkReach"),"line model controls");
    if(auto input=item("lineQueue"))input->setProperty("text","16");
    if(auto input=item("linePolicy"))input->setProperty("currentIndex",2);
    click("checkReach");click("applyLineModel");settle(160);
    auto profile=b->info(line)["physical"].toMap();
    expect(flag(profile,"checkReach")&&num(profile,"queueLimit")==16,"apply reach and queue limit");
    expect(num(profile,"queuePolicy")==2&&b->info(line)["queues"].toList().size()==2,"enable RED with ECN");
    snap("cable-ecn");
    click("lineModel");click("resetLineModel");click("applyLineModel");settle(140);
    expect(num(b->info(line)["physical"].toMap(),"queueLimit")==128,"restore defaults");
    expect(!b->info(line)["physical"].toMap().contains("queuePolicy")&&!b->info(line).contains("queues"),"return to tail drop");
    click("lineModel");settle(120);
    expect(item("lineDuplex"),"duplex mode controls");
    if(auto mode=item("lineDuplex"))mode->setProperty("currentIndex",2);
    click("applyLineModel");settle(200);
    expect(flag(b->info(line),"mismatch")&&item("duplexNote")&&item("duplexNote")->isVisible(),"duplex mismatch hint");
    snap("cable-duplex");
    click("lineModel");settle(90);
    expect(item("lineDuplex")&&item("lineDuplex")->property("currentIndex").toInt()==2,"restore previous duplex mode");
    click("resetLineModel");click("applyLineModel");settle(140);
    expect(!b->info(line)["physical"].toMap().contains("duplex")&&!b->info(line).contains("collisionStats"),"return to full duplex");
    auto fill=[&](QString name,QString value){click(name);key(Qt::Key_A,"",Qt::ControlModifier);type(value);};
    click("lineModel");click("lineTransit");settle(215);
    expect(item("transitKm")&&item("transitAB")&&item("transitBA"),"WAN path controls");
    fill("transitKm","2040");fill("transitAB","210");fill("transitBA","370");settle(240);
    auto estimate=item("transitEstimate");
    expect(estimate&&estimate->property("text").toString().contains("600 мс"),"WAN estimate");snap("cable-transit");
    click("applyLineModel");settle(245);
    auto delaySpec=b->info(line)["physical"].toMap()["transit"].toMap();
    expect(num(delaySpec,"fiberKm")==2040&&num(delaySpec,"delayAB")==210&&num(delaySpec,"delayBA")==370,"WAN persisted values");
    expect(delay().contains("220,000125 мс")&&delay().contains("380,000125 мс"),"separate one-way paths");snap("cable-carrier");
    expect(endpoint(line,0,str(b->info(1),"name"),"eth0")&&endpoint(line,1,str(b->info(2),"name"),"eth0"),
           "provider details keep both endpoints");
    click("lineModel");click("lineTransit");settle(200);
    expect(item("transitBA")&&item("transitBA")->property("text").toString()=="370","restore WAN field");
    click("clearTransit");click("applyLineModel");settle(202);
    expect(!b->info(line).contains("reverseNs")&&delay().contains("125 нс"),"remove provider only");
    click("lineModel");click("lineTraffic");settle(160);
    expect(item("linePriority0")&&item("fieldЛимит, Мбит/с"),"traffic controls");
    fill("fieldЛимит, Мбит/с","2");click("linePriority0");settle(150);
    fill("fieldДоля голоса при перегрузке, %","15");
    click("trafficMore0");fill("fieldВес данных","4");settle(180);snap("cable-weights");
    click("trafficDir1");fill("fieldЛимит, Мбит/с","0.5");click("trafficDir0");settle(140);
    expect(item("linePriority0")&&item("linePriority0")->property("checked").toBool(),"two independently editable shapers");
    click("applyLineModel");settle(380);
    auto limits=b->info(line)["physical"].toMap()["qos"].toList();
    expect(limits.size()==2&&num(limits.value(0).toMap(),"kbps")==2000&&num(limits.value(1).toMap(),"kbps")==500,"separate limits");
    expect(num(limits.value(0).toMap(),"normal")==4&&num(limits.value(0).toMap(),"voice")==15,"queue configuration");
    b->execute(2,"iperf3 -s");b->execute(1,"iperf3 -c 192.0.2.2 -u -b 3M --dscp af41 -t 1");b->advance(450*MS);settle(400);
    expect(item("wireBands0")&&item("wireBands1"),"live queue stats");snap("cable-bands");
    click("wireDetails0");b->advance(2*SEC);settle(400);snap("cable-loss");
    auto qos=b->info(line)["traffic"].toList().value(0).toMap();
    expect(num(qos["bands"].toList().value(1).toMap(),"frames")>100,"AF41 forwarded");
    click("lineModel");click("resetLineModel");click("applyLineModel");settle(200);
    expect(!b->info(line).contains("traffic"),"QoS reset");
    const auto spare=b->add("pc",0,-115);settle(150);
    click("Кабель");click("node"+QString::number(spare));
    mouse(center("jack2-eth0"),QEvent::MouseMove,Qt::NoButton);settle(225);
    auto busy=item("cablePayOut");
    expect(busy&&busy->property("occupied").toBool()&&item("portTip")&&!item("wireMeasure0"),
           "occupied socket takes precedence over the live ruler");
    click("jack2-eth0");
    expect(b->links().size()==1&&item("cablePayOut"),"busy port leaves the free end available");
    board->forceActiveFocus();key(Qt::Key_Escape,"");settle(65);
    expect(b->example(-1),"restore cold probe");
    expect(b->add("pc",-125,0)==1&&b->add("pc",125,0)==2,"new pair");
    for(int id:{1,2})expect(b->configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}}),"address");
    expect(b->connectPorts(1,"",2,"","auto")==line,"same layout");settle(100);
    expect(!item("cableLatch3-0"),"restoring a topology never replays a plug action");settle(120);selectWire();
    board->setProperty("fitted",false);
    auto oldZoom=board->property("zoom").toDouble();
    board->setProperty("zoom",oldZoom*.86);settle(90);
    expect(num(b->info(line),"length")==25,"zoom has no effect on length");
    auto dragStart=center("node2"),to=dragStart+QPointF(110,90)*workspace->scale();
    mouse(dragStart,QEvent::MouseMove,Qt::NoButton);
    mouse(dragStart,QEvent::MouseButtonPress,Qt::LeftButton);
    mouse(to,QEvent::MouseMove,Qt::LeftButton);settle(200);
    expect(item(reading)&&num(b->info(line),"length")==25,"preview precedes commit");snap("distance");
    expect(!item("wireHost"+QString::number(line)+"-0"),"dragging keeps only the compact distance preview");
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
    // The timer starts at actual arrival. At a low display refresh the two
    // flights may span more frames than an assumed 60 Hz render budget.
    QElapsedTimer clock;clock.start();
    bool sawRx=false,sawTx=false;
    while(item("flight")&&clock.elapsed()<3200){
        sawTx|=board->property("txDevice").toInt()==2&&board->property("txWire").toInt()==line;
        sawRx|=board->property("rxDevice").toInt()==2&&board->property("rxWire").toInt()==line;
        settle(20);
    }
    expect(sawTx&&sawRx,"receive the request and transmit the reply on the far jack");
    expect(!item("flight"),"both directions complete after resume");
    auto highlighted=[&](){
        auto active=board->property("active");
        return (active.canConvert<QJSValue>()?active.value<QJSValue>().toVariant().toMap():active.toMap()).contains("serial");
    };
    qInfo()<<"Both flights completed in ms"<<clock.elapsed();clock.restart();
    while(highlighted()&&clock.elapsed()<1200)settle(25);
    qInfo()<<"Highlight cleared after ms"<<clock.elapsed();
    expect(!item("flight")&&!highlighted(),"highlight expires after long pause");snap("echo");
    expect(!board->property("txDevice").toInt()&&!board->property("rxDevice").toInt(),"idle ports do not stay lit");
    int id=0;for(auto event:b->events("ICMP",line))id=qMax(id,num(event.toMap(),"serial"));
    expect(id&&QMetaObject::invokeMethod(w,"showPacket",Qt::DirectConnection,Q_ARG(QVariant,id)),"open OSI");
    settle(265);expect(prop("modal")=="packet"&&item("physicalTiming"),"show timing outside decoded headers");snap("packet");
    key(Qt::Key_Escape,"");settle(150);
    expect(b->openPreset("07-cities"),"cities");b->advance(43*SEC);settle(350);
    click("sampleStep5");settle(440);
    auto km=item("transitKm");
    expect(km&&km->isVisible()&&km->property("text").toString()=="306","gallery opens optical path directly");snap("cities");
    auto ruler=item("wireMeasure8"),title=item("noteCaption11");
    expect(ruler&&title&&!ruler->mapRectToScene(ruler->boundingRect()).intersects(title->mapRectToScene(title->boundingRect())),"ruler leaves provider name readable");
    if(km&&km->isVisible()){
        fill("transitKm","510");click("applyLineModel");settle(335);
        expect(num(b->info(8),"fiberNs")==2500000&&num(b->info(8),"transitNs")==5500000,"apply 510 km");
    }
    expect(b->example(-1),"dual-stack lab");
    for(int id:{1,2}){
        expect(b->add("pc",id==1?-150:150,0)==id,"host");
        expect(b->configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}}),"IPv4");
        expect(b->configure(id,{{"op","ipv6"},{"action","interface"},{"index",0},{"mode",2},
                                  {"ip","2001:db8:14::"+QString::number(id)},{"prefix",64}}),"IPv6");
    }
    expect(b->connectPorts(1,"eth0",2,"eth0","auto")==line,"wire for two families");
    b->advance(5*SEC);settle(310);
    auto probeLabel=[&](QString label){auto ctl=item(label);return ctl?ctl->property("text").toString():QString();};
    selectWire();click("pingCable");b->advance(30*MS);settle(190);
    expect(item("probeV4")&&item("probeV6")&&num(b->probeStatus(),"family")==4,"dual-stack defaults to IPv4");
    if(!item("probeV6"))return 7;
    click("probeV6");b->advance(50*MS);settle(290);
    expect(num(b->probeStatus(),"family")==6&&num(b->probeStatus(),"received")==1&&
        probeLabel("probeDiscovery").contains("NDP")&&!probeLabel("probeDiscovery").contains("ARP"),"separate NDP measurement");
    expect(probeLabel("probeTime").contains("Ответ за")&&item("probeDetail6"),"result during active animation");
    expect(probeLabel("nodeAddress1")=="2001:db8:14::1"&&probeLabel("nodeAddress2")=="2001:db8:14::2","show both measured addresses on the canvas");
    snap("cable-ping6");
    click("probeAgain");b->advance(50*MS);settle(205);
    expect(num(b->probeStatus(),"family")==6&&num(b->probeStatus(),"ndNs")==0&&num(b->probeStatus(),"previousNs")>0,"repeat through the same IPv6 ports");
    click("probeV4");b->advance(50*MS);settle(230);
    expect(num(b->probeStatus(),"family")==4&&num(b->probeStatus(),"received")==1&&!num(b->probeStatus(),"previousNs"),"switch family, don't compare unlike headers");
    expect(probeLabel("nodeAddress1")=="192.0.2.1"&&probeLabel("nodeAddress2")=="192.0.2.2","restore IPv4 labels");
    // Selecting a wire is a different action from clicking the packet on it.
    clock.restart();while(item("flight")&&clock.elapsed()<3500)settle(30);
    expect(!item("flight"),"previous reply left the wire");
    for(int id:{1,2})expect(b->configure(id,{{"op","host"},{"ip",""},{"prefix",24}}),"unconfigure IPv4");
    b->advance(SEC);settle(275);selectWire();click("pingCable");b->advance(70*MS);settle(230);
    expect(num(b->probeStatus(),"family")==6&&num(b->probeStatus(),"received")==1&&!item("probeV4"),"automatic IPv6-only cable");
    const int priorId=num(b->probeStatus(),"ident");
    click("probeSteps");settle(180);
    expect(w->property("simulation").toBool()&&num(b->probeStatus(),"family")==6&&num(b->probeStatus(),"ident")!=priorId,"start a new IPv6 probe in the stepper");
    // The test window is deliberately never activated. Trigger a real click
    // inside it instead of relying on the global shortcut focus.
    for(int k=0;k<8&&!num(b->probeStatus(),"received");++k){click("timelineStep");settle(70);}
    expect(num(b->probeStatus(),"received")==1&&probeLabel("probeTime").contains("Ответ за"),"step to the actual reply");
    snap("cable-step6");
    expect(item("flight")&&item("timelineProtocol"),"paused reply and protocol menu");
    if(item("flight")){
        // Precisely hit the arrow. The same cable remains clickable a few
        // pixels beyond its edge, including when a packet is held on pause.
        click("flight");settle(230);
        expect(prop("modal")=="packet"&&item("followExchange"),"inspect the actual arrow");
        if(item("followExchange")){
            click("followExchange");settle(225);
            auto rows=b->tracePage(0)["rows"].toList();
            expect(prop("modal").isEmpty()&&item("clearExchange")&&rows.size()==2&&
                str(b->traceMask(),"exchangeLabel").startsWith("ICMPv6"),"only the current Echo ID and sequence");
            snap("echo-pair6");
            click("traceOptions");settle(140);
            expect(item("traceLayer")&&item("traceApply"),"combined frame filter");
            snap("echo-filter6");click("traceApply");settle(130);
            click("clearExchange");settle(120);
            expect(b->traceMask().empty()&&b->tracePage(0)["rows"].toList().size()>2,"restore history after examining the reply");
            if(item("flight")){
                clickAt(center("flight")+QPointF(22*workspace->scale(),0));settle(190);
                expect(prop("modal").isEmpty()&&item("pingCable"),"select visible wire just beyond the arrow");
            }else expect(false,"preserve the frozen arrow");
        }
    }
    // Both horizontal links run right to left. The vertical one crosses them
    // bottom to top. Hover a visible part of each lane, never set hoveredCable.
    expect(b->example(-1),"empty document for cable crossings");settle(125);
    int west=b->add("switch",-150,0),east=b->add("switch",150,0);
    int north=b->add("switch",0,-142),south=b->add("switch",0,142);
    const QString westName="Коммутатор-лаборатории-запад-01",eastName="Коммутатор-лаборатории-восток-2";
    expect(b->configure(west,{{"op","name"},{"name",westName}})&&b->configure(east,{{"op","name"},{"name",eastName}}),"long device names");
    int upper=b->connectPorts(east,"Fa0/4",west,"Fa0/1","auto");
    int lower=b->connectPorts(east,"Fa0/6",west,"Fa0/3","auto");
    int across=b->connectPorts(south,"Fa0/7",north,"Fa0/2","auto");
    expect(upper>0&&lower>0&&across>0,"two parallel wires and a crossing");settle(170);
    board->setProperty("fitted",false);board->setProperty("zoom",1.);
    board->setProperty("panX",board->width()/2);board->setProperty("panY",board->height()/2);settle(90);
    auto hoverLane=[&](int cable,double t){
        const auto id=QString::number(cable);
        auto lane=item("wire"+id);
        if(!lane){expect(false,"missing hover lane "+id);return;}
        mouse(lane->mapToScene({lane->width()*t,lane->height()/2}),QEvent::MouseMove,Qt::NoButton);settle(95);
        auto card=item("wireMeasure"+id);
        expect(board->property("hoveredCable").toInt()==cable&&card,"hover the actual lane "+id);
        if(card)expect(board->boundingRect().contains(card->mapRectToItem(board,card->boundingRect())),"ruler stays on the board "+id);
    };
    hoverLane(upper,.35);
    expect(endpoint(upper,0,westName,"Fa0/1")&&endpoint(upper,1,eastName,"Fa0/4"),"reverse cable keeps names paired with full ports");
    expect(item("wireHalo"+QString::number(upper)+"-0")&&item("wireHalo"+QString::number(upper)+"-1")&&
           !item("wireHalo"+QString::number(lower)+"-0"),"only the hovered pair of LEDs is marked");
    snap("cable-parallel");
    mouse(center("jack"+QString::number(east)+"-Fa0/6"),QEvent::MouseMove,Qt::NoButton);settle(275);
    expect(item("portTip")&&board->property("inspectedWire").toInt()==lower&&
           item("wireHalo"+QString::number(lower)+"-1")&&!item("wireHalo"+QString::number(upper)+"-1"),
           "occupied jack traces only its actual peer");
    auto addressable=[&](QString label,QString name){
        auto text=item(label);
        return text&&text->property("text").toString()==name&&!text->property("truncated").toBool();
    };
    expect(addressable("tipLocalPort","Fa0/6")&&addressable("tipPeerPort","Fa0/3"),
           "preserve both jack numbers with long switch names");
    snap("cable-jack");
    hoverLane(lower,.35);
    expect(endpoint(lower,0,westName,"Fa0/3")&&endpoint(lower,1,eastName,"Fa0/6")&&
           !item("wireMeasure"+QString::number(upper)),"nearest lane replaces the previous ports");
    hoverLane(across,.36);
    expect(endpoint(across,0,str(b->info(north),"name"),"Fa0/2")&&endpoint(across,1,str(b->info(south),"name"),"Fa0/7"),
           "vertical cable reads from top to bottom");
    snap("cable-vertical");
    expect(b->configure(upper,{{"op","line"},{"enabled",false}}),"cut the reverse cable");
    board->setProperty("panX",board->width()+30);settle(125);
    hoverLane(upper,.68);
    expect(endpoint(upper,0,westName,"Fa0/1")&&endpoint(upper,1,eastName,"Fa0/4")&&
           item("wireFault"+QString::number(upper)),"cut wire with midpoint and far end outside the board");
    snap("cable-clipped");
    mouse(board->mapToScene({30,90}),QEvent::MouseMove,Qt::NoButton);settle(90);
    expect(!item("wireMeasure"+QString::number(upper))&&!item("wireHalo"+QString::number(upper)+"-0"),"leaving an unselected cable clears the preview");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"cable checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
