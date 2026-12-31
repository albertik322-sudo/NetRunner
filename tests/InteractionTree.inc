// Run only with QA resources on the designated secondary screen.
if(QCoreApplication::arguments().contains("--tree-check")){
    if(!allowedDisplay)return 8;
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto frame=[&](QString label){
        if(!QCoreApplication::arguments().contains("--tree-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/netcat");
        expect(w->grabWindow().save(".work/netcat/pvst-"+label+QString::number(w->width())+".png"),"capture "+label);
    };
    expect(b->openPreset("33-pvst"),"load independent spanning trees");
    b->advance(6*SEC);b->play(false,1);settle(300);
    click("node7");settle(220);click("switchingTab");settle(220);click("switchPage1");settle(220);
    expect(item("stpPriority")&&item("perVlanTree")&&item("treeVlan"),"switching panel");
    if(!item("treeVlan")){frame("missing");return 7;}
    auto choose=[&](QString name,int index){
        // Wait for the popup to highlight the requested row before Return.
        // Selecting a VLAN queues a priority refresh via Qt.callLater.
        auto waitChoice=[&](auto ready){
            for(int step=0;step<=30;++step){
                if(auto p=item(name);p&&ready(p))return true;
                if(step<30)settle(16);
            }
            return false;
        };
        click(name);
        bool ready=waitChoice([](auto p){return p->property("highlightedIndex").toInt()>=0;});
        for(int row=0;ready&&row<=index;++row){
            key(row?Qt::Key_Down:Qt::Key_Home,"");
            ready=waitChoice([&](auto p){return p->property("highlightedIndex").toInt()==row;});
        }
        key(ready?Qt::Key_Return:Qt::Key_Escape,ready?"\r":"");settle(30);
        expect(ready&&waitChoice([&](auto p){
            return p->property("highlightedIndex").toInt()==-1&&p->property("currentIndex").toInt()==index;
        }),name+" choice "+QString::number(index));
    };
    auto role=[&](){auto p=item("treeRole");return p?p->property("text").toString():QString();};
    choose("treeVlan",2);center("treeRole");settle(140);
    expect(role().contains("VLAN 10")&&role().contains("Gi0/1"),"office root port");frame("office");
    choose("treeVlan",3);
    expect(role().contains("VLAN 20")&&role().contains("Gi0/2"),"guest root port");
    choose("treeVlan",2);choose("stpPriority",1);
    b->changed();settle(85);
    expect(item("treeVlan")&&item("treeVlan")->property("currentIndex").toInt()==2&&
           item("stpPriority")&&item("stpPriority")->property("currentIndex").toInt()==1,
           "VLAN and pending priority survive an unrelated update");
    click("applyTree");b->advance(6*SEC);settle(240);
    auto info=b->treeInfo(7,10);
    expect(num(info,"priority")==0&&flag(info,"isRoot")&&flag(info,"custom"),"apply independent priority");
    expect(str(b->treeInfo(7,20),"path")=="Gi0/2","untouched VLAN 20");
    if(!item("treeVlan")){frame("missing");return 7;}
    choose("treeVlan",2);choose("stpPriority",0);
    click("applyTree");b->advance(6*SEC);settle(240);
    expect(!flag(b->treeInfo(7,10),"custom")&&str(b->treeInfo(7,10),"path")=="Gi0/1","inherit default priority");
    expect(fits()&&w->screen()==startingScreen,"dedicated display maintained");
    qInfo()<<"tree checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
