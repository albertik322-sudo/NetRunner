// The menu must work through the actual hit areas, not just its QML API.
{
    auto item=[&](const QString& name){return findItem(w->contentItem(),name);};
    auto rightAt=[&](QPointF p){
        mouse(p,QEvent::MouseMove,Qt::NoButton);
        for(auto event:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
            QMouseEvent ev(event,p,p,QPointF(w->mapToGlobal(p.toPoint())),Qt::RightButton,
                event==QEvent::MouseButtonPress?Qt::RightButton:Qt::NoButton,Qt::NoModifier);
            QCoreApplication::sendEvent(w,&ev);
        }
        settle(145);
    };
    auto right=[&](const QString& name){rightAt(center(name));};
    auto esc=[&](){key(Qt::Key_Escape,"");settle(125);};
    auto fits=[&](){
        const auto box=item("quickSurface");
        return box&&QRectF(0,0,w->width(),w->height()).contains(box->mapRectToScene(box->boundingRect()));
    };
    auto clearOf=[&](const QString& name){
        const auto box=item("quickSurface"),other=item(name);
        return box&&other&&!box->mapRectToScene(box->boundingRect()).adjusted(-6,-6,6,6)
            .intersects(other->mapRectToScene(other->boundingRect()));
    };
    auto content=[&](const QString& name){
        const auto label=item(name);
        return label?label->property("text").toString():QString();
    };
    auto compactMenu=[&](){
        const auto box=item("quickSurface"),action=item("quick-config");
        return fits()&&action&&action->mapToItem(box,QPointF()).y()<=64;
    };
    auto currentPort=[&](int n){
        const auto choice=item("portChoice");
        return choice&&choice->property("currentIndex").toInt()==n;
    };
    b->example(-1);settle();
    b->add("pc",-120,0);b->add("switch",95,0);settle(150);reset();
    auto before=b->snapshot();
    right("jack2-Fa0/2");
    expect(fits()&&item("quick-cable")&&!item("quick-peer")&&fullCanvas(),"free jack menu leaves the inspector closed");
    if(!item("quick-cable"))return 7;
    image("jack-free");
    key(Qt::Key_Delete,"");settle(60);
    expect(b->snapshot()==before&&fits(),"menu owns keyboard input without modifying the project");
    click("quick-cable");
    expect(prop("tool")=="cable"&&prop("sourceId")=="2"&&prop("sourcePort")=="Fa0/2","start at the exact free socket");
    right("node1");
    expect(prop("tool")=="select"&&prop("sourceId")=="0"&&!item("quickSurface")&&b->snapshot()==before,"right click cancels an active tool");
    right("jack2-Fa0/1");click("quick-cable");click("node1");settle(195);
    const auto line=b->links().value(0).toMap();
    expect(line["pa"]=="Fa0/1"&&line["pb"]=="eth0","attach through an explicit port");
    if(b->links().isEmpty())return 7;
    const auto cable=line["id"].toString();
    reset();
    right("wire"+cable);
    expect(fits()&&item("quick-a")&&item("quick-b")&&!item("quick-cable"),"wired link offers its two physical ends");
    expect(clearOf("jack2-Fa0/1")&&clearOf("labelBox2")&&clearOf("labelBox1"),
           "cable menu leaves room for the names of both ends");
    image("link-actions");
    click("quick-a");settle(145);reset();
    expect(prop("selected")=="2"&&prop("desiredPort")=="Fa0/1"&&currentPort(0),"cable end opens the corresponding socket");
    right("jack2-Fa0/2");click("quick-config");settle(180);
    expect(prop("desiredPort")=="Fa0/2"&&currentPort(1),"changing jack on the same chassis refreshes its form");
    click("fieldVLAN");key(Qt::Key_A,"a",Qt::ControlModifier);type("37");settle();
    key(Qt::Key_Space," ");settle();
    expect(!item("quickSurface"),"typing a space into an editor never opens preview");
    key(Qt::Key_A,"a",Qt::ControlModifier);type("37");settle();
    b->advance(SEC);settle(210);
    right("wireLed"+cable+"-0");
    expect(fits()&&item("quick-peer")&&!item("quick-cable")&&prop("desiredPort")=="Fa0/2","lamp menu addresses a different port without stealing selection");
    image("jack-busy");esc();
    expect(currentPort(1)&&item("fieldVLAN")&&item("fieldVLAN")->property("text").toString()=="37","Escape keeps unsaved edits");
    click("fieldVLAN");settle(70);
    expect(item("fieldVLAN")&&item("fieldVLAN")->hasActiveFocus(),"field has focus before context menu");
    rightAt(board->mapToScene({90,128}));
    expect(item("quick-note"),"background menu while editing the VLAN");
    esc();
    expect(item("fieldVLAN")&&item("fieldVLAN")->hasActiveFocus()&&content("fieldVLAN")=="37",
           "Escape from background menu preserves typing focus and unsaved data");
    click("Корпус");settle(120);
    right("casePort2-Fa0/2");
    expect(fits()&&item("quick-cable")&&prop("section")=="physical","case uses the same port menu and fits at the right edge");
    image("case-actions");
    click("quick-cable");
    expect(prop("sourcePort")=="Fa0/2"&&prop("tool")=="cable","start at a free socket in the chassis");
    esc();reset();
    click("themeSwitch");settle(250);
    right("jack2-Fa0/1");
    expect(item("quick-peer")&&item("quick-link")&&!item("quick-cable")&&
           board->property("inspectedWire").toString()==cable,"occupied jack traces the same link as the menu");
    image("jack-busy-dark");
    click("quick-peer");settle(170);reset();
    expect(prop("selected")=="1"&&prop("desiredPort")=="eth0","follow cable to peer port");
    const auto saved=b->snapshot();
    mouse(center("node1"),QEvent::MouseMove,Qt::NoButton);settle(60);
    key(Qt::Key_Space," ");settle(175);
    expect(fits()&&item("quickPreview")&&!item("quick-cable"),"Space opens a non-editing device preview");
    image("quick-look");
    key(Qt::Key_Space," ");settle(140);
    expect(!item("quickSurface")&&prop("selected")=="1"&&b->snapshot()==saved,"Space again restores the work area");
    key(Qt::Key_F10,"",Qt::ShiftModifier);settle(150);
    expect(fits()&&item("quick-cli"),"keyboard reaches actions on the selected device");
    key(Qt::Key_Down,"");key(Qt::Key_Return,"\r");settle(165);
    expect(prop("section")=="cli"&&!item("quickSurface")&&b->snapshot()==saved,"arrow and Enter open the terminal without moving the device");
    right("node1");
    expect(compactMenu()&&item("quick-cli")&&!item("quick-ping")&&!item("quick-cable"),"no gap from a previous preview or invalid shortcuts on an unconfigured, occupied PC");
    image("device-actions");esc();
    click("consoleInput");type("hel");settle(55);
    right("node1");click("quick-cli");settle(130);
    expect(item("consoleInput")&&item("consoleInput")->hasActiveFocus()&&content("consoleInput")=="hel",
           "reopening the same terminal keeps the prompt focused and the command intact");
    key(Qt::Key_P,"p");settle(70);
    expect(content("consoleInput")=="help"&&prop("tool")=="select","finish typing instead of starting Ping");
    click("themeSwitch");settle(250);
    b->example(-1);settle();
    b->add("ap",board->width()/2-50,board->height()/2-100);settle(120);reset();
    right("node1");
    expect(compactMenu()&&item("quick-coverage")&&!item("quick-cli"),"AP menu flips at bottom right and offers Wi-Fi actions");
    image("ap-edge");
    click("quick-look");settle(160);
    auto preview=item("quickPreview");
    expect(preview&&preview->property("n").toInt()==1&&content("quickSummary").contains(
        b->info(1)["radio"].toMap()["frequency"].toString()+" МГц"),"real AP frequency and no empty virtual clients");
    image("ap-look");
    clickAt(board->mapToScene({72,120}));settle(130);
    expect(!item("quickSurface")&&fullCanvas(),"outside click dismisses without activating a canvas control");
    rightAt(board->mapToScene({92,140}));
    expect(fits()&&item("quick-note"),"background menu provides actions at the clicked point");
    click("quick-note");settle(160);
    expect(prop("modal")=="note","start a note from the background menu");
    esc();
    right("node1");
    b->example(-1);settle(170);
    expect(!item("quickSurface"),"changing documents closes a menu referencing the old scene");

    // Both ends fit in the reduced viewport. The properties pane used to
    // cover the PC on the right, exposing just the midpoint of the cable.
    const auto rightBorder=board->width()/2;
    b->add("pc",rightBorder-355,0);b->add("pc",rightBorder-75,0);
    settle(150);reset();
    right("jack1-eth0");click("quick-cable");click("node2");settle(215);
    const auto containsNode=[&](int i){
        const auto node=item("node"+QString::number(i));
        return node&&board->boundingRect().contains(node->mapRectToItem(board,node->boundingRect()));
    };
    expect(prop("pane")=="wire"&&containsNode(1)&&containsNode(2)&&zoom()==1.,
           "opening cable details keeps both connected devices visible without zooming");
    image("cable-framed");
    b->example(-1);settle(160);

    // Two physical interfaces, each with its own address and gateway.
    b->add("pc",-112,0);b->add("pc",112,0);
    for(int id:{1,2}){
        expect(b->configure(id,{{"op","power"}})&&b->configure(id,{{"op","module"}})&&
               b->configure(id,{{"op","power"}}),"install a second Ethernet card");
        for(int i:{0,1}){
            const auto base="192.168."+QString::number(10+i)+".";
            expect(b->configure(id,{{"op","host"},{"port","eth"+QString::number(i)},
                   {"ip",base+QString::number(id)},{"prefix",24},{"gateway",base+"254"},{"metric",i?5:40}}),
                   "configure independent Ethernet addresses");
        }
    }
    const int first=b->connectPorts(1,"eth0",2,"eth0","auto");
    const int second=b->connectPorts(1,"eth1",2,"eth1","auto");
    expect(first>0&&second>0,"two parallel cables");
    b->advance(5*SEC);settle(165);reset();
    right("node1");click("quick-look");settle(125);
    expect(content("quickSummary").contains("192.168.11.254"),"preview gateway belongs to the primary IP");
    expect(board->property("inspectedWire").toInt()==first,"preview traces its first port, not the primary adapter");
    key(Qt::Key_Down,"");settle(120);
    expect(board->property("inspectedWire").toInt()==second,"arrow key traces the sibling cable");
    expect(clearOf("node1")&&clearOf("node2")&&clearOf("labelBox1")&&clearOf("labelBox2"),
           "preview opens away from the adjacent PC when there is space");
    image("two-cards");
    key(Qt::Key_Return,"\r");settle(175);reset();
    const auto adapter=[&](int i){
        const auto choice=item("adapterChoice");
        return choice&&choice->property("currentIndex").toInt()==i&&content("fieldIPv4")=="192.168."+QString::number(10+i)+".1";
    };
    expect(adapter(1),"select a non-primary row by keyboard from the preview");
    click("adapterChoice");settle(110);key(Qt::Key_Home,"");key(Qt::Key_Return,"\r");settle(175);
    expect(adapter(0),"choose the first card from the combobox");
    right("jack1-eth1");click("quick-config");settle(185);
    expect(adapter(1),"switch the same form to the second port from the canvas");
    right("jack1-eth1");
    expect(item("quick-copy")&&item("quick-ping")&&board->property("inspectedWire").toInt()==second,
           "occupied card uses the exact address and cable");
    click("quick-ping");
    expect(prop("tool")=="probe"&&prop("sourcePort")=="eth1","start a probe from the second card");
    right("node2");
    expect(prop("tool")=="select"&&!item("quickSurface"),"cancel a probe with the secondary button");
    right("jack1-eth1");click("quick-ping");
    mouse(center("jack2-eth0"),QEvent::MouseMove,Qt::NoButton);settle(275);
    expect(content("tipLocalPort")=="eth0","probe hover identifies the selected adapter");
    click("jack2-eth0");settle(155);
    expect(prop("probeOutlet")=="eth1"&&prop("probeInlet")=="eth0"&&
           b->probeStatus()["ip"]=="192.168.10.2"&&b->probeStatus()["sourceIp"]=="192.168.11.1",
           "explicit target socket overrides the automatically preferred card");
    esc();reset();
    right("wire"+QString::number(second));click("quick-traffic");settle(180);
    expect(w->property("simulation").toBool()&&prop("filterWire").toInt()==second,"filter the traffic log to one of two parallel lines");
    click("Реальное время");settle(160);
    b->example(-1);settle();
    b->add("router",0,0);settle(120);reset();
    right("jack1-Gi0/0");
    expect(item("quick-cable")&&content("quickSubtitle").contains("выключен"),"administratively disabled port still accepts a physical cable");
    image("router-off");esc();
    b->example(-1);settle();
    b->add("pc",-115,0);b->add("pc",115,0);
    expect(b->configure(1,{{"op","ipv6"},{"action","interface"},{"mode",2},{"index",0},
                    {"ip","2001:db8:31::1"},{"prefix",64}}),"enable IPv6 on a single port");
    b->connectPorts(1,"eth0",2,"eth0","auto");b->advance(6*SEC);settle(135);reset();
    right("jack1-eth0");
    expect(item("quick-ping")&&item("quick-copy6")&&!item("quick-copy"),"IPv6-only port offers its own address");
    esc();
    // A long cable is easy to follow in one direction. Check the way back,
    // including the original framing and the exact port on the near end.
    b->example(-1);settle();
    b->add("switch",0,0);b->add("pc",1750,0);
    const auto longLink=b->connectPorts(1,"Fa0/4",2,"eth0","auto");
    settle(190);reset();
    click("jack1-Fa0/4");settle(170);reset();
    const auto previous=pan();
    right("jack1-Fa0/4");click("quick-peer");settle(300);
    expect(item("backToSocket")&&prop("selected")=="2"&&
           board->contains(board->mapFromScene(center("node2"))),"reveal an offscreen endpoint and offer the way back");
    image("other-end");
    if(item("backToSocket"))click("backToSocket");
    settle(155);
    expect(!item("backToSocket")&&prop("selected")=="1"&&currentPort(3)&&close(previous,pan()),
           "return to the origin port without camera drift");
    expect(b->configure(longLink,{{"op","line"},{"enabled",false}}),"unplug the line manually");
    settle(170);reset();
    right("jack1-Fa0/4");
    expect(content("quickSubtitle")=="Линия отключена"&&item("quick-peer")&&!item("quick-cable"),
           "a disabled link still occupies the jack");
    esc();
    expect(b->example(1),"start from an exercise");settle(150);
    const int lesson=b->practiceId();
    expect(prop("pane")=="lab"&&lesson>0,"exercise pane is open");
    if(b->devices().isEmpty())b->add("pc",0,0);
    settle(150);
    const auto task=b->snapshot();
    right("node"+b->devices().first().toMap()["id"].toString());click("quick-look");settle(140);
    expect(item("quickPreview")&&prop("pane")=="lab"&&b->practiceId()==lesson&&task==b->snapshot(),
           "reading a preview keeps the current exercise");
    image("lesson-look");esc();
    b->benchmarkNetwork(96);settle(155);reset();
    board->setProperty("zoom",.31);settle(140);
    expect(board->property("sparse").toBool(),"large topology uses the overview renderer");
    rightAt(board->mapToScene(pan()));
    expect(fits()&&item("quick-table")&&!item("quick-note"),"overview hit resolves the underlying switch");
    esc();
    board->forceActiveFocus();
    mouse(board->mapToScene(pan()+QPointF(1,1)),QEvent::MouseMove,Qt::NoButton);
    key(Qt::Key_Space," ");settle(155);
    expect(item("quickPreview")&&item("quickPreview")->property("n").toInt()>=8,"preview a marker in the overview");
    esc();
    b->example(-1);settle(140);
}
