// Reproduce a background change (e.g. STP converging) at the point
// where a learner has chosen a port mode but has not pressed Apply yet.
if(QCoreApplication::arguments().contains("--draft-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto index=[&](QString name){auto obj=item(name);return obj?obj->property("currentIndex").toInt():-1;};
    auto selectMode=[&](QString name,int value){
        auto obj=item(name);
        if(!obj){expect(false,name+" unavailable");return;}
        center(name);obj->forceActiveFocus();
        key(Qt::Key_Home,"");
        for(int i=0;i<value;++i)key(Qt::Key_Down,"");
        expect(index(name)==value,name+" selected");
        b->changed();settle(125);
        expect(index(name)==value,name+" draft survives network state change");
    };
    expect(b->example(18),"DTP lab");settle(195);click("coachAction");settle(80);
    expect(prop("desiredPort")=="Gi0/1","actual DTP link");
    selectMode("switchMode",3);
    b->advance(20*SEC);settle(170);
    expect(index("switchMode")==3&&prop("desiredPort")=="Gi0/1","DTP selection preserved");
    click("Применить");b->advance(50*SEC);settle(210);
    expect(!b->grade().contains(false),"negotiated trunk and campus VLAN");
    expect(b->example(6),"DHCP lab");settle(200);click("node1");settle(150);
    selectMode("addressMethod",1);
    expect(item("requestLease"),"DHCP button still present");
    expect(b->example(7),"DNS lab");settle(135);click("hint0");settle(140);
    auto pane=item("inspectorScroll");
    auto anchor=item("hintLink0-1");
    if(anchor&&pane){
        auto rect=anchor->mapRectToItem(pane,anchor->boundingRect());
        if(!pane->boundingRect().contains(rect))qWarning()<<"hint geometry"<<rect<<pane->boundingRect()<<pane->property("contentY");
        expect(pane->boundingRect().contains(rect),"hint visible after opening");
        const auto p=anchor->mapToScene(anchor->boundingRect().center());
        mouse(p,QEvent::MouseMove,Qt::NoButton);
        mouse(p,QEvent::MouseButtonPress,Qt::LeftButton);
        auto wasPressed=anchor->property("pressed").toBool();
        b->changed();settle(85);
        auto current=item("hintLink0-1");
        if(!wasPressed||current!=anchor||!current->property("pressed").toBool())
            qWarning()<<"hint lost"<<p<<rect<<pane->property("contentY")<<wasPressed<<(current==anchor)
                      <<(current?current->mapToScene(current->boundingRect().center()):QPointF());
        mouse(p,QEvent::MouseButtonRelease,Qt::NoButton);settle(175);
        expect(item("consoleInput")&&prop("selected")=="1","hint press survives a status refresh");
    }else expect(false,"DNS hint available");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"draft checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
