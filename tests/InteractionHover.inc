// Window-local hover, scroll, drag and list selection. The animation layer
// is deliberately disabled for input, so it is absent from findItem().
if(QCoreApplication::arguments().contains("--palette-hover-check")){
    if(!allowedDisplay||!workspace)return 8;
    auto item=[&](QString key){return findItem(w->contentItem(),key);};
    auto cues=[&](){
        QList<QQuickItem*> pending{workspace},all;
        while(!pending.empty()){
            auto it=pending.takeLast();
            if(!it->isVisible())continue;
            if(it->objectName().startsWith("paletteCue-"))all.append(it);
            else pending.append(it->childItems());
        }
        return all;
    };
    auto move=[&](QPointF p,int wait=30){
        mouse(p,QEvent::MouseMove,Qt::NoButton);
        settle(wait);
    };
    auto leave=[&](){move(center("board"));};
    auto show=[&](QString kind){
        const auto label="palette"+kind;
        auto icon=item(label),view=item("paletteArea");
        if(!icon||!view){expect(false,"palette row "+kind);return QPointF();}
        const auto y=icon->mapToItem(view,icon->boundingRect().center()).y();
        if(y<20||y>view->height()-20){
            auto next=view->property("contentY").toDouble()+y-view->height()/2;
            auto last=qMax(0.,view->property("contentHeight").toDouble()-view->height());
            view->setProperty("contentY",qBound(0.,next,last));
            settle(80);
        }
        return center(label);
    };
    auto check=[&](QString kind,int variant=-1){
        const auto all=cues();
        auto cue=all.value(0);
        expect(all.size()==1&&cue->objectName()=="paletteCue-"+kind,"one hover "+kind);
        if(!cue)return;
        expect(!cue->isEnabled()&&!cue->acceptedMouseButtons(),"passive hover "+kind);
        expect(cue->property("progress").toDouble()>0.&&cue->property("progress").toDouble()<1.,"playing "+kind);
        if(variant>=0)expect(cue->property("variant").toInt()==variant,"independent hover variant "+kind);
    };
    b->example(-1);w->setProperty("paletteMode",0);settle(120);leave();
    const auto initial=b->snapshot();
    const QStringList kinds{"ap","pc","laptop","server","switch","router","firewall","phone","printer","camera","iot"};
    for(const auto& kind:kinds){
        auto p=show(kind);
        move(p,240);check(kind,0);
        leave();expect(cues().empty(),"stop on exit "+kind);
    }
    const auto ap=show("ap");
    move(ap,28);leave();settle(160);
    expect(cues().empty(),"no delayed playback on pass-through");
    move(ap,250);check("ap",1);
    move(ap+QPointF(8,0),1200);
    expect(cues().empty(),"remain idle while parked");
    leave();move(ap,230);check("ap",2);
    expect(initial==b->snapshot()&&b->devices().empty(),"hover leaves project untouched");
    const auto dst=center("board");
    drag(ap,dst);
    expect(b->devices().size()==1&&b->devices().value(0).toMap().value("type")=="ap","drag during hover");
    expect(cues().empty(),"no preview follows a drag");
    w->setProperty("paletteMode",1);settle(90);leave();
    move(center("paletteswitch"),225);check("switch");
    click("paletteswitch");expect(prop("tool")=="switch","rail click during preview");
    settle(220);expect(cues().empty(),"press does not replay the preview");
    click("paletteswitch");leave();
    w->setProperty("paletteMode",0);w->setProperty("leftTab","list");settle(120);
    expect(item("listed1"),"named device in left list");
    if(item("listed1")){
        move(center("listed1"),230);check("ap");click("listed1");
        expect(w->property("selected").toInt()==1,"reveal device from list");
    }
    leave();w->setProperty("leftTab","devices");settle(100);
    click("Параметры редактора");click("motionToggle");click("Закрыть  ·  Esc");
    move(show("router"),240);
    expect(cues().empty(),"reduced motion in palette");
    qInfo()<<"Palette hover checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
