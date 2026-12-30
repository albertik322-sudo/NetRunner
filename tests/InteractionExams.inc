if(QCoreApplication::arguments().contains("--exam-check")){
    auto item=[&](const QString& name){return findItem(w->contentItem(),name);};
    auto attr=[&](QString name,const char* key){
        auto it=item(name);
        return it?it->property(key):QVariant{};
    };
    auto picture=[&](QString label){
        if(!QCoreApplication::arguments().contains("--exam-images"))return;
        if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
        settle(210);
        const auto dir=".work/shots/exam-"+QString::number(w->width());
        QDir().mkpath(dir);
        expect(w->grabWindow().save(dir+"/"+label+".png"),"capture exam "+label);
    };
    auto returnKey=[&](int code){key(code,"");settle(125);};
    auto visible=[&](QString name){
        auto it=item(name);
        return it&&w->contentItem()->boundingRect().contains(it->mapRectToScene(it->boundingRect()));
    };
    b->example(-1);settle(155);
    click("Практикум");expect(attr("courseStars","text").toString()=="0 / 165","mixed course award capacity");
    click("examFilter");settle(200);
    expect(item("lesson51")&&!item("lesson1")&&attr("courseStars","text").toString()=="0 / 15","exam shelf and capacity");
    if(!item("lesson51"))return 7;
    picture("catalog");
    click("track2");settle(90);
    expect(item("lesson52")&&!item("lesson53")&&!item("lesson51"),"one intermediate final");
    click("track1");settle(90);click("lesson51");settle(380);
    expect(b->practiceId()==51&&item("examPanel")&&visible("submitExam"),"exam loaded at the minimum supported size");
    if(!item("examPanel"))return 7;
    expect(!item("hint0")&&!item("coachAction")&&!item("Вопрос для себя")&&!item("suggest")&&
           !item("openKnowledge")&&item("examBrief"),"no guided actions during exams");
    expect(attr("examStars","maximum")==5&&attr("examStars","value").toInt()==0,"empty five-star strip");
    picture("brief");
    returnKey(Qt::Key_F1);
    expect(!w->property("inKnowledge").toBool(),"F1 cannot open a solution");
    key(Qt::Key_A,"",Qt::ControlModifier|Qt::ShiftModifier);settle(105);
    expect(prop("pane")=="lab","planner shortcut disabled");
    click("node5");settle(120);
    expect(item("backToLesson")&&!item("deviceGrade")&&attr("stepStars","maximum")==5,"five stars on device panel");
    click("routerProtocols");settle(100);
    if(prop("protocolPage")!="dhcp"){w->setProperty("protocolPage","dhcp");settle(120);}
    expect(!item("autoPool")&&item("savePool"),"manual DHCP, no proposed solution");
    click("backToLesson");
    int previews=0;
    auto connection=QObject::connect(b,&Bridge::previewReady,b,[&](const List&){++previews;});
    auto tryMedia=[&](Bridge& b){
#define EXPECT(expr) expect(bool(expr),QStringLiteral("exam fixture " #expr))
#include "ExamSetup.inc"
        media(false);
        breakMedia(4);
#undef EXPECT
    };
    tryMedia(*b);
    b->previewGrade();
    b->advance(30*SEC);settle(700);
    expect(previews==0&&attr("examStars","value").toInt()==0&&!b->bestResult().contains("attempts"),"no preview grade");
    click("submitExam");settle(410);
    expect(attr("examStars","value").toInt()==4&&num(b->bestResult(),"attempts")==1&&
           prop("modal").isEmpty()&&!item("hint0"),"partial result after explicit submission");
    picture("partial");
    click("leaveExam");settle(200);
    expect(!b->practiceId()&&item("openKnowledge")&&item("suggest"),"normal workspace after exit");
    click("Практикум");click("examFilter");settle(105);click("lesson51");settle(155);
    expect(item("examPanel")&&attr("examStars","value").toInt()==4,"draft and submitted stars returned");
    expect(b->configure(7,{{"op","services"},{"http",true},{"page","Books"}}),"repair site");settle(430);
    expect(previews==0&&attr("examStars","value").toInt()==0,"editing clears the displayed assessment");
    QObject::disconnect(connection);
    click("submitExam");settle(830);
    expect(prop("modal")=="success"&&attr("successCat","trophy").toBool()&&attr("successStars","maximum")==5&&
           attr("successStars","drawn").toInt()==5&&b->bestResult()["stars"]==5,"success with trophy and five stars");
    picture("success");
    if(!item("successStay"))return 7;
    click("successStay");click("Практикум");click("doneLessons");settle(125);
    expect(item("lesson51")&&attr("courseStars","text").toString()=="5 / 165","five stars in archive");
    click("lesson51");settle(160);
    expect(attr("examStars","value").toInt()==5,"saved answer returned");
    b->example(1);settle(170);
    expect(item("hint0")&&item("suggest")&&item("openKnowledge"),"ordinary lesson keeps the tutor");
    returnKey(Qt::Key_F1);
    expect(item("dictionaryFilter"),"F1 restored after exam");
    if(item("dictionaryFilter")){
        click("dictionaryFilter");key(Qt::Key_A,"a",Qt::ControlModifier);type("NTP stratum");settle(165);
        if(item("topicLink")){click("topicLink");settle(295);}
        auto goal=item("sampleStep15"),first=item("sampleStep0"),scroll=item("inspectorScroll");
        expect(goal&&first&&scroll&&goal->mapToItem(scroll,QPointF{}).y()<first->mapToItem(scroll,QPointF{}).y()&&
               goal->mapToItem(scroll,goal->boundingRect().center()).y()<scroll->height(),"F1 brings the requested NTP step into view");
        picture("ntp");
    }
    qInfo()<<"Exam checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
