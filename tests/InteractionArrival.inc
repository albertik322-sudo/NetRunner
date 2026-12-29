// Manual placement is a visual action. Loading, undoing and programmatic
// construction must never look like an incoming wave of network traffic.
if(QCoreApplication::arguments().contains("--arrival-check")){
    if(!allowedDisplay||!workspace)return 8;
    auto board=findItem(w->contentItem(),"board");
    if(!board)return 7;
    // Repeater owns the QObjects independently of the visual parent. Walk
    // childItems() and include disabled overlays, which findItem() excludes.
    auto arrivals=[&](){
        QList<QQuickItem*> pending{board},found;
        while(!pending.isEmpty()){
            auto item=pending.takeLast();
            if(item->objectName().startsWith("arrival"))found.append(item);
            else pending.append(item->childItems());
        }
        return found;
    };
    auto cue=[&](int id)->QQuickItem*{
        for(auto item:arrivals())if(item->objectName()=="arrival"+QString::number(id))return item;
        return nullptr;
    };
    auto count=[&](){return arrivals().size();};
    auto placed=[&](int id,const QString& kind,int variant){
        auto fx=cue(id);
        expect(fx&&fx->isVisible()&&!fx->isEnabled(),kind+" draws without input");
        if(!fx)return;
        expect(fx->property("kind")==kind&&fx->property("variant").toInt()==variant,kind+" independent variant");
        expect(fx->property("progress").toDouble()<1.,kind+" active");
        expect(!fx->acceptedMouseButtons(),kind+" no mouse grab");
    };
    auto add=[&](QString kind,double x,double y){
        expect(QMetaObject::invokeMethod(w,"put",Q_ARG(QVariant,kind),Q_ARG(QVariant,x),Q_ARG(QVariant,y),Q_ARG(QVariant,0)),
               "place "+kind);
        return w->property("selected").toInt();
    };
    expect(count()==0,"no startup effects");
    b->example(-1);settle();
    const auto middle=center("board");
    drag(center("palettepc"),middle-QPointF(85*workspace->scale(),0));
    placed(1,"pc",0);
    // The full mouse target also covers the caption, whose centre is
    // 13 logical pixels below the equipment. Compare deltas in scene space.
    const auto old=center("node1");
    auto first=cue(1);
    const auto origin=first?first->mapToScene(first->boundingRect().center()):QPointF();
    drag(old,old+QPointF(0,66*workspace->scale()));
    auto effect=cue(1);
    expect(effect&&center("node1").y()>old.y()+29*workspace->scale(),"drag immediately after dropping");
    if(effect){
        const auto p=effect->mapToScene(effect->boundingRect().center());
        auto tile=effect->parentItem();
        const auto chassis=tile->mapToScene(tile->boundingRect().center());
        expect(QLineF(p,chassis).length()<.75&&QLineF(p-origin,center("node1")-old).length()<.75,
               "effect follows moving chassis");
    }
    click("palettepc");clickAt(center("board")+QPointF(120*workspace->scale(),0));
    placed(2,"pc",1);
    expect(b->connectPorts(1,"",2,"","auto")>0&&b->links().size()==1,"plug during animation");
    settle(1050);
    expect(!count(),"finished effects are destroyed");
    expect(b->links().size()==1,"effect completion preserves cable");
    b->example(-1);settle();
    b->add("ap",0,0);settle();
    expect(!count(),"loading devices does not animate");
    b->example(-1);settle();
    const QStringList kinds{"pc","laptop","server","switch","router","ap","firewall","printer","phone","camera","iot"};
    for(int round=0;round<3;++round){
        for(int i=0;i<kinds.size();++i){
            const auto& kind=kinds[i];
            const int id=add(kind,123*(i%4-2),134*(i/4-1));
            placed(id,kind,(round+(kind=="pc"?2:0))%3);
        }
        auto snapshot=b->snapshot();
        settle(120);
        expect(count()>0,"overlapping placements");
        settle(1070);
        expect(!count()&&snapshot==b->snapshot(),"no transient geometry in saved project");
        b->example(-1);settle();
    }
    const int id=add("switch",0,0);
    placed(id,"switch",0);
    b->undo(false);settle();
    expect(!count()&&b->devices().isEmpty(),"undo removes active cue");
    b->undo(true);settle();
    expect(!count()&&b->devices().size()==1,"redo restores device silently");
    b->example(-1);settle();
    add("ap",15,0);settle();
    expect(count()==1,"wave attaches to AP");
    click("Параметры редактора");click("motionToggle");click("Закрыть  ·  Esc");
    const int quiet=add("camera",100,170);
    expect(quiet>0&&!cue(quiet),"respect reduced motion");
    b->example(-1);settle();
    b->add("pc",-125,0);b->add("pc",125,0);settle(110);
    click("Кабель");click("node1");click("node2");
    expect(b->links().size()==1&&!findItem(w->contentItem(),"cableLatch3-0"),"reduced motion plugs the cable without a cue");
    settle(1000);
    expect(!count(),"no remaining timers after disabling motion");
    qInfo()<<"Placement checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
