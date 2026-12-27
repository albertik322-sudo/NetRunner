// The QA window deliberately never takes focus. Drive the same two functions
// as its animation timer so this test does not have to activate the desktop.
if(QCoreApplication::arguments().contains("--pet-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto snap=[&](QString name){
        if(!QCoreApplication::arguments().contains("--pet-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/netcat");
        expect(w->grabWindow().save(".work/netcat/"+name+QString::number(w->width())+".png"),"capture "+name);
    };
    auto inside=[&](QQuickItem *cat){
        if(!cat||!cat->parentItem())return false;
        return cat->parentItem()->boundingRect().contains(cat->mapRectToItem(cat->parentItem(),cat->boundingRect()));
    };
    expect(b->example(2),"simple topology");settle(330);
    auto board=item("board"),cat=item("netCat");
    expect(board&&inside(cat)&&w->property("showCat").toBool(),"pet on canvas");
    if(!board||!cat)return 7;
    auto original=b->snapshot();
    auto x=cat->x();
    auto call=[&](const char* name){return QMetaObject::invokeMethod(cat,name,Qt::DirectConnection);};
    bool walked=true;
    for(int i=0;i<16;++i)walked&=call("tick");
    expect(walked&&cat->property("walking").toBool(),"stands after two idle cycles");
    for(int i=0;i<5;++i)call("tick");
    expect(cat->x()>x&&inside(cat),"stroll");settle(90);snap("walk");
    bool bounded=true;
    for(int i=0;i<1024;++i){
        bounded&=call("tick")&&inside(cat)&&cat->x()>=cat->property("leftEdge").toReal()&&cat->x()<=cat->property("rightEdge").toReal();
    }
    expect(bounded,"walk, turn and idle inside the viewport");
    for(int i=0;i<70&&cat->property("walking").toBool();++i)call("tick");
    expect(!cat->property("walking").toBool(),"sit again");
    auto p=center("netCat");
    auto panX=board->property("panX").toReal();
    drag(p,p+QPointF(26,0));settle(150);
    expect(board->property("panX").toReal()>panX+15,"cat body passes background drag through");
    mouse(center("netCat"),QEvent::MouseMove,Qt::NoButton);settle(100);
    expect(item("hideNetCat")&&!cat->property("moving").toBool(),"hover to dismiss");
    if(item("hideNetCat")){
        p=center("hideNetCat");
        mouse(p,QEvent::MouseMove,Qt::NoButton);settle(520);
        expect(item("hideNetCat")&&item("tipBubble"),"button can be reached from sprite");snap("dismiss");
        clickAt(p);
    }
    expect(!item("netCat")&&!w->property("showCat").toBool(),"dismissed");
    expect(original==b->snapshot()&&!b->dirty(),"pet does not affect a lesson or document");
    expect(b->example(0),"change network");settle(225);
    expect(!item("netCat"),"still hidden after switching networks");
    click("Параметры редактора");settle(245);
    auto option=item("showNetCat");
    expect(option&&!option->property("checked").toBool(),"settings match");snap("settings");
    click("showNetCat");click("Закрыть  ·  Esc");settle(290);
    expect(w->property("showCat").toBool(),"enabled again");
    click("Симуляция");settle(200);
    expect(w->property("simulation").toBool()&&!item("netCat"),"no pet in packet analysis");
    click("Реальное время");settle(245);
    mouse({15,1},QEvent::MouseMove,Qt::NoButton);
    QMetaObject::invokeMethod(w,"startDemo",Qt::DirectConnection);settle(620);
    snap("network");
    click("themeSwitch");settle(350);snap("night");
    b->example(2);settle(295);
    expect(inside(item("netCat")),"pet returns on simple topology");snap("study");
    click("Параметры редактора");settle(180);click("motionToggle");click("Закрыть  ·  Esc");settle(285);
    expect(inside(item("netCat"))&&!cat->property("moving").toBool(),"reduced motion");
    board->setProperty("showCoverage",true);settle(180);
    expect(!item("netCat"),"no pet in the radio overlay");
    board->setProperty("showCoverage",false);settle(170);
    expect(inside(item("netCat")),"pet available after measurements");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"pet checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
