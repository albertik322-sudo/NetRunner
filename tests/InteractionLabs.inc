if(QCoreApplication::arguments().contains("--learn-check")){
    auto item=[&](const QString& name){return findItem(w->contentItem(),name);};
    auto attr=[&](const QString& name,const char* key){
        auto it=item(name);
        return it?it->property(key):QVariant{};
    };
    auto solved=[&](){return attr("topicExperiment","solved").toBool();};
    auto picture=[&](QString label){
        if(!QCoreApplication::arguments().contains("--learn-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        settle(190);
        const auto dir=".work/shots/learn-"+QString::number(w->width());
        QDir().mkpath(dir);
        expect(w->grabWindow().save(dir+"/"+label+".png"),"capture lesson "+label);
    };
    auto hit=[&](const QString& name){
        auto control=item(name);
        auto page=item("topicPage");
        if(!control||!page){expect(false,"missing control "+name);return;}
        if(page->isAncestorOf(control)){
            auto rect=control->mapRectToItem(page,control->boundingRect());
            if(rect.top()<-1||rect.bottom()>page->height()+1){
                const auto max=qMax(0.,page->property("contentHeight").toDouble()-page->height());
                page->setProperty("contentY",qBound(0.,page->property("contentY").toDouble()+
                    rect.center().y()-page->height()/2,max));settle(30);
            }
            expect(page->boundingRect().adjusted(-1,-1,1,1).contains(control->mapRectToItem(page,control->boundingRect())),
                   "fully clickable "+name);
        }
        expect(w->contentItem()->boundingRect().contains(control->mapRectToScene(control->boundingRect())),"onscreen "+name);
        click(name);
    };
    const auto source=b->snapshot();
    key(Qt::Key_F1,"");settle(180);
    auto book=w->property("book").value<QObject*>();
    auto shelf=book?book->property("shelf").value<QObject*>():nullptr;
    if(!shelf||!item("dictionaryFilter"))return 7;
    hit("onlyMiniLessons");
    expect(attr("topicResults","count")==39&&item("topicTry")&&attr("onlyMiniLessons","active").toBool(),
           "discover all mini-lessons");
    click("dictionaryFilter");type("OSPF");settle(110);
    int related=attr("topicResults","count").toInt();
    expect(related>0&&related<39&&item("topicTry"),"find a mini-lesson");
    key(Qt::Key_Return,"");settle(145);
    expect(item("topicExperiment")&&!item("topicPrompt"),"Enter opens the filtered mini-lesson");
    if(item("topicExperiment"))hit("topicBack");
    click("clearTopicSearch");settle(120);
    expect(attr("topicResults","count")==39,"clear text keeps filter");
    hit("onlyMiniLessons");
    expect(attr("topicResults","count")==490,"remove lesson filter");
    // Keep input through real buttons. Only the dictionary search is abbreviated.
    struct Scene {QString term,actions;};
    const Scene scenes[]={
        {"bit","dataBit1"},{"byte","dataBit128 dataBit32 dataBit8 dataBit2"},
        {"checksum","changeAddressBit updateChecksum"},{"l5","sessionResume sessionNext sessionNext"},
        {"l6","decodeLegacy decodeUtf8"},{"twisted","wireDistance80"},{"fiber","wireDistance204"},
        {"fa","wireA100"},{"gi","wireB1000"},{"bandwidth","wireA1000 wireB1000"},
        {"latency","wireQueue wireDistance10"},{"trace","pathTtl1 pathTtl2 pathTtl3"},
        {"ttl","pathTtl3"},{"fin","pathFinClient pathReply pathFinServer"},{"rst","pathClosed pathAbort"},
        {"voice","switchDataPlain switchVoiceTag"},{"pagp","switchPAgp1Desirable"},
        {"multicast","switchJoin2 switchJoin1"},{"shutdown","switchPort1On"},
        {"hysteresis","wifiWalk2 wifiWalk1"},{"sae","wifiSaeMode1 wifiSaeMatch1"},
        {"owe","wifiOweAp1 wifiOweClient1"},{"mimo","wifiMimoAp1 wifiMimoClient1 wifiMimoChannel1"},
        {"localpref","bgpPref80 bgpPref200"},{"med","bgpMed90 bgpMed20"},
        {"bgp_community","bgpTagOrdinary"},{"bgp_noexport","bgpTagNoExport"},{"bgp_noadv","bgpTagNoAdvertise"},
        {"bgp_max","bgpAnnounce bgpAnnounce bgpFilter bgpRestart"},
        {"dr","ospfR1Power ospfR1Power"},{"ospf_two","ospfPeer4"},{"ospf_drother","ospfPeer1"},
        {"ospf_p2p","ospfPoint"},{"ospf_asbr","ospfRedistribute"},{"ospf_stub","ospfStub"},
        {"amnezia","tunnelExtra32 tunnelPacket1408"},{"aesgcm","sealOriginal sealDamaged"},
        {"dpd","peerCheck peerCheck peerCheck"},{"sia","siaProbe siaActive siaReply"}
    };
    for(const auto& scene:scenes){
        const auto& id=scene.term;
        bool shown=QMetaObject::invokeMethod(shelf,"showKey",Q_ARG(QVariant,QVariant(id)));
        settle(46);
        expect(shown&&shelf->property("key").toString()==id&&item("topicTry")&&item("topicPractice"),
               "theory and mini-lesson "+id);
        expect(bool(item("topicLink"))==(id!="sia"),"real-world observation link "+id);
        if(!item("topicTry"))continue;
        hit("topicTry");settle(55);
        expect(item("topicExperiment")&&!solved()&&!attr("topicExperiment","objective").toString().isEmpty()&&
               !attr("topicExperiment","life").toString().isEmpty(),"goal and analogy "+id);
        if(id=="dpd"){
            hit("peerCheck");hit("peerTimeout");expect(!solved(),"unanswered checks do not prove liveness");
            hit("restartExperiment");
        }else if(id=="sia"){
            hit("siaProbe");hit("siaSilent");expect(!solved(),"silent peer");
            hit("restartExperiment");
        }else if(id=="twisted"&&item("wireStation")){
            auto pt=center("wireStation");
            drag(pt,pt+QPointF(item("labCable")->width()*.54*workspace->scale(),0));settle(145);
            expect(attr("labCable","distance")==100,"drag changes cable length");
        }
        const auto commands=scene.actions.split(' ');
        for(int i=0;i<commands.size();++i){
            hit(commands[i]);
            if(i+1<commands.size()&&id!="dr")expect(!solved(),"incomplete "+id+" after "+commands[i]);
        }
        expect(solved(),"interactive result "+id);
        picture(id);
        hit("restartExperiment");
        expect(!solved()&&item("experimentResult"),"reset "+id);
        hit("topicBack");
        expect(item("topicName")&&item("topicTry")&&!item("topicExperiment"),"return to theory "+id);
    }
    hit("onlyMiniLessons");picture("browse");hit("onlyMiniLessons");
    expect(b->snapshot()==source,"embedded experiments do not edit the user's diagram");
    hit("topicTry");hit("topicPractice");
    expect(item("topicPrompt")&&!item("topicExperiment"),"lesson to question");
    hit("topicBack");
    expect(item("topicTry")&&!item("topicPrompt"),"question to theory");
    auto memoContains=[&](const QString& line){
        auto raw=attr("terminalStepMemo","commands");
        if(raw.metaType()==QMetaType::fromType<QJSValue>())raw=raw.value<QJSValue>().toVariant();
        return raw.toStringList().contains(line);
    };
    auto back=[&](){key(Qt::Key_Escape,"");settle(215);};
    QMetaObject::invokeMethod(shelf,"showKey",Q_ARG(QVariant,QVariant("shutdown")));settle(90);
    hit("topicLink");settle(450);
    expect(b->presetKey()=="01-campus"&&item("sampleStep16"),"open the port experiment from F1");
    if(!item("sampleStep16"))return 7;
    const auto untouched=b->snapshot();
    click("sampleStep16");settle(290);
    expect(item("terminalViewport")&&item("consoleInput")&&item("terminalStepMemo")&&
           memoContains("conf t")&&memoContains("shutdown")&&memoContains("show ip interface brief"),
           "list stays in the terminal");
    picture("memo");
    expect(b->snapshot()==untouched,"opening the memo did not change the router");
    if(!item("terminalStepToggle"))return 7;
    auto fitsMemo=[&](){
        auto view=item("terminalViewport"),memo=item("terminalStepMemo"),entry=item("consoleInput");
        auto box=[](QQuickItem* it){return it->mapRectToScene(it->boundingRect());};
        return view&&memo&&entry&&view->height()>40&&box(memo).bottom()<box(view).top()&&
               box(view).bottom()<box(entry).top()&&w->contentItem()->boundingRect().contains(box(entry));
    };
    expect(fitsMemo(),"commands, input and terminal output do not overlap");
    click("consoleInput");type("show ip");click("terminalStepToggle");settle(120);
    expect(!item("terminalStepScroll")&&fitsMemo()&&w->activeFocusItem()==item("consoleInput"),"collapse and restore focus");
    type(" route");click("terminalStepToggle");settle(120);
    expect(item("terminalStepScroll")&&fitsMemo()&&attr("consoleInput","text").toString()=="show ip route",
           "reopen without replacing the typed command");
    back();
    if(!item("sampleStep16")){QMetaObject::invokeMethod(w,"toSample");settle(185);}
    expect(item("sampleStep16")&&!item("terminalStepMemo"),"guide restored");
    click("node4");settle(95);
    if(!item("consoleInput"))click("CLI");
    settle(155);
    expect(item("consoleInput")&&!item("terminalStepMemo"),"no memo on a manual visit");
    expect(b->openPreset("37-nssa"),"open election network");settle(260);
    for(int priority:{0,1}){
        click("sampleStep"+QString::number(8+priority));settle(240);
        expect(memoContains("ip ospf priority "+QString::number(priority))&&fitsMemo(),"current election step only");
        QMetaObject::invokeMethod(w,"toSample");settle(190);
    }
    qInfo()<<"Learn checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
