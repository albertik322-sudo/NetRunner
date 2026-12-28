// DNS roles, delegation and cache in the real inspector.
if(QCoreApplication::arguments().contains("--dns-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(380);};
    auto shot=[&](QString name){
        if(!QCoreApplication::arguments().contains("--dns-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/netcat");
        expect(w->grabWindow().save(".work/netcat/dns-"+name+QString::number(w->width())+".png"),"capture "+name);
    };
    show("dnsRoots");
    b->advance(7*SEC);settle(130);shot("resolver");
    expect(b->presetKey()=="39-zones"&&item("dnsRole")&&!item("dnsZone")&&
           item("fieldКорневые серверы")&&item("dnsShortNames"),"recursive server controls");
    if(!item("dnsShortNames"))return 7;
    auto steps=[&](){return b->info(2)["dnsStats"].toMap()["trace"].toStringList();};
    auto ask=[&](){b->execute(1,"nslookup portal.office.test");b->advance(SEC);settle(280);};
    ask();
    expect(b->output(1).contains("192.0.2.16")&&steps().size()==7,"resolution completed");
    expect(item("dnsClear")&&item("dnsStep4"),"path in inspector");
    if(!item("dnsClear")){shot("error");return 7;}
    center("dnsClear");settle(170);shot("path");
    ask();expect(steps().size()==1&&steps().first().startsWith("Кэш"),"cached");
    click("dnsClear");settle(200);expect(steps().empty(),"flush resolver");
    click("dnsShortNames");click("saveService");settle(270);
    expect(!flag(b->info(2)["services"].toMap(),"dnsMinimise"),"toggle QNAME minimisation");
    ask();expect(steps().join(" ").count("portal.office.test")==4,"full name on every server");
    show("dnsZone");
    expect(item("dnsZone")&&!item("dnsShortNames")&&item("fieldДомен зоны"),"view authority");
    if(!item("dnsZone"))return 7;
    center("dnsZone");settle(120);shot("zone");
    click("dnsRole");settle(160);key(Qt::Key_Home,"");key(Qt::Key_Return,"\r");settle(190);
    expect(item("dnsZone")&&!item("fieldДомен зоны")&&!item("fieldКорневые серверы"),"switch to flat mode");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"dns checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
