// End-to-end checks for overlapping UI states. Only included by the test executable.
// A real channel is opt-in. The update service remains in review mode and cannot
// launch the installer or touch the player's profile, settings or installation.
if(QCoreApplication::arguments().contains("--liveupdate-check")){
    auto args=QCoreApplication::arguments();
    const auto origin=args.value(args.indexOf("--from")+1);
    const auto goal=args.value(args.indexOf("--expect")+1);
    auto* service=qobject_cast<UpdateService*>(QQmlEngine::contextForObject(w)->contextProperty("updater").value<QObject*>());
    if(!service||!service->enabled()||!args.contains("--from")||!args.contains("--expect"))return 7;
    QNetworkAccessManager transport;
    UpdateHarness mock(service);
    const auto stale=args.contains("--banner")?args.value(args.indexOf("--banner")+1):QString();
    if(!stale.isEmpty()){
        if(!ntupdate::validVersion(stale))return 7;
        QFile previous(QDir::current().filePath("dist/NetTracer-"+stale+"-Update.json"));
        if(!previous.open(QIODevice::ReadOnly)||previous.size()>ntupdate::maxFeed)return 7;
        mock.live(mock.net);
        mock.net.responses.append(UpdateResponse(previous.readAll()));
    }else mock.live(transport);
    mock.installed(origin);
    QStringList fetched;
    QObject::connect(&transport,&QNetworkAccessManager::finished,&transport,[&](QNetworkReply* reply){
        fetched<<reply->url().fileName();
    });
    auto waitWhile=[&](auto condition,int ms){
        QElapsedTimer clock;clock.start();
        while(condition()&&clock.elapsed()<ms)settle(30);
        settle(120);
    };
    QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,"welcome"));settle(145);
    mock.background();
    waitWhile([&]{return service->state()=="checking";},16500);
    const auto announced=stale.isEmpty()?goal:stale;
    expect(prop("modal")=="updates"&&service->version()==announced&&service->state()=="available","signed offer "+announced);
    expect((stale.isEmpty()?fetched==QStringList{"stable.json"}:fetched.isEmpty()&&mock.net.calls.size()==1)&&service->notes().size()>=1,"no download before clicking");
    if(!stale.isEmpty()){
        mock.live(transport);
        mock.installed(origin);
    }
    const auto before=fetched.size();
    if(failed)return 7;
    click("applyUpdate");
    waitWhile([&]{return service->state()=="checking"||service->state()=="downloading"||service->state()=="ready";},110000);
    expect(fetched.mid(before)==QStringList{"stable.json","NetTracer-"+goal+"-Setup-x64.exe"},"one live download for the latest");
    expect(service->state()=="installing"&&service->version()==goal&&service->received()==service->size(),"installer verified on disk, launch suppressed");
    expect(QFileInfo(mock.file()).size()==service->size()&&service->size()>0,"expected bytes in private temporary folder");
    qInfo()<<"liveupdate"<<origin<<announced<<goal<<service->state()<<service->received()<<fetched<<"checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
if(QCoreApplication::arguments().contains("--defer-check")){
    auto* service=qobject_cast<UpdateService*>(QQmlEngine::contextForObject(w)->contextProperty("updater").value<QObject*>());
    if(!service||!service->enabled())return 7;
    UpdateHarness mock(service);
    auto init=[&](QString scene){
        w->setProperty("updateWaiting",false);
        w->setProperty("updateShown","");
        mock.skipped();
        QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,scene));settle(210);
    };
    auto announce=[&]{mock.earlier();mock.background();settle(165);};
    auto escape=[&]{key(Qt::Key_Escape,"");settle(130);};
    auto notified=[&](){return prop("modal")=="updates"&&findItem(w->contentItem(),"applyUpdate");};
    init("welcome");
    key(Qt::Key_F1,"");settle(115);announce();
    expect(w->property("inKnowledge").toBool()&&prop("modal")=="welcome","no intrusion into F1");
    escape();
    expect(!w->property("inKnowledge").toBool()&&notified(),"resume deferred offer over welcome after closing F1");
    if(notified()){click("laterUpdate");expect(prop("modal")=="welcome","return to welcome");}
    init("main");click("Кабель");announce();
    expect(prop("tool")=="cable"&&!notified(),"never interrupt a cable");
    click("Кабель");settle(160);
    expect(notified(),"resume deferred offer when current cable tool closes");
    if(notified())click("laterUpdate");
    init("cli");click("consoleInput");type("show ip ro");announce();
    expect(!notified()&&prop("section")=="cli","no interruption during typing");
    click("Выбор");settle(170);
    expect(!w->property("editing").toBool(),"left keyboard focus");
    expect(notified(),"resume deferred offer after leaving the input");
    if(notified())click("laterUpdate");
    auto line=findItem(w->contentItem(),"consoleInput");
    expect(line&&line->property("text")=="show ip ro","deferred offer kept the command");
    init("main");
    const auto onDevice=center("node1");
    mouse(onDevice,QEvent::MouseButtonPress,Qt::LeftButton);
    mouse(onDevice+QPointF(38,-13),QEvent::MouseMove,Qt::LeftButton);
    announce();
    expect(!notified(),"keep dragging a device");
    mouse(onDevice+QPointF(38,-13),QEvent::MouseButtonRelease,Qt::NoButton);
    settle(170);
    expect(notified(),"resume deferred offer after completing drag");
    if(notified())click("laterUpdate");
    init("library");announce();
    expect(prop("modal")=="library","keep current dialog");
    escape();
    expect(notified(),"show at first idle point");
    if(notified())click("laterUpdate");
    mock.earlier();mock.background();settle(150);
    expect(!notified(),"no duplicate notification for deferred version");
    mock.latest();mock.background();settle(150);
    expect(notified()&&service->version()=="1.10.0","discover a newer release while the original is deferred");
    expect(mock.net.unexpected==0,"no unexpected download");
    qInfo()<<"defer checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
if(QCoreApplication::arguments().contains("--burst-check")){
    auto press=[&](QString button,int hold=22,int after=28){
        auto point=center(button);
        mouse(point,QEvent::MouseMove,Qt::NoButton);
        mouse(point,QEvent::MouseButtonPress,Qt::LeftButton);
        settle(hold);
        mouse(point,QEvent::MouseButtonRelease,Qt::NoButton);
        settle(after);
    };
    for(int round=0;round<12&&!failed;round++){
        expect(b->example(1),"fresh cable exercise");settle(95);
        press("hint0",25,12+round*4);
        press("Кабель");press("node1");press("node2");
        expect(b->links().size()==1,"both cable clicks in round "+QString::number(round));
        press("Снять выделение",17,8+round*6);
        press("Проверить решение",50,90);
        expect(num(b->bestResult(),"attempts")==round+1&&num(b->bestResult(),"stars")==3,"snapshot checked exactly once in round "+QString::number(round));
        if(prop("modal")=="success")press("successStay",20,42);
        expect(prop("modal").isEmpty(),"stay in current lesson");
        for(int i=0;i<6&&!failed;i++){
            int index=(round+i)%3;
            press("answer"+QString::number(index),20+5*(i%3),15);
            expect(marked(index)&&!marked((index+2)%3),"quick quiz choice "+QString::number(index)+" in round "+QString::number(round));
        }
    }
    qInfo()<<"burst checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
if(QCoreApplication::arguments().contains("--palette-check")){
    const auto available=startingScreen->availableGeometry();
    auto limit=windowSizing::limit(available.size());
    const QStringList kinds{"pc","laptop","server","switch","router","ap","firewall","phone","printer","camera","iot"};
    for(auto logical:{QSize(1050,660),QSize(1210,680),QSize(1280,790),QSize(1440,840),QSize(1500,870),QSize(1680,945)}){
        auto size=logical.boundedTo(limit).expandedTo(expectedMinimum);
        w->setGeometry(available.x()+(available.width()-size.width())/2,available.y()+(available.height()-size.height())/2+12,size.width(),size.height());
        settle(70);
        if(w->screen()!=startingScreen||!available.contains(w->geometry()))return 8;
        w->setProperty("paletteMode",0);settle(90);
        for(auto kind:kinds){
            auto item=findItem(w->contentItem(),"name-"+kind);
            expect(item&&!item->property("truncated").toBool()&&item->property("contentWidth").toDouble()<=item->width()+1.0,
                "whole palette name "+kind+" "+QString::number(size.width()));
        }
        auto note=findItem(w->contentItem(),"paletteHint");
        auto view=findItem(w->contentItem(),"paletteArea");
        expect(note&&note->property("contentWidth").toDouble()<=note->width()+1,"hint fits the width");
        if(w->property("viewHeight").toInt()>=865&&view&&note){
            const auto rect=note->mapRectToItem(view,note->boundingRect());
            expect(rect.bottom()<=view->height()+1,"readable palette hint at "+QString::number(size.height()));
        }
    }
    auto compact=QSize(1050,660).expandedTo(expectedMinimum);
    w->setGeometry(available.x()+(available.width()-compact.width())/2,available.y()+(available.height()-compact.height())/2+12,
                   compact.width(),compact.height());
    w->setProperty("fullPanel",true);
    auto startCable=[&](){
        w->setProperty("paletteMode",1);
        QMetaObject::invokeMethod(w,"changeTool",Q_ARG(QVariant,"cable"));settle(125);
    };
    startCable();click("Найти устройство на схеме");settle(130);
    expect(prop("tool")!="cable"&&findItem(w->contentItem(),"deviceSearch")&&
           w->activeFocusItem()==findItem(w->contentItem(),"deviceSearch"),"open search directly from cable mode");
    startCable();click("moreEquipment");settle(130);
    auto list=findItem(w->contentItem(),"paletteArea"),last=findItem(w->contentItem(),"name-iot");
    expect(prop("tool")!="cable"&&list&&last&&list->boundingRect().contains(last->mapToItem(list,last->boundingRect().center())),
           "peripherals replace cable tools and scroll into view");
    QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,"pc"));settle(190);
    click("fieldIPv4");
    for(const auto& name:{"fieldПрефикс","fieldОсновной шлюз","fieldDNS-сервер"}){
        key(Qt::Key_Tab,"\t");settle(95);
        expect(focusedInInspector(name),"Tab reveals "+QString(name));
    }
    for(const auto& name:{"fieldОсновной шлюз","fieldПрефикс","fieldIPv4"}){
        key(Qt::Key_Backtab,"",Qt::ShiftModifier);settle(95);
        expect(focusedInInspector(name),"Shift+Tab reveals "+QString(name));
    }
    qInfo()<<"palette checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
if(QCoreApplication::arguments().contains("--conflict-check")){
    QTemporaryDir root;
    if(!root.isValid())return 7;
    // These are two isolated editor models. Only the test window receives events.
    Bridge second(nullptr,true),reader(nullptr,true);
    auto url=QUrl::fromLocalFile(root.filePath("Общая сеть.ntt"));
    expect(b->example(-1)&&b->add("pc",110,90)>0&&b->save(url),"initial file");
    expect(second.open(url),"second window");
    expect(second.add("server",300,80)>0&&second.save({}),"save independent revision");
    auto firstCopy=second.snapshot();
    expect(b->add("router",160,210)>0&&b->dirty(),"different work in first window");
    auto thisCopy=b->snapshot();
    // Global shortcuts require the OS focus. The dedicated test window stays
    // non-activating. Use the actual toolbar buttons for the same actions.
    settle(145);click("Сохранить  ·  Ctrl+S");settle(110);
    auto has=[&](QString button){return findItem(w->contentItem(),button)!=nullptr;};
    expect(prop("modal")=="conflict"&&has("conflictCopy")&&has("conflictStay"),"Save shows both options");
    expect(b->dirty()&&b->snapshot()==thisCopy&&reader.open(url)&&reader.snapshot()==firstCopy,"disk and editor contents kept");
    if(has("conflictStay"))click("conflictStay");
    expect(prop("modal").isEmpty()&&b->dirty(),"keep editing");
    click("Новая схема");settle(120);
    expect(prop("modal")=="confirm","protected navigation");
    if(has("Сохранить"))click("Сохранить");
    settle(115);
    expect(prop("modal")=="conflict"&&prop("fileAction")=="before","before opening another diagram");
    key(Qt::Key_Escape,"");settle(90);
    expect(prop("modal").isEmpty()&&b->dirty()&&b->snapshot()==thisCopy,"leave dialog preserving draft");
    auto* service=qobject_cast<UpdateService*>(QQmlEngine::contextForObject(w)->contextProperty("updater").value<QObject*>());
    if(service&&service->enabled()){
        UpdateHarness mock(service);
        mock.skipped();mock.latest();mock.latest();mock.ready();mock.background();settle(165);
        if(has("applyUpdate"))click("applyUpdate");
        settle(145);
        expect(prop("modal")=="confirm"&&service->state()=="ready"&&b->dirty(),"protect open file before updating");
        if(has("Сохранить"))click("Сохранить");
        settle(120);
        expect(prop("modal")=="conflict"&&service->state()=="ready"&&b->dirty(),"never install on save conflict");
        if(has("conflictStay"))click("conflictStay");
        expect(prop("modal").isEmpty()&&service->state()=="ready"&&b->snapshot()==thisCopy,"postpone the installation");
        expect(mock.net.unexpected==0,"no additional network requests");
    }
    auto copy=QUrl::fromLocalFile(root.filePath("Моя сеть — копия.ntt"));
    expect(b->save(copy)&&!b->dirty()&&!b->fileConflict(),"save the copy");
    expect(reader.open(url)&&reader.snapshot()==firstCopy,"keep newer file");
    expect(reader.open(copy)&&reader.snapshot()==thisCopy,"copy matches every change");
    qInfo()<<"conflict checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
