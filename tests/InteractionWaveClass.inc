// The same four observations can be made in the hardware view and with
// the accessible echo chart. Merely opening either must never earn credit.
{
    key(Qt::Key_Escape,"");settle(150);
    auto observed=[&](int i){return b->lesson().value("inspected").toList().contains(i);};
    auto waveStart=[&](){
        expect(b->example(46),"start echo lesson");
        b->advance(2*SEC);settle(240);
        expect(b->practiceId()==46&&graph->property("showCoverage").toBool(),"lesson opens Wi-Fi view");
    };
    auto changeHeight=[&](QString name){
        auto handle=item(name);
        expect(handle,"height slider "+name);
        if(!handle)return;
        auto at=[&](double f){return handle->mapToScene({handle->width()*f,handle->height()*.5});};
        drag(at(.5),at(.16));settle(120);
        expect(observed(2)&&!observed(3),"low plane only");
        drag(at(.16),at(.86));settle(120);
        expect(observed(3),"high plane");
    };
    waveStart();
    click("coachAction");
    expect(waitUntil(valid)&&read()["id"]==3,"lesson hint opens the actual AP in relief");
    if(valid()){
        expect(!observed(0)&&!observed(1)&&!observed(2)&&!observed(3),"no auto completion");
        click("surfacePulse");settle(150);
        expect(observed(0)&&!observed(1),"pulse alone");
        click("surfacePulse");click("surfacePaths");settle(150);
        expect(observed(1)&&!observed(2),"view a reflected path");
        click("hideRoomPaths");click("surfaceSlice");settle(110);
        changeHeight("surfaceHeight");
        key(Qt::Key_Escape,"");settle(160);
        expect(b->grade().size()==5&&!b->grade().contains(false),"complete hardware investigation");
    }
    waveStart();
    click("lessonEcho");settle(140);
    expect(item("echoPulse")&&!observed(0)&&!observed(1),"open echo chart with no credit");
    if(item("echoPulse")){
        click("echoPulse");settle(90);
        expect(observed(0)&&!observed(2),"emit a pulse on the chart");
        click("echoPaths");settle(110);
        expect(observed(1),"display actual delayed copies");
        changeHeight("echoHeight");
        key(Qt::Key_Escape,"");settle(130);
        expect(!item("echoPulse")&&!b->grade().contains(false),"complete accessible chart investigation");
    }
}
