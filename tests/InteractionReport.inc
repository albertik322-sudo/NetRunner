auto prepareDnsReport=[&](ReportService* service){
    if(!service||!b->example(7)||b->practiceId()!=7||!b->path().isEmpty())return false;
    settle(220);
    w->setProperty("pane","device");
    w->setProperty("selected",1);
    w->setProperty("section","cli");
    settle(160);
    click("reportProblem");settle(110);
    auto field=findItem(w->contentItem(),"reportInput");
    auto diagram=findItem(w->contentItem(),"reportDiagram");
    const auto course=service->summary()["course"].toMap();
    const auto view=service->summary()["view"].toMap();
    if(!field||!diagram||!diagram->property("checked").toBool()||service->state()!="draft"||
       course["id"].toInt()!=7||view["section"]!="cli"||view["selected"].toInt()!=1)return false;
    field->setProperty("text",QStringLiteral("NetRunner QA · Проверка доставки из урока DNS. Контрольная запись разработчика."));
    settle(80);
    return true;
};

// This opt-in path uses a fresh, isolated course, a fixed non-personal comment
// and the actual production endpoint. It never submits an opened project.
if(QCoreApplication::arguments().contains("--report-server-check")){
    auto* service=qobject_cast<ReportService*>(QQmlEngine::contextForObject(w)->contextProperty("incident").value<QObject*>());
    if(!service)return 7;
    QNetworkAccessManager live;
    ReportHarness harness(*service);harness.useTransport(live);
    if(!prepareDnsReport(service))return 7;
#ifdef Q_OS_WIN
    harness.useWindows();
#endif
    click("sendReport");
    QElapsedTimer clock;clock.start();
    while(service->state()=="sending"&&clock.elapsed()<18000)settle(40);
    expect(service->state()=="sent"&&!service->receipt().isEmpty(),"production receipt");
    qInfo()<<"Delivery"<<service->state()<<service->receipt()<<service->detail();
    if(service->state()=="sent"){
        click("reportDone");settle(100);
        expect(prop("section")=="cli"&&b->practiceId()==7,"returned to DNS terminal");
    }
    qInfo()<<"Delivery checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}

// Window-local synthetic interactions, using a local network reply only.
if(QCoreApplication::arguments().contains("--report-check")){
    auto* service=qobject_cast<ReportService*>(QQmlEngine::contextForObject(w)->contextProperty("incident").value<QObject*>());
    if(!service)return 7;
    ReportHarness fake(*service);
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto val=[&](QString label,const char* key){auto e=item(label);return e?e->property(key):QVariant();};
    auto textOf=[&](QString label){return val(label,"text").toString();};
    auto view=[&](){return service->summary()["view"].toMap();};
    auto photo=[&](QString name){
        if(!QCoreApplication::arguments().contains("--report-images"))return;
        if(!allowedDisplay||w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){expect(false,"screen");return;}
        settle(180);QDir().mkpath(".work/preview130");
        expect(w->grabWindow().save(".work/preview130/"+name+".png"),"image "+name);
    };
    auto escape=[&](){key(Qt::Key_Escape,"");settle(110);};
    auto invoke=[&](QString action,QString value){QMetaObject::invokeMethod(w,action.toUtf8(),Q_ARG(QVariant,value));settle(150);};
    auto checkForm=[&](){return item("problemBody")&&item("reportInput")&&service->state()=="draft";};
    expect(service->state()=="idle"&&fake.calls==0,"no report on launch");
    photo("toolbar");
    expect(item("reportProblem")!=nullptr,"top bar");
    click("reportProblem");settle(90);
    expect(checkForm()&&!item("sendReport")&&!item("exportProblemReport")&&fake.calls==0,"comment required, no network on opening");
    if(!checkForm())return 7;
    expect(val("reportInput","activeFocus").toBool(),"first focus");
    key(Qt::Key_F1,"");settle();
    expect(!w->property("inKnowledge").toBool()&&checkForm(),"F1 preserves report");
    photo("form");
    escape();
    expect(service->state()=="idle"&&fake.calls==0,"empty escape");
    if(service->state()!="idle")return 7;
    b->openPreset("26-air");settle(170);
    w->setProperty("tool","meter");w->setProperty("pane","meter");settle();
    click("reportProblem");settle(80);
    expect(checkForm()&&view()["pane"]=="meter"&&view()["tool"]=="meter"&&service->summary()["network"].toMap()["preset"]=="26-air","capture Wi-Fi context");
    const auto frozen=service->preview(true);
    type("Wi-Fi 6 GHz");settle();
    expect(textOf("reportInput")=="Wi-Fi 6 GHz"&&item("sendReport"),"type and enable");
    click("reportPreview");settle();
    expect(item("diagnosticSummary")&&fake.calls==0,"human-readable privacy summary");
    photo("details");
    click("reportRaw");settle(110);
    expect(item("diagnosticPreview")&&fake.calls==0,"on-device preview only");
    photo("raw");
    click("reportBack");
    expect(textOf("reportInput")=="Wi-Fi 6 GHz"&&service->preview(true)==frozen,"comment and snapshot unchanged across preview");
    click("reportDiagram");
    expect(!val("reportDiagram","checked").toBool(),"opt out of diagram");
    click("reportCancel");settle();
    expect(item("keepReport")&&item("discardReport"),"guard unsent draft");
    click("keepReport");settle();
    fake.status=503;
    click("sendReport");settle(200);
    expect(service->state()=="error"&&textOf("reportInput")=="Wi-Fi 6 GHz"&&fake.calls==1&&
        !fake.data().contains("diagram")&&fake.data()["comment"]=="Wi-Fi 6 GHz","offline, comment kept and no diagram");
    expect(item("exportProblemReport")&&textOf("reportStatus").contains("HTTP 503"),"offline recovery and HTTP reason");
    photo("offline");
    const auto posted=fake.posted;
    fake.status=0;
    click("sendReport");settle(80);
    expect(fake.calls==2&&service->state()=="sending"&&!item("sendReport")&&fake.posted==posted,"blocking double click and retry identity");
    click("reportCancel");settle();
    expect(service->state()=="error"&&textOf("reportInput")=="Wi-Fi 6 GHz","cancel response wait");
    fake.status=201;
    click("sendReport");settle(180);
    expect(fake.calls==3&&service->state()=="sent"&&fake.posted==posted&&
           textOf("reportReceipt")==service->receipt()&&service->receipt().startsWith("NT-"),"confirmed with ticket");
    photo("sent");
    click("reportDone");settle();
    expect(prop("pane")=="meter"&&prop("tool")=="meter"&&service->state()=="idle","return to meter");
    b->example(26);settle(220);
    w->setProperty("pane","lab");
    invoke("openModal","letter");
    click("reportInDialog");settle(100);
    expect(checkForm()&&view()["dialog"]=="letter"&&view()["panelStep"].toInt()>0&&
        service->summary()["course"].toMap()["id"].toInt()==26&&textOf("reportInput").isEmpty(),"in ARP story, clean new form");
    photo("arp");
    click("reportCancel");settle();
    expect(prop("modal")=="letter","return to ARP page");
    QMetaObject::invokeMethod(w,"closeModal");settle();
    click("openKnowledge");settle(185);click("reportInKnowledge");settle(100);
    const auto log=QJsonDocument::fromJson(service->preview(false).toUtf8()).object()["events"].toArray();
    bool tagged=false;
    for(const auto& row:log)if(row.toObject()["event"]=="button"&&row.toObject()["code"]=="TopBar"&&row.toObject()["number"].toInt()>0)tagged=true;
    expect(tagged,"control mapped to embedded source position");
    expect(checkForm()&&view()["knowledge"].toBool(),"report inside F1");
    escape();expect(w->property("inKnowledge").toBool(),"leave knowledge open");escape();
    b->example(11);settle(150);
    w->setProperty("pane","device");
    for(const auto& row:b->devices())if(row.toMap()["type"]=="router"){w->setProperty("selected",row.toMap()["id"].toInt());break;}
    w->setProperty("section","protocols");w->setProperty("protocolPage","ospf");settle(165);
    QMetaObject::invokeMethod(w,"toggleTheme");settle(120);
    key(Qt::Key_F12,"",Qt::ControlModifier);settle(130);
    expect(checkForm()&&view()["section"]=="protocols"&&view()["tab"]=="ospf"&&view()["protocolStep"].toInt()>0,"keyboard OSPF report");
    photo("device");
    if(item("reportInput")){
        item("reportInput")->setProperty("text",QString(3001,'z'));settle();
        expect(!item("sendReport"),"large message");
        click("reportCancel");click("discardReport");settle(110);
        expect(service->state()=="idle"&&fake.calls==3&&prop("section")=="protocols","discard with no upload");
    }
    if(!prepareDnsReport(service))return 7;
    expect(view()["pane"]=="device"&&service->summary()["network"].toMap()["links"].toInt()==1,"DNS terminal report context");
    fake.status=0;
    fake.failure=QNetworkReply::HostNotFoundError;
    click("sendReport");settle(150);
    expect(service->state()=="error"&&item("exportProblemReport")&&textOf("reportStatus").contains("DNS")&&
           fake.data().contains("diagram")&&fake.calls==4,"typed DNS error, diagram retained, no automatic retry");
#ifdef Q_OS_WIN
    expect(textOf("reportStatus").contains("«Повторить»"),"the fallback names the visible retry button");
#endif
    photo("dns-error");
    click("reportCancel");click("discardReport");settle(100);
    expect(service->state()=="idle"&&prop("section")=="cli"&&b->practiceId()==7&&fake.calls==4,"DNS exercise intact");
    qInfo()<<"Report checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
