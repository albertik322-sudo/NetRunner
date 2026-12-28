// Window-local events only. Exercises both opt-in examples and solutions
// entered without ever choosing the prescribed walkthrough.
if(QCoreApplication::arguments().contains("--choices-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto content=[&](QString name,const char* key="text"){auto obj=item(name);return obj?obj->property(key).toString():QString();};
    auto value=[&](QString name,QString text){
        click(name);key(Qt::Key_A,"",Qt::ControlModifier);type(text);
        expect(content(name)==text,"entered "+name+" "+text);
    };
    auto start=[&](int n){
        expect(b->example(n),QString("start %1").arg(n));settle(180);
        expect(item("whyStep")&&prop("pane")=="lab","example link available");
    };
    auto snap=[&](QString name){
        if(!QCoreApplication::arguments().contains("--choices-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/choices");
        expect(w->grabWindow().save(".work/choices/"+name+QString::number(w->width())+".png"),"capture "+name);
    };
    auto hover=[&](QString key,QString fragment,QString name){
        mouse(QPointF(25,2),QEvent::MouseMove,Qt::NoButton);settle();
        auto before=b->snapshot();
        mouse(center(key),QEvent::MouseMove,Qt::NoButton);settle(585);
        expect(content(key,"help").contains(fragment),"context "+fragment+" in "+content(key,"help"));
        auto tip=item("tipBubble");
        expect(tip&&tip->property("showing").toBool(),"hover over "+key);
        if(tip){
            auto rect=tip->mapRectToScene(tip->boundingRect());
            expect(w->contentItem()->boundingRect().contains(rect),"bubble fits");
            expect(!rect.contains(center(key)),"bubble does not intercept its owner");
        }
        snap(name);
        mouse(QPointF(25,2),QEvent::MouseMove,Qt::NoButton);settle(100);
        expect(!item("tipBubble")&&before==b->snapshot()&&b->lesson()["used"].toList().isEmpty(),"hover is free and read-only");
    };
    auto host=[&](int n,QString address,int prefix,QString gateway="",QString dns=""){
        expect(b->configure(n,{{"op","host"},{"ip",address},{"prefix",prefix},{"gateway",gateway},{"dns",dns}}),"set "+address);
    };
    auto finish=[&](){
        if(item("backToLesson"))click("backToLesson");
        click("Проверить решение");settle(210);
        expect(prop("modal")=="success"&&item("successStay")&&num(b->bestResult(),"stars")==3,"custom work earns full stars");
        if(item("successStay"))click("successStay");
    };
    auto statusOk=[&](){
        auto t=w->property("study").value<QObject*>();
        auto data=t?t->property("feedback"):QVariant{};
        return flag(data.canConvert<QJSValue>()?data.value<QJSValue>().toVariant().toMap():data.toMap(),"ok");
    };
    start(2);
    hover("whyStep","192.168.1.10","start");
    click("coachAction");value("fieldIPv4","172.21.15.17");value("fieldПрефикс","23");
    hover("formExampleTip","192.168.1.10","draft");
    click("formExampleTip");expect(item("formPinnedTip")&&content("fieldIPv4")=="172.21.15.17","pin preserves draft");
    click("formExampleTip");click("Применить");settle(220);
    expect(statusOk(),"first custom address accepted");click("deviceNext");
    if(QCoreApplication::arguments().contains("--choices-images"))settle(3560);
    hover("whyStep","172.21.14.","second");click("coachAction");
    click("fillExample");expect(content("fieldПрефикс")=="23"&&content("fieldIPv4").startsWith("172.21.14.")&&str(b->info(2),"ip").isEmpty(),"peer-specific proposal unapplied");
    value("fieldIPv4","172.21.15.17");click("Применить");settle(175);
    expect(!statusOk()&&content("savedStudyStatus").contains("занят"),"conflict diagnosed");
    value("fieldIPv4","172.21.14.250");click("Применить");settle(225);
    expect(statusOk(),"neighbors across an octet boundary");finish();
    start(25);host(2,"10.0.4.31",26);host(1,"10.0.4.10",26);settle(220);finish();
    start(4);
    b->execute(3,"en\nconf t\nint fa0/1\nswitchport access vlan 113\nend");settle(155);
    click("coachNext");click("coachNext");
    hover("whyStep","113","vlan");click("coachAction");click("fillExample");click("Применить");settle(240);
    expect(statusOk(),"new VLAN applied to the other port");finish();
    start(29);
    host(3,"172.18.6.94",27);host(1,"172.18.6.93",27);settle(145);
    hover("whyStep","172.18.6.","dhcp");
    click("coachAction");click("fillExample");click("saveService");b->advance(5*SEC);settle(330);
    expect(statusOk()&&num(b->info(3)["services"].toMap(),"prefix")==27,"pool fitted to custom server");
    click("deviceNext");click("coachAction");click("fillExample");click("requestLease");b->advance(SEC);settle(260);
    expect(!statusOk()&&!item("requestLease")&&item("addressCheck")&&content("savedStudyStatus").contains("ARP"),"pending ARP validation");
    snap("address-check");
    b->play(false,1);settle(140);
    expect(content("requestLease")=="Продолжить проверку","resume address validation on pause");
    click("requestLease");expect(b->running(),"simulation proceeds without a new DHCP exchange");
    waitLease(1);expect(statusOk(),"lease from actual server accepted");finish();
    start(6);click("coachAction");click("fillExample");click("requestLease");b->advance(SEC);settle(190);
    expect(!statusOk()&&!flag(b->info(1),"bound"),"lease pending when student continues");
    click("deviceNext");waitLease(1);
    auto meter=w->property("learning").value<QObject*>();
    expect(meter&&meter->property("done").toInt()==1,"pending lease earns credit on a different step");
    start(7);host(2,"172.22.17.14",28);host(1,"172.22.17.11",28,"","172.22.17.14");settle(140);
    click("coachNext");click("coachAction");
    hover("formExampleTip","172.22.17.14","domain");
    click("fillExample");value("dnsZone","A own.test 172.22.17.14");click("saveService");settle(230);
    expect(statusOk(),"new record accepted");click("deviceNext");click("coachAction");
    expect(content("consoleInput")=="nslookup own.test","uses the student's name");finish();
    start(8);expect(b->configure(2,{{"op","services"},{"http",true},{"page","Site"},{"dnsOn",true},{"zone","A new.test 192.168.20.10"}}),"allow custom name");
    settle(220);click("coachNext");click("coachAction");
    expect(content("webUrl")=="new.test","chosen site in browser");click("openWebsite");b->advance(2*SEC);settle(310);
    expect(statusOk(),"new site accepted");finish();
    start(9);host(2,"192.168.72.33",27);
    settle(130);hover("whyStep","192.168.72.32","route");
    click("whyStep");expect(item("stepTip")&&b->lesson()["used"].toList().empty(),"pinning a sample costs no points");snap("pinned");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"choices checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
