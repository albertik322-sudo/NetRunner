// Window-local checks of the IPv6-only editor, lab, family selection and
// diagnostics. No network connections, clipboard or desktop input.
if(QCoreApplication::arguments().contains("--native6-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto text=[&](QString label){auto p=item(label);return p?p->property("text").toString():QString();};
    auto frame=[&](QString name){
        if(!QCoreApplication::arguments().contains("--native6-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/netcat");
        expect(w->grabWindow().save(".work/netcat/native6-"+name+QString::number(w->width())+".png"),"capture "+name);
    };
    auto fill=[&](QString field,QString value){click(field);key(Qt::Key_A,"",Qt::ControlModifier);type(value);settle(160);};
    auto step=[&](int i){
        QMetaObject::invokeMethod(w,"toSample");settle(310);
        click("sampleStep"+QString::number(i));settle(455);
    };
    auto state=[&](int id){return b->routingInfo(id,"bgp/6/0",true);};
    auto chosen=[&](int id){
        for(auto raw:state(id)["paths6"].toList())if(flag(raw.toMap(),"selected"))return str(raw.toMap(),"next");
        return QString{};
    };
    auto probe=[&](int ms){
        step(ms==8?4:ms==5?7:9);b->advance(SEC);settle(225);
        expect(item("probeDetail6")&&!item("probeV4"),"automatic protocol selection on lab click");
        auto s=b->probeStatus();auto cold=s.value("rttNs").toULongLong();
        auto timing=s["pathTiming"].toMap();auto hops=timing["hops"].toList();
        expect(item("probeTiming")&&hops.size()==8&&num(timing,"outCount")==4,"eight links with time");
        expect(num(s,"family")==6&&num(s,"received")==1&&cold==ms*MS+38212+num(timing,"lookupNs"),"cold RTT "+QString::number(ms));
        if(item("probeTiming")){
            if(!item("probeWayBack"))click("probeTiming");
            settle(240);
            expect(item("probeWayOut")&&item("probeWayBack")&&item("probeLeg3"),"view both paths");
            if(ms==8){
                expect(item("probeLookup0")&&item("probeLookup1")&&text("probeDiscovery").contains("NDP"),"local and remote lookups");
                if(auto notice=item("workspaceNotice")){
                    auto board=item("board");
                    expect(board&&board->mapRectToScene(board->boundingRect()).contains(notice->mapRectToScene(notice->boundingRect())),"notification stays on canvas");
                }
                frame("lookup");
                if(item("probeLookup1")){
                    click("probeLookup1");settle(300);
                    expect(w->property("packet").toInt()==num(hops.value(1).toMap(),"resolvedBy")&&item("physicalTiming"),"show NDP which unblocked forwarding");
                    expect(!item("workspaceNotice"),"stale notice cannot cover packet details");
                    frame("answer");key(Qt::Key_Escape,"");settle(240);
                    if(item("probeLeg1")){
                        click("probeLeg1");settle(290);
                        expect(item("openResolution")&&text("lookupBeforeSend").contains("MAC"),"frame includes discovery delay");
                        frame("details");
                        if(item("openResolution"))click("openResolution");
                        settle(150);
                        expect(w->property("packet").toInt()==num(hops.value(1).toMap(),"resolvedBy"),"link to lookup");
                        key(Qt::Key_Escape,"");settle(260);
                    }else expect(false,"path should stay open");
                    QMetaObject::invokeMethod(w,"beginSimulation",Q_ARG(QVariant,false));settle(200);
                }
            }
            if(item("probeWayBack")){
                click("probeWayBack");settle(190);
                expect(item("probeLeg3")&&item("probeWayBack")->property("active").toBool(),"return path");
                if(ms==5)frame("back");
            }
            if(item("probeWayBack"))click("probeTiming");
            settle(200);
        }
        click("probeAgain");b->advance(SEC);settle(260);
        s=b->probeStatus();auto ns=s.value("rttNs").toULongLong();
        expect(num(s,"family")==6&&num(s,"received")==1&&ns==ms*MS+38212,"warm RTT "+QString::number(ms));
        expect(s["previousRttNs"].toULongLong()==cold&&num(s["pathTiming"].toMap(),"lookupNs")==0,"previous complete RTT");
    };
    const QString upper="2001:db8:50:34::4",lower="2001:db8:50:35::5";
    expect(b->openPreset("50-native"),"open native IPv6");
    b->advance(42*SEC);b->play(false,1);settle(320);
    auto doc=b->snapshot();
    step(0);
    expect(item("bgpDetails-"+upper)&&item("bgpDetails-"+lower)&&!item("setBgpRouterId"),"both providers");
    expect(text("bgpCounts-"+upper).startsWith("IPv6")&&!text("bgpCounts-"+upper).contains("IPv4"),"no phantom IPv4 routes");
    frame("sessions");
    if(!item("bgpOpenPaths-"+upper))return 7;
    click("bgpRefresh-"+upper);b->advance(SEC);settle(410);
    expect(num(state(3)["peers"].toList().value(0).toMap(),"asked")==1,"one refresh, IPv6 only");
    click("bgpOpenPaths-"+upper);settle(285);
    expect(text("pathReason0").contains("fe80:")&&item("pathReason1")&&chosen(3)==upper,"both IPv6 paths");frame("paths");
    probe(8);frame("rtt");
    step(6);
    expect(text("fieldIP соседа")==upper&&!item("bgpEnable6")&&item("bgpFamilyNote"),"edit native address without redundant checkbox");
    expect(item("bgpIn6")&&!item("bgpIn")&&!item("bgpOut")&&text("fieldLOCAL_PREF")=="180","native filter choices");
    if(!item("fieldLOCAL_PREF")){frame("missing");return 7;}
    fill("fieldLOCAL_PREF","90");frame("pref");click("applyBgpPeer");b->advance(2*SEC);settle(320);
    expect(chosen(3)==lower&&chosen(6)=="2001:db8:50:46::4","one site changes its exit");
    probe(5);step(8);
    expect(text("fieldIP соседа")=="2001:db8:50:46::4","reverse preference");
    fill("fieldLOCAL_PREF","90");click("applyBgpPeer");b->advance(2*SEC);settle(320);
    expect(chosen(6)=="2001:db8:50:56::5","reverse exit changed");
    probe(2);
    // Re-open with no Router ID and only one neighbor at the origin.
    auto copy=doc;auto parts=copy["devices"].toList();
    for(auto& raw:parts){
        auto row=raw.toMap();
        if(num(row,"id")!=3)continue;
        QStringList lines;
        for(auto line:str(row,"config").split('\n'))
            if(!line.contains("bgp router-id")&&!line.contains(lower))lines<<line;
        row["config"]=lines.join('\n')+"\n";raw=row;
    }
    copy["devices"]=parts;
    expect(b->load(copy),"open unnumbered AS");b->advance(9*SEC);settle(300);
    Map issue;
    for(auto raw:b->diagnose()){
        auto row=raw.toMap();
        if(num(row,"id")==3&&str(row,"part")=="process"&&str(row,"title").contains("Router ID"))issue=row;
    }
    expect(!issue.empty(),"Router ID advice on IPv6-only equipment");if(issue.empty())return 7;
    QMetaObject::invokeMethod(w,"gotoIssue",Q_ARG(QVariant,issue));settle(400);
    expect(item("fieldRouter ID")&&!item("fieldCluster ID"),"Router ID available without opening advanced");
    frame("identity");
    if(!item("fieldRouter ID"))return 7;
    fill("fieldRouter ID","192.0.2.3");click("startBgp");b->advance(28*SEC);settle(340);
    expect(chosen(3)==upper&&item("fieldIP соседа"),"one route restored");
    expect(!item("recheckProblem"),"dismiss fixed Router ID hint");
    fill("fieldIP соседа",lower);fill("fieldAS соседа","65005");
    expect(item("bgpFamilyNote")&&item("bgpOut6")&&!item("bgpEnable6"),"new IPv6 peer selects MP-BGP");
    auto choose=[&](QString field,QString name){
        click(field);settle(90);key(Qt::Key_Home,"");settle(75);
        auto it=item(field);
        for(int i=0;i<2;++i){
            key(Qt::Key_Down,"");settle(65);
            if(it&&it->property("highlightedIndex").toInt()==(name=="LOCAL6"?1:2))break;
        }
        key(Qt::Key_Return,"\r");settle(160);
        expect(it&&it->property("currentText")==name,"select "+name);
    };
    choose("bgpIn6","REMOTE6");choose("bgpOut6","LOCAL6");frame("new");
    click("applyBgpPeer");b->advance(25*SEC);settle(430);
    expect(state(3)["paths6"].toList().size()==2&&chosen(3)==upper,"new IPv6 neighbor with both policies");
    expect(b->load(b->snapshot()),"reopen saved topology");b->advance(42*SEC);settle(270);
    expect(state(3)["paths6"].toList().size()==2&&chosen(3)==upper,"saved policies and address");
    click("openKnowledge");settle(240);
    auto book=w->property("book").value<QObject*>();
    auto shelf=book?book->property("shelf").value<QObject*>():nullptr;
    if(!shelf)return 7;
    QMetaObject::invokeMethod(shelf,"showKey",Q_ARG(QVariant,"asymmetric_route"));settle(350);
    expect(item("topicFlow")&&item("diagramNext"),"asymmetry animation");
    for(int i=0;i<3;++i)click("diagramNext");
    settle(350);
    expect(text("frameExplanation").contains("5 мс"),"compare asymmetric times");frame("diagram");
    qInfo()<<"native IPv6 UI checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
