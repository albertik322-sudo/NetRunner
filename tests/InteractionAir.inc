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
    expect(qAbs(number("sinr")-8.19)<.05&&flag(sample(),"available"),"partially overlapping channels");
    expect(number("receiver")==3&&!item("clientHint")&&value("radioState","text").toString()=="Есть радиосвязь","radio status and current receiver");
    expect(ready(),"initial field finishes");
    {
        click("fieldWaves");settle();click("fieldRelief");settle(300);
        auto scene=item("waveSurface");
        expect(scene&&graph->property("relief").toBool(),"field relief opens from waves");
        if(scene){
            const auto pitch=scene->property("pitch").toReal();
            const auto yaw=scene->property("yaw").toReal();
            auto at=scene->mapToScene({scene->width()*.5,scene->height()*.5});
            drag(at,at+QPointF(50,35));settle();
            expect(scene->property("pitch").toReal()!=pitch&&scene->property("yaw").toReal()!=yaw,"turn projected field");
            click("surfacePause");settle();
            expect(scene->property("hold").toBool(),"pause the surface without modifying the simulation");
            click("surfaceReset");settle();
            expect(scene->property("pitch").toReal()==pitch&&scene->property("yaw").toReal()==yaw,"restore viewpoint");
            click("surfaceScale");settle(120);
            for(int i=0;i<80&&!scene->property("ready").toBool();++i)settle(90);
            expect(scene->property("ready").toBool()&&graph->property("naturalScale").toBool(),
                   "physical field patch loaded");
            expect(qAbs(scene->property("waveCm").toDouble()-12.3025)<.004,
                   "actual wavelength in centimetres");
            // A submillimetre shift of a reflector affects the carrier phase.
            const auto baseKey=value("field2","sourceKey").toString();
            const auto originalWall=graph->property("editedWall");
            auto panel=b->walls().value(0).toMap();
            panel["x"]=panel.value("x").toDouble()+.002;
            graph->setProperty("editedWall",panel);
            expect(!baseKey.isEmpty()&&baseKey!=value("field2","sourceKey").toString(),
                   "close-up retains fractional wall positions");
            graph->setProperty("editedWall",originalWall);
            expect(value("field2","sourceKey").toString()==baseKey,"restore the original field");
            click("surfaceReflections");settle();
            expect(!graph->property("showEchoes").toBool()&&qAbs(number("sinr")-8.19)<.05,
                   "hiding reflected waves leaves the radio calculation unchanged");
            click("surfaceReflections");settle();
            key(Qt::Key_Escape,"");settle();
            expect(!item("waveSurface")&&prop("pane")=="meter"&&!graph->property("naturalScale").toBool(),
                   "return to meter with Esc");
        }
        expect(qAbs(number("sinr")-8.19)<.05&&graph->property("receiverId").toInt()==3,"relief preserves measurement");
        click("openAir");settle(180);
    }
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
    {
        const auto before=number("metres"),power=number("totalLevel");
        expect(item("meterStorey")&&number("rxStorey")==1&&number("slabs")==0,"follow laptop floor by default");
        choose("meterStorey",2);
        expect(number("txStorey")==1&&number("rxStorey")==2&&number("slabs")==1&&number("rise")==3,
               "second floor crosses one slab");
        expect(qAbs(number("metres")-std::hypot(before,3.))<.001&&number("slabLoss")>0&&number("totalLevel")<power,
               "vertical separation affects the actual trace");
        expect(ready()&&b->snapshot()==initial,"changing the measurement floor never moves the devices");
        choose("meterStorey",0);
        expect(number("rxStorey")==1&&!number("slabs")&&number("totalLevel")==power&&b->snapshot()==initial,
               "automatic floor restores the original measurement and preserves the preview");
    }
    click("fresnelSwitch");expect(!item("firstZone"),"hide zone");click("fresnelSwitch");
    {
        const auto before=value("field2","sourceKey");
        const auto position=[&]{return graph->property("pulseMetres").toDouble();};
        const auto direct=number("metres");
        click("pulseMode");settle(160);
        expect(graph->property("pulseActive").toBool()&&item("pulseScrub")&&!item("firstZone")&&ready(),
               "timing atlas in paths view");
        const auto timed=value("field2","sourceKey");
        expect(timed!=before,"timing layer separate from normal coverage");
        click("pulseFromStart");settle(100);
        expect(position()==0&&value("pulseArrival","text").toString()=="Сигнал в пути","rewind pulse");
        click("pulseNext");
        expect(qAbs(position()-direct)<1.e-6&&value("pulseArrival","text").toString()=="Прямой луч"&&
               value("pulseTime","text").toString().startsWith("93,"),"direct arrival at 28 metres");
        click("pulseNext");
        expect(position()>direct&&value("pulseArrival","text").toString().startsWith("Отражение"),
               "next path arrives later");
        click("pulsePrev");expect(qAbs(position()-direct)<1.e-6,"previous arrival");
        click("pulseFromStart");click("pulsePlay");settle(220);click("pulsePlay");
        const auto paused=position();settle(150);
        expect(paused>0&&paused<direct&&position()==paused,"pause holds the displayed travel distance");
        if(auto scrub=item("pulseScrub")){
            center("pulseScrub");
            auto at=[&](double v){return scrub->mapToScene({9.+(scrub->width()-18.)*v,scrub->height()*.5});};
            drag(at(paused/scrub->property("to").toDouble()),at(.64));
            expect(qAbs(position()/scrub->property("to").toDouble()-.64)<.02,"scrub impulse");
            const auto time=position();
            key(Qt::Key_Right,"");settle(50);
            expect(position()>time,"step through time with keyboard");
        }
        expect(value("field2","sourceKey")==timed&&ready()&&b->snapshot()==initial,
               "scrubbing never retraces the field or changes any station");
        if(QCoreApplication::arguments().contains("--air-images")&&allowedDisplay&&
           w->screen()==startingScreen&&startingScreen->availableGeometry().contains(w->geometry())){
            QDir().mkpath(".work/netcat");
            expect(w->grabWindow().save(".work/netcat/pulse-"+QString::number(w->width())+".png"),"capture timed field");
        }
        click("pulseMode");settle(120);
        expect(!graph->property("pulseActive").toBool()&&item("firstZone")&&ready()&&
               value("field2","sourceKey")==before,"restore the live field");
    }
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
    const auto original24=b->snapshot();
    click("node2");settle(160);click("wifiMode");settle(120);
    expect(item("radioMixed24")&&!value("radioMixed24","checked").toBool(),"2.4 GHz mixed mode is opt-in");
    if(item("radioMixed24")){
        click("radioMixed24");
        b->advance(SEC);QMetaObject::invokeMethod(b,"changed");settle(220);
        expect(value("radioMixed24","checked").toBool()&&b->snapshot()==original24,"live radio refresh preserves unapplied option");
        click("saveWireless");settle(190);
        expect(flag(current(2),"mixed24")&&!flag(current(4),"mixed24")&&b->dirty(),"mixed mode affects only the selected AP");
        b->undo(false);settle(180);
        expect(b->snapshot()==original24&&!flag(current(2),"mixed24"),"undo restores OFDM and original document");
    }
    expect(b->openPreset("26-air"),"reset AP pane");settle(180);
    click("node2");settle(150);click("openAir");settle(150);
    expect(item("powerMark4")&&graph->property("receiverId").toInt()==3,"shortcut from access point");
    click("airDouble");click("startMeter");expect(initial==b->snapshot(),"closing a preview cannot write changes");
    expect(b->openPreset("28-hidden"),"hidden station experiment");b->advance(SEC);settle(160);
    click("node1");settle(155);
    expect(item("hiddenStations")&&item("radioTrials"),"hear AP but not each other");
    click("hiddenStations");settle(100);
    expect(item("radioRtsTotals"),"show actual AP totals");
    click("radioTrials");settle(105);
    click("runRadioTrials");settle(115);
    expect(item("radioTrialResults")&&!b->dirty(),"independent comparison, working file untouched");
    choose("radioBytes",0);
    expect(!item("radioTrialResults"),"do not display stale comparison");
    click("runRadioTrials");expect(item("radioTrialResults"),"repeat with short frames");
    click("Снять выделение");settle(120);click("sampleStep2");settle(120);
    expect(prop("section")=="radio"&&prop("selected").toInt()==2,"jump to left client");
    click("wifiMode");click("radioRts");
    expect(!item("radioMixed24"),"no 802.11b option on a 5 GHz client");
    expect(value("radioRtsBytes","text")=="512","initial threshold");
    click("saveWireless");settle(120);
    expect(num(current(2),"rtsThreshold")==512&&num(current(2),"aid")>0,"change MAC without a new association");
    if(!allowedDisplay)return 8;
    auto frame=[&](QString label){
        if(!QCoreApplication::arguments().contains("--air-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/netcat");
        expect(w->grabWindow().save(".work/netcat/ob-"+label+QString::number(w->width())+".png"),"capture "+label);
    };
    expect(b->openPreset("42-cells"),"two BSS experiment");b->advance(SEC);settle(230);
    auto both=b->snapshot();frame("plan");click("sampleStep0");settle(180);
    expect(item("sharedSpectrum")&&prop("section")=="radio"&&prop("selected").toInt()==1,"other stations");
    if(item("sharedSpectrum")){
        click("sharedSpectrum");settle(140);
        expect(item("overlapCounts")&&value("sharedChannel","currentText").toString()=="149","compare channel ready");
        click("sharedRun");settle(120);
        expect(item("sharedResults")&&value("sharedCountcurrent","text").toString().contains("127 / 128")&&
            value("sharedCounttrial","text").toString().contains("128 / 128"),"compare received packets on a copy");
        if(item("sharedUse")){center("sharedUse");settle(180);frame("lab");}
        choose("sharedDirection",1);
        expect(!item("sharedResults"),"do not display stale direction");
        click("sharedRun");settle(150);
        expect(item("sharedUse")&&b->snapshot()==both&&!b->dirty(),"compare downlink");
        if(item("sharedUse")){
            center("sharedUse");settle(180);frame("down");
            click("sharedUse");settle(200);
            expect(b->snapshot()==both&&!b->dirty()&&num(current(1),"channel")==36,"preview is read only");
            click("saveWireless");settle(120);b->advance(SEC);settle(150);
            expect(b->dirty()&&num(current(1),"channel")==149&&num(current(7),"channel")==36&&
                !flag(current(1),"sharedAir"),"retune selected AP only");
            b->undo(false);b->advance(SEC);settle(180);
            expect(b->snapshot()==both&&!b->dirty()&&flag(current(1),"sharedAir"),"undo including mutual interference");
        }
    }
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"Radio lab checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
