// The same home plan goes through the real palette, GPU scene and RF meter.
// Generated only for BUILD_TESTING. No desktop cursor or radio hardware.
if(QCoreApplication::arguments().contains("--room-check")){
    if(!allowedDisplay||!workspace)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto graph=w->property("board").value<QObject*>();
    if(!graph)return 7;
    auto review=[&](QString scene){
        return QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,scene));
    };
    auto waitUntil=[&](auto predicate,int attempts=300){
        for(int i=0;i<attempts&&!predicate();++i)settle(30);
        return predicate();
    };
    auto valid=[&](){
        return item("waveSurface")&&item("roomView")&&graph->property("radioReady").toBool();
    };
    auto roomProp=[&](const char* name){
        auto room=item("roomView");
        return room?room->property(name):QVariant{};
    };
    auto read=[&](){return roomProp("reading").toMap();};
    auto panelProp=[&](const char* name){
        auto panel=item("waveSurface");
        return panel?panel->property(name):QVariant{};
    };
    auto closePopup=[&](){clickAt(center("roomOrbit"));settle(100);};
    expect(review("roomFlat"),"create a real floor plan");
    b->play(false,1);settle(280);
    const auto initial=b->snapshot();
    const auto previous=graph->property("zoom").toDouble();
    expect(b->walls().size()==22&&b->devices().size()==6,"two APs and four clients, 22 panel segments");
    click("fieldPlan");settle(100);
    expect(graph->property("planMode").toBool()&&graph->property("zoom").toDouble()>previous,
           "frame the floor plan without the radio horizon");
    for(int id=1;id<=6;++id){
        auto node=item("node"+QString::number(id));
        expect(node&&node->mapRectToScene(node->boundingRect()).width()<80,"compact equipment on plan");
    }
    const auto planZoom=graph->property("zoom");
    click("fieldRelief");
    expect(waitUntil(valid),"wait for both transmitters in 3D");
    if(!valid())return 7;
    expect(!roomProp("graphicsError").toBool(),"3D pipeline available");
    expect(roomProp("deviceCount").toInt()==6&&roomProp("wallCount").toInt()==22,"read the user's room");
    expect(roomProp("loaded").toInt()==2&&roomProp("failed").toInt()==0,"two RF volumes");
    expect(roomProp("radios").toList().size()==2&&panelProp("selected").toInt()==0,"all transmitters active together");
    expect(item("sourceLabel1")&&item("sourceLabel2"),"two selectable radio labels");
    click("sourceLabel1");
    expect(read()["id"].toInt()==1&&read()["frequency"].toInt()==2437,"choose 2.4 GHz");
    const auto sourceOrigin=roomProp("probe");
    click("sourceLabel2");
    expect(read()["id"].toInt()==2&&read()["frequency"].toInt()==5190,"switch to 5 GHz");
    click("surfaceScale");
    expect(waitUntil([&](){return graph->property("naturalScale").toBool()&&graph->property("radioReady").toBool();}),
           "open a patch for AP2 before placing the probe");
    click("surfaceScale");
    expect(waitUntil(valid)&&roomProp("probe")==sourceOrigin,"an unpinned probe stays put after close-up");
    click("sourceLabel2");
    expect(panelProp("selected").toInt()==0,"show all sources again");
    const auto at=center("roomOrbit");
    drag(at,at+QPointF(65,20));
    expect(panelProp("yaw").toDouble()!=-22&&panelProp("pitch").toDouble()!=41,"rotate the 3D room");
    click("surfaceReset");
    expect(panelProp("yaw").toDouble()==-22&&panelProp("pitch").toDouble()==41,"reset room");
    clickAt(at+QPointF(14,-16));
    expect(panelProp("pinned").toBool()&&panelProp("showPaths").toBool(),"place a probe in the room");
    auto probe=roomProp("probe").value<QVector3D>();
    const int source=read()["id"].toInt();
    auto ordinary=b->measureFor(probe.x(),probe.y(),source,15,0,1).value(0).toMap();
    expect(ordinary.contains("totalLevel")&&qAbs(ordinary["totalLevel"].toDouble()-read()["level"].toDouble())<.0001,
           "3D probe matches 2D meter at 1.5 m");
    expect(read()["echoes"].toInt()>0,"the room returns actual echoes");
    click("surfacePaths");settle();
    expect(item("hideRoomPaths"),"inspect path list");
    click("hideRoomPaths");settle(90);
    expect(!panelProp("showPaths").toBool(),"hide projected paths");
    click("surfaceSlice");settle();
    auto slider=item("surfaceHeight");
    expect(slider&&panelProp("section").toBool(),"horizontal cut plane opens");
    float raisedHeight=0;
    if(slider){
        const auto from=slider->mapToScene(slider->boundingRect().center());
        drag(from,slider->mapToScene({slider->width()*.76,slider->height()*.5}));settle();
        raisedHeight=roomProp("probe").value<QVector3D>().z();
        expect(raisedHeight>=2.2f&&raisedHeight<=2.4f,"drag probe height");
        // In auto mode the strongest transmitter can change with height.
        // Compare both distances against the AP that actually won there.
        const auto raised=read();
        const int chosen=raised["id"].toInt();
        const auto flat=b->measureFor(probe.x(),probe.y(),chosen,15,0,1).value(0).toMap();
        const auto horizontal=flat["metres"].toDouble();
        const auto slant=std::hypot(horizontal,double(raisedHeight)-1.5);
        expect(chosen>0&&horizontal>0.&&qAbs(raised["distance"].toDouble()-slant)<.00001,
               "true slant range to elevated probe");
        for(const auto& other:roomProp("radios").toList())
            expect(other.toMap()["level"].toDouble()<=raised["level"].toDouble()+1.e-6,
                   "auto mode follows the strongest radio at the new height");
    }
    click("surfaceSlice");click("surfaceOptions");settle();
    expect(item("roomBounces")&&item("roomSolid"),"settings include wall opacity and optional slabs");
    click("roomSolid");expect(panelProp("solid").toBool(),"opaque shell");
    click("roomBounces");closePopup();
    expect(waitUntil(valid)&&panelProp("horizontalEchoes").toBool(),"recalculate slab reflections");
    click("surfacePulse");settle(180);
    const auto d0=roomProp("pulseMetres").toFloat();
    settle(220);
    expect(d0>=0&&roomProp("pulseMetres").toFloat()>d0,"a pulse advances by path length");
    click("surfacePause");settle();
    const auto paused=roomProp("pulseMetres");
    settle(120);expect(paused==roomProp("pulseMetres"),"hold the impulse at a fixed instant");
    auto timeline=item("surfaceTimeline");
    expect(timeline,"nanosecond time control");
    if(timeline){
        clickAt(timeline->mapToScene({timeline->width()*.57,timeline->height()*.5}));settle();
        const auto cursor=roomProp("pulseMetres").toReal();
        expect(cursor>panelProp("range").toDouble()*.48&&cursor<panelProp("range").toDouble()*.66,"seek pulse");
        settle(100);expect(cursor==roomProp("pulseMetres").toReal(),"pause after seeking");
        auto panel=item("waveSurface");
        // Exercise positions where (clock + 1 - clock) rounds below 1.
        for(int tick:{2,4,11,101,503,1311,1877,2103,4051}){
            panel->setProperty("clock",tick/2000000.);
            QMetaObject::invokeMethod(panel,"seek",Q_ARG(QVariant,6.4));
            expect(qAbs(roomProp("pulseMetres").toReal()-6.4)<.00001,"scrub lands at requested distance");
        }
    }
    const auto level=read()["level"];
    expect(qAbs(roomProp("pulseRange").toDouble()-panelProp("range").toDouble())<.01,
           "3D timeline spans the computed return paths");
    click("surfaceReflections");
    expect(qAbs(roomProp("pulseMetres").toReal()-6.4)<.00001,"hiding echoes preserves the paused time");
    expect(level==read()["level"]&&roomProp("loaded").toInt()==2,"hiding echoes does not change reception");
    click("surfaceReflections");click("surfacePulse");click("sourceLabel1");click("surfaceScale");
    expect(waitUntil([&](){return graph->property("naturalScale").toBool()&&graph->property("radioReady").toBool();}),
           "switch to true-scale patch on a multi-radio plan");
    const auto patchHeight=graph->property("patchHeight").toReal();
    expect(graph->property("patchSource").toInt()==1&&graph->property("patchBounces").toBool()&&
           patchHeight>=2.2&&patchHeight<=2.4&&qAbs(patchHeight-raisedHeight)<.001,
           "keep selected AP, height and bounces");
    click("surfaceScale");expect(waitUntil(valid),"return from patch to same room");
    expect(panelProp("selected").toInt()==1,"preserve the chosen source");
    key(Qt::Key_Escape,"");settle();
    expect(!item("roomView")&&graph->property("planMode").toBool()&&planZoom==graph->property("zoom"),
           "return to the compact 2D plan");
    click("fieldPlan");
    expect(!graph->property("planMode").toBool()&&qAbs(graph->property("zoom").toDouble()-previous)<.001,
           "recover previous 2D framing");
    expect(initial==b->snapshot(),"3D controls never change the project");
    click("fieldRelief");click("surfaceClose");settle(200);
    expect(!item("roomView"),"close while sampling, no stale result");

    // Save an off-centre view. A fresh fit must not pass as camera restoration.
    auto board=item("board");
    if(!board)return 7;
    auto pan=[&](){return QPointF(board->property("panX").toReal(),board->property("panY").toReal());};
    auto zoom=[&](){return board->property("zoom").toReal();};
    auto onPlan=[&](QPointF point){return board->mapToScene(pan()+point*zoom());};
    const auto oldPan=pan();
    drag(board->mapToScene({58,110}),board->mapToScene({91,126}));
    const auto savedPan=pan();
    const auto savedZoom=zoom();
    expect(!board->property("fitted").toBool()&&QLineF(oldPan,savedPan).length()>20,"manually pan the 2D view");
    click("fieldPlan");
    expect(board->property("planMode").toBool()&&w->property("collapsed").toBool(),"edit plan without inspector");

    // Project the document positions, independently of the visual hit boxes.
    // The inspector must not open and resize the plan partway through a drag.
    const auto laptop=b->devices().value(2).toMap();
    const QPointF start(laptop.value("x").toReal(),laptop.value("y").toReal());
    const auto step=board->property("snapUnits").toReal();
    const auto end=start+QPointF(2*step,step);
    drag(onPlan(start),onPlan(end));
    const auto moved=b->devices().value(2).toMap();
    expect(step>0&&laptop.value("id").toInt()==3&&w->property("selected").toInt()==3&&
           qAbs(moved.value("x").toReal()-end.x())<.001&&qAbs(moved.value("y").toReal()-end.y())<.001,
           "drag the laptop by two columns and one row on the compact plan");
    const auto edited=b->snapshot();
    const auto wall=b->walls().value(2).toMap();
    clickAt(onPlan({(wall.value("x").toReal()+wall.value("x2").toReal())/2,
                    (wall.value("y").toReal()+wall.value("y2").toReal())/2}));
    expect(prop("pane")=="wall"&&w->property("selected").toInt()==wall.value("id").toInt(),
           "select a wall at its physical midpoint after the viewport changes");
    click("Свернуть правую панель");click("fieldPlan");settle();
    expect(!board->property("planMode").toBool()&&!board->property("fitted").toBool()&&
           qAbs(zoom()-savedZoom)<.001&&QLineF(pan(),savedPan).length()<.01,
           "restore the original off-centre view after editing the plan");
    expect(edited==b->snapshot(),"leaving the plan retains the user's edit");
    // Enter through the editable gallery without using the review script.
    b->example(-1);settle(110);
    click("Файл");click("Стартовое окно");click("startGallery");
    click("galleryQuery");type("дом и кабинет");settle(100);
    expect(item("gallery-51-room"),"find the two-room radio example");
    click("launchPreset");settle(260);
    expect(b->presetKey()=="51-room"&&graph->property("planMode").toBool()&&!b->dirty(),
           "the editable example opens in plan mode");
    if(b->presetKey()!="51-room")return 7;
    click("sampleStep0");
    expect(waitUntil(valid)&&roomProp("loaded").toInt()==2,"first guided action opens both radios");
    key(Qt::Key_Escape,"");settle();
    click("sampleStep1");
    expect(waitUntil(valid)&&panelProp("pulse").toBool()&&read()["id"]==1,"guided action sends an impulse from AP1");
    key(Qt::Key_Escape,"");settle();
    click("sampleStep2");
    expect(waitUntil(valid)&&panelProp("section").toBool()&&read()["id"]==2,"guided action opens a slice of AP2");
    key(Qt::Key_Escape,"");settle();
    click("sampleStep3");settle();
    expect(prop("pane")=="meter"&&graph->property("receiverId").toInt()==3,"guided action pins a laptop");
    graph->setProperty("meterId",1);
    QMetaObject::invokeMethod(graph,"readSignal");
    settle(80);
    const auto weak=graph->property("reading").toMap();
    click("fieldRelief");
    expect(waitUntil(valid)&&panelProp("selected").toInt()==1&&read()["id"]==1&&
           qAbs(weak["totalLevel"].toDouble()-read()["level"].toDouble())<.0001,
           "carry a manually selected transmitter from the 2D meter into 3D");
    expect(!b->dirty(),"radio experiments do not edit the project");
    // The 2D topology overview must never tear down a 3D survey when the
    // viewport settles or when two storeys have disjoint footprints.
    key(Qt::Key_Escape,"");settle();b->example(-1);settle();
    const auto leftRadio=b->add("ap",-1000,0),rightRadio=b->add("ap",1000,0);
    for(const auto id:{leftRadio,rightRadio}){
        expect(b->configure(id,{{"op","radio"},{"enabled",true},{"ssid",QString("AP%1").arg(id)},
                {"auth","owe"},{"secure",false},{"key",QString()},{"band",24},{"channel",6},
                {"width",20},{"wifi6",true},{"powerDbm",16},
                {"measured",true},{"reflections",true},{"storey",id==leftRadio?1:2}}),"set radio floor");
    }
    for(int id=0;id<122;++id)b->add("pc",-1100+(id%12)*18,-100+(id/12)*18);
    graph->setProperty("showCoverage",true);
    QMetaObject::invokeMethod(graph,"fit");settle(300);
    expect(graph->property("sparse").toBool()&&graph->property("canProject").toBool(),
           "Wi-Fi tools remain available in the large topology overview");
    click("fieldRelief");settle(220);
    expect(waitUntil(valid)&&roomProp("deviceCount").toInt()==123&&roomProp("loaded").toInt()==2,
           "3D keeps both transmitters and the equipment of the first storey");
    if(auto panel=item("waveSurface")){
        QMetaObject::invokeMethod(panel,"moveFloor",Q_ARG(QVariant,2));
        expect(waitUntil(valid)&&roomProp("deviceCount").toInt()==1,"only electronics on the second storey");
        auto pin=roomProp("probe").value<QVector3D>();
        expect(roomProp("bounds").toRectF().contains(pin.x(),pin.y())&&read()["id"]==rightRadio,
               "the unpinned meter moves inside the second storey's footprint");
    }else expect(false,"large room remains open");
    qInfo()<<"Room checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
