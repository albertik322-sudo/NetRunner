// The QA window deliberately never takes focus. Advance the companion's local
// clock between real window-local mouse events. No global pointer is moved.
if(QCoreApplication::arguments().contains("--pet-check")){
    if(!allowedDisplay)return 8;
    const auto context=QQmlEngine::contextForObject(w);
    const auto persistent=context?context->contextProperty("persistentSettings"):QVariant{};
    if(!persistent.isValid()||persistent.toBool())return 8;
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
    const auto classic=[&](){return w->property("classicCat").toBool();};
    expect(w->property("classicCat").isValid()&&!classic(),"QA profile starts with neon");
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
    const QImage originalSheet(":/art/netcat-classic.png");
    const QStringList rows={"sit","walk","held","fall","land","wash","stretch","sleep","play","listen","walk"};
    expect(sheet.size()==QSize(128*12,112*rows.size()),"native NetCat atlas");
    expect(originalSheet.size()==QSize(64*12,56*10),"classic NetCat atlas is bundled");
    if(sheet.size()!=QSize(128*12,112*rows.size())||originalSheet.size()!=QSize(64*12,56*10))return 7;
    auto hit=[&](qreal x,qreal y,bool solid){
        QVariant result;
        const QVariant px=(x+.5)*cat->width()/128,py=(y+.5)*cat->height()/112;
        return QMetaObject::invokeMethod(cat,"onFur",Qt::DirectConnection,Q_RETURN_ARG(QVariant,result),
                                         Q_ARG(QVariant,px),Q_ARG(QVariant,py))&&result.toBool()==solid;
    };
    mouse(center("grabNetCat"),QEvent::MouseMove,Qt::NoButton);
    settle(80);
    auto dismiss=item("hideNetCat");
    expect(dismiss,"dismiss button is reachable on hover");
    auto verifyPose=[&](int row,int direction,bool originalArt){
        cat->setProperty("pose",rows[row]);
        cat->setProperty("direction",direction);
        const bool mirrored=originalArt&&direction<0;
        bool matches=cat->property("spriteRow").toInt()==row&&cat->property("flipped").toBool()==mirrored;
        bool clearArt=true;
        for(int frame=0;frame<12;++frame){
            cat->setProperty("frame",frame);
            auto opaque=[&](int x,int y){
                if(originalArt)return qAlpha(originalSheet.pixel(frame*64+(mirrored?63-x/2:x/2),row*56+y/2))!=0;
                return qAlpha(sheet.pixel(frame*128+x,row*112+y))!=0;
            };
            for(int y=4;y<112;y+=13)for(int x=5;x<128;x+=11){
                // While held the grab must survive moving off the silhouette.
                const bool solid=rows[row]=="held"||opaque(x,y);
                matches&=hit(x,y,solid);
            }
            if(dismiss&&dismiss->isVisible()){
                auto rect=dismiss->mapRectToItem(cat,dismiss->boundingRect()).adjusted(-1,-1,1,1);
                const int left=qMax(0,int(std::floor(rect.left()*128/cat->width())));
                const int right=qMin(128,int(std::ceil(rect.right()*128/cat->width())));
                const int bottom=qMin(112,int(std::ceil(rect.bottom()*112/cat->height())));
                for(int y=0;y<bottom;++y)for(int x=left;x<right;++x)
                    clearArt&=!opaque(x,y);
            }
        }
        const auto label=QString("%1 %2/%3").arg(originalArt?"classic":"neon",rows[row]).arg(direction);
        expect(matches,"hit testing follows the current pose and direction "+label);
        expect(clearArt,"dismiss button clears ears and tail "+label);
    };
    for(int row=0;row<rows.size();++row)verifyPose(row,row==1?1:-1,false);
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
    const auto walkingState=[&](){
        QVariantList state;
        for(auto key:{"cx","cy","pose","direction","frame","elapsed","waypoint","trip"})state<<cat->property(key);
        return state;
    };
    const auto stride=walkingState();
    click("Параметры редактора");settle(180);
    auto selectedLook=[&](bool old){
        auto neon=item("neonNetCat"),vintage=item("classicNetCat");
        return neon&&vintage&&neon->property("active").toBool()!=old&&vintage->property("active").toBool()==old;
    };
    expect(selectedLook(false),"current look is selected");
    for(auto name:{"neonNetCatPreview","classicNetCatPreview"}){
        auto preview=item(name);
        expect(preview&&preview->property("status").toInt()==1,"ready thumbnail "+QString(name));
    }
    snap("catLooks");
    click("classicNetCat");settle(190);
    expect(classic()&&selectedLook(true)&&w->property("showCat").toBool(),"select classic independently");
    snap("classicSettings");
    click("Закрыть  ·  Esc");settle(180);
    expect(item("netCat")==cat&&walkingState()==stride,"look change keeps position and exact stride");
    snap("classicWalk");
    const auto step=cat->position();complete(130);
    expect(step!=cat->position()&&pose()=="walk","classic continues the previous route");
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
    mouse(center("grabNetCat"),QEvent::MouseMove,Qt::NoButton);settle(80);
    for(int direction:{-1,1})for(int row=0;row<10;++row)verifyPose(row,direction,true);
    QMetaObject::invokeMethod(cat,"start",Qt::DirectConnection,Q_ARG(QVariant,QVariant("sit")));
    mouse({15,1},QEvent::MouseMove,Qt::NoButton);
    expect(hit(15,73,true)&&hit(113,73,false),"classic tail is on the left");
    cat->setProperty("direction",-1);
    // At exactly 104/128 the mirrored tail starts in source column 11, not 12.
    expect(hit(103.5,73,true)&&hit(102,73,false),"mirrored tail includes its left pixel boundary");
    cat->setProperty("direction",1);
    snap("classic");
    clickAt(cat->mapToScene(QPointF(cat->width()*15/128,cat->height()*73/112)));
    expect(pose()=="play","tap classic tail to play");complete(510);snap("classicPlay");complete(800);
    auto release=board->mapToScene(QPointF(board->width()*.48,board->height()*.12));
    drag(center("grabNetCat"),release);
    expect(pose()=="fall","classic falls on release");complete(950);
    expect(pose()=="wash","classic grooms after landing");snap("classicWash");complete(2600);
    const auto spot=cat->position();
    click("Параметры редактора");settle(175);
    expect(selectedLook(true),"classic still selected after reopening settings");
    click("neonNetCat");click("Закрыть  ·  Esc");settle(180);
    expect(!classic()&&cat->position()==spot&&pose()=="sit","return to neon without moving the pet");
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
    mouse(center("Кабель"),QEvent::MouseMove,Qt::NoButton);settle(635);
    expect(item("tipBubble")&&!item("tipNetCat"),"hiding the cat keeps command help as text");
    expect(original==b->snapshot()&&!b->dirty(),"pet does not affect a lesson or document");
    expect(b->example(0),"change network");settle(225);
    expect(!item("netCat"),"still hidden after switching networks");
    click("Параметры редактора");settle(245);
    auto option=item("showNetCat");
    expect(option&&!option->property("checked").toBool(),"settings match");snap("settings");
    click("classicNetCat");click("Закрыть  ·  Esc");settle(150);
    expect(classic()&&!w->property("showCat").toBool()&&!item("netCat"),"style selection never unhides a disabled pet");
    click("Параметры редактора");settle(155);
    expect(selectedLook(true),"choice retained even while hidden");
    click("neonNetCat");
    click("showNetCat");click("Закрыть  ·  Esc");settle(290);
    expect(!classic()&&w->property("showCat").toBool(),"enabled again");
    mouse(center("probeTool"),QEvent::MouseMove,Qt::NoButton);settle(640);
    auto actionArt=item("tipNetCat");
    expect(actionArt&&actionArt->property("status").toInt()==1&&
           actionArt->property("source").toUrl().path().endsWith("/actions/ping.png"),"ping has an illustrated hint");
    if(auto tip=item("tipBubble")){
        const auto bounds=tip->mapRectToScene(tip->boundingRect());
        const auto button=item("probeTool");
        expect(w->contentItem()->boundingRect().contains(bounds)&&button&&
               !button->mapRectToScene(button->boundingRect()).intersects(bounds),"illustrated help clears its control");
    }
    snap("ping-hint");
    b->example(-1);settle(150);
    click("Симуляция");settle(200);
    expect(w->property("simulation").toBool()&&!item("netCat"),"no pet in packet analysis");
    expect(item("timelineNetCat"),"sleeping NetCat in an empty unfiltered journal");snap("quiet-journal");
    w->setProperty("protocol","ARP");settle(85);
    expect(!item("timelineNetCat"),"an active protocol filter is not an idle network");
    w->setProperty("protocol","");settle(85);
    expect(item("timelineNetCat"),"no filters and no packets");
    b->add("pc",-125,0);b->add("pc",125,0);b->connectPorts(1,"",2,"","auto");
    for(int id:{1,2})b->configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}});
    b->probe(1,2);b->advance(20*MS);settle(140);
    expect(!item("timelineNetCat")&&b->count()>0,"the first network frame replaces the empty journal");
    click("Реальное время");settle(245);
    mouse({15,1},QEvent::MouseMove,Qt::NoButton);
    QMetaObject::invokeMethod(w,"startDemo",Qt::DirectConnection);settle(620);
    snap("network");
    click("themeSwitch");settle(350);snap("night");
    // Sample one actual arrow from the live queue, between event-loop turns.
    // Only its visual progress changes here, not the simulated packet timing.
    expect(b->example(-1)&&b->add("pc",-125,0)==1&&b->add("pc",125,0)==2,"pair for NetCat ping");
    for(int id:{1,2})expect(b->configure(id,{{"op","host"},{"ip","192.0.2."+QString::number(id)},{"prefix",24}}),"address");
    expect(b->connectPorts(1,"",2,"","auto")>0,"wire for NetCat ping");settle(280);
    mouse({15,1},QEvent::MouseMove,Qt::NoButton);
    QMetaObject::invokeMethod(cat,"start",Qt::DirectConnection,Q_ARG(QVariant,QVariant("sit")));
    expect(!item("packetGlint")&&b->probe(1,2),"idle implant before ping");b->advance(20*MS);
    auto packet=item("flight");
    expect(packet&&num(b->probeStatus(),"received")==1,"actual packet on screen");
    if(packet){
        packet->setProperty("progress",.5);
        cat->setProperty("cx",packet->x()-8*cat->width()/128);
        cat->setProperty("cy",packet->y()+cat->height()*.76);
        auto glint=item("packetGlint");
        expect(glint&&pose()=="sit"&&inside(cat),"passing packet lights the implant");
        if(glint){
            packet->setProperty("progress",.15);const auto x0=packet->x(),look=glint->x();
            packet->setProperty("progress",.85);
            expect((glint->x()-look)*(packet->x()-x0)>0,"reflection follows the arrow");
            packet->setProperty("progress",.5);
            bool aligned=true;
            for(int frame=0;frame<12;++frame){
                cat->setProperty("frame",frame);
                const bool open=frame<3||frame>5;
                aligned&=glint->isVisible()==open;
                if(!open)continue;
                auto lens=glint->parentItem()->mapToItem(cat,QPointF(.5,.5));
                aligned&=sheet.pixel(frame*128+int(lens.x()*128/cat->width()),int(lens.y()*112/cat->height()))==0xffffb1eau;
            }
            expect(aligned,"reflection respects breathing, right implant and blink");
            const auto facing=cat->property("direction");
            w->setProperty("classicCat",true);
            for(int direction:{-1,1}){
                cat->setProperty("direction",direction);
                bool follows=true;
                for(int frame=0;frame<12;++frame){
                    cat->setProperty("frame",frame);
                    const auto lens=glint->parentItem()->mapToItem(cat,QPointF(.5,.5));
                    const int col=int(lens.x()*64/cat->width());
                    const int px=frame*64+(direction<0?63-col:col),py=int(lens.y()*56/cat->height());
                    const bool open=originalSheet.pixel(px-2,py-2)==0xffffffffu;
                    follows&=glint->isVisible()==open&&(!open||originalSheet.pixel(px,py)==0xff0a1028u);
                }
                expect(follows,"packet reflection follows classic pupil and blink "+QString::number(direction));
            }
            w->setProperty("classicCat",false);
            cat->setProperty("direction",facing);
            cat->setProperty("frame",0);
            for(const auto& busy:rows.mid(1)){
                cat->setProperty("pose",busy);
                expect(!glint->isVisible(),"no reflection while "+busy);
            }
            cat->setProperty("pose","sit");
            auto here=cat->property("cx");cat->setProperty("cx",packet->x()+cat->width()*2);
            expect(!glint->isVisible(),"distant packet");cat->setProperty("cx",here);
            b->play(false,1);expect(!glint->isVisible(),"frozen packet");b->play(true,1);
            expect(glint->isVisible()&&hit(72,37,true)&&hit(13,79,false),"resume without changing click targets");
            QMetaObject::invokeMethod(board,"clearPackets",Qt::DirectConnection);
            expect(!glint->isVisible()&&pose()=="sit","clearing traffic removes the reflection");
        }
    }
    b->example(2);settle(295);
    expect(inside(item("netCat")),"pet returns on simple topology");snap("study");
    // Keep the original item pointer: findItem deliberately skips hidden items.
    const auto at=[&](){return QPointF(cat->property("cx").toDouble(),cat->property("cy").toDouble());};
    const auto basePan=board->property("panX").toDouble();
    const auto across=board->width()*2.;
    const auto shift=[&](double dx){board->setProperty("panX",basePan+dx);};
    const auto still=[&](QPointF pt){return QLineF(at(),pt).length()<.01;};
    const auto initial=at();
    const auto beforePan=b->snapshot();
    shift(-across);settle(220);
    expect(!item("netCat")&&still(initial-QPointF(across,0)),"no snap back to the viewport after panning");
    shift(0);settle(210);
    expect(inside(item("netCat"))&&still(initial),"return to the same spot before the delay ends");
    const auto zoom=board->property("zoom").toDouble();
    const auto baseY=board->property("panY").toDouble();
    const auto extent=cat->size();
    board->setProperty("zoom",zoom*.82);
    const QPointF pivot(basePan,baseY);
    expect(still(pivot+(initial-pivot)*.82)&&extent==cat->size(),"zoom projects the anchor without resizing the sprite");
    board->setProperty("zoom",zoom);settle(190);
    expect(still(initial),"zoom round trip restores the exact position");
    for(int sign:{1,-1}){
        w->setProperty("classicCat",sign<0);
        const auto origin=at();
        shift(-sign*across);settle(850);
        QElapsedTimer clock;clock.start();
        shift(sign*across);settle(3000);
        const auto absent=origin+QPointF(sign*across,0);
        expect(!item("netCat")&&still(absent),"a second pan starts a fresh delay");
        if(sign>0)snap("pan-away");
        while(clock.elapsed()<4800&&pose()!="walk")settle(25);
        const auto delay=clock.elapsed();
        qInfo()<<"NetCat return after last pan (ms)"<<delay;
        expect(delay>=3200&&delay<4400&&pose()=="walk","walk after 3.5 seconds of rest");
        expect(sign>0?at().x()>board->width():at().x()<0,"starts behind the correct edge");
        auto departure=at();complete(600);
        expect(!inside(cat)&&cat->isVisible()&&(departure.x()-at().x())*sign>25,
               "walk into view instead of appearing at the destination");
        snap(sign>0?"pan-peek":"classic-peek");
        // The middle of the sprite is still clipped. Find a visible piece
        // of the current stride using its real per-pixel hit mask.
        QPointF paw;
        for(int py=12;py<100&&paw.isNull();py+=3)for(int px=3;px<126;px+=3){
            const auto part=cat->mapToItem(board,QPointF((px+.5)*cat->width()/128,(py+.5)*cat->height()/112));
            if(part.x()<4||part.x()>board->width()-4||part.y()<12||part.y()>board->height()-60)continue;
            if(hit(px,py,true)){paw=board->mapToScene(part);break;}
        }
        expect(!paw.isNull(),"a real part of the approaching cat is visible");
        if(!paw.isNull()){
            mouse(paw,QEvent::MouseMove,Qt::NoButton);settle(55);
            expect(!item("hideNetCat")&&!cat->property("interested").toBool(),"hover at the edge cannot block the entrance");
            if(sign>0){
                clickAt(paw);
                expect(pose()=="walk"&&cat->property("playOnArrival").toBool(),"remember a tap before both paws arrive");
            }else{
                const auto safe=board->mapToScene(QPointF(board->width()*.54,board->height()*.22));
                mouse(paw,QEvent::MouseButtonPress,Qt::LeftButton);
                mouse(safe,QEvent::MouseMove,Qt::LeftButton);
                expect(pose()=="held"&&inside(cat),"take over an unfinished return");
                if(auto grip=item("grabNetCat"))grip->ungrabMouse();
                mouse(safe,QEvent::MouseButtonRelease,Qt::NoButton);
                expect(pose()=="walk","cancelled carry continues from the edge");
            }
            mouse({15,1},QEvent::MouseMove,Qt::NoButton);
        }
        complete(1050);
        expect(cat->isVisible()&&cat->property("direction").toInt()==-sign,"walk faces inwards");
        snap(sign>0?"pan-in":"classic-in");
        if(sign>0){
            for(int i=0;i<70&&pose()=="walk";i++)tick(40);
            expect(pose()=="play"&&inside(cat),"play only after the walk finishes");
            complete(450);snap("pan-play");complete(900);
        }else{
            const auto halfWay=at();
            shift(0);settle(190);complete(190);
            expect(!item("netCat")&&still(halfWay+QPointF(across,0)),"new pan interrupts the unfinished walk");
            shift(-across);settle(200);
            expect(still(halfWay),"revisit the actual intermediate position");
            complete(1400);
        }
        expect(inside(cat)&&clear()&&pose()!="walk","finish on a safe tile");
        snap(sign>0?"pan-here":"classic-here");
        shift(0);settle(180);
        expect(!item("netCat"),"the new spot is attached to the new part of the network");
        b->example(2);settle(275);
        expect(inside(item("netCat"))&&pose()=="sit","a new lesson cancels the old return");
    }
    w->setProperty("classicCat",false);
    expect(b->snapshot()==beforePan&&!b->dirty(),"following the camera never edits the network");
    click("Параметры редактора");settle(180);click("motionToggle");click("classicNetCat");click("Закрыть  ·  Esc");settle(285);
    expect(classic()&&inside(item("netCat"))&&!cat->property("moving").toBool(),"classic respects reduced motion");
    auto beforeMove=cat->position();
    drag(center("grabNetCat"),board->mapToScene(QPointF(board->width()*.63,board->height()*.16)));
    expect(inside(cat)&&pose()=="sit"&&cat->position()!=beforeMove,"reduced motion moves immediately without a fall");
    shift(across);settle(190);
    expect(!item("netCat"),"reduced motion still anchors the cat");
    settle(3600);
    expect(inside(item("netCat"))&&pose()=="sit"&&!cat->property("moving").toBool(),"reduced motion returns with no animation");
    shift(0);
    board->setProperty("showCoverage",true);settle(180);
    expect(!item("netCat"),"no pet in the radio overlay");
    board->setProperty("showCoverage",false);settle(170);
    expect(inside(item("netCat")),"pet available after measurements");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"pet checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
