// The QA window deliberately never takes focus. Advance the companion's local
// clock between real window-local mouse events. No global pointer is moved.
if(QCoreApplication::arguments().contains("--pet-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto snap=[&](QString name){
        if(!QCoreApplication::arguments().contains("--pet-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        settle(45);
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
    auto pose=[&](){return cat->property("pose").toString();};
    auto tick=[&](int ms){return QMetaObject::invokeMethod(cat,"proceed",Qt::DirectConnection,Q_ARG(QVariant,ms));};
    auto clear=[&](){
        for(auto id:{1,2})if(auto node=item("node"+QString::number(id))){
            if(node->mapRectToItem(board,node->boundingRect()).intersects(cat->mapRectToItem(board,cat->boundingRect())))return false;
        }
        return true;
    };
    auto complete=[&](int ms){while(ms>0){tick(std::min(ms,40));ms-=40;}};
    // Sample the atlas independently of the QML coordinates. In particular
    // the implant must not change sides after walking to the left.
    const QImage sheet(":/art/netcat.png");
    const QStringList rows={"sit","walk","held","fall","land","wash","stretch","sleep","play","listen","walk"};
    expect(sheet.size()==QSize(128*12,112*rows.size()),"native NetCat atlas");
    if(sheet.size()!=QSize(128*12,112*rows.size()))return 7;
    auto hit=[&](int x,int y,bool solid){
        QVariant result;
        const QVariant px=(x+.5)*cat->width()/128,py=(y+.5)*cat->height()/112;
        return QMetaObject::invokeMethod(cat,"onFur",Qt::DirectConnection,Q_RETURN_ARG(QVariant,result),
                                         Q_ARG(QVariant,px),Q_ARG(QVariant,py))&&result.toBool()==solid;
    };
    mouse(center("grabNetCat"),QEvent::MouseMove,Qt::NoButton);
    settle(80);
    auto dismiss=item("hideNetCat");
    expect(dismiss,"dismiss button is reachable on hover");
    for(int row=0;row<rows.size();++row){
        cat->setProperty("pose",rows[row]);
        cat->setProperty("direction",row==1?1:-1);
        bool matches=cat->property("spriteRow").toInt()==row;
        bool clearArt=true;
        for(int frame=0;frame<12;++frame){
            cat->setProperty("frame",frame);
            for(int y=4;y<112;y+=13)for(int x=5;x<128;x+=11){
                // While held the grab must survive moving off the silhouette.
                const bool solid=rows[row]=="held"||qAlpha(sheet.pixel(frame*128+x,row*112+y))!=0;
                matches&=hit(x,y,solid);
            }
            if(dismiss&&dismiss->isVisible()){
                auto rect=dismiss->mapRectToItem(cat,dismiss->boundingRect()).adjusted(-1,-1,1,1);
                const int left=qMax(0,int(std::floor(rect.left()*128/cat->width())));
                const int right=qMin(128,int(std::ceil(rect.right()*128/cat->width())));
                const int bottom=qMin(112,int(std::ceil(rect.bottom()*112/cat->height())));
                for(int y=0;y<bottom;++y)for(int x=left;x<right;++x)
                    clearArt&=qAlpha(sheet.pixel(frame*128+x,row*112+y))==0;
            }
        }
        expect(matches,"hit testing follows the current pose and direction "+QString::number(row));
        expect(clearArt,"dismiss button clears ears and tail "+QString::number(row));
    }
    QMetaObject::invokeMethod(cat,"start",Qt::DirectConnection,Q_ARG(QVariant,QVariant("sit")));
    mouse({15,1},QEvent::MouseMove,Qt::NoButton);
    expect(hit(101,79,true)&&hit(13,79,false),"right-hand tail and clear space on the left");
    auto tail=cat->mapToScene(QPointF(cat->width()*101/128,cat->height()*79/112));
    clickAt(tail);expect(pose()=="play","tap tail to play");complete(1250);
    expect(pose()=="sit"&&cat->property("spriteRow").toInt()==0,"front view after leftward walk and play");
    auto x=cat->x(),y=cat->y();snap("sit");
    expect(tick(4430)&&pose()=="walk","begins exploring");
    complete(540);
    expect(std::hypot(cat->x()-x,cat->y()-y)>15&&inside(cat),"stroll");snap("walk");
    bool bounded=true,unobstructed=true;QSet<QString> seen;
    double minY=cat->y(),maxY=cat->y();
    for(int i=0;i<2300;++i){
        bounded&=tick(60)&&inside(cat);
        unobstructed&=clear();
        minY=qMin(minY,cat->y());maxY=qMax(maxY,cat->y());
        seen.insert(pose());
    }
    expect(bounded&&maxY>minY+40,"turn, walk up and down inside the viewport");
    expect(unobstructed,"never hide a computer");
    expect(seen.contains("sit")&&seen.contains("walk")&&seen.contains("listen")&&
           seen.contains("sleep")&&seen.contains("stretch"),"idle animation variety");
    // A free corner and a corner over a wire have different targets. Do not
    // assume a particular end point after the long walk at different UI scales.
    if(b->links().isEmpty())return 7;
    const auto cableId=num(b->links().first().toMap(),"id");
    const auto wireName="wire"+QString::number(cableId);
    auto wire=item(wireName);
    if(!wire)return 7;
    const auto mid=wire->mapToItem(board,wire->boundingRect().center());
    QMetaObject::invokeMethod(cat,"start",Qt::DirectConnection,Q_ARG(QVariant,QVariant("sit")));
    cat->setProperty("cx",mid.x()+cat->width()*.5-1);
    cat->setProperty("cy",mid.y()+cat->height()*.5-1);
    auto onCable=cat->mapToScene(QPointF(1,1));
    auto onCanvas=cat->mapToScene(QPointF(1,cat->height()-1));
    expect(inside(cat)&&wire->contains(wire->mapFromScene(onCable))&&
           !wire->contains(wire->mapFromScene(onCanvas)),"separate wire and canvas hits");
    const auto initialPan=board->property("panX").toReal();
    clickAt(onCable);
    expect(prop("pane")=="wire"&&w->property("selected").toInt()==cableId&&pose()=="sit"&&
           initialPan==board->property("panX").toReal(),"transparent corner selects cable");
    QMetaObject::invokeMethod(w,"clearPick",Qt::DirectConnection);
    drag(onCanvas,onCanvas+QPointF(28,0)*workspace->scale());settle(170);
    expect(board->property("panX").toReal()>initialPan+15&&pose()!="held","transparent corner pans canvas");
    board->setProperty("panX",initialPan);
    cat->setProperty("cx",x+cat->width()*.5);cat->setProperty("cy",y+cat->height()*.5);
    settle(175);
    QPointF p=center("grabNetCat");
    auto panX=board->property("panX").toReal(),panY=board->property("panY").toReal();
    auto dest=board->mapToScene(QPointF(board->width()*.66,board->height()*.09));
    mouse(p,QEvent::MouseMove,Qt::NoButton);
    mouse(p,QEvent::MouseButtonPress,Qt::LeftButton);
    for(int i=1;i<=8;++i){mouse(p+(dest-p)*i/8,QEvent::MouseMove,Qt::LeftButton);tick(24);}
    settle(80);
    expect(pose()=="held"&&cat->property("held").toBool()&&inside(cat),"held by scruff");snap("held");
    expect(qAbs(cat->x()+cat->width()*.5-board->mapFromScene(dest).x())<2,"scruff under pointer");
    auto heldY=cat->y();
    mouse(dest,QEvent::MouseButtonRelease,Qt::NoButton);
    expect(pose()=="fall"&&cat->property("fallMs").toDouble()>=165,"gravity on release");
    tick(140);snap("fall");expect(cat->y()>heldY&&pose()=="fall","moves down");
    complete(250);
    expect(pose()=="land"&&inside(cat),"landing");snap("land");
    complete(625);
    expect(pose()=="wash","cleans paw");snap("lick");
    complete(500);snap("wash");
    complete(2200);
    expect(pose()=="sit"&&inside(cat),"returns to idle");
    expect(board->property("panX").toReal()==panX&&board->property("panY").toReal()==panY,"drag does not pan");
    clickAt(center("grabNetCat"));expect(pose()=="play","tap to play");complete(510);snap("play");complete(800);
    // Edge drop and a drop on a real device must both find an open resting place.
    for(QPointF end:{board->mapToScene(QPointF(board->width()-2,board->height()-2)),center("node1")}){
        drag(center("grabNetCat"),end);complete(3550);
        expect(inside(cat)&&clear()&&pose()=="sit","safe drop");
    }
    auto lastSpot=cat->position();p=center("grabNetCat");
    mouse(p,QEvent::MouseButtonPress,Qt::LeftButton);mouse(dest,QEvent::MouseMove,Qt::LeftButton);
    auto target=item("grabNetCat");if(target)target->ungrabMouse();settle(55);
    mouse(dest,QEvent::MouseButtonRelease,Qt::NoButton);
    expect(!cat->property("held").toBool()&&lastSpot==cat->position(),"lost pointer cancels the carry");
    mouse(center("grabNetCat"),QEvent::MouseMove,Qt::NoButton);settle(100);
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
    auto beforeMove=cat->position();
    drag(center("grabNetCat"),board->mapToScene(QPointF(board->width()*.63,board->height()*.16)));
    expect(inside(cat)&&pose()=="sit"&&cat->position()!=beforeMove,"reduced motion moves immediately without a fall");
    board->setProperty("showCoverage",true);settle(180);
    expect(!item("netCat"),"no pet in the radio overlay");
    board->setProperty("showCoverage",false);settle(170);
    expect(inside(item("netCat")),"pet available after measurements");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"pet checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
