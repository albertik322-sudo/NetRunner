// Called from the isolated QA build only. A complete multi-LAN file can
// be generated with test_scale --large --export <absolute-path.ntt>.
if(QCoreApplication::arguments().contains("--scale-check")){
    if(!allowedDisplay)return 8;
    const auto args=QCoreApplication::arguments();
    const auto path=args.value(args.indexOf("--scale-check")+1);
    auto board=findItem(w->contentItem(),"board");
    if(!board||!QFileInfo::exists(path))return 7;
    QObject context;
    int problems=0,bursts=0;
    QObject::connect(b,&Bridge::problem,&context,[&](QString text){qWarning()<<text;++problems;});
    QObject::connect(b,&Bridge::workloadChanged,&context,[&](){if(b->catchingUp())++bursts;});
    QElapsedTimer clock;clock.start();
    if(!b->open(QUrl::fromLocalFile(path)))return 7;
    b->play(false,1);settle(300);
    qInfo()<<"load and settle ms"<<clock.elapsed()<<b->devices().size()<<"devices"<<b->links().size()<<"links";
    QList<int> ids;
    for(auto raw:b->devices()){
        auto d=raw.toMap();
        if(str(d,"type")=="pc")ids<<num(d,"id");
    }
    expect(ids.size()==1536&&board->property("sparse").toBool(),"complete routed network overview");
    if(ids.size()!=1536)return 7;
    auto snap=[&](QString name){
        if(!args.contains("--scale-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        QDir().mkpath(".work/scale160");
        expect(w->grabWindow().save(".work/scale160/"+name+QString::number(w->width())+".png"),name);
    };
    auto until=[&](double target,int limit){
        QElapsedTimer timer;timer.start();
        while(b->seconds()<target&&b->running()&&timer.elapsed()<limit)settle(50);
        expect(b->seconds()>=target&&b->running(),"simulation makes progress");
        b->play(false,1);settle();
        return timer.elapsed();
    };
    b->play(true,40);
    qInfo()<<"STP and OSPF ms"<<until(70,30000);
    auto render=[&](const QString& name,double dx,double dy){
        QElapsedTimer timer;timer.start();
        QVector<int> samples;
        int previous=0;
        double x=board->property("panX").toDouble(),y=board->property("panY").toDouble();
        QObject scope;
        QObject::connect(w,&QQuickWindow::frameSwapped,&scope,[&]{
            int ms=int(timer.elapsed());
            if(previous)samples<<ms-previous;
            previous=ms;
            board->setProperty("panX",x+dx*std::sin(ms/360.));
            board->setProperty("panY",y+dy*std::sin(ms/240.));
            w->update();
        },Qt::QueuedConnection);
        w->update();settle(2600);
        std::sort(samples.begin(),samples.end());
        qInfo()<<name<<"samples"<<samples.size()<<"fps"<<samples.size()*1000./timer.elapsed()
               <<"median ms"<<samples.value(samples.size()/2)<<"p95 ms"<<samples.value(samples.size()*95/100)
               <<"max ms"<<samples.value(samples.size()-1);
        expect(samples.size()>=10,"panning renders");
        board->setProperty("panX",x);board->setProperty("panY",y);
    };
    snap("overview");
    auto start=b->seconds();
    clock.restart();
    for(int k=0;k<ids.size();++k)expect(b->probe(ids[k],ids[(k+64)%ids.size()]),"probe queued");
    qInfo()<<"dispatch via editor ms"<<clock.elapsed();
    b->play(true,5);render("full OSPF network with ARP",28,16);
    until(start+3.,30000);
    int ok=0;
    for(auto id:ids)if(b->output(id).count("TTL=")==1)++ok;
    qInfo()<<"received"<<ok<<"of"<<ids.size()<<"bursts"<<bursts;
    expect(ok==ids.size()&&bursts>0,"ICMP after a cold ARP burst");
    int id=ids.at(12*64+25);auto d=b->info(id);
    auto pos=QPointF(board->property("panX").toDouble()+d["x"].toDouble()*board->property("zoom").toDouble(),
                     board->property("panY").toDouble()+d["y"].toDouble()*board->property("zoom").toDouble());
    clickAt(board->mapToScene(pos));settle(375);
    expect(!w->property("collapsed").toBool()&&!board->property("fitted").toBool()&&
           board->property("zoom").toDouble()>=1.,"inspector resize preserves the chosen device zoom");
    expect(!board->property("sparse").toBool()&&w->property("selected").toInt()==id,"overview click zooms and selects");
    expect(findItem(board,"node"+QString::number(id)),"selected node drawn");
    snap("detail");
    b->play(true,1);render("detail",185,120);b->play(false,1);settle(250);
    expect(QMetaObject::invokeMethod(board,"fit"),"fit whole network");settle(240);
    expect(board->property("sparse").toBool()&&fits(),"return to overview");
    expect(!problems&&w->screen()==startingScreen&&startingScreen->availableGeometry().contains(w->geometry()),"no diagnostics or monitor change");
    qInfo()<<"scale checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
