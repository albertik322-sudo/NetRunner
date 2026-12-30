// Exercise real button events in a local window, including release without a final move.
if(QCoreApplication::arguments().contains("--canvas-check")){
    if(!allowedDisplay||!workspace)return 8;
    auto board=findItem(w->contentItem(),"board");
    auto left=findItem(w->contentItem(),"panLeft");
    auto wheel=findItem(w->contentItem(),"panWheel");
    if(!board||!left||!wheel)return 7;
    auto readyIcon=[&](const QString& label,const QString& file){
        auto it=findItem(w->contentItem(),label);
        return it&&it->property("status").toInt()==1&&it->property("source").toUrl().path().endsWith("/netcat/"+file+".png");
    };
    expect(readyIcon("runnerLogo","compact"),"NetCat header mark loaded");
    auto product=[&](const QString& label){
        const auto mark=findItem(w->contentItem(),label);
        return mark&&mark->property("text").toString()==">_NetRunner"&&mark->width()>95;
    };
    expect(product("runnerWordmark")&&w->title().endsWith(">_NetRunner"),"terminal prompt in window and header");
    auto fontOf=[](QQuickItem* it){return it?it->property("font").value<QFont>():QFont();};
    auto logoType=[&](const QString& name){
        const auto mark=findItem(w->contentItem(),name);
        if(!mark)return false;
        const auto logo=findItem(mark,"logoType"),prompt=findItem(mark,"logoPrompt");
        if(!logo||!prompt)return false;
        const auto font=fontOf(logo);
        const auto lower=logo->mapToItem(mark,QPointF(0,logo->height()));
        const auto upper=logo->mapToItem(mark,QPointF(0,0));
        const QFontMetricsF mono(fontOf(prompt));
        return QFontInfo(font).family()=="Exo 2"&&font.weight()==QFont::ExtraBold&&
               QFontInfo(fontOf(prompt)).family()=="JetBrains Mono"&&
               qAbs(mono.horizontalAdvance("111")-mono.horizontalAdvance("WWW"))<.1&&
               qAbs(upper.x()-lower.x()-.158384*logo->height())<.2;
    };
    expect(logoType("runnerWordmark"),"header uses Exo 2 ExtraBold, nine-degree lean and fixed-width prompt");
    expect(QFontInfo(QGuiApplication::font()).family()=="Manrope","Manrope is the application default");
#ifdef Q_OS_WIN
    const auto launcher=QGuiApplication::windowIcon();
    for(int px:{16,20,24,28,32,36,40,44,48,64,72,80,96,128,256})
        expect(launcher.availableSizes().contains(QSize(px,px))&&!launcher.pixmap(px,px).isNull(),
               "launcher has native image at "+QString::number(px));
#endif
    auto panel=[&](){return findItem(w->contentItem(),"inspectorScroll");};
    auto statusLabel=[&](){
        auto label=findItem(w->contentItem(),"documentState");
        return label?label->property("text").toString():QString{};
    };
    auto fullCanvas=[&](){
        return !panel()&&w->property("collapsed").toBool()&&
               qAbs(board->x()+board->width()-workspace->width())<1;
    };
    click("Новая схема");
    expect(b->devices().isEmpty()&&fullCanvas(),"blank document gives the canvas the full right edge");
    expect(statusLabel()=="Свободный режим","blank document is not a teaching project");
    click("Показать подсказки для схемы");
    expect(panel()&&findItem(w->contentItem(),"Разместить ПК"),"first steps remain available on request");
    // The QA window cannot take OS focus for global shortcuts.
    click("Файл");click("Стартовое окно");settle(115);
    expect(readyIcon("welcomeNetCat","main"),"full NetCat illustration loaded");
    expect(product("welcomeWordmark"),"startup and workspace wordmarks agree");
    expect(logoType("welcomeWordmark"),"startup uses the same logo lettering");
    const auto author=findItem(w->contentItem(),"welcomeAuthor");
    expect(author&&QFontInfo(fontOf(author)).family()=="Manrope"&&
           QFontMetricsF(fontOf(author)).inFont(QChar(0x401)),"welcome text uses Manrope with Cyrillic");
    if(QCoreApplication::arguments().contains("--canvas-images")&&w->screen()==startingScreen&&
       startingScreen->availableGeometry().contains(w->geometry())){
        settle(145);QDir().mkpath(".work/preview132");
        expect(w->grabWindow().save(".work/preview132/welcome.png"),"capture the startup panel");
    }
    click("Пустая схема");settle(140);
    expect(prop("modal").isEmpty()&&fullCanvas(),"a new document closes even a manually opened guide");
    b->example(1);settle();
    expect(prop("pane")=="lab"&&panel(),"a lesson still opens its assignment");
    expect(statusLabel()=="Учебный проект","the lesson keeps its status");
    click("Новая схема");
    expect(!b->practiceId()&&fullCanvas(),"leaving a lesson hides the guide");
    // Same topology, three different entry points. A user's own copy must
    // not inherit campus shortcuts just because the addresses still match.
    expect(b->example(0),"open the campus demo");settle();
    const auto campus=b->snapshot();
    expect(panel()&&findItem(w->contentItem(),"Отправить ping"),"campus demo keeps the guided ping");
    QMetaObject::invokeMethod(w,"startDemo",Qt::DirectConnection);settle();
    expect(panel()&&findItem(w->contentItem(),"Открыть lab.local на ПК1"),"live demo keeps the web shortcut");
    click("Новая схема");
    expect(b->devices().isEmpty()&&fullCanvas(),"new canvas leaves the live demo");
    expect(b->openPreset("01-campus"),"open the gallery campus");settle();
    expect(panel()&&findItem(w->contentItem(),"sampleStep0"),"gallery campus keeps the experiment");
    click("sampleStep0");
    expect(findItem(w->contentItem(),"К опыту")&&findItem(w->contentItem(),"Открыть lab.local на ПК1"),
           "campus ping keeps the gallery actions");
    expect(b->load(campus),"open an unchanged user copy of the demo");settle();
    expect(fullCanvas()&&b->snapshot()==campus,"user copy opens on the full canvas");
    click("probeTool");click("node1");click("node6");
    expect(panel()&&findItem(w->contentItem(),"probeTime")&&!findItem(w->contentItem(),"Открыть lab.local на ПК1"),
           "user ping opens packet tracing without the campus actions");
    click("Свернуть правую панель");
    const auto pcStart=center("node1"),pcEnd=pcStart+QPointF(22,0)*workspace->scale();
    mouse(pcStart,QEvent::MouseButtonPress,Qt::LeftButton);
    mouse(pcEnd,QEvent::MouseMove,Qt::LeftButton);settle();
    expect(fullCanvas(),"collapsed trace stays closed during a drag on the user canvas");
    mouse(pcEnd,QEvent::MouseButtonRelease,Qt::NoButton);settle();
    expect(panel()&&prop("pane")=="device","dropping a PC after ping opens its inspector");
    expect(b->openPreset("51-room"),"open the room example");settle();
    expect(panel()&&findItem(w->contentItem(),"sampleStep0"),"a gallery exercise keeps its instructions");
    b->example(-1);settle();
    b->add("pc",-66,0);b->add("pc",66,0);settle(150);
    expect(fullCanvas(),"adding nodes to a custom document does not bring back the guide");
    expect(statusLabel()=="Есть изменения","unsaved changes have priority over mode");
    click("node1");
    expect(prop("pane")=="device"&&panel(),"selecting a PC opens its inspector");
    click("Снять выделение");
    expect(fullCanvas(),"deselecting a PC restores the free canvas");
    click(w->property("compact").toBool()?"Диагностика":"Почему не работает?");
    expect(prop("pane")=="issues"&&panel(),"diagnostics remain available on a free canvas");
    board->forceActiveFocus();key(Qt::Key_Escape,"");settle();
    expect(fullCanvas(),"Esc returns from diagnostics without a guide");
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
    {
        const auto wasFull=w->property("fullPanel");
        w->setProperty("fullPanel",true);settle();
        auto calcItem=[&](const QString& name){return findItem(w->contentItem(),name);};
        auto fitsAddress=[&](QQuickItem* f){
            if(!f)return false;
            const auto inner=f->width()-f->property("leftPadding").toReal()-f->property("rightPadding").toReal();
            return inner>=QFontMetricsF(fontOf(f)).horizontalAdvance("255.255.255.255")+2&&
                   f->property("contentWidth").toReal()<=inner;
        };
        auto editing=[&](const QString& field,const QString& text){
            click(field);key(Qt::Key_A,"a",Qt::ControlModifier);type(text);settle();
        };
        auto result=[&](){
            auto field=calcItem("calculatedNetwork");
            return field?field->property("text").toString():QString();
        };
        for(int dark=0;dark<2;++dark){
            click("Расчёт подсети");settle(160);
            auto address=calcItem("subnetAddress"),mask=calcItem("subnetPrefix");
            expect(address&&mask&&prop("modal")=="calc","open calculator from the actual palette");
            if(!address||!mask)return 7;
            if(QCoreApplication::arguments().contains("--canvas-images"))
                qInfo()<<"Subnet input widths"<<address->width()<<mask->width();
            expect(fitsAddress(address)&&fitsAddress(mask)&&qAbs(address->width()-mask->width())<=1,
                   "IPv4 and dotted mask both fit without horizontal scrolling");
            expect(result()=="192.168.10.0/24","calculator defaults to the expected network");
            editing("subnetAddress","192.168.254.253");
            editing("subnetPrefix","255.255.255.252");
            expect(fitsAddress(address)&&fitsAddress(mask)&&result()=="192.168.254.252/30",
                   "show both 15-character values and recalculate with the dotted mask");
            image(dark?"calc-dark":"calc");
            editing("subnetPrefix","255.0.255.0");
            expect(result().isEmpty(),"invalid masks clear the previous network result");
            editing("subnetPrefix","24");
            expect(result()=="192.168.254.0/24","switch back to a numeric prefix");
            key(Qt::Key_Escape,"");settle(160);
            expect(prop("modal").isEmpty(),"Escape closes the subnet calculator");
            click("themeSwitch");settle(260);
        }
        // Both the workspace and the popup layer use logical coordinates.
        const auto oldToast=w->property("toast");
        w->setProperty("toast",QStringLiteral("Проверьте адрес шлюза. Адрес должен принадлежать сети этого устройства."));
        settle();
        const auto note=findItem(w->contentItem(),"workspaceNotice");
        const auto area=board->mapRectToScene(board->boundingRect());
        const auto box=note?note->mapRectToScene(note->boundingRect()):QRectF();
        expect(note&&area.contains(box)&&qAbs(area.center().x()-box.center().x())<2,
               "notice is visible and centred on the scaled canvas");
        image("notice");
        w->setProperty("toast",oldToast);
        const auto first=QStringLiteral("Клиент-Бухгалтерия-Москва-2700");
        const auto second=QStringLiteral("Склад-Самара-Филиал-Номер-130");
        expect(b->configure(1,{{"op","name"},{"name",first}})&&b->configure(2,{{"op","name"},{"name",second}}),
               "label the two ends of the cable");
        const auto wasCable=w->property("pendingCable");
        w->setProperty("pendingCable",QVariantMap{{"a",1},{"b",2}});
        QMetaObject::invokeMethod(w,"openModal",Q_ARG(QVariant,"connect"));settle(150);
        auto fullName=[&](const QString& side,const QString& name){
            auto label=calcItem("cableEnd"+side);
            auto choice=calcItem("cablePort"+side);
            if(!label||!choice||label->property("text").toString()!=name||label->property("truncated").toBool())return false;
            const auto title=label->mapRectToScene(label->boundingRect());
            const auto port=choice->mapRectToScene(choice->boundingRect());
            return qAbs(title.left()-port.left())<2&&title.bottom()<=port.top()+1&&
                   label->property("contentWidth").toDouble()<=label->width()+1&&
                   label->property("contentHeight").toDouble()<=label->height()+1;
        };
        expect(fullName("A",first)&&fullName("B",second),"each complete endpoint is above its own port");
        image("cable-ends");
        // Use the real popup with a typical long target name and address.
        if(auto port=calcItem("cablePortA")){
            const auto savedWidth=port->width();
            const auto longOption=first+QStringLiteral("  192.168.254.253");
            port->setProperty("model",QStringList{QStringLiteral("eth0"),longOption});
            click("cablePortA");settle(125);
            auto popup=port->property("popup").value<QObject*>();
            const auto available=popup?popup->property("width").toDouble():0.;
            expect(popup&&popup->property("visible").toBool()&&qAbs(savedWidth-port->width())<1&&
                   available>=QFontMetricsF(fontOf(port)).horizontalAdvance(longOption)+20,
                   "long choices expand the popup, leaving the field in place");
            key(Qt::Key_Escape,"");settle();
            expect(prop("modal")=="connect","Escape returns to the port picker");
        }
        auto chooser=calcItem("cableMode");
        if(chooser)chooser->setProperty("currentIndex",1);
        settle();
        const auto submit=calcItem("Подключить");
        editing("connectMetres","101");
        expect(submit&&!submit->isEnabled()&&calcItem("lengthIssue"),"manual lengths outside the copper range explain the error");
        editing("connectMetres","12,5");
        expect(submit&&submit->isEnabled()&&!calcItem("lengthIssue"),"accept a decimal comma without a stale warning");
        key(Qt::Key_Escape,"");settle(150);
        w->setProperty("pendingCable",wasCable);
        expect(prop("modal").isEmpty()&&b->links().isEmpty(),"closing the cable dialog leaves the canvas unchanged");
        w->setProperty("fullPanel",wasFull);settle();
    }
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
#include "InteractionQuick.inc"
    // Two off-grid neighbours make a real snap distinguishable from ordinary grid rounding.
    b->example(-1);settle();
    b->add("pc",-163,-52);b->add("pc",163,-52);b->add("server",0,72);
    settle(150);reset();
    auto placeOf=[&](int index){
        const auto row=b->devices().value(index).toMap();
        return QPointF(row.value("x").toDouble(),row.value("y").toDouble());
    };
    auto guide=[&](const QString& name){return findItem(board,name)!=nullptr;};
    auto moveServer=[&](Qt::KeyboardModifiers mods,bool guided){
        const auto start=board->mapFromScene(center("node3"));
        const auto end=start+QPointF(3,-120);
        pointer(start,QEvent::MouseButtonPress,Qt::LeftButton,mods);
        pointer(end,QEvent::MouseMove,Qt::LeftButton,mods);settle(55);
        expect(guide("alignRow")==guided&&guide("equalRow")==guided,"show a row and balanced gaps only when snapping");
        expect(close(placeOf(2),{0,72}),"a live guide does not modify the model");
        if(guided)image("align");
        pointer(end,QEvent::MouseButtonRelease,Qt::LeftButton,mods);settle(90);
        expect(!guide("alignRow")&&!guide("equalRow"),"no stale guides on release");
        expect(close(placeOf(2),guided?QPointF(0,-52):QPointF(3,-48)),"drop matches the guide or the precision gesture");
        b->undo(false);settle(110);
        expect(close(placeOf(2),{0,72}),"one undo restores the original device");
        if(panel())click("Снять выделение");
        reset();
    };
    moveServer(Qt::NoModifier,true);
    moveServer(Qt::AltModifier,false);
    board->setProperty("snap",false);
    moveServer(Qt::NoModifier,false);
    board->setProperty("snap",true);
    {
        const auto start=board->mapFromScene(center("node3"));
        const auto end=start+QPointF(3,-120);
        const auto original=b->snapshot();
        pointer(start,QEvent::MouseButtonPress,Qt::LeftButton,Qt::NoModifier);
        pointer(end,QEvent::MouseMove,Qt::LeftButton,Qt::NoModifier);settle(55);
        auto alt=[&](QEvent::Type type){
            QKeyEvent e(type,Qt::Key_Alt,Qt::NoModifier);
            QCoreApplication::sendEvent(w,&e);settle(35);
        };
        alt(QEvent::KeyPress);
        expect(!guide("alignRow")&&close(board->mapFromScene(center("node3")),end),"press Alt without moving the mouse");
        alt(QEvent::KeyRelease);
        expect(guide("alignRow"),"release Alt restores the exact guide");
        key(Qt::Key_Escape,"");settle(45);
        pointer(end+QPointF(15,9),QEvent::MouseMove,Qt::LeftButton,Qt::NoModifier);
        pointer(end+QPointF(15,9),QEvent::MouseButtonRelease,Qt::LeftButton,Qt::NoModifier);settle(85);
        expect(!guide("alignRow")&&b->snapshot()==original&&fullCanvas(),"Escape cancels the gesture through mouse release");
    }
    w->setProperty("tool","router");reset();
    const auto dropPoint=pan()+QPointF(-160,67);
    pointer(dropPoint,QEvent::MouseMove,Qt::NoButton,Qt::NoModifier);settle(90);
    expect(guide("alignColumn")&&guide("alignRow")&&guide("deviceGhost"),"palette tool previews both axes");
    image("placement");
    pointer(dropPoint,QEvent::MouseButtonPress,Qt::LeftButton,Qt::NoModifier);
    pointer(dropPoint,QEvent::MouseButtonRelease,Qt::LeftButton,Qt::NoModifier);settle(110);
    expect(close(placeOf(3),{-163,72})&&!guide("deviceGhost"),"preview and committed coordinates match");
    // Reproduce a free floor plan. Moving an item must not open the inspector
    // halfway through the gesture or hide the selected node behind it.
    b->example(-1);settle();
    const int ap=b->add("ap",-120,0),pc=b->add("pc",board->width()/2-54,0);
    const int wall=b->wall({{"x",0},{"y",-80},{"x2",0},{"y2",80},{"material","brick"}});
    const int note=b->annotate("Комната",-140,-130,0,0);
    settle(150);reset();
    auto moveObject=[&](QString label,QString kind){
        const auto start=center(label),end=start+QPointF(40,0)*workspace->scale();
        mouse(start,QEvent::MouseButtonPress,Qt::LeftButton);
        mouse(end,QEvent::MouseMove,Qt::LeftButton);settle();
        expect(fullCanvas()&&close(center(label),end),"steady canvas while dragging "+kind);
        mouse(end,QEvent::MouseButtonRelease,Qt::NoButton);settle(125);
        expect(panel()&&prop("pane")==kind&&close(center(label),end),"inspector only after dropping "+kind);
        click("Снять выделение");
        expect(fullCanvas(),"clear "+kind+" without reopening the tutorial");
    };
    moveObject("node"+QString::number(ap),"device");
    moveObject("wall"+QString::number(wall),"wall");
    moveObject("noteCaption"+QString::number(note),"note");
    const auto atEdge="node"+QString::number(pc);
    click(atEdge);
    expect(panel()&&board->contains(board->mapFromScene(center(atEdge))),"reveal the selected PC at the right edge");
    b->example(-1);settle();
    b->add("pc",-66,0);b->add("pc",66,0);settle(150);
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
        // Establish the reference centre with the inspector already open.
        click("node1");reset();
        settle(125);
        auto pet=findItem(board,"netCat");
        const auto petBefore=pet?pet->position():QPointF();
        const auto old=pan(),pos=center("node1");
        pull(blank,blank+delta,button);
        expect(close(pan(),old+delta)&&prop("selected")=="1","pan without deselecting");
        expect(pet&&close(pet->position(),petBefore+delta),"NetCat keeps its location through the last pan delta");
        expect(close(center("node1"),pos+delta*workspace->scale())&&zoom()==1.,"drag includes last delta and preserves scale");
        reset();expect(close(center("node1"),pos),"device did not move in world space");
    };
    reset();click("node1");settle(160);
    image("left");
    const auto old=pan();
    pull(blank,blank+QPointF(2,2),Qt::MiddleButton);
    expect(prop("selected")=="1"&&close(old,pan()),"middle tap ignored");
    pull(blank,blank+QPointF(2,2),Qt::LeftButton);
    expect(prop("selected")=="0"&&close(old,pan())&&fullCanvas(),"slight movement clears selection without shifting a manual view");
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
    settle(160);
    // The hand tool keeps the image but deliberately disables its hit area.
    // findItem only returns controls that can receive clicks.
    if(auto pet=board->findChild<QQuickItem*>("netCat");pet&&pet->isVisible()){
        const auto grip=pet->mapToItem(board,pet->boundingRect().center()),viewStart=pan();
        pull(grip,grip-QPointF(24,16),Qt::LeftButton);
        expect(close(pan(),viewStart-QPointF(24,16))&&!pet->property("held").toBool()&&
               close(pet->mapToItem(board,pet->boundingRect().center()),grip-QPointF(24,16)),"hand tool pans through the pet");
    }else expect(false,"hand tool leaves the companion on the canvas");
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
