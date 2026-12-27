// Exercise real button events in a local window, including release without a final move.
if(QCoreApplication::arguments().contains("--canvas-check")){
    if(!allowedDisplay)return 8;
    b->example(-1);settle();
    b->add("pc",-66,0);b->add("pc",66,0);settle(150);
    auto board=findItem(w->contentItem(),"board");
    auto left=findItem(w->contentItem(),"panLeft");
    auto wheel=findItem(w->contentItem(),"panWheel");
    if(!board||!left||!wheel)return 7;
    auto mode=[&](bool enabled){
        return board->property("leftPan").toBool()==enabled&&left->property("active").toBool()==enabled&&
               wheel->property("active").toBool()!=enabled;
    };
    expect(mode(true),"default to left drag");
    expect(center("panLeft").y()>w->height()-35*workspace->scale()&&
           center("panWheel").x()<center("panLeft").x()&&center("panLeft").x()<w->width(),"switch on bottom bar");
    auto image=[&](QString name){
        if(!QCoreApplication::arguments().contains("--canvas-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        settle(190);
        QDir().mkpath(".work/preview132");
        expect(w->grabWindow().save(".work/preview132/"+name+".png"),"capture "+name);
    };
    auto pan=[&](){return QPointF(board->property("panX").toDouble(),board->property("panY").toDouble());};
    auto zoom=[&](){return board->property("zoom").toDouble();};
    auto reset=[&](){
        board->setProperty("fitted",false);
        board->setProperty("zoom",1.);
        board->setProperty("panX",board->width()/2);
        board->setProperty("panY",board->height()/2);
        settle(85);
    };
    auto pointer=[&](QPointF local,QEvent::Type type,Qt::MouseButton button,Qt::KeyboardModifiers mods){
        auto p=board->mapToScene(local);
        QMouseEvent ev(type,p,p,QPointF(w->mapToGlobal(p.toPoint())),type==QEvent::MouseMove?Qt::NoButton:button,
                       type==QEvent::MouseButtonRelease?Qt::NoButton:button,mods);
        QCoreApplication::sendEvent(w,&ev);
    };
    auto pull=[&](QPointF from,QPointF to,Qt::MouseButton button,Qt::KeyboardModifiers mods=Qt::NoModifier){
        pointer(from,QEvent::MouseButtonPress,button,mods);
        pointer(from+(to-from)*.55,QEvent::MouseMove,button,mods);
        pointer(to,QEvent::MouseButtonRelease,button,mods);
        settle(90);
    };
    auto close=[](QPointF a,QPointF b){return QLineF(a,b).length()<1.6;};
    const QPointF blank(43,105),delta(57,36);
    auto frame=[&](Qt::MouseButton button,Qt::KeyboardModifiers mods=Qt::NoModifier){
        click("node1");reset();
        const auto old=pan();
        pull(old+QPointF(137,101),old-QPointF(137,90),button,mods);
        expect(prop("pane")=="many"&&close(old,pan()),QString("select both, button %1 modifiers %2").arg(int(button)).arg(int(mods)));
    };
    auto scroll=[&](){
        const auto p=board->mapToScene(blank);
        const auto before=zoom();
        QWheelEvent ev(p,QPointF(w->mapToGlobal(p.toPoint())),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(w,&ev);settle();
        expect(zoom()>before,"wheel scroll still zooms");
    };
    auto moveView=[&](Qt::MouseButton button){
        reset();click("node1");settle(90);
        const auto old=pan(),pos=center("node1");
        pull(blank,blank+delta,button);
        expect(close(pan(),old+delta)&&prop("selected")=="1","pan without deselecting");
        expect(close(center("node1"),pos+delta*workspace->scale())&&zoom()==1.,"drag includes last delta and preserves scale");
        reset();expect(close(center("node1"),pos),"device did not move in world space");
    };
    reset();click("node1");settle(160);
    image("left");
    const auto old=pan();
    pull(blank,blank+QPointF(2,2),Qt::MiddleButton);
    expect(prop("selected")=="1"&&close(old,pan()),"middle tap ignored");
    pull(blank,blank+QPointF(2,2),Qt::LeftButton);
    expect(prop("selected")=="0"&&close(old,pan()),"slight movement is a click");
    moveView(Qt::LeftButton);
    frame(Qt::MiddleButton);frame(Qt::LeftButton,Qt::ShiftModifier);
    scroll();
    click("panWheel");settle(160);expect(mode(false),"wheel button swaps both roles");
    reset();image("wheel");
    moveView(Qt::MiddleButton);frame(Qt::LeftButton);scroll();
    reset();
    w->setProperty("tool","hand");
    const auto handStart=pan();
    pull(blank,blank+delta,Qt::LeftButton);
    expect(close(pan(),handStart+delta),"hand tool stays independent");
    w->setProperty("tool","select");reset();
    click("panLeft");settle(125);
    expect(mode(true),"return to left drag");
    click("node1");reset();
    auto origin=center("node1"),view=pan();
    drag(origin,origin+QPointF(0,85*workspace->scale()));
    expect(center("node1").y()>origin.y()+45*workspace->scale()&&close(pan(),view),"device drag still moves just the device");
    w->setProperty("tool","group");
    pull(blank,blank+QPointF(135,104),Qt::LeftButton);
    expect(prop("modal")=="note"&&close(view,pan()),"group tool draws its own rectangle");
    expect(w->screen()==startingScreen&&startingScreen->availableGeometry().contains(w->geometry()),"no display change");
    qInfo()<<"Canvas checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
