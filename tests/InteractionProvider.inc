// QA only. Drive the inspector with real pointer and keyboard events.
if(QCoreApplication::arguments().contains("--lease-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto action=[&](QString label){return item(label)!=nullptr;};
    auto frame=[&](QString label){
        if(!QCoreApplication::arguments().contains("--lease-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/netcat");
        expect(w->grabWindow().save(".work/netcat/provider-"+label+QString::number(w->width())+".png"),"capture "+label);
    };
    auto wan=[&]{return b->info(2)["ports"].toList().value(1).toMap();};
    auto step=[&](int i){
        QMetaObject::invokeMethod(w,"toSample");settle(300);
        click("sampleStep"+QString::number(i));settle(430);
    };
    auto text=[&](QString field){return item(field)?item(field)->property("text").toString():QString();};
    auto fill=[&](QString field,QString value){click(field);key(Qt::Key_A,"",Qt::ControlModifier);type(value);settle(110);};
    expect(b->openPreset("49-provider"),"provider gallery");
    b->advance(42*SEC);b->play(false,1);settle(320);
    auto doc=b->snapshot();
    step(0);
    expect(prop("desiredPort")=="Gi0/1"&&action("wanMethod")&&action("wanRenew")&&action("leaseTimes"),"provider port");
    if(!action("leaseTimes"))return 7;
    click("leaseTimes");settle(180);
    expect(action("releaseLease")&&!action("fieldIPv4")&&str(wan(),"dhcpRoutes").contains("/24"),"two routes, no static settings");
    frame("lease");
    auto first=wan()["leaseExpiry"].toDouble();
    click("wanRenew");b->advance(SEC);settle(230);
    expect(wan()["leaseExpiry"].toDouble()>first&&flag(wan(),"bound"),"unicast renewal from inspector");
    click("releaseLease");b->advance(SEC);settle(230);
    expect(!flag(wan(),"bound")&&!action("leaseTimes")&&action("wanRenew"),"release clears timers");
    click("wanRenew");b->advance(2*SEC);settle(175);
    expect(num(wan(),"dhcpStage")==3&&!action("wanRenew"),"probes before use");frame("probes");
    b->advance(6*SEC);settle(280);
    expect(flag(wan(),"bound")&&action("wanRenew")&&b->snapshot()==doc,"non-persistent WAN lease");
    click("wanMethod");settle(150);
    expect(action("fieldIPv4")&&text("fieldIPv4").isEmpty()&&!action("wanRenew"),"manual does not copy transient address");
    if(!action("fieldIPv4"))return 7;
    fill("fieldIPv4","192.0.2.77");click("Применить");b->advance(SEC);settle(230);
    expect(!flag(wan(),"dhcp")&&str(wan(),"ip")=="192.0.2.77","static address");
    click("wanMethod");settle(170);
    expect(action("fieldДистанция маршрута DHCP"),"DHCP distance visible on external NAT port");
    if(!action("fieldДистанция маршрута DHCP"))return 7;
    fill("fieldДистанция маршрута DHCP","15");click("Применить");b->advance(8*SEC);settle(370);
    expect(flag(wan(),"bound")&&num(wan(),"leaseDistance")==15&&str(b->info(2),"table").contains("[15/0]"),"apply DHCP with custom distance");
    // Toggling between ports must not leak the outgoing edit buffer.
    click("portChoice");settle(100);key(Qt::Key_Home,"");key(Qt::Key_Return,"\r");settle(230);
    expect(text("fieldIPv4")=="10.49.0.1"&&!action("wanRenew"),"private port retains fixed address");
    step(8);
    expect(action("editPool")&&prop("protocolPage")=="dhcp","open pool on provider");
    if(!action("editPool"))return 7;
    click("editPool");settle(240);
    auto field=QString("dhcpRoutes");
    expect(action(field)&&text(field).contains("192.0.2.9")&&!action("dhcpDefault"),"manual routes populated");
    if(!action(field))return 7;
    fill(field,"198.51.100.0/24 192.0.2.9");
    expect(action("dhcpDefault"),"offer default with classless table");
    frame("specific");click("savePool");settle(240);
    expect(str(b->dhcpInfo(4),"dhcpRoutes")=="198.51.100.0/24 192.0.2.9","save single route");
    step(5);click("wanRenew");b->advance(SEC);settle(200);
    expect(str(wan(),"gateway").isEmpty()&&!str(b->info(2),"table").contains("0.0.0.0/0 "),"ACK replaces default");
    step(8);click("editPool");settle(220);
    expect(action("dhcpDefault"),"reopen single route");
    if(!action("dhcpDefault"))return 7;
    click("dhcpDefault");settle(220);
    expect(text(field)=="0.0.0.0/0 192.0.2.1\n198.51.100.0/24 192.0.2.9"&&!action("dhcpDefault"),"restore default without duplicate");
    frame("pool");click("savePool");settle(240);
    step(5);click("wanRenew");b->advance(SEC);settle(175);
    expect(str(wan(),"gateway")=="192.0.2.1","renew both routes");
    for(int i:{3,4}){
        step(i);b->advance(2*SEC);settle(185);
        expect(str(b->webStatus(1),"status")=="200"&&b->webPage(1).contains(i==3?"витрина":"склад",Qt::CaseInsensitive),"provider web request");
    }
    // A selector left on the outside network after renumbering. Show the
    // suggestion only for an unambiguous single-port change. A deliberate
    // routed source, or a more complex ACL, must never be silently replaced.
    auto copy=doc;auto parts=copy["devices"].toList();
    for(auto& raw:parts){
        auto row=raw.toMap();
        if(num(row,"id")!=2)continue;
        auto config=str(row,"config");
        config.replace("permit 10.49.0.0 0.0.0.255","permit 192.0.2.0 0.0.0.255");
        row["config"]=config;raw=row;
    }
    copy["devices"]=parts;
    expect(b->load(copy),"open stale PAT selector");b->advance(42*SEC);settle(300);
    Map issue;
    for(auto row:b->diagnose())if(str(row.toMap(),"title").startsWith("PAT "))issue=row.toMap();
    expect(str(issue,"protocol")=="nat"&&num(issue,"id")==2,"advice leads to PAT");
    if(issue.empty())return 7;
    QMetaObject::invokeMethod(w,"gotoIssue",Q_ARG(QVariant,issue));settle(400);
    expect(action("usePatNetwork")&&text("usePatNetwork").contains("10.49.0.0/24"),"show exact proposed selector");
    if(!action("usePatNetwork"))return 7;
    frame("network");click("usePatNetwork");settle(260);
    expect(!action("usePatNetwork")&&!action("recheckProblem")&&b->dirty(),"replace only on request and remove stale advice");
    expect(b->probe(1,7),"warehouse through corrected PAT");b->advance(SEC);
    expect(num(b->probeStatus(),"received")==1,"return path through PAT");
    qInfo()<<"DHCP provider checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
