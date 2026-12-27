// The complete wireless lab, from gallery to live settings and recovery.
// Input is restricted to this test window on the dedicated display.
if(QCoreApplication::arguments().contains("--air-check")){
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto graph=w->property("board").value<QObject*>();
    if(!graph)return 7;
    auto sample=[&](){
        auto r=graph->property("reading");
        return r.metaType()==QMetaType::fromType<QJSValue>()?r.value<QJSValue>().toVariant().toMap():r.toMap();
    };
    auto number=[&](QString key){return sample().value(key).toDouble();};
    auto current=[&](int id){return b->info(id).value("radio").toMap();};
    auto value=[&](QString label,const char* key){auto e=item(label);return e?e->property(key):QVariant();};
    auto choose=[&](QString label,int index){
        click(label);key(Qt::Key_Home,"");
        for(int i=0;i<index;++i)key(Qt::Key_Down,"");
        key(Qt::Key_Return,"\r");settle(115);
    };
    auto slide=[&](QString label,double target){
        center(label);
        auto slider=item(label);if(!slider)return;
        auto at=[&](double v){return slider->mapToScene({9.+(slider->width()-18.)*(v+5.)/37.,slider->height()*.5});};
        drag(at(slider->property("value").toDouble()),at(target));settle(100);
        expect(qAbs(value(label,"value").toDouble()-target)<.1,
               label+" drag to "+QString::number(target)+" got "+value(label,"value").toString());
    };
    auto ready=[&](){
        for(int i=0;i<65&&!value("field2","ready").toBool();++i)settle(50);
        return value("field2","ready").toBool();
    };
    b->example(-1);settle();
    click("Файл");click("Стартовое окно");click("startGallery");
    click("galleryQuery");type("радиолаб");settle(120);
    expect(item("gallery-26-air"),"wireless lab in gallery");
    click("launchPreset");settle(300);
    expect(b->presetKey()=="26-air"&&prop("modal").isEmpty(),"load lab");
    if(b->presetKey()!="26-air")return 7;
    auto initial=b->snapshot();
    click("sampleStep0");settle(190);
    expect(prop("pane")=="meter"&&graph->property("locked").toBool(),"guide pins a receiver");
    expect(item("signalScope")&&item("airSource")&&item("powerMark4"),"scope and selected station");
    expect(graph->property("receiverId").toInt()==3&&number("id")==2&&number("frequency")==2437,"real laptop and AP");
    expect(qAbs(number("sinr")-8.3)<.1&&flag(sample(),"available"),"partially overlapping channels");
    expect(number("receiver")==3&&!item("clientHint")&&value("radioState","text").toString()=="Есть радиосвязь","radio status and current receiver");
    expect(ready(),"initial field finishes");
    {
        const double originalZoom=graph->property("zoom").toDouble();
        const double distance=number("metres"),power=number("totalLevel");
        expect(qAbs(distance-28.03)<.01&&value("meterBadge","text").toString().startsWith("28 м"),
               "distance to AP2, not the interfering AP4");
        expect(item("mapScale")&&!item("distanceRings"),"scale present, rings opt in");
        click("mapScale");settle();
        expect(item("distanceRings")&&graph->property("rangeOrigin").toInt()==2,
               "rings around the measured station");
        struct View {double zoom;int units;QString label;int step;};
        for(auto view:std::array<View,7>{{
            {.012,1280,"128 м",1000},{.5,40,"4 м",20},{.7,20,"2 м",20},
            {1.,20,"2 м",10},{1.4,10,"1 м",10},{2.,10,"1 м",5},{3.2,5,"50 см",5}}}){
            graph->setProperty("zoom",view.zoom);
            const auto pixels=graph->property("cellPixels").toDouble();
            expect(qAbs(pixels-view.units*view.zoom)<.01&&pixels>=14&&pixels<28,
                   "physical grid step for "+view.label);
            expect(value("mapScale","caption").toString()=="1 клетка = "+view.label&&
                   qAbs(value("mapScale","span").toDouble()-pixels*value("mapScale","cells").toInt())<.01,
                   "scale bar ticks align with "+view.label);
            expect(graph->property("snapUnits").toInt()==std::min(view.units,20)&&
                   value("distanceRings","interval").toInt()==view.step,"snap and rings "+view.label);
        }
        // The last atlas cannot be used as a coverage boundary at a distant zoom.
        graph->setProperty("zoom",.5);
        expect(!value("field2","coversView").toBool()&&!graph->property("radioReady").toBool(),
               "never display a cropped radio map");
        expect(ready()&&value("field2","coversView").toBool()&&graph->property("radioReady").toBool(),
               "zoomed out map fills the whole viewport");
        graph->setProperty("zoom",originalZoom);settle();
        click("Сетка");expect(value("mapScale","caption").toString()=="Масштаб"&&item("distanceRings"),
                              "hidden grid keeps ruler and rings");
        click("Сетка");click("mapScale");settle();
        expect(!item("distanceRings")&&number("metres")==distance&&number("totalLevel")==power&&b->snapshot()==initial,
               "camera and distance overlays do not change RF or topology");
        expect(ready(),"initial field restored");
    }
    const auto url=value("field2","sourceKey");
    click("signalScope");expect(item("scopeCaption"),"QPSK explanation");click("signalScope");
    click("airDouble");expect(value("airPower","value").toDouble()==10,"change by 3 dB");
    click("airHalf");expect(value("airPower","value").toDouble()==7,"halve power");
    auto signal=number("totalLevel");auto floor=number("background");auto ratio=number("sinr");
    slide("airPower",23);
    expect(number("totalLevel")==signal&&number("background")==floor,"interference does not change level or temperature");
    expect(qAbs(number("sinr")-ratio+16.)<.05&&!flag(sample(),"available"),"loss of contact with the same useful level");
    expect(value("radioState","text").toString().endsWith("Помехи"),"identify interference despite strong reception");
    expect(b->snapshot()==initial&&num(current(4),"powerDbm")==7,"no changes during preview");
    expect(item("airReset")&&item("airApply"),"undo preview or apply");
    if(!value("field2","software").toBool())expect(value("field2","sourceKey")==url,"GPU power change reuses geometry");
    click("meterPage1");settle();
    expect(item("fadeChart")&&item("firstZone")&&item("backToAir"),"real paths with preview retained");
    click("fresnelSwitch");expect(!item("firstZone"),"hide zone");click("fresnelSwitch");
    click("backToAir");expect(item("powerMark4")&&value("airPower","value").toDouble()==23,"controller survives review");
    click("airSeparate");
    expect(number("sinr")>40.&&number("background")==floor&&!flag(sample(),"hasInterference"),"separate bands");
    click("airCollide");expect(number("sinr")<0.,"restore interference");
    choose("airChannel",5);
    expect(!flag(sample(),"hasInterference")&&number("airtime")==37,"coordination on the same primary channel");
    click("airReset");expect(b->snapshot()==initial&&!item("airApply")&&qAbs(number("sinr")-ratio)<.01,"discard all");
    choose("airSource",0);expect(item("powerMark2")&&value("airPower","value").toDouble()==15,"own transmitter");
    click("airDouble");
    expect(qAbs(number("totalLevel")-signal-3.)<.001&&number("background")==floor,
           QString("double desired power at %1 dBm, level change %2").arg(number("power")).arg(number("totalLevel")-signal));
    auto initialUp=number("upMargin");click("airHalf");
    expect(qAbs(number("upMargin")-initialUp)<.001,"strong downlink does not boost reply");
    click("airBand1");expect(number("frequency")==5180&&number("wavelength")<6&&number("loss")>10,"5 GHz");
    click("airBand2");expect(number("frequency")==6515&&number("wavelength")<5&&number("loss")>18,"6 GHz");
    expect(ready(),"band redraw finishes");
    choose("airSource",2);expect(item("powerMark3")&&!item("airBand1"),"laptop transmitter");
    double prior=number("upMargin");auto priorSignal=number("totalLevel");
    slide("airPower",-4);
    expect(qAbs(prior-number("upMargin")-19.)<.01&&number("totalLevel")==priorSignal,"independent uplink");
    expect(value("airHalf","text").toString()=="−1 дБ","show actual power step at lower boundary");
    expect(b->snapshot()==initial,"editing multiple devices still a preview");
    click("airApply");settle(180);
    expect(num(current(2),"band")==60&&num(current(3),"powerDbm")==-4&&b->dirty(),"transaction saved");
    b->undo(false);settle(200);expect(initial==b->snapshot()&&!b->dirty(),"single undo restores all devices");
    if(item("startMeter")&&prop("pane")=="meter")click("startMeter");
    if(!item("sampleStep6")){b->openPreset("26-air");settle(180);}
    click("sampleStep6");settle(150);
    expect(number("fresnel")>.7&&sample()["edges"].toList().size()==2&&number("loss")==80,"shadow and exposed edges");
    expect(number("totalLevel")>number("directLevel")+40.&&flag(sample(),"available"),"reception by diffraction");
    expect(item("reflectionChoice")&&item("firstZone"),"choose a route under obstruction");
    click("meterPage2");click("fieldHeat");expect(graph->property("heatMap").toBool(),"heat map");
    click("fieldWaves");click("startMeter");settle();
    click("node2");settle(100);click("channelChart");settle();
    expect(item("channelBest"),"candidate from predicted response");
    if(item("channelBest")){
        click("channelBest");expect(!b->dirty()&&item("savePlan"),"suggested channel is optional");
        click("savePlan");expect(num(current(2),"channel")!=6&&b->dirty(),"chosen channel applied");b->undo(false);settle(150);
    }
    expect(b->openPreset("26-air"),"reload lab");settle(180);
    click("node2");settle(150);click("openAir");settle(150);
    expect(item("powerMark4")&&graph->property("receiverId").toInt()==3,"shortcut from access point");
    click("airDouble");click("startMeter");expect(initial==b->snapshot(),"closing a preview cannot write changes");
    qInfo()<<"Radio lab checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
