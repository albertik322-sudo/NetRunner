// Window-local test events. Never move the desktop cursor or type into another application.
#include <QQuickWindow>
#include <QQuickItem>
#include <QPointer>
#include <QQuickTextDocument>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QCoreApplication>
#include <QTimer>
#include <cmath>
#include <QSet>
#include <QSslSocket>
#include <QEventLoop>
#include <QMouseEvent>
#include <QScreen>
#include <QGuiApplication>
#include <QIcon>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QJSValue>
#include "Bridge.h"
#include <QQmlEngine>
#include <QQmlContext>
#include "UpdateHarness.h"
#include "ReportHarness.h"
#include <QJsonArray>
#include <QDir>
#include "WindowSizing.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
void settle(int ms=55){
    QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();
}
QQuickItem* findItem(QQuickItem* root,QString key){
    if(!root->isVisible()||!root->isEnabled())return nullptr;
    if(root->objectName()==key)return root;
    for(auto child:root->childItems())if(auto item=findItem(child,key))return item;
    return nullptr;
}
QTextDocument* terminalDocument(QQuickItem* output){
    auto quick=output?output->property("textDocument").value<QQuickTextDocument*>():nullptr;
    return quick?quick->textDocument():nullptr;
}
QColor terminalColour(QTextDocument* doc,const QString& fragment){
    if(!doc)return {};
    const int offset=int(doc->toPlainText().indexOf(fragment));
    if(offset<0)return {};
    const auto block=doc->findBlock(offset);
    if(!block.isValid()||!block.layout())return {};
    const int pos=offset-block.position();
    for(const auto& part:block.layout()->formats())
        if(part.start<=pos&&pos<part.start+part.length&&part.format.foreground().style()!=Qt::NoBrush)
            return part.format.foreground().color();
    return {};
}
}
int runInteractions(QQuickWindow* w,Bridge* b){
    int failed=0,passed=0;
    auto expect=[&](bool ok,QString label){
        if(!ok){qCritical()<<"FAIL"<<label<<w->property("pane")<<w->property("modal");++failed;}
        else ++passed;
    };
    auto center=[&](QString key){
        auto item=findItem(w->contentItem(),key);
        if(!item){expect(false,"control "+key);return QPointF(0,0);}
        // Scroll only in-window inspector content. A center below a clipped
        // Flickable must never be treated as a successful click.
        for(auto parent=item->parentItem();parent;parent=parent->parentItem()){
            if(parent->objectName()!="inspectorScroll")continue;
            double cy=parent->property("contentY").toDouble();
            auto pt=item->mapToItem(parent,item->boundingRect().center());
            if(pt.y()<1||pt.y()>=parent->height()-1){
                double maxY=qMax(0.,parent->property("contentHeight").toDouble()-parent->height());
                parent->setProperty("contentY",qBound(0.,cy+pt.y()-parent->height()/2,maxY));
                settle(30);
            }
            break;
        }
        return item->mapToScene(item->boundingRect().center());
    };
    auto mouse=[&](QPointF p,QEvent::Type type,Qt::MouseButtons buttons){
        QMouseEvent ev(type,p,p,QPointF(w->mapToGlobal(p.toPoint())),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,buttons,Qt::NoModifier);
        QCoreApplication::sendEvent(w,&ev);
    };
    auto clickAt=[&](QPointF p){
        mouse(p,QEvent::MouseMove,Qt::NoButton);
        mouse(p,QEvent::MouseButtonPress,Qt::LeftButton);
        mouse(p,QEvent::MouseButtonRelease,Qt::NoButton);settle();
    };
    auto click=[&](QString label){
        auto p=center(label);clickAt(p);

    };
    auto drag=[&](QPointF from,QPointF to){
        mouse(from,QEvent::MouseButtonPress,Qt::LeftButton);
        for(int i=1;i<=5;++i)mouse(from+(to-from)*i/5.0,QEvent::MouseMove,Qt::LeftButton);
        mouse(to,QEvent::MouseButtonRelease,Qt::NoButton);settle();
    };
    auto key=[&](int code,QString text,Qt::KeyboardModifiers mods=Qt::NoModifier){
        QKeyEvent press(QEvent::KeyPress,code,mods,text),release(QEvent::KeyRelease,code,mods,text);
        QCoreApplication::sendEvent(w,&press);QCoreApplication::sendEvent(w,&release);
    };
    auto type=[&](QString text){for(auto ch:text)key(ch.toUpper().unicode(),ch);};
    auto readableInput=[&](const QString& name,const QString& value){
        const auto input=findItem(w->contentItem(),name);
        if(!input||input->property("text").toString()!=value||value.isEmpty())return false;
        const auto available=input->width()-input->property("leftPadding").toReal()-input->property("rightPadding").toReal();
        return input->property("contentWidth").toReal()<=available+1;
    };
    auto focusedInInspector=[&](const QString& name){
        const auto target=findItem(w->contentItem(),name);
        const auto view=findItem(w->contentItem(),"inspectorScroll");
        if(!target||!view||w->activeFocusItem()!=target)return false;
        const auto rect=target->mapRectToItem(view,target->boundingRect());
        return rect.top()>=-1&&rect.bottom()<=view->height()+1;
    };
    auto prop=[&](const char* n){return w->property(n).toString();};
    bool allowedDisplay=w->screen()!=QGuiApplication::primaryScreen();
#ifdef Q_OS_LINUX
    const auto xvfb=qEnvironmentVariable("NETTRACER_XVFB");
    allowedDisplay|=xvfb.startsWith(':')&&xvfb==qEnvironmentVariable("DISPLAY")&&
                    QGuiApplication::platformName()=="xcb"&&QCoreApplication::arguments().contains("--virtual-display");
#endif
    expect(allowedDisplay&&w->screen()->availableGeometry().contains(w->geometry()),"dedicated display");
    auto expectedMinimum=windowSizing::minimum(w->screen()->availableGeometry().size());
    expect(w->minimumSize()==expectedMinimum,"native minimum reacts to monitor work area");
    auto startingSize=w->size();
    auto startingScreen=w->screen();
    auto workspace=findItem(w->contentItem(),"workspace");
    auto shiftStudyAP=[&](QPointF delta){
        auto board=findItem(w->contentItem(),"board");
        expect(board&&workspace&&board->property("showCoverage").toBool(),"study on Wi-Fi canvas");
        if(!board||!workspace)return;
        const auto origin=center("node3");
        drag(origin,origin+delta*(workspace->scale()*board->property("zoom").toDouble()));
        b->advance(2*SEC);settle(230);
    };
    auto fits=[&](){return workspace&&workspace->width()>=1049&&workspace->height()>=659&&
                       qAbs(workspace->width()*workspace->scale()-w->width())<1.6&&
                       qAbs(workspace->height()*workspace->scale()-w->height())<1.6;};
    expect(fits(),"usable logical area");
#ifdef Q_OS_WIN
    MINMAXINFO track{};
    SendMessageW(reinterpret_cast<HWND>(w->winId()),WM_GETMINMAXINFO,0,reinterpret_cast<LPARAM>(&track));
    expect(track.ptMinTrackSize.x>=int(expectedMinimum.width()*w->devicePixelRatio())&&
           track.ptMinTrackSize.y>=int(expectedMinimum.height()*w->devicePixelRatio()),"Windows resize tracking limit");
#endif
    auto marked=[&](int i){
        auto item=findItem(w->contentItem(),"answer"+QString::number(i));
        return item&&item->property("marked").toBool();
    };
    // Wait for the client to complete address conflict detection. A DHCP
    // server binding alone does not mean the host can use the address yet.
    auto waitLease=[&](int uid,int seconds=10){
        for(int n=0;n<seconds*5&&!flag(b->info(uid),"bound");++n)b->advance(200*MS);
        settle(230);
        expect(flag(b->info(uid),"bound"),QString("lease usable on host %1").arg(uid));
    };
    #include "InteractionArrival.inc"
    #include "InteractionHover.inc"
    #include "InteractionCanvas.inc"
    #include "InteractionChoices.inc"
    #include "InteractionExams.inc"
    #include "InteractionLabs.inc"
    #include "InteractionPet.inc"
    #include "InteractionCable.inc"
    #include "InteractionDns.inc"
    #include "InteractionSpeed.inc"
    #include "InteractionTree.inc"
    #include "InteractionScale.inc"
    #include "InteractionDraft.inc"
    #include "InteractionReport.inc"
    #include "InteractionUpdateReport.inc"
    #include "InteractionEdges.inc"
    #include "InteractionRoom.inc"
    #include "InteractionAir.inc"
    if(QCoreApplication::arguments().contains("--illustration-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto book=w->property("book").value<QObject*>();
        auto shelf=book?book->property("shelf").value<QObject*>():nullptr;
        if(!shelf)return 7;
        auto at=[&](QString label,const char* key){auto it=item(label);return it?it->property(key):QVariant();};
        auto find=[&](QString id){
            QMetaObject::invokeMethod(shelf,"showKey",Q_ARG(QVariant,id));
            settle(110);
            expect(at("illustration","entry")==id,"topic "+id);
        };
        auto number=[&](){return at("topicFlow","index").toInt();};
        auto scroll=[&](QString target){
            auto view=item("topicPage"),widget=item(target);
            if(!view||!widget)return;
            auto point=widget->mapToItem(view,widget->boundingRect().center());
            if(point.y()>view->height()-10||point.y()<0){
                auto limit=qMax(0.,view->property("contentHeight").toDouble()-view->height());
                view->setProperty("contentY",qBound(0.,view->property("contentY").toDouble()+point.y()-view->height()*.5,limit));
                settle(70);
            }
        };
        click("openKnowledge");find("arp");
        click("diagramPlay");settle(170);click("diagramPlay");
        const auto position=at("topicFlow","fraction").toDouble();settle(220);
        expect(!at("topicFlow","playing").toBool()&&position==at("topicFlow","fraction").toDouble()&&position>0,"pause preserves frame");
        click("diagramPlay");settle(3200);
        expect(number()>=1,"animated advance");
        click("diagramPrevious");expect(number()==0,"previous step");
        for(int i=1;i<=6;++i){click("diagramNext");expect(number()==i%6,"step or replay");}
        find("osi");click("diagramField6");expect(item("diagramField6")->property("selected").toBool(),"physical layer");
        find("wpa3");click("comparison0");expect(item("comparison0")->property("selected").toBool(),"select security row");
        find("wifi");auto before=at("radioDemo","path").toMap();
        click("radioBand60");click("woodSurface");scroll("waveFarther");click("waveFarther");
        auto after=at("radioDemo","path").toMap();
        expect(!before.isEmpty()&&after["wavelength"].toDouble()<before["wavelength"].toDouble()&&qAbs(after["direct"].toDouble()-6.02)<.0001,"radio controls");
        expect(!item("tonePlot")&&!after.contains("spectrum"),"ordinary topic skips channel response");
        find("subcarrier");
        auto use=[&](QString target){scroll(target);click(target);};
        use("radioBand50");use("spectrumWidth20");
        expect(at("tonePlot","count")==242,"F1 occupied tones at 20 MHz");
        use("spectrumWidth80");
        expect(at("tonePlot","count")==996,"F1 occupied tones at 80 MHz");
        use("toneMin");const auto minimum=at("tonePlot","selected").toDouble();
        use("toneMax");const auto maximum=at("tonePlot","selected").toDouble();
        expect(maximum>minimum&&at("tonePlot","strongest")==at("tonePlot","cursor"),"compare channel extrema");
        auto previous=at("radioDemo","path").toMap()["spectrum"].toMap()["levels"].toList();
        use("waveFarther");
        expect(previous.size()==996&&at("radioDemo","path").toMap()["spectrum"].toMap()["levels"].toList()!=previous,
               "F1 displacement updates channel response");
        use("radioBand24");
        expect(at("tonePlot","count")==484&&!item("spectrumWidth80"),"2.4 GHz limits width to 40 MHz");
        find("sinr");
        expect(!item("tonePlot"),"release channel chart on leaving the topic");
        auto air=[&](){return at("channelDemo","sample").toMap();};
        auto sinr=air()["sinr"].toDouble();
        scroll("airDemoDouble");click("airDemoDouble");
        expect(air()["sinr"].toDouble()<sinr-2.95,"raise interference");
        click("compareChannels1");expect(air()["shared"].toBool()&&air()["airtime"].toInt()==37,"contention");
        click("compareChannels2");expect(!air()["hasInterference"].toBool()&&air()["airtime"].toInt()==92,"clean band");
        find("fresnel");
        auto shape=[&](){return at("screenDemo","sample").toMap();};
        click("fresnelBand2");expect(shape()["zone"].toDouble()<43,"6 GHz radius");
        scroll("screenShift");click("clearZone");
        expect(!shape()["blocked"].toBool(),"exposed path");
        click("coverZone");expect(shape()["blocked"].toBool()&&shape()["direct"].toDouble()<shape()["signal"].toDouble(),"edge in shadow");
        find("mask");
        click("prefix24");expect(at("subnetDemo","first")==at("subnetDemo","second")&&at("subnetDemo","summary").toMap()["hosts"]=="254","same subnet");
        click("prefix28");expect(at("subnetDemo","first")!=at("subnetDemo","second")&&at("subnetDemo","summary").toMap()["hosts"]=="14","different subnets");
        find("route");click("routeGoal2");expect(at("routeDemo","winner")==2,"default route");
        click("routeGoal0");expect(at("routeDemo","winner")==0,"longest prefix");
        find("ospf");click("cost10");expect(at("routeCost","direct")==10,"equal paths");
        key(Qt::Key_Escape,"");settle();click("Параметры редактора");click("motionToggle");click("Закрыть  ·  Esc");
        click("openKnowledge");find("arp");
        expect(!item("diagramPlay"),"reduced motion");
        click("diagramNext");expect(number()==1&&!at("topicFlow","playing").toBool(),"controls always work");
        QMetaObject::invokeMethod(shelf,"home");settle(80);
        auto all=shelf->property("words").toList();
        if(all.isEmpty())all=shelf->property("words").value<QJSValue>().toVariant().toList();
        expect(all.size()>=450,"all topics");
        QSet<QString> rendered;
        int n=0;
        for(auto raw:all){
            auto id=raw.toMap()["key"].toString();
            QMetaObject::invokeMethod(shelf,"selectAt",Q_ARG(QVariant,n++),Q_ARG(QVariant,false));
            settle(21);
            auto view=item("topicPage"),figure=item("illustration");
            // Spectrum adds a second interactive figure below the room diagram.
            const auto peak=figure&&figure->property("kind")=="spectrum"?620.:360.;
            expect(figure&&view&&figure->width()>460&&figure->height()>=100&&figure->height()<peak&&
                    figure->property("entry")==id&&figure->width()<=view->width()&&
                    figure->y()+figure->height()<=view->property("contentHeight").toDouble()+1,"visible illustration "+id);
            if(figure)rendered<<figure->property("kind").toString();
            if(n%35==0&&(!allowedDisplay||w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())))return 8;
        }
        expect(rendered.size()==10&&rendered.contains("spectrum"),"all figure types");
        expect(!b->dirty()&&b->practiceId()==0,"lessons do not mutate the project");
        find("wavepulse");click("topicLink");settle(160);
        expect(b->practiceId()==46&&b->lesson().value("inspected").toList().isEmpty(),
               "F1 starts the echo lesson without awarding observations");
        qInfo()<<"illustrations"<<n<<"checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--touch-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto checked=[&](){auto s=item("themeSwitch");return s&&s->property("checked").toBool();};
        auto handle=[&](){auto h=item("themeKnob");return h?h->x():-1.;};
        expect(item("themeSwitch")&&!checked()&&handle()>=0&&handle()<6,"light theme in simple mode");
        click("themeSwitch");settle(300);
        expect(checked()&&handle()>26,"dark slider on the right");
        click("Параметры редактора");
        expect(item("darkToggle")&&item("darkToggle")->property("checked").toBool(),"setting synchronized");
        click("darkToggle");click("Закрыть  ·  Esc");settle(240);
        expect(!checked()&&handle()<=5,"slider follows settings");
        auto middle=center("themeSwitch");
        double k=w->property("uiScale").toReal();
        drag(middle-QPointF(17*k,0),middle+QPointF(23*k,0));settle(240);
        expect(checked()&&handle()>26,"drag to dark");
        drag(middle+QPointF(17*k,0),middle-QPointF(23*k,0));settle(240);
        expect(!checked()&&handle()<=5,"drag to light");
        click("node1");settle(170);
        auto audio=w->property("feedbackStats").value<QObject*>();
        auto count=[&](){return audio?audio->property("count").toInt():-1;};
        int before=count();
        auto closeTo=[&](QString a,QString b){
            auto first=item(a),second=item(b);
            return first&&second&&first->opacity()>.98&&
                qAbs(first->mapToScene(first->boundingRect().center()).x()-second->mapToScene(second->boundingRect().center()).x())<2;
        };
        expect(closeTo("deviceTabsIndicator","IPv4"),"selected page highlighted");
        for(QString name:{"Терминал","Веб","Корпус","Терминал"}){
            mouse(center(name),QEvent::MouseMove,Qt::NoButton);settle(220);
            expect(closeTo("deviceTabsPreview",name),"hover follows "+name);
            expect(closeTo("deviceTabsIndicator","IPv4")&&prop("section")=="config","hover does not switch");
        }
        expect(count()==before,"no sound on hover");
        click("Терминал");settle(230);
        expect(closeTo("deviceTabsIndicator","Терминал")&&prop("section")=="cli","selection follows click");
        mouse(center("board"),QEvent::MouseMove,Qt::NoButton);settle(170);
        expect(item("deviceTabsPreview")&&item("deviceTabsPreview")->opacity()==0,"clean exit");
        click("Параметры редактора");click("motionToggle");click("Закрыть  ·  Esc");
        click("themeSwitch");
        expect(checked()&&handle()>26,"instant switch with motion disabled");
        click("IPv4");expect(closeTo("deviceTabsIndicator","IPv4"),"non-animated selection");
        click("Симуляция");expect(closeTo("modeTabsIndicator","Симуляция"),"simulation switch");
        qInfo()<<"touch checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--knowledge-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto read=[&](QString label){auto it=item(label);return it?it->property("text").toString():QString();};
        auto press=[&](int code){key(code,"");settle(105);};
        auto open=[&](){return w->property("inKnowledge").toBool()&&item("knowledgeBody");};
        auto query=[&](QString word){
            click("dictionaryFilter");key(Qt::Key_A,"a",Qt::ControlModifier);type(word);settle(100);
        };
        auto book=w->property("book").value<QObject*>();
        auto shelf=book?book->property("shelf").value<QObject*>():nullptr;
        auto at=[&](){return shelf?shelf->property("key").toString():"";};
        auto isCorrect=[&](){return shelf&&shelf->property("correct").toBool();};
        auto right=[&](){return shelf?shelf->property("exercise").toMap()["right"].toInt():-1;};
        auto choice=[&](int n){return "caseOption"+QString::number(n);};
        click("node4");click("CLI");click("consoleInput");type("show ip ro");settle(120);
        press(Qt::Key_F1);
        expect(open()&&at()=="network"&&item("dictionaryFilter"),"F1 in CLI opens knowledge");
        auto panel=item("knowledgeBody");
        if(panel){
            auto rect=panel->mapRectToScene(panel->boundingRect());
            expect(rect.top()>=0&&rect.left()>=0&&rect.right()<=w->width()&&rect.bottom()<=w->height()&&qAbs(rect.center().x()-w->width()/2.)<2,"visible whole window");
        }
        type("arp");settle(150);
        expect(at()=="arp"&&read("topicName")=="ARP","exact lookup on typing");
        click("onlyProtocols");expect(at()=="arp"&&!item("topic-arpcache"),"filter protocols");
        click("onlyProtocols");
        click("knowledgeManual");expect(item("Работа со схемой")&&!item("dictionaryFilter"),"manual remains available");
        click("knowledgeTopics");expect(at()=="arp","retain topic");
        press(Qt::Key_Escape);
        expect(!open()&&read("consoleInput")=="show ip ro","Escape returns to unchanged command");
        type("ute");settle(50);
        expect(read("consoleInput")=="show ip route","terminal focus restored");
        click("openKnowledge");expect(open(),"top entry");
        query("zzzzxyq");expect(!item("topicPractice")&&item("resetTopicSearch"),"no matches");
        click("resetTopicSearch");expect(at()=="network","reset");
        query("address resolution protocol");expect(at()=="arp","English");
        click("topicPractice");expect(item("caseOption0")&&item("caseOption1")&&item("caseOption2"),"three choices");
        int first=right(),wrong=(first+1)%3;
        click(choice(wrong));
        expect(!isCorrect()&&item("topicReason")&&item("caseRetry")&&item(choice(wrong))->property("marked").toBool(),"wrong answer and explanation");
        click("caseRetry");expect(!item("topicReason")&&right()==first,"retry without reshuffling");
        click(choice(first));expect(isCorrect()&&item("caseAnother"),"correct answer");
        click("caseAnother");expect(shelf&&shelf->property("number")==1,"second ARP case");
        click(choice(right()));expect(isCorrect()&&shelf->property("done").toBool(),"both solved");
        click("topicBack");
        expect(b->practiceId()==0&&item("topicPractice")&&read("topicPractice")=="Повторить","separate progress from course");
        auto linked=item("term-ipv4");
        if(linked){
            auto p=linked->mapToScene(linked->boundingRect().center());
            mouse(p,QEvent::MouseMove,Qt::NoButton);settle(300);
            expect(item("termBubble"),"dotted term opens popup inside book");
            clickAt(p);expect(at()=="ipv4"&&item("topicBack"),"follow a term");
            click("topicBack");expect(at()=="arp","return after following a term");
        }else expect(false,"ARP includes IPv4 link");
        click("topicLink");settle(160);
        expect(!open()&&b->practiceId()==26,"specific ARP practice opens");
        b->example(1);settle(160);
        mouse(center("term-network"),QEvent::MouseMove,Qt::NoButton);settle(290);
        expect(item("termBubble"),"lesson tooltip retained");
        press(Qt::Key_F1);expect(open()&&at()=="network"&&!item("termBubble"),"contextual F1");
        press(Qt::Key_Escape);expect(b->practiceId()==1&&prop("pane")=="lab","same lab");
        b->example(0);settle(130);
        click("Практикум");click("По теме");
        expect(open()&&prop("modal")=="library","course shortcut");
        press(Qt::Key_Escape);expect(!open()&&prop("modal")=="library","return to catalog");
        click("Закрыть  ·  Esc");
        b->add("pc",640,320);settle(90);auto size=b->devices().size();
        press(Qt::Key_F1);query("ARP");click("topicLink");
        expect(!open()&&prop("modal")=="confirm"&&b->dirty(),"prompt to save drawing");
        click("Отмена");expect(b->devices().size()==size&&b->dirty(),"keep drawing");
        b->example(0);settle(130);
        click("openKnowledge");query("Route Reflector");
        expect(at()=="bgp_rr","precise topic by alternate name");
        click("topicLink");settle(180);
        expect(b->presetKey()=="23-reflector"&&item("backToTopic")&&w->property("practiceStep").toInt()>0,"example with highlighted step");
        click("backToTopic");expect(at()=="bgp_rr"&&open(),"back from experiment");
        click("knowledgeClose");
        qInfo()<<"knowledge checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--stars-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto artReady=[&](QString label){
            auto image=item(label);
            return image&&image->property("status").toInt()==1&&!image->property("sourceSize").toSize().isEmpty();
        };
        auto picture=[&](const QString& label){
            if(!QCoreApplication::arguments().contains("--stars-images"))return;
            if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
            settle(175);
            QDir().mkpath(".work/netcat");
            expect(w->grabWindow().save(".work/netcat/"+label+".png"),"capture "+label);
        };
        auto meter=w->property("learning").value<QObject*>();
        auto count=[&](){return meter?meter->property("done").toInt():-1;};
        auto fill=[&](){return meter?meter->property("fill").toDouble():-1.;};
        auto audio=w->property("feedbackStats").value<QObject*>();
        auto last=[&](){return audio?audio->property("latest").toString():QString();};
        auto n=[&](){return audio?audio->property("count").toInt():-1;};
        auto waitFor=[&](auto condition){for(int i=0;i<65&&!condition();++i)settle(30);return condition();};
        auto host=[&](int id,QString ip){return b->configure(id,{{"op","host"},{"ip",ip},{"prefix",24}});};
        auto drawn=[&](QString label){auto mark=item(label);return mark?mark->property("drawn").toDouble():-1.;};
        // After the real sweep ends, sample the same visual clock at fixed
        // fractions. No grade, course record, timer or simulator tick changes.
        auto awardFrames=[&](bool trophy){
            auto badge=item("successCat"),row=item("successStars"),next=item("successNext");
            if(!badge||!row||!next){expect(false,"award components");return;}
            const auto full=drawn("successStars");
            const auto rest=badge->mapRectToScene(badge->boundingRect());
            const auto area=next->mapRectToScene(next->boundingRect());
            const auto clip=trophy?QString("trophy"):QString("success");
            auto sample=[&](double fraction){
                row->setProperty("drawn",full*fraction);settle(20);
                return badge->mapRectToScene(badge->boundingRect());
            };
            const auto first=sample(.08);
            expect(item("awardMotion")&&first.center().y()>rest.center().y(),clip+" anticipates the lift");
            picture(clip+"-launch");
            const auto peak=sample(.5);
            expect(peak.center().y()<rest.center().y()-2&&row->mapRectToScene(row->boundingRect()).bottom()<peak.top(),
                   clip+" rises without touching the stars");
            expect(item(trophy?"cupReflection":"checkStroke")&&!item(trophy?"checkStroke":"cupReflection"),
                   clip+" animates the right artwork");
            expect(next->mapRectToScene(next->boundingRect())==area&&w->activeFocusItem()==next,clip+" keeps the primary action fixed and focused");
            picture(clip+"-peak");
            sample(.86);
            auto sparkle=item("awardSparkle");
            expect(sparkle&&sparkle->opacity()>.4&&rest.contains(sparkle->mapToScene(sparkle->boundingRect().center())),
                   clip+" catches the light on the award");
            picture(clip+"-shine");
            expect(sample(1)==rest&&!item("awardMotion"),clip+" releases the effects at rest");
        };
        // Read the result after compositing. A coloured outline alone must
        // never count as a filled star, even at smaller UI scales.
        auto awardColours=[&](const QString& name,bool night=false,bool half=false){
            auto mark=item(name);
            if(!mark||!mark->isVisible()||w->screen()!=startingScreen)return false;
            const auto view=w->grabWindow();
            if(view.isNull())return false;
            const auto bounds=mark->mapRectToScene(mark->boundingRect());
            const auto device=QTransform::fromScale(view.width()/double(w->width()),view.height()/double(w->height()));
            const auto rect=device.mapRect(bounds);
            const auto pixels=rect.toAlignedRect().intersected(view.rect());
            auto pink=[](QColor c){return c.red()>c.green()+67&&c.blue()>c.green()+33;};
            auto blue=[](QColor c){return c.blue()>c.red()+62&&c.green()>c.red()+44;};
            int outline=0;
            for(int y=pixels.top();y<=pixels.bottom();++y){
                for(int x=pixels.left();x<=pixels.right();++x){
                    const auto color=view.pixelColor(x,y);
                    outline+=night?pink(color):blue(color);
                }
            }
            if(outline<4)return false;
            // A 1½ rating straddles the middle of the second star. At other
            // scores test the first filled star, or the single course badge.
            const auto mid=half?rect.center().x():rect.left()+rect.height()*.5;
            auto sample=[&](double dx,double dy=0.){
                const QPoint at(qRound(mid+rect.height()*dx-.5),qRound(rect.center().y()+rect.height()*dy-.5));
                return pixels.contains(at)?view.pixelColor(at):QColor{};
            };
            const QColor left=sample(-.12),right=sample(.12);
            if(!left.isValid()||!right.isValid()||!(night?blue(left):pink(left)))return false;
            if(name=="successStars"){
                // Both points are inside the face, away from the border.
                const auto upper=sample(0,-.17),lower=sample(0,.14);
                if(!upper.isValid()||!lower.isValid()||upper.lightness()<=lower.lightness()+7)return false;
            }
            return half?(!pink(right)&&!blue(right)):(night?blue(right):pink(right));
        };
        expect(b->example(2),"two addresses and ping");settle(190);
        expect(meter&&count()==0&&item("earnedStars"),"new attempt has zero stars");
        expect(!awardColours("earnedStars"),"empty progress has no fill");
        click("coachNext");click("coachNext");settle(150);
        expect(count()==0&&fill()==0,"no stars just for next");
        expect(host(1,"192.168.1.87"),"first alternative address");
        expect(waitFor([&](){return count()==1&&drawn("earnedStars")==1;}),"one real step, one filled star");
        expect(last()=="checkpoint","quiet step sound");
        expect(awardColours("earnedStars"),"pink and blue ink on first earned star");
        expect(host(2,"192.168.1.88"),"second alternative address");
        expect(waitFor([&](){return count()==2&&drawn("earnedStars")==2;}),"second filled star");
        expect(!flag(b->bestResult(),"complete")&&!b->bestResult().contains("attempts"),"no hidden grade");
        click("coachAction");b->advance(SEC);
        expect(waitFor([&](){return count()==3&&fill()==3;}),"response gives third star");
        expect(prop("modal").isEmpty()&&!flag(b->bestResult(),"complete"),"explicit check is the decision");
        click("Проверить решение");
        expect(prop("modal")=="success"&&item("successNext")&&item("successStay"),"central success actions");
        expect(last()=="solved","completion sound");
        expect(item("awardMotion")&&artReady("successCat"),"the award moves during the first star sweep");
        expect(waitFor([&](){return drawn("successStars")==3;}),"complete star sweep");
        expect(awardColours("successStars"),"pink and blue ink on completion");
        auto badge=item("successCat"),stars=item("successStars");
        expect(artReady("successCat")&&stars&&qFuzzyCompare(badge->scale(),1.)&&
               stars->mapRectToScene(stars->boundingRect()).bottom()<badge->mapRectToScene(badge->boundingRect()).top(),
               "NetCat settles below the stars without covering them");
        awardFrames(false);
        picture("success");
        expect(num(b->bestResult(),"stars")==3&&num(b->bestResult(),"attempts")==1,"one result");
        auto mainButton=item("successNext"),more=item("successStay");
        if(mainButton&&more){
            auto a=mainButton->mapRectToScene(mainButton->boundingRect());
            auto m=more->mapRectToScene(more->boundingRect());
            expect(a.right()<m.left()&&a.height()>m.height(),"side by side, primary is larger");
            expect(qAbs(a.united(m).center().x()-w->width()/2.)<4&&m.bottom()<w->height(),"buttons centered and visible");
        }
        click("successStay");expect(prop("modal").isEmpty()&&b->practiceId()==2&&b->links().size()==1,"stay to experiment");
        expect(host(1,"10.2.0.5"),"break network after award");settle(300);
        expect(item("continueAfterTest")&&drawn("earnedStars")==3&&num(b->bestResult(),"stars")==3,"keep best and next action");
        click("continueAfterTest");expect(b->practiceId()==26,"go to next unfinished after edit");
        expect(b->resumeLesson(2,true)&&b->info(1)["ip"]=="192.168.1.87","preserved best solution");
        settle(130);
        expect(prop("modal").isEmpty()&&!item("awardMotion"),"reviewing a saved solution never replays the arrival");
        click("Параметры редактора");click("motionToggle");click("Закрыть  ·  Esc");
        b->example(24);settle(150);expect(b->configure(2,{{"op","power"}}),"turn second PC on");
        expect(waitFor([&](){return fill()==1.5&&drawn("earnedStars")==1.5;}),"two stages use halves");
        expect(awardColours("earnedStars",false,true),"partial rating in day theme");
        picture("partial");
        QMetaObject::invokeMethod(w,"toggleTheme");settle(260);
        expect(drawn("earnedStars")==1.5&&awardColours("earnedStars",true,true),"partial rating in night theme");
        picture("partial-dark");
        QMetaObject::invokeMethod(w,"toggleTheme");settle(180);
        click("Проверить решение");expect(prop("modal")=="success","power lab passed");
        expect(artReady("successCat")&&!item("awardMotion")&&drawn("successStars")==3&&qFuzzyCompare(item("successCat")->scale(),1.),
               "reduced motion goes straight to the final reward");
        key(Qt::Key_Escape,"");settle(120);expect(prop("modal").isEmpty(),"Escape stays");
        click("Параметры редактора");click("motionToggle");click("Закрыть  ·  Esc");
        b->example(1);settle(140);
        click("coachAction");click("node2");settle(200);
        expect(fill()==1&&count()==1,"cable is one third");
        click("backToLesson");click("coachNext");click("coachAction");settle(140);
        expect(fill()==1&&item("stepStars"),"a draft command gives no credit");
        click("sendCommand");b->advance(SEC);settle(200);expect(fill()==2,"executed command counts");
        click("deviceNext");click("coachAction");b->advance(SEC);
        expect(waitFor([&](){return fill()==3;}),"probe is third step");
        click("Проверить решение");expect(last()=="solved","full credit event");
        click("successNext");
        expect(b->practiceId()==26&&prop("modal").isEmpty(),"skip the completed pair and power lessons");
        b->example(32);settle(130);b->add("pc",0,0);
        expect(waitFor([&](){return fill()==3./8;}),"eight stages use eighths");
        b->example(3);settle(140);
        expect(b->connectPorts(1,"",3,"","auto",5)>0,"draft edit");
        expect(waitFor([&](){return count()==1;}),"draft star");
        click("coachNext");click("Практикум");
        expect(artReady("studyCat"),"practice header artwork");
        expect(awardColours("catalogStar"),"course total uses the completion palette");
        picture("practice");
        click("resumeCourse");
        expect(fill()==.75&&b->practiceId()==3,"draft retains step");
        expect(!item("missingLinkCat"),"no premature warning on a draft");
        click("Проверить решение");expect(prop("modal").isEmpty()&&!flag(b->bestResult(),"complete"),"incomplete never opens success");
        expect(artReady("missingLinkCat")&&item("fixLesson"),"missing cable artwork accompanies the repair action");
        picture("missing");
        b->example(9);settle(125);
        b->execute(3,"en\nconf t\nip route 0.0.0.0 0.0.0.0 10.0.1.2\nend");
        expect(waitFor([&](){return count()>0&&fill()<3;}),"background partial grading");
        expect(num(b->bestResult(),"attempts")==0,"preview does not count");
        b->revealHint(0);
        b->execute(4,"en\nconf t\nip route 10.0.0.10 255.255.255.255 10.0.1.1\nend");
        expect(waitFor([&](){return fill()==2;}),"paid hint reflected in maximum");
        click("Проверить решение");expect(num(b->bestResult(),"stars")==2&&prop("modal")=="success","two-star finish");
        QMetaObject::invokeMethod(w,"toggleTheme");settle(290);
        expect(waitFor([&](){return drawn("successStars")==2;})&&awardColours("successStars",true),"two stars in night theme");
        picture("success-dark");
        QMetaObject::invokeMethod(w,"toggleTheme");settle(160);
        click("successStay");
        b->example(24);settle(120);
        QMetaObject::invokeMethod(w,"setSound",Q_ARG(QVariant,false),Q_ARG(QVariant,32));
        auto before=n();b->configure(2,{{"op","power"}});settle(300);click("Проверить решение");
        expect(before==n()&&prop("modal")=="success","mute includes completion");
        // Supply only the result view with a course summary. Do not edit the learner's records.
        auto summary=item("lessonSuccess");
        expect(summary&&artReady("successCat"),"course result view");
        if(summary){
            const auto original=summary->property("app");
            const auto exam=w->property("exam");
            expect(exam.metaType().id()==QMetaType::Bool&&!exam.toBool(),"ordinary lesson uses the course award rules");
            QVariantMap history;
            for(int id=1;id<b->library().size();++id)history[QString::number(id)]=QVariantMap{{"complete",true}};
            auto icon=[&](bool showCat=true){
                summary->setProperty("app",QVariantMap{{"track",w->property("track")},{"progress",history},
                    {"nextLesson",0},{"award",w->property("award")},{"score",100},{"showCat",showCat},{"exam",exam}});
                return artReady("successCat")?item("successCat")->property("source").toString():QString();
            };
            expect(icon()=="qrc:/art/netcat/actions/trophy.png","trophy for an entirely completed course");
            expect(waitFor([&](){return drawn("successStars")==3;}),"course star sweep complete");
            awardFrames(true);
            picture("trophy");
            if(auto row=item("successStars")){
                icon(false);row->setProperty("drawn",1.5);settle(30);
                expect(artReady("successCat")&&!item("awardMotion")&&qFuzzyCompare(item("successCat")->scale(),1.),
                       "hiding the companion keeps the trophy still");
                row->setProperty("drawn",3.);
            }
            history.remove("1");
            expect(icon()=="qrc:/art/netcat/success.png","no trophy with an earlier gap even without a next lesson");
            summary->setProperty("app",original);
        }
        qInfo()<<"stars checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--station-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        show("desk");
        expect(b->openPreset("15-office"),"gallery entry");
        b->advance(35*SEC);settle(220);
        click("node1");expect(action("stationClients"),"find peripheral action");
        click("stationClients");expect(prop("section")=="equipment"&&action("printJob"),"printer default");
        click("printJob");b->advance(SEC);settle();
        click("printStatus");b->advance(SEC);settle();
        expect(num(b->stationInfo(1)["print"].toMap(),"state")==5,"status while printing");b->advance(2*SEC);settle();
        auto get=[&](int id){return b->stationInfo(id);};
        expect(num(get(2),"received")==1&&get(2)["jobs"].toList().size()==1,"send text");
        auto choose=[&](int n){
            if(auto choice=item("stationAction")){
                choice->forceActiveFocus();
                key(Qt::Key_Down,"");settle(120);
                expect(choice->property("currentIndex").toInt()==n,"switch to "+QString::number(n));
            }else expect(false,"missing operation control");
        };
        choose(1);click("startVideo");b->advance(SEC);settle(215);
        expect(num(get(1)["video"].toMap(),"frames")>=4&&action("remotePreview"),"receive frames");
        click("pauseVideo");b->advance(SEC);settle(160);
        expect(flag(get(1)["video"].toMap(),"paused"),"pause RTSP presentation");
        click("pauseVideo");b->advance(SEC);settle(160);
        expect(!flag(get(1)["video"].toMap(),"paused"),"resume RTSP presentation");
        click("startVideo");b->advance(SEC);settle(160);
        expect(!flag(get(4)["video"].toMap(),"active"),"stop the stream");
        choose(2);expect(action("makeCall"),"phone action");
        click("makeCall");b->advance(SEC);settle(160);
        expect(!flag(get(1)["call"].toMap(),"active"),"multiple phones require a destination");
        choose(3);click("readSensor");b->advance(SEC);settle(160);
        expect(str(get(1),"response")=="22.0","GET temperature");
        click("trackTemperature");b->advance(SEC);settle(180);
        expect(num(get(5),"observers")==1,"Observe registered");
        click("trackTemperature");b->advance(SEC);settle(180);
        expect(!num(get(5),"observers"),"Observe cancelled");
        click("lightOn");b->advance(SEC);settle(180);
        expect(flag(get(5),"lamp"),"confirm remote PUT");
        show("call");b->advance(SEC);settle(180);
        expect(flag(get(3)["call"].toMap(),"talk")&&action("Завершить"),"connected phones");
        click("Завершить");b->advance(SEC);settle(180);
        expect(!flag(get(6)["call"].toMap(),"active"),"hangup from phone");
        show("printer");expect(action("peripheralOn"),"service on/off button");
        click("peripheralOn");click("saveEndpoint");settle(150);
        expect(!flag(b->info(2)["equipment"].toMap(),"enabled"),"change settings");
        if(!allowedDisplay)return 8;
        auto frame=[&](QString label){
            if(!QCoreApplication::arguments().contains("--station-images"))return;
            if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
            QDir().mkpath(".work/netcat");
            expect(w->grabWindow().save(".work/netcat/call-"+label+QString::number(w->width())+".png"),"capture "+label);
        };
        expect(b->openPreset("47-call"),"QoS preset");b->advance(7*SEC);settle(300);
        frame("guide");
        auto phone=[&](){return get(4)["call"].toMap();};
        auto quality=[&](){return phone()["quality"].toMap();};
        auto back=[&]{QMetaObject::invokeMethod(w,"toSample");settle(250);};
        auto dial=[&](int step,bool priority){
            click("sampleStep"+QString::number(step));settle(160);
            b->advance(SEC);settle(200);
            expect(flag(phone(),"talk")&&action("callPlayout"),"established media and timing view");
            expect(flag(b->speedInfo(1),"active")&&num(b->speedInfo(1),"dscp")==8,"paired load starts after incoming voice");
            b->advance(2200*MS);settle(180);
            expect(flag(quality(),"adaptive")==bool(step==2),"receiver mode");
            expect(num(quality(),"played")>15&&str(quality(),"sound").size()==50,"timeline");
            if(!priority&&step==0)expect(num(quality(),"gaps")>10&&num(quality(),"late")>10,"congested phone");
            frame(priority?"priority":step?"auto":"fifo");
            b->advance(4*SEC);settle(250);
            expect(!flag(phone(),"active")&&flag(b->speedInfo(1),"complete"),"hangup and measured throughput");
            if(priority)expect(!num(quality(),"gaps")&&num(quality(),"played")==300,"all voice delivered");
            back();
        };
        dial(0,false);dial(2,false);
        click("sampleStep3");settle(480);
        expect(action("linePriority0"),"direct link to scheduler in active direction");
        if(!action("linePriority0"))return 7;
        click("linePriority0");settle(180);frame("tune");click("applyLineModel");settle(140);
        expect(flag(b->info(11)["traffic"].toList().value(0).toMap(),"priority"),"trust DSCP");
        back();dial(4,true);
        click("sampleStep6");settle(140);
        expect(prop("protocol")=="RTCP"&&!b->events("RTCP",0).empty(),"RTCP filter");
        frame("control");
        w->setProperty("protocol","RTP");settle(150);
        expect(action("traceOlder")&&!action("traceNewer")&&b->count()==2000&&b->overwritten()>0,"paging and bounded history");
        if(!action("traceOlder"))return 7;
        click("traceOlder");settle(110);
        expect(action("traceNewer")&&!b->running(),"pause and read older entries");
        frame("older");click("traceNewer");click("traceOptions");settle(210);
        expect(action("traceApply")&&action("traceLimit")&&action("traceFile"),"filter controls");
        if(!action("traceApply"))return 7;
        auto fill=[&](QString label,QString value){click("field"+label);key(Qt::Key_A,"",Qt::ControlModifier);type(value);};
        const auto fullAddress=QStringLiteral("2001:0db8:3212:5467:ab12:cd34:7890:a2f0/128");
        fill("Адрес или сеть",fullAddress);settle();
        expect(readableInput("fieldАдрес или сеть",fullAddress),"packet filter shows full IPv6 and prefix");
        fill("Адрес или сеть","10.47.0.13");fill("Порт TCP или UDP","4000");fill("DSCP","64");
        click("traceApply");settle(140);
        expect(action("traceError")&&b->traceMask().empty(),"invalid DSCP keeps previous view");
        fill("DSCP","EF");
        for(QString target:{"traceLimit","traceSide"}){
            click(target);settle(100);key(Qt::Key_Home,"");key(Qt::Key_Down,"");key(Qt::Key_Return,"\r");settle(190);
        }
        click("traceApply");settle(230);
        expect(b->traceLimit()==10000&&str(b->traceMask(),"address")=="10.47.0.13"&&num(b->traceMask(),"direction")==1,"limit and address mask");
        auto chosen=b->tracePage(0)["rows"].toList();
        expect(chosen.size()==300&&str(chosen.first().toMap(),"proto")=="RTP","filter over stored bytes");
        frame("filtered");
        auto originalFilter=b->traceMask();
        if(!chosen.isEmpty()){
            const auto sid=num(chosen.first().toMap(),"serial");
            click("event"+QString::number(sid));settle(200);
            expect(action("followExchange"),"RTP payload has UDP endpoints");
            if(!action("followExchange"))return 7;
            click("followExchange");settle(180);
            expect(prop("protocol").isEmpty()&&num(b->traceMask(),"exchange")==sid&&str(b->traceMask(),"exchangeLabel").startsWith("UDP"),"inspect both directions using addresses and ports");
            frame("exchange");
            click("clearExchange");settle(140);
            expect(prop("protocol")=="RTP"&&b->traceMask()==originalFilter&&b->tracePage(0)["rows"].toList()==chosen,"return to exact original filter");
        }
        click("traceOptions");settle(180);frame("fields");click("traceClear");click("traceApply");settle(150);
        expect(b->traceMask().empty()&&b->traceLimit()==10000&&b->count()==2000,"reset display fields without losing capture");
        qInfo()<<"station checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    #include "InteractionGre.inc"
    #include "InteractionProvider.inc"
    #include "InteractionNative6.inc"
    if(QCoreApplication::arguments().contains("--screen-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        show("fw");expect(action("fwEnabled")&&action("fwZoneGi0/0"),"firewall zones");
        click("fwTab1");click("fwTest");click("fwRun");
        expect(action("fwReport")&&item("fwReport")->property("text").toString().contains("отброшено"),"dry run");
        click("fwTab1");click("fwAdd");click("fieldПорт назначения");type("80");click("fwRun");settle(150);
        auto state=[&](){return b->firewallInfo(3);};
        auto rules=[&](){return state()["rules"].toList();};
        expect(rules().size()==4&&num(rules().value(0).toMap(),"port")==80,"allow return");
        click("fwTest");click("fwRun");
        expect(action("fwReport")&&item("fwReport")->property("text").toString().contains("разрешено"),"dry run with new rule");
        click("fwTab1");click("fwUp1");
        expect(num(rules().value(1).toMap(),"port")==80,"reorder");
        click("fwEdit1");click("Удалить");click("Удалить правило № 2");settle(120);
        expect(rules().size()==3,"remove");
        show("fwLog");b->advance(SEC);settle(560);
        click("fwDenied");expect(num(state(),"blocked")>0&&item("fwDenied")&&item("fwDenied")->property("checked").toBool(),"deny filter");
        click("fwTab0");click("fwEnabled");click("saveZones");
        expect(!flag(state(),"enabled")&&rules().size()==3,"switch off without losing rules");
        if(!allowedDisplay)return 8;
        auto frame=[&](QString label){
            if(!QCoreApplication::arguments().contains("--screen-images"))return;
            if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
            QDir().mkpath(".work/netcat");
            expect(w->grabWindow().save(".work/netcat/pat-"+label+QString::number(w->width())+".png"),"capture "+label);
        };
        auto choose=[&](QString name,int index){
            click(name);settle(150);key(Qt::Key_Home,"");
            for(int i=0;i<index;++i)key(Qt::Key_Down,"");
            key(Qt::Key_Return,"\r");settle(160);
        };
        auto fill=[&](QString label,QString value){click(label);key(Qt::Key_A,"",Qt::ControlModifier);type(value);};
        expect(b->openPreset("46-ports"),"TFTP lab");b->advance(SEC);settle(320);
        click("node3");click("routerProtocols");settle(270);
        expect(action("fwEnabled")&&flag(state(),"enabled")&&rules().size()==2,"firewall preset");
        click("fwTab1");click("fwEdit0");settle(170);
        expect(item("fwTftp")&&item("fwTftp")->property("checked").toBool(),"related TFTP enabled");
        frame("tftp");click("fwRun");
        expect(flag(rules().value(0).toMap(),"tftp")&&action("fwEdit1"),"preserve helper on save");
        click("fwEdit1");fill("fieldПорт назначения","80-83");fill("fieldОтправитель","10.46.0.1/25");click("fwRun");settle(140);
        expect(action("fwRun")&&num(rules().value(1).toMap(),"portEnd")==82,"non-network prefix rejected");
        fill("fieldОтправитель","10.46.0.0/25");click("fwRun");settle(160);
        expect(action("fwEdit1")&&num(rules().value(1).toMap(),"portEnd")==83&&flag(rules().value(0).toMap(),"tftp"),"firewall range saved");
        click("fwTab0");click("fwLimits");fill("fieldЗапрос UDP","70");frame("timers");click("fwSaveTimers");settle(200);
        expect(num(state()["timers"].toMap(),"udp")==70&&num(state()["timers"].toMap(),"exchange")==120,"distinct UDP timers");
        choose("protocolSelector",0);
        auto nat=[&](){return b->info(3)["nat"].toMap();};
        b->execute(1,"tftp 198.51.100.70 get plan.txt local-port 50000");b->advance(SEC);settle(650);
        expect(action("natTable")&&num(nat(),"flows")==2&&num(state(),"transfers")==1,"accepted new TID after edit");
        click("natTable");click("natPeers0");settle(210);frame("peers");click("natTable");
        click("natPolicy");choose("natFilter",2);click("natTimes");fill("fieldUDP","180");frame("policy");
        click("applyNatPolicy");settle(170);
        expect(num(nat()["timers"].toMap(),"udp-timeout")==180&&num(nat(),"filter")==2&&flag(nat(),"preserve"),"PAT filtering and timeouts");
        click("applyNatService");settle(200);frame("service");
        expect(nat()["services"].toList().size()==2&&num(nat(),"filter")==2,"PAT per-service timeout");
        b->execute(5,"tftp 198.51.100.70 get plan.txt local-port 50000");b->advance(SEC);settle(650);
        expect(num(nat(),"filtered")>0,"new TID denied by strict filter");
        #include "InteractionConsole.inc"
        qInfo()<<"screen checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--ipv6-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        show("v6Router");b->advance(7*SEC);settle(430);
        expect(action("v6Mode")&&action("v6Advert"),"show IPv6 port settings");
        auto port=[&](int id,int i=0){return b->ipv6Info(id)["ports"].toList().value(i).toMap();};
        auto probe=[&](){return b->ipv6Info(1)["ping"].toMap();};
        expect(item("v6Port")&&item("v6Port")->property("currentIndex").toInt()==1,"selected DHCPv6 port");
        if(auto address=item("fieldIPv6-адрес")){
            const auto prior=address->property("text");
            const auto full=QStringLiteral("2001:0db8:a123:b541:17d2:780e:1968:7109");
            address->setProperty("text",full);settle(90);
            expect(readableInput("fieldIPv6-адрес",full),"complete manual IPv6 address is legible");
            address->setProperty("text",prior);settle();
        }else expect(false,"manual router address available");
        click("fieldАренда, с");key(Qt::Key_A,"",Qt::ControlModifier);type("320");click("v6Apply");
        expect(num(port(3,1),"lifetime")==320,"lease duration");
        show("v6Lease");b->advance(7*SEC);settle(445);
        expect(flag(port(2),"leased")&&action("v6Release"),"show DHCPv6 state");
        click("v6Release");b->advance(SEC);settle(410);
        expect(!flag(port(2),"leased")&&str(port(2),"address").isEmpty(),"release");
        click("v6Renew");b->advance(6*SEC);settle(430);
        expect(flag(port(2),"leased"),"reacquire address");
        show("v6Ping");b->advance(7*SEC);settle(1380);
        expect(action("v6Target"),"suggest destination");
        click("v6Trace");b->advance(SEC);settle(415);
        expect(action("v6Result")&&flag(probe(),"ok")&&probe()["lines"].toStringList().size()==2,"trace in two hops");
        click("v6Ping");b->advance(SEC);settle(415);
        expect(action("v6Result")&&flag(probe(),"ok")&&!flag(probe(),"trace"),"echo");
        click("v6Tab2");click("v6Flush");expect(port(1)["neighbors"].toList().isEmpty(),"flush cache");
        click("v6Tab3");click("Статический маршрут");
        expect(action("v6Route"),"show form");
        click("IPv4");expect(action("host6"),"back to IPv4");click("host6");
        expect(prop("section")=="ipv6","reopen IPv6 from config");
        b->example(-1);b->add("pc",-110,0);b->add("pc",110,0);
        b->connectPorts(1,"",2,"","auto",7);
        for(int i:{1,2})b->configure(i,{{"op","ipv6"},{"action","interface"},{"mode",2},{"index",0},{"ip","2001:db8:14::"+QString::number(i)},{"prefix",64}});
        b->advance(5*SEC);settle(300);
        click("probeTool");click("node1");click("node2");b->advance(SEC);settle(500);
        expect(flag(probe(),"ok")&&prop("pane")=="guide"&&action("probeTime")&&action("probeDetail6")&&
            num(b->probeStatus(),"family")==6&&!action("probeV4"),"toolbar IPv6-only measurement");
        click("probeDetail6");settle(300);
        expect(prop("section")=="ipv6"&&action("v6Result")&&flag(probe(),"ok"),"open the same IPv6 result without re-sending");
        show("ospf6");b->advance(10*SEC);settle(660);
        auto o6=[&](){return b->ipv6Info(4)["ospf"].toMap();};
        expect(prop("protocolPage")=="ospf6"&&num(o6(),"full")==3&&action("o6Inspect"),"OSPFv3 neighbors");
        click("o6Tab2");settle(210);expect(action("o6Edit1"),"OSPFv3 port list");
        click("o6Edit1");settle(210);expect(action("o6Mode")&&action("o6Save"),"OSPFv3 port editor");
        click("o6Advanced");expect(action("fieldHello, с")&&action("fieldInstance ID"),"OSPFv3 advanced");
        click("fieldСтоимость");key(Qt::Key_A,"",Qt::ControlModifier);type("25");click("o6Save");b->advance(SEC);settle(540);
        bool backup=false;
        for(auto raw:b->ipv6Info(4)["table"].toList()){
            auto m=raw.toMap();if(str(m,"network")=="2001:db8:20::"&&num(m,"metric")==19&&num(m,"index")==2)backup=true;
        }
        expect(backup&&num(o6(),"full")==3,"OSPFv3 SPF over backup");
        click("o6Tab3");settle(210);expect(num(o6(),"total")>5,"OSPFv3 database");
        click("o6Tab1");click("o6Exports");settle(250);
        expect(action("o6Source")&&action("o6Announce"),"OSPFv3 redistribution panel");
        if(!action("o6Source"))return 7;
        click("o6Source");settle(120);key(Qt::Key_End,"");key(Qt::Key_Return,"\r");settle(200);
        click("o6Announce");settle(150);
        expect(action("o6Always")&&action("o6ExternalType"),"default-information originate");
        click("o6Always");click("fieldМетка");type("124");settle(280);
        if(QCoreApplication::arguments().contains("--ipv6-images")){
            if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return 7;}
            QDir().mkpath(".work/netcat");
            expect(w->grabWindow().save(".work/netcat/v6-external"+QString::number(w->width())+".png"),"redistribution image");
        }
        click("o6ApplySource");b->advance(SEC);settle(600);
        auto def=[&](){return o6()["exports"].toMap()["default"].toMap();};
        expect(flag(def(),"always")&&str(def(),"tag")=="124","OSPFv3 external settings");
        auto learned=[&](){
            for(auto raw:b->ipv6Info(3)["table"].toList()){
                auto entry=raw.toMap();
                if(str(entry,"origin")=="E2"&&num(entry,"prefix")==0&&str(entry,"tag")=="124")return true;
            }
            return false;
        };
        expect(learned(),"OSPFv3 default learned over wire");
        click("o6Tab1");click("o6Exports");settle(250);expect(action("o6Always"),"restore saved external source");
        click("o6Announce");click("o6ApplySource");b->advance(SEC);settle(470);
        expect(def().isEmpty()&&!learned(),"OSPFv3 default retracted");
        click("o6Tab2");settle(210);click("o6Areas");settle(250);
        expect(action("o6Stub")&&!action("fieldСтоимость выхода"),"OSPFv3 area editor");
        if(!action("o6Stub"))return 7;
        click("o6Stub");settle(120);
        expect(action("fieldСтоимость выхода"),"cost is available on an area border");
        click("fieldСтоимость выхода");key(Qt::Key_A,"",Qt::ControlModifier);type("17");
        click("o6ApplyArea");b->advance(10*SEC);settle(590);
        expect(num(o6()["stubs"].toMap(),"10")==17&&num(o6(),"full")==2,"only area 10 lost adjacency");
        b->execute(3,"enable\nconf t\nipv6 router ospf 1\narea 10 stub\nend");
        b->advance(15*SEC);settle(620);
        auto branchCost=[&](){
            for(auto raw:b->ipv6Info(3)["table"].toList()){
                auto entry=raw.toMap();
                if(str(entry,"origin")=="I"&&num(entry,"prefix")==0)return num(entry,"metric");
            }
            return -1;
        };
        expect(branchCost()==19&&num(o6(),"full")==3,"OSPFv3 branch default from border");
        click("o6Areas");settle(230);
        expect(action("fieldСтоимость выхода"),"saved stub and cost");
        click("o6Stub");click("o6ApplyArea");
        b->execute(3,"enable\nconf t\nipv6 router ospf 1\nno area 10 stub\nend");
        b->advance(20*SEC);settle(620);
        expect(o6()["stubs"].toMap().isEmpty()&&branchCost()<0&&num(o6(),"full")==3,"remove stub default");
        click("o6Tab1");click("o6AllRoutes");settle(300);
        expect(prop("section")=="ipv6"&&action("v6OpenOspf"),"IPv6 route shortcut");
        click("v6OpenOspf");settle(290);
        expect(prop("protocolPage")=="ospf6"&&action("o6Inspect"),"back to OSPFv3");
        click("o6Inspect");settle(260);
        expect(prop("protocol")=="OSPFv3","OSPFv3 packet filter");
        auto frame=[&](QString label){
            if(!QCoreApplication::arguments().contains("--ipv6-images"))return;
            if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
            QDir().mkpath(".work/netcat");
            expect(w->grabWindow().save(".work/netcat/v6-"+label+QString::number(w->width())+".png"),"capture "+label);
        };
        show("v6Reserve");
        auto waitResult=[&](){
            for(int i=0;i<200&&b->analyzing();++i)settle(25);
            settle(175);
            expect(action("lossPlot")&&action("faultEdit"),"IPv6 failover chart");
        };
        waitResult();frame("reserve");
        auto left=item("labelBox1"),right=item("labelBox3");
        expect(left&&right&&left->mapToScene(QPointF(left->width(),0)).x()+1<right->mapToScene(QPointF(0,0)).x(),"IPv6 captions separated");
        click("faultEdit");settle(220);frame("interval");
        auto choice=[&](QString label){auto c=item(label);return c?c->property("currentIndex").toInt():-1;};
        expect(choice("faultFamily")==2&&choice("faultStep")==1&&choice("faultSeconds")==1,"preset retained family, duration and interval");
        expect(choice("faultSource")==0&&choice("faultTarget")==1,"preset retained host pair");
        click("faultStep");settle(130);key(Qt::Key_Home,"");key(Qt::Key_Return,"\r");settle(200);
        expect(choice("faultStep")==0,"select 500 ms interval");
        click("runFault");waitResult();
        expect(prop("pane")=="reserve"&&prop("probeIndex").toInt()>=6&&prop("probeIndex").toInt()<36,"new chart selection");
        show("v6Relay");b->advance(7*SEC);settle(390);frame("relay");
        expect(action("v6Relay")&&item("v6Relay")->property("checked").toBool(),"configured DHCPv6 relay");
        expect(action("fieldСервер или следующий агент")&&!action("fieldАренда, с"),"no competing local pool");
        click("v6Relay");settle(120);
        expect(!action("fieldСервер или следующий агент")&&action("fieldАренда, с"),"local pool controls");
        click("v6Relay");click("v6Apply");settle(200);
        expect(str(port(3),"relay")=="2001:db8:30::2","relay destination retained");
        show("v6Service");b->advance(7*SEC);settle(390);
        click("v6Pools");settle(200);
        expect(action("v6PoolSelect")&&action("v6PoolRemove"),"remote prefixes");frame("pools");
        if(!action("v6PoolSelect"))return 7;
        click("fieldАренда, с");key(Qt::Key_A,"",Qt::ControlModifier);type("337");click("v6PoolSave");settle(240);
        auto pools=[&](){return b->ipv6Info(5)["pools"].toList();};
        expect(num(pools().value(0).toMap(),"lifetime")==337,"remote lease duration");
        click("v6PoolSelect");settle(140);key(Qt::Key_End,"");key(Qt::Key_Return,"\r");settle(200);
        auto subnet=item("fieldСеть клиентов /64");
        expect(subnet&&subnet->property("text").toString()=="2001:db8:20::","second subnet");
        click("v6PoolRemove");settle(200);
        expect(pools().size()==1&&str(pools().value(0).toMap(),"network")=="2001:db8:10::","remove one pool");
        show("pdWan");b->advance(10*SEC);settle(410);
        expect(action("fieldИмя блока")&&action("v6PdManaged")&&action("fieldЖелаемая длина")&&
            !action("fieldНомер подсети /64"),"delegated WAN");frame("pd-ask");
        if(!action("fieldЖелаемая длина"))return 7;
        click("fieldЖелаемая длина");key(Qt::Key_A,"",Qt::ControlModifier);type("57");click("v6Apply");
        b->advance(11*SEC);settle(420);
        expect(num(port(3,2),"pdHint")==57&&str(port(3,2),"block")=="2001:db8:500::/56"&&
            action("v6Renew")&&flag(port(3,2),"leased"),"hint is not the assigned length");frame("pd-lease");
        click("v6Renew");b->advance(SEC);settle(410);expect(num(port(3,2),"pdValid")>=88,"extend prefix");
        show("pdLan");b->advance(11*SEC);settle(410);
        expect(action("fieldНомер подсети /64")&&!action("fieldЖелаемая длина"),"delegated LAN");frame("pd-lan");
        if(!action("fieldНомер подсети /64"))return 7;
        click("fieldНомер подсети /64");key(Qt::Key_A,"",Qt::ControlModifier);type("12");click("v6Apply");
        b->advance(15*SEC);settle(410);expect(str(port(3),"subnet")=="2001:db8:500:c::/64","LAN subnet changed");
        show("pdProvider");b->advance(10*SEC);settle(410);
        expect(action("v6PdSupply")&&action("v6PdGuard")&&action("fieldСеть для выдачи блоков"),"provider settings");
        if(!action("v6PdSupply"))return 7;
        center("fieldДлина блока");settle(160);frame("pd-pool");click("v6PdSupply");settle(150);
        expect(!action("v6PdGuard")&&!action("fieldСеть для выдачи блоков"),"hide pool controls");
        click("v6PdSupply");click("v6Apply");settle(400);
        expect(num(port(4),"pdCount")==1&&flag(port(4),"pdGuard"),"retain prefix assignments");frame("pd-return");
        show("v6Acl");b->advance(8*SEC);settle(400);
        frame("rules");expect(action("acl6Line10")&&action("acl6Line20"),"IPv6 rule list");
        if(!action("acl6Line10"))return 7;
        click("acl6Tab2");settle(200);click("acl6Test");settle(180);
        auto verdict=[&](){auto p=item("acl6Verdict");return p?p->property("text").toString():QString();};
        expect(verdict().contains("Не пройдёт")&&verdict().contains("10"),"IPv6 probe denial");
        auto visibleResult=[&](){
            auto scroller=item("inspectorScroll"),text=item("acl6Verdict");
            if(!text||!scroller)return false;
            auto bounds=text->mapRectToItem(scroller,text->boundingRect());
            return bounds.top()>=-1&&bounds.bottom()<=scroller->height()+1;
        };
        expect(visibleResult(),"IPv6 probe result inside visible area");
        frame("probe");
        click("fieldК порту");key(Qt::Key_A,"",Qt::ControlModifier);type("443");click("acl6Test");settle(150);
        expect(verdict().contains("Пройдёт")&&verdict().contains("20")&&visibleResult(),"IPv6 alternate service");
        click("acl6Tab1");settle(220);frame("bindings");
        auto acl=[&](){return b->access6Info(3,"GUEST6");};
        auto current=[&](){return str(acl()["ports"].toList().value(1).toMap(),"in");};
        expect(item("acl6Port")&&item("acl6Port")->property("currentIndex").toInt()==1,"selected second port");
        click("acl6Bind");settle(250);expect(current().isEmpty(),"unbind IPv6");
        click("acl6Bind");settle(250);expect(current()=="GUEST6","rebind IPv6");
        click("acl6Tab0");settle(130);click("acl6Add");settle(230);
        frame("editor");
        click("fieldПорядковый номер");type("5");
        click("fieldПорт получателя");type("80");click("acl6RuleSave");settle(230);
        auto list=acl()["entries"].toList();
        expect(list.size()==3&&str(list.value(0).toMap(),"text")=="permit tcp any any eq 80","new exception before block");
        if(action("acl6Line5")){
            click("acl6Line5");settle(180);expect(action("fieldПравило без номера"),"edit command");click("acl6RuleSave");settle(150);
        }
        expect(fits()&&w->screen()==startingScreen,"IPv6 screen maintained");
        qInfo()<<"ipv6 checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--apps-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        auto term=[&](){return b->applicationInfo(1)["terminal"].toMap();};
        auto wait=[&](){b->advance(SEC);settle(410);};
        show("ssl");wait();expect(action("showCertificate")&&flag(b->webStatus(1),"verified"),"verified certificate");
        click("showCertificate");expect(item("showCertificate")&&item("showCertificate")->property("checked").toBool(),"display certificate");
        show("sslFail");wait();expect(action("showCertificate")&&!flag(b->webStatus(1),"verified"),"name mismatch");
        show("sslServer");expect(action("certificateType")&&action("saveAccess"),"certificate settings");
        click("fieldСрок действия, дней");key(Qt::Key_A,"",Qt::ControlModifier);type("55");click("saveAccess");
        expect(num(b->applicationInfo(2),"days")==55,"change certificate");
        show("sshServer");expect(action("listenSsh")&&action("listenTelnet"),"allowed shells");
        click("listenTelnet");click("saveAccess");expect(!flag(b->applicationInfo(2),"telnet"),"disable Telnet");
        show("sshAuth");
        expect(action("consoleInput")&&item("consoleInput")->property("echoMode").toInt()>0&&!action("terminalHelp"),"masked input");
        click("consoleInput");type("2406");key(Qt::Key_Return,"\r");wait();
        expect(action("trustHost")&&action("rejectHost"),"explicit approval");
        click("rejectHost");wait();expect(!flag(term(),"active"),"key rejected");
        show("sshClient");expect(action("remoteMode")&&!action("remoteSubmit"),"require a teaching code before connecting");
        click("fieldУчебный код");type("2406");settle();expect(action("remoteSubmit"),"enable after input");click("remoteSubmit");wait();
        expect(prop("section")=="cli"&&action("trustHost"),"verify SSH host");
        if(action("trustHost")){
            auto proof=str(b->applicationInfo(2),"fingerprint");
            expect(!proof.isEmpty()&&item("terminalText")->property("text").toString().contains(proof),"key shown");
            click("trustHost");wait();expect(flag(term(),"ready"),"remote session ready");
            click("consoleInput");type("help");key(Qt::Key_Return,"\r");wait();
            auto doc=terminalDocument(item("terminalText"));
            const auto hostname=terminalColour(doc,"hostname   ");
            expect(doc&&doc->toPlainText().endsWith(b->output(1))&&b->output(1).contains("> help\nhostname   ")
                   &&hostname.isValid()&&hostname!=terminalColour(doc,"имя устройства"),"remote help follows the device prompt");
            click("consoleInput");type("ipconfig");key(Qt::Key_Return,"\r");wait();expect(b->output(1).contains("10.18.2.2"),"remote shell");
            click("openRemote");wait();expect(!flag(term(),"active"),"leave session");
        }
        show("ftpClient");click("fieldУчебный код");type("2406");settle();expect(action("remoteSubmit"),"enable after input");click("remoteSubmit");wait();
        expect(action("download-notes.txt"),"FTP list");
        if(action("download-notes.txt")){
            click("download-notes.txt");click("remoteSubmit");wait();
            expect(num(b->fileData(1,"notes.txt"),"size")>0,"FTP transfer");
            click("Мои файлы");expect(prop("section")=="files","show local folder");
        }
        qInfo()<<"apps checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--snmp-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        auto read=[&](){return b->monitoringInfo(1);};
        auto recent=[&](){return read()["latest"].toMap();};
        show("svi");expect(action("snmpSave")&&action("snmpVlan"),"management VLAN");
        click("fieldМесто установки");key(Qt::Key_A,"",Qt::ControlModifier);type("Room 8");click("snmpSave");
        expect(str(b->monitoringInfo(2),"location")=="Room 8","change installation location");
        show("snmp");expect(action("snmpRun"),"start poll");
        click("snmpRun");b->advance(5*SEC);settle(300);
        expect(flag(read(),"polling")&&flag(recent(),"ok")&&str(recent(),"name")=="Fa0/2","load status");
        expect(b->configure(6,{{"op","line"},{"enabled",false}}),"unplug port");
        b->advance(4*SEC);settle(300);expect(num(recent(),"oper")==2,"see down state");
        click("snmpTab3");settle(300);
        expect(num(read()["notices"].toList().value(0).toMap(),"kind")==3,"linkDown notification");
        click("Очистить журнал");expect(read()["notices"].toList().isEmpty(),"clear trap log");
        click("snmpTab0");click("snmpStop");expect(!flag(read(),"polling"),"stop poll");
        click("snmpTab1");click("snmpRun");b->advance(SEC);settle(350);
        expect(str(read()["results"].toList().value(0).toMap(),"name")=="sysName","numeric query");
        click("Продолжить");b->advance(SEC);settle(350);
        expect(str(read()["results"].toList().value(0).toMap(),"name")=="sysLocation","next field");
        show("trafficChart");b->advance(12*SEC);settle(450);
        auto points=read()["samples"].toList();
        bool traffic=false;for(auto v:points)traffic|=v.toMap()["in"].toDouble()>100000;
        expect(traffic&&points.size()>=10,"live camera history");
        qInfo()<<"snmp checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--bgp-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(510);};
        auto peer=[&](){return b->info(3)["bgp"].toMap()["peers"].toList().value(0).toMap();};
        show("bgpLive");
        auto info=peer();
        expect(str(info,"state")=="Established"&&flag(info,"refresh")&&num(info,"maximum")==25,"live session limits");
        click("bgpRefresh-192.0.2.2");b->advance(SEC);settle(420);
        expect(num(peer(),"asked")==1&&str(peer(),"state")=="Established","soft refresh button");
        click("Пути");expect(item("pathReason0"),"received paths");
        click("Фильтры");click("bgpFilterExample");click("bgpFilterApply");settle(200);
        expect(b->info(3)["bgp"].toMap()["filters"].toList().size()==2,"create list");
        click("Соседи");click("editBgp-192.0.2.2");settle();
        auto maximum=item("fieldЛимит сетей");
        if(maximum){
            click("fieldЛимит сетей");key(Qt::Key_A,"",Qt::ControlModifier);type("55");click("applyBgpPeer");settle();
        }
        expect(num(peer(),"maximum")==55&&str(peer(),"inList")=="LAN"&&num(peer(),"asked")==1,"edit keeps filter and session");
        click("editBgp-192.0.2.2");click("bgpTransport");settle(150);
        click("bgpTtlMode");key(Qt::Key_Home,"");key(Qt::Key_Down,"");key(Qt::Key_Return,"\\r");settle(120);
        expect(item("bgpHops")&&item("bgpFromPort"),"external hop count and source");
        click("bgpPassive");click("applyBgpPeer");b->advance(18*SEC);settle(500);
        expect(num(peer(),"multihop")==2&&flag(peer(),"passive")&&str(peer(),"state")=="Established","passive eBGP reconnects with multihop TTL");
        click("editBgp-192.0.2.2");settle(150);
        auto classic=item("bgpClassic");
        expect(classic&&classic->isVisible(),"BGP compatibility in connection settings");
        if(!classic||!classic->isVisible())return 7;
        // findItem deliberately skips disabled controls. Track the same
        // visible checkbox across the transition, including its lifetime.
        QPointer<QQuickItem> offer6=item("bgpEnable6");
        expect(offer6&&offer6->isEnabled(),"BGP can offer IPv6 before compatibility");
        click("bgpClassic");settle(110);
        expect(offer6&&offer6->isVisible()&&!offer6->isEnabled(),"classic BGP cannot offer IPv6");
        click("applyBgpPeer");b->advance(18*SEC);settle(500);
        expect(flag(peer(),"classic")&&!flag(peer(),"as4")&&!flag(peer(),"refresh")&&str(peer(),"state")=="Established","two-byte BGP session");
        click("editBgp-192.0.2.2");settle(150);
        expect(item("bgpClassic")&&item("bgpClassic")->property("checked").toBool(),"classic mode restored in form");
        click("bgpClassic");settle(110);
        expect(item("bgpEnable6"),"IPv6 can be offered again");
        click("applyBgpPeer");b->advance(18*SEC);settle(500);
        expect(!flag(peer(),"classic")&&flag(peer(),"as4")&&flag(peer(),"refresh")&&str(peer(),"state")=="Established","BGP extensions restored");
        show("reflectPath");
        expect(item("pathReason0")&&b->presetKey()=="23-reflector","guided reflection path");
        expect(str(b->info(3)["bgp"].toMap()["paths"].toList().value(0).toMap(),"originator")=="10.0.0.5","originator preserved");
        show("reflectList");expect(item("bgpFilterApply")&&b->presetKey()=="23-reflector","guided filter");
        show("areaDB");expect(b->presetKey()=="24-areas"&&prop("protocolPage")=="ospf","guided area database");
        auto frame=[&](QString label){
            if(!QCoreApplication::arguments().contains("--bgp-images"))return;
            if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
            QDir().mkpath(".work/netcat");
            expect(w->grabWindow().save(".work/netcat/mp6-"+label+QString::number(w->width())+".png"),"capture "+label);
        };
        show("mp6Path");b->advance(5*SEC);settle(450);
        expect(b->presetKey()=="38-mp6"&&item("bgpFamily1"),"MP-BGP exercise");
        if(!item("bgpFamily1")){frame("missing");return 7;}
        click("bgpFamily1");settle(250);
        auto reason=item("pathReason0");
        expect(reason&&reason->property("text").toString().contains("fe80:"),"IPv6 next hop shown");frame("path");
        click("Фильтры");click("bgpFilterExample");click("bgpFilterApply");settle(200);
        expect(b->info(3)["bgp"].toMap()["filters6"].toList().size()==1,"IPv6 policy editor");
        click("Сети");settle(250);
        expect(item("applyBgpNetwork"),"IPv6 prefix announcement");frame("networks");
        show("mp6Peer");b->advance(5*SEC);settle(450);
        click("editBgp-10.31.0.1");settle(250);
        expect(item("bgpSelf6")&&item("bgpOut6"),"separate IPv6 next-hop and filter controls");
        click("bgpSelf6");settle(240);frame("peer");
        click("applyBgpPeer");b->advance(3*SEC);settle(280);
        auto paths=b->info(3)["bgp"].toMap()["paths6"].toList();
        expect(paths.size()==1&&!flag(paths.value(0).toMap(),"resolved")&&num(peer(),"received")==1,"one address family lost only");
        click("editBgp-10.31.0.1");click("bgpSelf6");click("applyBgpPeer");b->advance(3*SEC);
        expect(flag(b->info(3)["bgp"].toMap()["paths6"].toList().value(0).toMap(),"resolved"),"restored IPv6 family");
        show("bgpLive");click("editBgpProcess");click("bgpAdvanced");
        for(auto name:{"fieldKeepalive, с","fieldHold Time, с"}){
            click(name);key(Qt::Key_A,"",Qt::ControlModifier);type("0");
        }
        click("startBgp");settle();
        auto timers=b->info(3)["bgp"].toMap();
        expect(num(timers,"keep",-1)==0&&num(timers,"hold",-1)==0,"disable BGP timers");
        click("editBgpProcess");
        if(!item("fieldKeepalive, с"))click("bgpAdvanced");
        for(auto name:{"fieldKeepalive, с","fieldHold Time, с"}){
            auto field=item(name);
            expect(field&&field->property("text").toString()=="0","reopen timer without a default");
        }
        qInfo()<<"bgp checks"<<passed<<"failed"<<failed;return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--ospf-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(350);};
        auto fill=[&](QString label,QString value){click(label);key(Qt::Key_A,"",Qt::ControlModifier);type(value);};
        auto state=[&](){return b->routingInfo(3,"ospf");};
        show("ospfLive");b->advance(SEC);settle(400);
        expect(item("ospfPeer0")&&item("ospfDatabase")&&item("ospfRules"),"OSPF overview");
        if(!item("ospfPeer0"))return 7;
        auto at=center("ospfPeer0");mouse(at,QEvent::MouseMove,Qt::NoButton);
        mouse(at,QEvent::MouseButtonPress,Qt::LeftButton);
        b->advance(2*SEC);settle(530);
        mouse(at,QEvent::MouseButtonRelease,Qt::NoButton);settle(100);
        expect(item("ospfPeer0")&&item("ospfPeer0")->property("symbol").toString()=="caret-down","hold through timer update");
        click("ospfDatabase");expect(item("ospfRecord0")&&item("ospfFilter"),"LSA table");
        click("ospfRecord0");expect(item("ospfRecord0")->property("symbol").toString()=="caret-down","LSA details");
        click("ospfCounters");expect(item("ospfCounters")->property("symbol").toString()=="caret-down","counters");
        click("igpOverview");click("ospfRules");expect(item("ospfStatic")&&item("ospfPolicyApply"),"OSPF network options");
        click("ospfStatic");fill("fieldМетрика","28");fill("fieldРавных путей (ECMP)","5");click("ospfPolicyApply");
        expect(num(state(),"metric")==28&&num(state(),"paths")==5&&flag(state(),"statics"),"save external settings");
        click("ospfRules");click("ospfRanges");fill("fieldИсходная область","1");fill("fieldОбщий диапазон","10.3.0.0/16");click("ospfAddRange");
        expect(state()["ranges"].toList().size()==1,"create range");
        show("ospfPort");expect(item("fieldHello, с")&&item("ospfMedia"),"link parameters");
        fill("fieldDead, с","1");click("igpApply");expect(item("igpApply")&&num(state()["ports"].toList().value(1).toMap(),"dead")==8,"reject impossible timer");
        fill("fieldDead, с","10");click("igpApply");expect(item("ospfDatabase")&&num(state()["ports"].toList().value(1).toMap(),"dead")==10,"apply timer");
        show("ospfRoutes");
        // Full adjacency precedes the updated Router-LSA. Allow the 5 s
        // MinLSInterval and one more second for flooding and SPF.
        for(int step=0;step<24&&num(b->routingInfo(3,"ospf",true),"count")==0;++step)
            b->advance(250*MS);
        b->play(false,5); // Publish the current table without waiting for the UI sampling timer.
        expect(item("igpRoutes")&&num(b->routingInfo(3,"ospf",true),"count")==1,"OSPF route");
        auto routePane=item("interiorPane");
        const auto learned=routePane?routePane->property("live").toMap()["learned"].toList():QVariantList{};
        const auto path=learned.value(0).toMap();
        expect(routePane&&routePane->property("page").toInt()==2&&learned.size()==1
               &&str(path,"prefix")=="10.0.2.0/24"&&str(path,"next")=="10.0.1.2","OSPF route shown via R4");
        if(!allowedDisplay)return 8;
        auto frame=[&](QString label){
            if(!QCoreApplication::arguments().contains("--ospf-images"))return;
            if(w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){++failed;return;}
            QDir().mkpath(".work/netcat");
            expect(w->grabWindow().save(".work/netcat/nssa-"+label+QString::number(w->width())+".png"),"capture "+label);
        };
        auto choose=[&](QString name,int index){
            click(name);settle(150);key(Qt::Key_Home,"");
            for(int i=0;i<index;++i)key(Qt::Key_Down,"");
            key(Qt::Key_Return,"\r");settle(160);
            auto obj=item(name);
            expect(obj&&obj->property("currentIndex").toInt()==index,name+" choice "+QString::number(index));
        };
        show("ospfPort");
        fill("fieldОбласть OSPF","7");settle(220);
        frame("before");choose("ospfAreaKind",2);settle(140);
        choose("ospfNssaDefault",1);
        click("ospfNssaAlways");settle(120);frame("port");
        click("igpApply");settle(210);
        auto nssa=state()["nssa"].toMap()["7"].toMap();
        expect(flag(nssa,"always")&&flag(nssa,"defaultRoute"),"NSSA options stored");
        show("ospfNssa");b->advance(51*SEC);settle(420);
        expect(b->presetKey()=="37-nssa"&&item("ospfDatabase")&&item("nssaRole0"),"election visible");
        if(!item("ospfDatabase")){frame("missing");return 7;}
        frame("overview");
        click("ospfDatabase");settle(180);
        choose("ospfFilter",6);
        choose("ospfAreaFilter",2);
        auto pane=item("interiorPane");
        auto details=[&](){return pane?pane->property("details").toMap():Map{};};
        expect(num(details(),"matched")==1&&item("ospfRecord0"),"Type-7 scope");
        if(item("ospfRecord0"))click("ospfRecord0");
        settle(120);frame("database");
        choose("ospfAreaFilter",1);expect(num(details(),"matched")==0,"NSSA advertisements stay out of area 0");
        choose("ospfFilter",5);expect(num(details(),"matched")==1,"one translation in area 0");
        show("eiShares");b->advance(10*SEC);settle(420);
        auto ei=[&](){return b->routingInfo(3,"eigrp");};
        auto shares=[&](){
            for(auto raw:b->routingInfo(3,"eigrp",true)["alternatives"].toList())
                if(str(raw.toMap(),"prefix")=="10.43.2.0/24")return num(raw.toMap(),"shares");
            return 0;
        };
        expect(item("eiRules")&&shares()==3,"variance weights before edit");
        if(!item("eiRules"))return 7;
        click("eiRules");settle(130);frame("shares-policy");
        expect(item("fieldVariance")&&item("eiPolicyApply")&&item("eiMin"),"EIGRP settings");
        if(!item("fieldVariance"))return 7;
        fill("fieldVariance","129");click("eiPolicyApply");settle(160);
        expect(num(ei(),"variance")==3&&item("fieldVariance"),"reject high variance");
        fill("fieldVariance","2");click("eiPolicyApply");b->advance(SEC);settle(430);
        expect(num(ei(),"variance")==2&&shares()==1,"exclude path at boundary");
        click("igpOverview");click("eiRules");fill("fieldVariance","3");
        choose("eiStub",1);click("eiPolicyApply");b->advance(5*SEC);settle(430);
        expect(num(ei(),"role")==1&&shares()==3,"branch keeps receiving paths");frame("shares-dual");
        click("igpEdit");choose("igpPort",1);click("igpAdvanced");settle(160);
        expect(item("fieldHello EIGRP, с")&&item("fieldHold, с"),"EIGRP timers");
        if(!item("fieldHold, с"))return 7;
        fill("fieldHello EIGRP, с","3");fill("fieldHold, с","9");click("igpApply");b->advance(SEC);settle(400);
        auto eiPort=ei()["ports"].toList().value(1).toMap();
        expect(num(eiPort,"eiHello")==3&&num(eiPort,"eiHold")==9&&num(ei(),"variance")==3,"save EIGRP timers separately");
        expect(b->openPreset("43-rip"),"RIPv2 lab");b->advance(8*SEC);settle(230);
        click("sampleStep0");settle(400);
        auto rip=[&](){return b->routingInfo(3,"rip",false);};
        auto ways=[&](){
            int n=0;
            for(auto raw:b->routingInfo(3,"rip",true)["database"].toList())
                if(str(raw.toMap(),"prefix")=="172.24.20.0/24"&&!flag(raw.toMap(),"gone"))++n;
            return n;
        };
        expect(item("ripNetwork0")&&item("ripTime0")&&ways()==2,"RIP route timers");frame("rip-paths");
        if(!item("ripTime0"))return 7;
        click("igpOverview");settle(145);
        expect(item("ripSpeaker0")&&item("ripSpeaker1")&&item("ripFull"),"RIP updates from both peers");
        click("ripRules");settle(165);
        expect(item("ripDefault")&&item("ripSummary")&&item("fieldТайм-аут"),"RIP policy");frame("rip-policy");
        if(!item("fieldТайм-аут"))return 7;
        fill("fieldТайм-аут","4");click("ripApply");settle(140);
        expect(num(rip(),"invalid")==24&&item("fieldТайм-аут"),"reject short timer");
        click("ripReset");fill("fieldРавных путей","1");click("ripApply");b->advance(SEC);settle(360);
        expect(num(rip(),"paths")==1&&num(rip(),"invalid")==180&&ways()==1,"single RIP path");
        click("igpEdit");choose("igpPort",1);choose("ripHorizon",1);click("igpApply");settle(155);
        expect(num(rip()["ports"].toList().value(1).toMap(),"horizon")==1,"split horizon policy");
        expect(b->openPreset("43-rip"),"RIP restart");b->advance(8*SEC);settle(200);
        click("sampleStep5");settle(200);expect(item("ripReset"),"guide takes you to timers");
        expect(b->openPreset("44-quick"),"HSRPv2 lab");b->advance(9*SEC);settle(310);
        click("sampleStep0");settle(340);
        auto gateway=[&](){return b->info(4)["standby"].toList().value(0).toMap();};
        expect(item("hsrpVersion")&&item("hsrpCountdown")&&str(gateway(),"role")=="Standby","show standby expiry");
        if(!item("hsrpCountdown"))return 7;
        mouse(QPointF(197,329),QEvent::MouseMove,Qt::NoButton);settle(300);
        frame("hsrp-role");
        click("hsrpDetails");settle(110);
        expect(item("hsrpQuick")&&item("fieldHello, мс")&&item("hsrpCost0"),"read HSRP port settings");
        if(!item("hsrpCost0"))return 7;
        fill("fieldHold, мс","30");click("applyStandby");settle(190);
        expect(num(gateway(),"holdMs")==900,"bad HSRP timer cannot alter live role");
        click("hsrpQuick");settle(150);
        click("addHsrpLine");settle(210);
        fill("hsrpCost1","22");frame("hsrp-tracking");click("applyStandby");settle(380);
        expect(num(gateway(),"effective")==78&&gateway()["tracks"].toList().size()==2,"sum decrements of offline lines");
        expect(b->example(34),"create independent HSRPv2 group");settle(220);
        click("node4");click("routerProtocols");settle(200);
        choose("hsrpVersion",1);fill("fieldГруппа","4095");fill("fieldВиртуальный IP","10.16.0.17");
        click("hsrpDetails");click("hsrpQuick");click("applyStandby");settle(250);
        expect(num(gateway(),"version")==2&&num(gateway(),"group")==4095&&num(gateway(),"holdMs")==900,"create fast group from scratch");
        expect(b->openPreset("45-circuit"),"access switch lab");b->advance(10*SEC);settle(300);
        if(b->presetKey()!="45-circuit")return 7;
        click("node3");click("protectionTab");settle(260);
        auto ruleState=[&](){return b->info(3)["protection"].toMap();};
        auto clientPort=[&](){return b->info(3)["ports"].toList().value(0).toMap();};
        expect(item("protectionLine")&&num(ruleState(),"total")==2,"both DHCP clients attached");
        choose("protectionPort",0);
        if(!item("fieldЛимит DHCP, пакетов/с"))return 7;
        fill("fieldЛимит DHCP, пакетов/с","1");click("protectGlobal");settle(190);
        expect(item("protectCircuit")&&item("protectDst")&&item("protectSrc")&&item("retryCause1"),"additional validation options");
        if(!item("retryCause1"))return 7;
        click("protectDst");click("retryCause1");settle(180);
        frame("circuit-rules");
        click("applyProtection");settle(300);
        expect(num(ruleState(),"validation")==1&&flag(ruleState(),"circuit")&&num(clientPort(),"dhcpLimit")==1,"limit and validation applied");
        expect(ruleState()["recovery"].toStringList()==QStringList{"dhcp-rate-limit"},"recovery edited in form");
        b->execute(1,"ipconfig /release");b->advance(100*MS);b->execute(1,"ipconfig /renew");b->advance(100*MS);settle(650);
        expect(item("recoverPort")&&str(clientPort(),"fault")=="dhcp-rate-limit","fault and recovery action");
        if(!item("recoverPort"))return 7;
        fill("fieldЛимит DHCP, пакетов/с","8");click("applyProtection");settle(250);
        expect(num(clientPort(),"dhcpLimit")==8&&!flag(clientPort(),"up"),"an edit does not silently re-enable a port");
        auto target=center("recoverPort");mouse(target,QEvent::MouseMove,Qt::NoButton);settle(160);
        frame("circuit-tripped");
        click("recoverPort");b->advance(9*SEC);settle(600);
        expect(flag(clientPort(),"up")&&num(ruleState(),"total")==2,"reconnected client obtains address");
        expect(!item("recoverPort"),"recovery action gone");
        qInfo()<<"ospf checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--provider-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        auto data=[&](int id){return b->providerInfo(id);};
        auto fill=[&](QString label,QString value){click(label);key(Qt::Key_A,"",Qt::ControlModifier);type(value);};
        show("vrf");expect(prop("selected")=="5"&&action("mplsPort0")&&action("vrfName"),"open VRF");
        fill("vrfName","Mirror");click("vrfAdd");settle(150);
        expect(data(5)["domains"].toList().size()==3,"create table");
        click("mplsPort3");expect(action("mplsMode"),"edit one port");
        click("mplsSavePort");expect(action("mplsPort3"),"port editor return");
        click("mplsTab1");click("mplsAdd");expect(action("labelNet")&&action("savePush"),"edit push route");
        fill("labelNet","172.22.0.0");fill("labelHop","192.0.2.2");fill("labelStack","600,212");
        click("savePush");expect(data(5)["routes"].toList().size()==3,"save push");
        click("mplsTab2");click("mplsAdd");expect(action("saveLabel")&&action("labelOutput"),"open swap");
        fill("labelInput","401");fill("labelOutput","501");fill("labelNext","192.0.2.2");click("saveLabel");
        expect(data(5)["bindings"].toList().size()==3&&action("mplsEdit2"),"save swap");
        click("mplsEdit2");expect(action("labelRemove"),"load saved binding");click("labelRemove");
        expect(data(5)["bindings"].toList().size()==2,"remove swap");
        show("ldp");b->advance(SEC);settle(760);
        expect(action("labelId")&&num(data(4),"established")==2,"show sessions");
        click("labelId");fill("ldpId","192.0.2.77");click("saveLdp");b->advance(10*SEC);settle(760);
        expect(str(data(4),"identifier")=="192.0.2.77"&&num(data(4),"established")==2,"LDP reestablished");
        click("mplsTab2");expect(action("mplsAdd")&&!action("mplsEdit0"),"dynamic read-only");
        expect(b->probe(1,2),"ping through core");b->advance(SEC);
        expect(num(b->probeStatus(),"received")==1&&!b->events("MPLS",0).empty(),"transport");
        show("vpnv4");b->advance(28*SEC);settle(660);
        expect(num(data(5),"vpnActive")==1&&num(data(5),"vpnTotal")==4&&action("vpnSetup-Luna"),"VPNv4 table");
        click("vpnSetup-Luna");settle(190);
        expect(action("vpnImport")&&action("vpnExport")&&action("vpnRd"),"VPNv4 form");
        fill("fieldRT импорта","65000:999");click("vpnSave");b->advance(SEC);settle(520);
        expect(b->probe(1,2),"VPNv4 isolated ping");b->advance(2*SEC);
        expect(num(b->probeStatus(),"received")==0&&num(data(5),"vpnTotal")==4,"blocked VRF import");
        click("vpnSetup-Luna");click("vpnMirror");click("vpnSave");b->advance(SEC);settle(520);
        expect(b->probe(1,2),"VPNv4 restored ping");b->advance(SEC);
        expect(num(b->probeStatus(),"received")==1,"restored VRF import");
        w->setProperty("section","config");settle(300);
        expect(action("addLoopback"),"loopback configuration");
        click("addLoopback");settle(340);
        auto lo=b->info(5)["ports"].toList().last().toMap();
        expect(prop("desiredPort")=="Loopback1"&&str(lo,"name")=="Loopback1"&&flag(lo,"loopback"),"loopback auto-select");
        expect(action("fieldIPv4"),"loopback address input");
        qInfo()<<"provider checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--ipsec-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        if(!vpn::wireAvailable)return 0;
        auto settings=[&](int id){return b->info(id)["tunnels"].toMap()["profiles"].toList().value(0).toMap();};
        show("ipsec");expect(action("startIke")&&prop("selected")=="3","IPsec panel");
        click("startIke");b->advance(SEC);settle(300);
        expect(flag(settings(3),"ready")&&str(settings(3),"spiIn")==str(settings(5),"spiOut"),"negotiate both sides");
        click("tunnelDetail");expect(action("spiIn")&&action("spiOut"),"show SPI");
        auto oldSpi=str(settings(3),"spiIn");click("startIke");b->advance(SEC);settle(300);
        expect(oldSpi!=str(settings(3),"spiIn"),"new pair of SAs");
        expect(b->probe(1,2),"inner traffic");b->advance(SEC);settle(220);
        click("espInspect");settle(220);
        expect(prop("protocol")=="ESP"&&w->property("packet").toInt()>0,"open captured ESP");
        show("ikeReady");expect(action("ikeInspect"),"details shortcut");
        click("ikeInspect");settle(180);expect(prop("protocol")=="IKEv2"&&w->property("packet").toInt()>0,"open negotiation");
        show("ikeForm");expect(action("saveTunnel")&&action("clampTunnel"),"IPsec edit");
        click("saveTunnel");expect(str(settings(3),"protocol")=="ipsec"&&num(settings(3),"mtu")==1446,"settings preserved");
        show("vpnForm");expect(action("IPsec")&&action("tunnelDestination"),"IPsec offered");
        click("IPsec");click("tunnelDestination");key(Qt::Key_End,"");key(Qt::Key_Return,"\r");settle(170);
        click("suggestSite");click("mirrorSite");click("saveTunnel");settle(175);
        expect(str(settings(3),"protocol")=="ipsec"&&str(settings(5),"protocol")=="ipsec","automatic pair");
        b->probe(1,2);b->advance(SEC);settle(200);
        expect(num(b->probeStatus(),"received")==1&&flag(settings(5),"ready"),"auto IPsec traffic");
        show("natOffice");b->advance(SEC);settle(230);
        expect(flag(settings(3),"natTraversal")&&flag(settings(5),"remoteNat")&&action("vpnNatStatus"),"detected translated path");
        click("authInspect");settle(185);
        auto captured=b->hop(w->property("packet").toInt());
        expect(prop("protocol")=="IKEv2"&&str(captured,"summary").startsWith("IKE_AUTH")&&str(captured,"summary").contains("NAT-T"),"open actual IKE_AUTH");
        show("natPublic");b->advance(23*SEC);settle(350);
        expect(action("natInspect")&&num(settings(5),"natReceived")>0,"keepalive after idle");
        click("natInspect");settle(180);
        expect(prop("protocol")=="NAT-T"&&w->property("packet").toInt()>0,"open one-byte NAT keepalive");
        show("natForm");expect(action("fieldСвой адрес после NAT"),"address field");
        click("saveTunnel");expect(str(settings(3),"publicIp")=="198.51.100.1"&&num(settings(3),"mtu")==1438,"translated profile preserved");
        qInfo()<<"ipsec checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--letters-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        b->example(26);settle();
        click("storyStart");
        auto page=[&](){auto story=item("arpStory");return story?story->property("page").toInt():-1;};
        auto visits=[&](){return b->lesson()["inspected"].toList().size();};
        auto inside=[&](QString label){
            auto e=item(label);if(!e)return false;
            auto p=e->mapRectToScene(e->boundingRect());
            return p.width()>30&&p.height()>17&&w->contentItem()->boundingRect().contains(p);
        };
        expect(page()==0&&prop("modal")=="letter","open simple example");
        expect(inside("storyNext"),"visible first action");
        click("storyNext");expect(page()==1&&inside("letterBox3"),"all mailboxes inside the window");
        click("letterBox1");expect(page()==1&&item("arpStory")&&item("arpStory")->property("missed").toBool(),"gentle retry");
        click("letterBox3");expect(page()==1&&!visits()&&!b->count(),"unrelated click cannot give credit");
        click("letterBox2");expect(page()==2&&!visits(),"deliver a note");
        click("storyNext");expect(page()==3&&visits()==1&&b->events("ARP",0).size()==2,"first real ARP exchange");
        expect(action("storyDetail"),"optional packet details");
        click("storyDetail");expect(action("storyReturn")&&action("Байты"),"byte inspector embedded");
        click("Байты");click("storyReturn");expect(page()==3&&visits()==1,"back to the same question");
        click("storyNext");expect(page()==4&&visits()==1,"unicast ARP answer");
        click("storyNext");expect(page()==5&&visits()==2,"ICMP is another message");
        click("storyBack");expect(page()==4&&visits()==2,"back does not reset");
        click("storyNext");click("storyNext");
        expect(page()==6&&b->events("ICMP",0).size()==2,"ICMP reply");
        click("storyNext");expect(page()==7&&b->events("ARP",0).size()==2&&b->events("ICMP",0).size()==4,"two fewer frames on repeat");
        expect(inside("storyNext"),"finish is visible");
        click("storyNext");
        expect(prop("modal")=="success"&&action("successStay"),"offer the next assignment");
        click("successStay");
        expect(prop("modal").isEmpty()&&prop("pane")=="lab"&&num(b->bestResult(),"stars")==3,"full credit despite retry");
        click("storyAgain");expect(page()==0,"repeat for past solutions");
        click("storyNext");
        if(auto box=item("letterBox2")){box->forceActiveFocus();key(Qt::Key_Return,"\r");settle();}
        expect(page()==2,"keyboard selection");
        click("storyNext");expect(page()==3&&b->events("ARP",0).size()==4,"fresh exchange retains history");
        click("Закрыть  ·  Esc");expect(num(b->bestResult(),"stars")==3,"awards survive partial replay");
        b->example(26);settle();
        click("hint0");settle(125);click("hintLink0-0");
        expect(page()==0,"direct link from hint");
        click("Закрыть  ·  Esc");
        b->example(1);settle();click("walkLink");
        expect(page()==0,"first cable has an optional simple introduction");
        click("storyNext");click("letterBox2");for(int i=0;i<5;++i)click("storyNext");
        expect(page()==7&&!b->count()&&!visits(),"introduction is isolated from other tasks");
        click("storyNext");expect(prop("modal").isEmpty()&&prop("pane")=="lab","back to cable exercise");
        show("letterNight");expect(page()==7&&inside("storyNext"),"comparison in dark mode");
        qInfo()<<"letters checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--basics-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        int id=0;
        auto start=[&](int n){
            id=n;expect(b->example(n),QString("start %1").arg(id));settle(150);
            expect(action("coachAction")&&prop("pane")=="lab",QString("guide %1").arg(id));
        };
        auto textOf=[&](QString name){auto obj=item(name);return obj?obj->property("text").toString():QString();};
        auto act=[&]{click("coachAction");};
        auto next=[&]{
            if(action("deviceNext"))click("deviceNext");
            else click("coachNext");
            expect(prop("pane")=="lab",QString("return lesson %1").arg(id));
        };
        auto end=[&](bool already=false){
            if(!already){
                if(id<=8||id==13||(id>=24&&id<=33)||id==45){
                    settle(175);
                    auto meter=w->property("learning").value<QObject*>();
                    if(meter&&meter->property("fill").toDouble()!=3)
                        qWarning()<<"before grading"<<id<<meter->property("checks").value<QJSValue>().toVariant();
                    expect(meter&&meter->property("fill").toDouble()==3,QString("all observed steps in lesson %1").arg(id));
                }
                if(action("backToLesson"))click("backToLesson");
                click("Проверить решение");
            }
            settle(130);
            expect(prop("modal")=="success"&&action("successNext"),QString("end screen for %1").arg(id));
            if(action("successStay"))click("successStay");
            expect(num(b->bestResult(),"stars")==3&&action("nextLesson"),QString("3 stars for %1").arg(id));
        };
        auto study=[&]{
            auto t=w->property("study").value<QObject*>();
            if(!t)return QVariantMap{};
            auto data=t->property("feedback");
            if(data.canConvert<QJSValue>())return data.value<QJSValue>().toVariant().toMap();
            return data.toMap();
        };
        auto ready=[&]{
            b->advance(SEC);settle(250);
            auto mark=study();bool ok=mark["ok"].toBool();
            if(!ok)qWarning()<<"lesson"<<id<<"step"<<textOf("stepStatus")<<"outcome"<<mark;
            expect(ok,QString("explain step result %1").arg(id));
        };
        auto send=[&](QString prefix){
            act();expect(textOf("consoleInput").startsWith(prefix),"draft "+prefix);
            click("sendCommand");b->advance(5*SEC);settle(150);
        };
        auto apply=[&](QString save="Применить",bool open=true){
            if(open)act();
            expect(action("moreStudyFields"),QString("focused %1").arg(id));
            click("fillExample");click(save);ready();
        };
        auto ping=[&]{act();ready();expect(b->probeStatus()["received"].toInt()>0,QString("reply in %1").arg(id));};
        auto typeField=[&](QString name,QString value){
            click(name);key(Qt::Key_A,"",Qt::ControlModifier);type(value);
        };
        auto cable=[&](int dest){
            act();click("node"+QString::number(dest));b->advance(3*SEC);settle(175);
            expect(prop("pane")=="wire",QString("connected %1").arg(id));
        };
        start(1);cable(2);next();send("ping 192.168.1.2");next();ping();end();
        start(24);act();click("Включить");ready();next();ping();end();
        start(2);click("whyStep");expect(action("stepTip"),"free help");act();
        expect(!action("host6")&&!action("addressMethod")&&!action("fieldDNS-сервер"),"only two fields");
        click("fillExample");
        expect(textOf("fieldIPv4")=="192.168.1.10"&&str(b->info(1),"ip").isEmpty(),"example is editable until applied");
        click("moreStudyFields");expect(action("host6")&&action("fieldDNS-сервер"),"expert fields restored");
        click("moreStudyFields");expect(!action("host6")&&textOf("fieldIPv4")=="192.168.1.10","draft survives");
        click("Применить");ready();next();act();typeField("fieldIPv4","192.168.1.10");click("Применить");
        settle(150);expect(!study()["ok"].toBool(),"duplicate IP not green");
        typeField("fieldIPv4","192.168.1.37");click("Применить");ready();next();ping();end();
        start(3);cable(3);next();cable(3);next();ping();next();act();expect(prop("section")=="table","switch table");end();
        start(32);
        for(int i=0;i<3;i++){
            act();
            auto canvas=item("board");
            if(canvas)clickAt(canvas->mapToScene({canvas->width()*(i==0?.23:i==1?.75:.5),canvas->height()*(i==2?.29:.6)}));
            expect(b->devices().size()==i+1,QString("place device %1").arg(i));
            if(action("backToLesson"))click("backToLesson");
            next();
        }
        cable(3);next();cable(3);next();apply();next();apply();next();ping();end();
        start(25);act();expect(action("prefix24")&&textOf("subnetConclusion").contains("за границей"),"prefix bounds");
        click("prefix24");expect(textOf("subnetConclusion").contains("одной сети"),"larger range");
        click("subnetNext");expect(textOf("fieldПрефикс")=="25","preview did not apply changes");
        apply("Применить",false);next();ping();end();
        start(5);apply();next();apply();next();ping();end();
        start(27);act();expect(textOf("fieldIPv4")=="10.5.0.1","read gateway");next();apply();next();ping();next();send("tracert ");end();
        start(30);act();expect(textOf("subnetConclusion").contains("14"),"14 usable");
        click("prefix26");expect(textOf("subnetConclusion").contains("62"),"62 usable");
        click("prefix27");expect(textOf("subnetConclusion").contains("30")&&textOf("subnetNext")=="К настройке ПК1","smallest usable");
        click("subnetNext");apply("Применить",false);next();send("ping 192.168.9.1");end();
        qInfo()<<"basics checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--school-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        int id=0;
        auto start=[&](int n){
            id=n;expect(b->example(n),QString("start %1").arg(id));settle(150);
            expect(action("coachAction")&&prop("pane")=="lab",QString("guide %1").arg(id));
        };
        auto textOf=[&](QString name){auto obj=item(name);return obj?obj->property("text").toString():QString();};
        auto act=[&]{click("coachAction");};
        auto next=[&]{
            if(action("deviceNext"))click("deviceNext");
            else click("coachNext");
            expect(prop("pane")=="lab",QString("return lesson %1").arg(id));
        };
        auto end=[&](bool already=false){
            if(!already){
                if(id<=8||id==13||(id>=24&&id<=33)){
                    settle(175);
                    auto meter=w->property("learning").value<QObject*>();
                    if(meter&&meter->property("fill").toDouble()!=3)
                        qWarning()<<"before grading"<<id<<meter->property("checks").value<QJSValue>().toVariant();
                    expect(meter&&meter->property("fill").toDouble()==3,QString("all observed steps in lesson %1").arg(id));
                }
                if(action("backToLesson"))click("backToLesson");
                click("Проверить решение");
            }
            settle(130);
            expect(prop("modal")=="success"&&action("successNext"),QString("end screen for %1").arg(id));
            if(action("successStay"))click("successStay");
            expect(num(b->bestResult(),"stars")==3&&action("nextLesson"),QString("3 stars for %1").arg(id));
        };
        auto study=[&]{
            auto t=w->property("study").value<QObject*>();
            if(!t)return QVariantMap{};
            auto data=t->property("feedback");
            if(data.canConvert<QJSValue>())return data.value<QJSValue>().toVariant().toMap();
            return data.toMap();
        };
        auto ready=[&]{
            b->advance(SEC);settle(250);
            if((id==6||id==29)&&study()["waiting"].toBool()){
                expect(textOf("savedStudyStatus").contains("ARP")&&!action("requestLease"),"explain pending ARP checks without restarting DHCP");
                waitLease(prop("selected").toInt());
            }
            auto mark=study();bool ok=mark["ok"].toBool();
            if(!ok)qWarning()<<"lesson"<<id<<"step"<<textOf("stepStatus")<<"outcome"<<mark;
            expect(ok,QString("explain step result %1").arg(id));
        };
        auto apply=[&](QString save="Применить",bool open=true){
            if(open)act();
            expect(action("moreStudyFields"),QString("focused %1").arg(id));
            click("fillExample");
            // A client set to automatic can already have an ACK from the
            // pool we just activated. It must finish probing the address.
            if(id==29&&save=="requestLease"&&action("addressCheck"))
                expect(!action("requestLease")&&study()["waiting"].toBool(),"existing automatic request");
            else click(save);
            ready();
        };
        auto ping=[&]{act();ready();expect(b->probeStatus()["received"].toInt()>0,QString("reply in %1").arg(id));};
        auto typeField=[&](QString name,QString value){
            click(name);key(Qt::Key_A,"",Qt::ControlModifier);type(value);
        };
        auto cable=[&](int dest){
            act();click("node"+QString::number(dest));b->advance(3*SEC);settle(175);
            expect(prop("pane")=="wire",QString("connected %1").arg(id));
        };
        auto send=[&](QString prefix){
            act();expect(textOf("consoleInput").startsWith(prefix),"draft "+prefix);
            click("sendCommand");b->advance(5*SEC);settle(150);
        };
        auto exchange=[&](int count){
            act();
            expect(prop("modal")=="exchange"&&action("exchangeDetail")&&!textOf("plainMessage").isEmpty(),QString("read trace %1").arg(id));
            if(!action("exchangeDetail")){if(prop("modal")!="")click("Закрыть  ·  Esc");return;}
            click("exchangeDetail");expect(action("Слои OSI"),"read original packet");
            click("exchangeReturn");
            if(id==28)expect(b->lesson()["inspected"].toList().size()==1,"only visible data counted");
            click("exchangeNext");click("exchangePrev");
            for(int j=0;j<count;j++){
                expect(action("exchangeNext")&&action("exchangeDetail"),"trace next");
                click("exchangeNext");
            }
            expect(prop("modal")==QString(id==6?"":"success")&&!action("exchangeNext"),"return from lease or finish the page lesson");
        };
        auto browse=[&](QString host){
            act();expect(textOf("webUrl")==host,"proposed "+host);
            click("openWebsite");ready();
        };
        start(6);
        click("coachNext");click("coachNext");act();
        expect(action("exchangeBack")&&!action("exchangeNext")&&!action("exchangeRepeat"),"no invented lease");
        click("exchangeBack");apply("requestLease");next();send("ipconfig");next();exchange(4);ping();end();
        start(29);
        expect(str(b->info(3),"ip")=="10.8.0.5","stock DHCP server has an address");
        expect(b->configure(3,{{"op","host"},{"dhcp",true}}),"switch server to dynamic addressing");
        act();click("fillExample");click("saveService");settle(230);
        expect(!study()["ok"].toBool()&&action("dhcpFix")&&textOf("savedStudyStatus").contains("IPv4"),
               "a pool alone does not complete the first step");
        next();act();click("requestLease");b->advance(SEC);settle(210);
        expect(!study()["waiting"].toBool()&&textOf("savedStudyStatus").contains("Сервер3")&&action("dhcpFix"),
               "client explains why there is no offer");
        expect(b->configure(3,{{"op","host"},{"ip","194.0.2.5"},{"prefix",24}}),"address outside the training subnet");
        click("requestLease");b->advance(8*SEC);settle(230);
        expect(!flag(b->info(1),"bound")&&str(b->info(1),"ip").isEmpty()&&
               str(b->info(1)["ports"].toList().value(0).toMap(),"dhcpServer").isEmpty()&&
               !study()["ok"].toBool()&&action("dhcpFix")&&textOf("savedStudyStatus").contains("194.0.2.5")&&
               textOf("savedStudyStatus").contains("10.8.0."),"direct server stays silent when the pool belongs to another subnet");
        auto repairButton=item("dhcpFix");
        expect(repairButton&&w->contentItem()->contains(repairButton->mapToScene(repairButton->boundingRect().center())),
               "server shortcut fits the window");
        if(!repairButton)return 7;
        auto repairPane=item("inspectorScroll");
        expect(repairPane&&repairPane->boundingRect().adjusted(-1,-1,1,1).contains(
                   repairButton->mapRectToItem(repairPane,repairButton->boundingRect())),
               "the entire server shortcut fits the visible inspector after DHCP feedback wraps");
        click("dhcpFix");
        expect(prop("selected")=="3"&&prop("section")=="config"&&action("fillExample"),
               "open IPv4 on the serving adapter");
        click("fillExample");
        expect(textOf("fieldIPv4")=="10.8.0.5"&&str(b->info(3),"ip")=="194.0.2.5","example needs explicit apply");
        click("Применить");settle(160);
        expect(str(b->info(3),"ip")=="10.8.0.5"&&!flag(b->info(3),"dhcp"),"static server address restored");
        click("backToLesson");act();
        expect(prop("selected")=="1"&&action("requestLease"),"return to the original client step");
        click("requestLease");ready();
        expect(!action("dhcpFix")&&flag(b->info(1),"bound"),"offer received after fixing server");
        expect(b->configure(3,{{"op","host"},{"ip","194.0.2.5"},{"prefix",24}}),"move the server while a valid lease exists");
        settle(210);
        expect(flag(b->info(1),"bound")&&!study()["ok"].toBool()&&action("dhcpFix"),"old lease alone does not prove connectivity");
        expect(b->configure(3,{{"op","host"},{"ip","10.8.0.5"},{"prefix",24}}),"restore the original subnet");
        settle(210);expect(study()["ok"].toBool(),"lease usable after restoring the server subnet");
        next();apply("requestLease");next();ping();end();
        start(7);send("nslookup lab.local");next();act();
        expect(action("dnsZone")&&!action("dhcpService"),"DNS opened");
        apply("saveService",false);next();send("nslookup lab.local");end();
        start(8);apply("saveService");next();browse("lab.local");next();exchange(2);end(true);
        start(31);ping();next();browse("192.168.20.10");next();
        act();click("openWebsite");b->advance(20*SEC);settle(300);
        expect(study()["ok"].toBool()&&str(b->webStatus(1),"state")=="error","DNS failure is expected");
        next();apply();next();browse("lab.local");end();
        start(28);browse("lab.local");next();exchange(7);end(true);
        start(13);act();click("Использовать Wi-Fi");click("network_Campus");settle(150);
        expect(focusedInInspector("wirelessPassword"),"protected network reveals and focuses its key field");
        typeField("wirelessPassword","badpassword");click("saveWireless");b->advance(2*SEC);settle(220);
        expect(!study()["ok"].toBool()&&textOf("savedStudyStatus").contains("ключ"),"wrong WPA key explained");
        apply("saveWireless",false);next();act();expect(prop("section")=="radio","show coverage");next();ping();end();
        start(4);apply();next();act();b->advance(7*SEC);settle(260);
        expect(!num(b->probeStatus(),"received")&&study()["ok"].toBool(),"expected isolation");
        next();apply();next();ping();end();
        start(33);cable(3);next();apply("saveWireless");next();act();expect(textOf("fieldIPv4")=="10.7.0.1","studio gateway");
        next();apply();next();apply();next();ping();next();apply("saveService");next();
        browse("portal.test");next();browse("portal.test");end();
        start(45);act();shiftStudyAP({20,160});ready();
        expect(textOf("lessonSignal0").contains("0,0 дБ"),"direct ray through the opening");
        next();act();expect(prop("pane")=="meter","a measurement at the fixed laptop");next();ping();end();
        qInfo()<<"school checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--inter-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        int id=0;
        auto getText=[&](QString name){auto obj=item(name);return obj?obj->property("text").toString():QString();};
        auto start=[&](int n){
            id=n;expect(b->example(n),QString("start %1").arg(id));settle(150);
            expect(action("coachAction")&&prop("pane")=="lab",QString("guide %1").arg(id));
        };
        auto act=[&]{click("coachAction");};
        auto next=[&]{
            if(action("deviceNext"))click("deviceNext");
            else click("coachNext");
            expect(prop("pane")=="lab",QString("return lesson %1").arg(id));
        };
        auto time=[&](int seconds=1){b->advance(seconds*SEC);settle(185);};
        auto end=[&](bool graded=false){
            if(!graded){
                if(action("backToLesson"))click("backToLesson");
                click("Проверить решение");
            }
            settle(130);
            expect(prop("modal")=="success"&&action("successNext"),QString("end screen for %1").arg(id));
            if(action("successStay"))click("successStay");
            bool complete=num(b->bestResult(),"stars")==3&&action("nextLesson");
            if(!complete)qWarning()<<"Exercise"<<id<<"results"<<b->grade();
            expect(complete,QString("3 stars for %1").arg(id));
        };
        auto choice=[&](QString name,int index){
            auto obj=item(name);expect(obj,"active "+name);
            if(!obj)return;
            center(name);obj->forceActiveFocus();
            key(Qt::Key_Home,"");
            for(int i=0;i<index;++i)key(Qt::Key_Down,"");
            settle(85);
            expect(obj->property("currentIndex").toInt()==index,"choose "+name+" "+QString::number(index));
        };
        auto browse=[&](QString url){
            act();expect(getText("webUrl")==url,"browser opens "+url);
            click("openWebsite");time();
            expect(str(b->webStatus(prop("selected").toInt()),"state")=="ok","successful visit "+url);
        };
        auto ping=[&](bool receive=true){
            act();time(receive?1:7);
            expect((num(b->probeStatus(),"received")>0)==receive,QString("echo result %1").arg(id));
        };
        start(14);act();expect(prop("selected")=="3","coverage by the right AP");next();act();
        auto from=center("node3"),where=center("node1");auto scale=workspace->scale();
        drag(from,where+QPointF(0,-90*scale));time(3);next();act();
        expect(prop("pane")=="meter","meter on laptop");next();ping();end();
        start(15);act();expect(prop("selected")=="4","guest channel");next();act();
        choice("apChannel",0);click("saveWireless");time(2);next();act();next();ping();end();
        start(47);act();choice("apBand",1);click("saveWireless");time(2);next();
        expect(b->info(3)["radio"].toMap()["band"]==50&&b->grade().contains(false),"5 GHz alone leaves a narrow channel");
        act();choice("apWidth",2);click("saveWireless");time(2);next();ping();end();
        start(48);
        auto stationY=[&](int uid){
            for(const auto& row:b->snapshot().value("devices").toList())
                if(num(row.toMap(),"id")==uid)return row.toMap()["y"].toDouble();
            return -1.e6;
        };
        shiftStudyAP({0,40});
        expect(prop("pane")=="lab"&&stationY(3)==40&&stationY(4)==0,"single AP drag keeps live measurements");
        click("node3");expect(prop("pane")=="device"&&prop("section")=="radio"&&prop("selected")=="3",
                               "clicking the same AP opens radio controls");
        const auto second=center("node4");
        for(auto event:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
            QMouseEvent press(event,second,second,QPointF(w->mapToGlobal(second.toPoint())),Qt::LeftButton,
                              event==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::ControlModifier);
            QCoreApplication::sendEvent(w,&press);
        }
        settle(120);expect(prop("pane")=="many","Ctrl click adds a second AP");
        shiftStudyAP({0,40});
        expect(prop("pane")=="many"&&stationY(3)==80&&stationY(4)==40&&stationY(1)==160,
               "only the two selected radios move together");
        start(48);act();choice("apChannel",0);click("saveWireless");time(2);next();
        expect(getText("lessonSignal0").contains("AP3")&&getText("lessonSignal1").contains("AP4"),"both halls measured");
        act();expect(prop("selected")=="4","inspect neighbouring radio");next();ping();next();ping();end();
        start(9);for(int i=0;i<2;++i){
            act();click("fillExample");expect(getText("fieldСледующий узел")==QString("10.0.1.%1").arg(2-i),"next hop");
            click("Добавить маршрут");next();
        }
        ping();end();
        start(10);for(int i=0;i<4;i++){
            act();expect(prop("protocolPage")=="rip","RIPv2");
            if(i%2)click("igpPassive");
            click("igpApply");next();
        }
        time(35);act();end();
        start(16);for(int i=0;i<3;i++){
            act();
            if(!i)choice("stpPriority",1);
            click("rapidTree");
            if(!i){
                b->changed();settle(85);
                expect(item("stpPriority")&&item("stpPriority")->property("currentIndex").toInt()==1,
                       "retain pending STP priority across an unrelated update");
                expect(item("rapidTree")&&item("rapidTree")->property("checked").toBool(),
                       "retain pending rapid mode across an unrelated update");
            }
            click("applyTree");next();
        }
        time(8);act();end();
        start(19);
        auto service=[&](QString name){
            act();click(name);click("saveService");next();
            act();click("runUtility");time(4);next();
        };
        service("ntpService");service("syslogService");
        act();expect(!b->logText(2).isEmpty(),"Syslog record");next();
        service("tftpService");act();expect(getText("consoleInput")=="type plan.txt","local document command");click("sendCommand");end();
        start(36);act();click("Выключить питание");click("addCard");click("Включить питание");
        expect(b->info(3)["ports"].toList().size()==2,"added adapter");next();act();click("node3");next();
        act();expect(item("adapterChoice")&&item("adapterChoice")->property("currentIndex").toInt()==1,"select second adapter");
        click("fillExample");click("Применить");next();browse("10.35.1.5");next();browse("10.35.2.5");end();
        start(44);act();expect(getText("fieldIPv4")=="10.44.0.2","printer");next();
        act();expect(getText("fieldIPv4")=="10.44.0.10","dns");next();
        act();click("autoPool");time(42);next();act();expect(prop("protocolPage")=="dhcp","leases");next();
        browse("room.test");next();browse("room.test");end();
        qInfo()<<"inter checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--advanced-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        int id=0;
        auto getText=[&](QString name){auto obj=item(name);return obj?obj->property("text").toString():QString();};
        auto start=[&](int n){
            id=n;expect(b->example(n),QString("start %1").arg(id));settle(150);
            expect(action("coachAction")&&prop("pane")=="lab",QString("guide %1").arg(id));
        };
        auto act=[&]{click("coachAction");};
        auto next=[&]{
            if(action("deviceNext"))click("deviceNext");
            else click("coachNext");
            expect(prop("pane")=="lab",QString("return lesson %1").arg(id));
        };
        auto time=[&](int seconds=1){b->advance(seconds*SEC);settle(185);};
        auto end=[&](bool graded=false){
            if(!graded){
                if(action("backToLesson"))click("backToLesson");
                click("Проверить решение");
            }
            settle(130);
            expect(prop("modal")=="success"&&action("successNext"),QString("end screen for %1").arg(id));
            if(action("successStay"))click("successStay");
            bool complete=num(b->bestResult(),"stars")==3&&action("nextLesson");
            if(!complete)qWarning()<<"Exercise"<<id<<"results"<<b->grade();
            expect(complete,QString("3 stars for %1").arg(id));
        };
        auto choice=[&](QString name,int index){
            auto obj=item(name);expect(obj,"active "+name);
            if(!obj)return;
            center(name);obj->forceActiveFocus();
            key(Qt::Key_Home,"");
            for(int i=0;i<index;++i)key(Qt::Key_Down,"");
            settle(85);
            expect(obj->property("currentIndex").toInt()==index,"choose "+name+" "+QString::number(index));
        };
        auto browse=[&](QString url){
            act();expect(getText("webUrl")==url,"browser opens "+url);
            click("openWebsite");time();
            expect(str(b->webStatus(prop("selected").toInt()),"state")=="ok","successful visit "+url);
        };
        auto ping=[&](bool receive=true){
            act();time(receive?1:7);
            expect((num(b->probeStatus(),"received")>0)==receive,QString("echo result %1").arg(id));
        };
        auto fill=[&](QString name,QString value){
            click(name);key(Qt::Key_A,"",Qt::ControlModifier);type(value);
            expect(getText(name)==value,"editable "+name+" "+value);
        };
        auto send=[&](QString command){
            act();expect(getText("consoleInput")==command,command);click("sendCommand");time();
            auto out=b->output(prop("selected").toInt());
            expect(!out.contains("Сначала enable")&&!out.contains("Неизвестн")&&!out.contains("недопустим"),"answer "+command);
        };
        auto igp=[&](bool passive,int area=0){
            act();expect(prop("protocolPage")=="ospf","OSPF");
            if(passive)click("igpPassive");
            // Entering a nonzero area reveals area type and moves the submit button.
            if(area){fill("fieldОбласть OSPF",QString::number(area));settle(90);expect(item("ospfAreaKind"),"area options after editing");}
            auto uid=prop("selected").toInt();
            auto iface=prop("desiredPort");
            click("igpApply");
            bool saved=false;
            for(auto raw:b->routingInfo(uid,"ospf")["ports"].toList()){
                auto entry=raw.toMap();
                if(str(entry,"name")==iface)saved=flag(entry,"enabled")&&flag(entry,"passive")==passive&&num(entry,"area")==area;
            }
            if(!saved)qWarning()<<"IGP"<<uid<<iface<<passive<<area<<b->routingInfo(uid,"ospf")["selectors"]<<prop("toast");
            expect(saved,QString("lesson %1 OSPF R%2 %3 area %4").arg(id).arg(uid).arg(iface).arg(area));
            next();
        };
        auto access=[&](bool guest){
            act();click("exampleAcl");
            if(guest){
                fill("endpointОтправитель","10.0.0.20");
                fill("endpointПолучатель","203.0.113.10");
            }
            click("createAcl");next();
            act();click("bindAcl");next();
        };
        start(11);igp(true);igp(false);igp(false);igp(true);time(35);act();
        expect(b->grade().at(0).toBool(),"first OSPF route");end();
        start(21);act();choice("switchMode",1);fill("fieldРазрешённые VLAN","10,20");
        click("Применить");next();
        for(int i=1;i<=2;++i){
            act();expect(getText("fieldТег VLAN")==QString::number(i*10),"tag preset");
            fill("fieldIPv4 шлюза",QString("10.%1.0.1").arg(i));click("saveSub");next();
        }
        time();ping();end();
        start(22);act();fill("fieldDHCP Relay","10.0.1.10");click("Применить");next();
        act();click("fillExample");click("requestLease");waitLease(1);next();send("nslookup pool.local");end();
        start(17);for(int i=0;i<2;++i){
            act();if(i)choice("groupMode",1);click("memberGi0/1");click("memberGi0/2");click("applyGroup");next();
        }
        time(42);send("show etherchannel summary");next();act();end(true);
        start(18);act();choice("switchMode",3);click("Применить");time(45);next();
        act();click("Список VLAN");next();ping();end();
        start(12);act();next();act();click("newNatRule");next();ping();next();act();end();
        start(35);act();next();act();fill("fieldВнутренний IPv4","10.33.0.10");click("newNatRule");next();browse("198.51.100.1:8080");end();
        start(20);browse("10.30.0.10");next();ping();next();access(false);ping(false);next();browse("10.30.0.10");end();
        start(34);act();next();
        for(int i=0;i<2;i++){
            act();fill("fieldГруппа","7");fill("fieldВиртуальный IP",QString("10.16.%1.1").arg(i));click("applyStandby");next();
        }
        time(45);send("show standby brief");end();
        start(23);igp(true);igp(false);igp(false);igp(false,1);igp(false,1);igp(true,1);time(45);
        for(int n:{3,4,5}){
            auto live=b->routingInfo(n,"ospf",true);
            auto peers=live["neighbors"].toList();
            bool up=peers.size()==(n==4?2:1);
            for(auto peer:peers)up&=str(peer.toMap(),"state")=="Full";
            if(!up||!num(live,"count"))qWarning()<<"Campus"<<n<<peers<<live["learned"];
            expect(up&&num(live,"count")>0,QString("campus OSPF on R%1").arg(n));
        }
        act();expect(item("routedNat")&&item("routedNat")->property("checked").toBool(),"campus has routed LAN");
        fill("fieldСеть отправителей","10.0.0.0");click("newNatRule");next();access(true);ping(false);next();ping();end();
        start(49);act();if(!action("rfPower"))click("tuning");
        fill("rfPower","16");click("saveWireless");time(2);next();
        expect(b->grade().contains(false),"power limit alone is insufficient");
        shiftStudyAP({320,100});act();expect(prop("pane")=="meter","inspect return margin");next();ping();end();
        start(50);act();next();act();shiftStudyAP({0,-100});
        expect(getText("lessonSignal0").contains("Эхо")&&!getText("lessonSignal0").contains("нет"),"wall path in the shadow");
        next();ping();end();
        qInfo()<<"advanced checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--finals-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        int id=0;
        auto getText=[&](QString name){auto obj=item(name);return obj?obj->property("text").toString():QString();};
        auto start=[&](int n){
            id=n;expect(b->example(n),QString("start %1").arg(id));settle(150);
            expect(action("coachAction")&&prop("pane")=="lab",QString("guide %1").arg(id));
        };
        auto act=[&]{click("coachAction");};
        auto next=[&]{
            if(action("deviceNext"))click("deviceNext");
            else click("coachNext");
            expect(prop("pane")=="lab",QString("return lesson %1").arg(id));
        };
        auto time=[&](int seconds=1){b->advance(seconds*SEC);settle(185);};
        auto end=[&](bool graded=false){
            if(!graded){
                if(action("backToLesson"))click("backToLesson");
                click("Проверить решение");
            }
            settle(130);
            expect(prop("modal")=="success"&&action("successNext"),QString("end screen for %1").arg(id));
            if(action("successStay"))click("successStay");
            bool complete=num(b->bestResult(),"stars")==3&&action("nextLesson");
            if(!complete)qWarning()<<"Exercise"<<id<<"results"<<b->grade();
            expect(complete,QString("3 stars for %1").arg(id));
        };
        auto choice=[&](QString name,int index){
            auto obj=item(name);expect(obj,"active "+name);
            if(!obj)return;
            center(name);obj->forceActiveFocus();
            key(Qt::Key_Home,"");
            for(int i=0;i<index;++i)key(Qt::Key_Down,"");
            settle(85);
            expect(obj->property("currentIndex").toInt()==index,"choose "+name+" "+QString::number(index));
        };
        auto browse=[&](QString url){
            act();expect(getText("webUrl")==url,"browser opens "+url);
            click("openWebsite");time();
            expect(str(b->webStatus(prop("selected").toInt()),"state")=="ok","successful visit "+url);
        };
        auto ping=[&](bool receive=true){
            act();time(receive?1:7);
            expect((num(b->probeStatus(),"received")>0)==receive,QString("echo result %1").arg(id));
        };
        auto fill=[&](QString name,QString value){
            click(name);key(Qt::Key_A,"",Qt::ControlModifier);type(value);
            expect(getText(name)==value,"editable "+name+" "+value);
        };

        start(37);act();fill("fieldМоя AS","65001");click("startBgp");next();
        act();fill("fieldIP соседа","192.0.2.2");fill("fieldAS соседа","64550");click("applyBgpPeer");time(9);next();
        act();fill("fieldАдрес сети","10.37.1.0");click("applyBgpNetwork");time(11);next();
        act();expect(prop("protocolPage")=="bgp","BGP paths");next();browse("10.37.2.10");end();
        start(38);act();choice("tunnelDestination",2);click("suggestSite");
        if(auto mirror=item("mirrorSite");mirror&&!mirror->property("checked").toBool())click("mirrorSite");
        click("saveTunnel");next();act();expect(prop("selected")=="5","remote tunnel");next();ping();next();browse("10.38.2.10");end();
        start(39);ping();next();act();click("openWebsite");time(7);
        expect(str(b->webStatus(1),"state")!="ok","large response blocked");next();
        act();click("clampTunnel");click("saveTunnel");next();browse("10.38.2.10");end();
        start(40);waitLease(1);act();expect(getText("fieldIPv4").startsWith("10.99."),"unexpected lease at start");next();
        act();click("protectDhcp");click("trustDhcp");click("applyProtection");next();act();click("requestLease");waitLease(1);
        expect(getText("fieldIPv4").startsWith("10.40."),"right lease");next();act();next();
        browse("10.40.0.2");end();
        start(41);time(3);act();next();act();click("trustArp");click("applyProtection");next();
        act();click("protectArp");click("sourceGuard");click("applyProtection");next();
        act();click("runInspection");time();expect(action("inspection0"),"isolated test");next();ping();end();
        start(42);act();fill("fieldЛимит Broadcast, кадров/с","16");click("bpduProtection");click("applyProtection");next();
        act();click("runInspection");time();expect(action("inspection0"),"line test");next();ping();end();
        start(43);time(10);ping();next();act();next();act();fill("fieldAS","120");
        click("igpApply");next();act();expect(getText("fieldAS")=="120","AS retained");click("igpApply");time(25);next();
        act();expect(prop("protocolPage")=="eigrp","DUAL");end();
        qInfo()<<"finals checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--rescue-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        for(auto pair:std::vector<std::pair<int,QString>>{
            {1,"cable"},{24,"physical"},{2,"config"},{3,"cable"},{32,"pc"},{25,"config"},{5,"config"},
            {27,"config"},{30,"config"},{6,"config"},{29,"services"},{7,"services"},{8,"services"},{31,"config"},
            {13,"radio"},{4,"config"},{33,"cable"},{28,"web"},{26,"letter"}}){
            auto [id,where]=pair;
            QString msg=QString("recovery %1 %2").arg(id).arg(where);
            expect(b->example(id),msg+" load");settle(150);
            click("Проверить решение");
            expect(action("fixLesson")&&action("returnSteps")&&!action("nextLesson"),msg+" failed with help");
            if(!action("fixLesson"))continue;
            if(id==1){click("returnSteps");expect(action("coachAction")&&!action("fixLesson"),"steps restored");click("Проверить решение");}
            click("fixLesson");settle(110);
            if(where=="letter")expect(prop("modal")==where,msg);
            else if(where=="cable"||where=="pc")expect(prop("tool")==where,msg);
            else expect(prop("pane")=="device"&&prop("section")==where,msg+" got "+prop("section"));
            expect(!b->bestResult()["complete"].toBool(),msg+" never awards itself");
        }
        qInfo()<<"rescue checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--update-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        auto* u=qobject_cast<UpdateService*>(QQmlEngine::contextForObject(w)->contextProperty("updater").value<QObject*>());
        expect(u&&u->enabled(),"update service");
        if(!u||!u->enabled())return 7;
        UpdateHarness mock(u);
        auto snap=[&](QString label){
            if(!QCoreApplication::arguments().contains("--update-images"))return;
            auto path=QDir::current().filePath(".work/shots/"+label+".png");
            expect(w->grabWindow().save(path),"snapshot "+label);
        };
        auto offer=[&]{return action("laterUpdate")&&action("applyUpdate")&&action("changeNote0")&&action("changeNote2");};
        show("welcome");
        mock.net.responses.append(UpdateResponse({},200,true));
        mock.background();
        settle(175);
        expect(u->state()=="error"&&prop("modal")=="welcome","offline startup calm");
        mock.manifest();mock.background();settle(155);
        expect(offer()&&prop("modal")=="updates","new release on startup");
        expect(mock.net.calls.size()==2&&mock.net.calls[1].url().fileName()=="stable.json","no early package");
        snap("updateOffer");
        click("laterUpdate");
        expect(prop("modal")=="welcome"&&mock.net.calls.size()==2,"defer and restore previous dialog");
        key(Qt::Key_Escape,"");settle(145);
        expect(prop("modal").isEmpty()&&action("updateBadge"),"available without nagging");
        click("updateBadge");
        expect(offer(),"manual reopen");
        mock.net.responses.append(UpdateResponse({},200,false,true));
        click("applyUpdate");settle(55);
        expect(u->state()=="checking"&&action("laterUpdate"),"checking the latest before download");
        key(Qt::Key_Escape,"");settle(120);
        expect(u->state()=="available"&&prop("modal").isEmpty(),"Escape also cancels the recheck");
        click("updateBadge");
        mock.manifest();mock.ready(220);
        click("applyUpdate");
        expect(u->state()=="downloading"&&action("updateProgress"),"download chosen");
        settle(245);snap("updateLoad");
        click("laterUpdate");settle(120);
        expect(u->state()=="available"&&prop("modal").isEmpty(),"cancel restores app");
        show("settings");
        expect(item("developerCredit")&&item("developerCredit")->property("text").toString().contains("raskek"),
               "identify developer in settings");
        expect(item("versionStats")&&!u->property("statistics").toBool()&&!action("retryVersionSave"),
               "optional statistics off on first launch");
        click("versionStats");
        expect(u->property("statistics").toBool()&&u->automatic(),"version reporting independent of automatic updates");
        click("versionStats");
        expect(!u->property("statistics").toBool(),"can withdraw consent");
        click("autoUpdates");expect(!u->automatic(),"optional background check");
        click("autoUpdates");expect(u->automatic(),"enable check");
        click("checkUpdates");expect(offer(),"settings entry");
        mock.manifest();mock.net.responses.append(UpdateResponse("truncated file"));
        click("applyUpdate");settle(160);
        expect(u->state()=="error"&&action("applyUpdate"),"failed integrity stays in app");
        snap("updateFailed");click("laterUpdate");
        expect(prop("modal")=="settings","back to settings after failure");
        show("dark");mock.reset();mock.standalone();
        mock.installed("1.10.0");mock.manifest();
        show("settings");click("checkUpdates");settle(130);
        expect(u->state()=="current"&&!action("applyUpdate"),"current version");
        click("laterUpdate");click("darkToggle");
        mock.installed("1.0.0");mock.manifest();click("checkUpdates");settle(150);
        expect(offer(),"portable offer");snap("updateDark");
        click("laterUpdate");key(Qt::Key_Escape,"");settle(120);
        b->example(-1);b->add("pc",0,0);settle(135);
        expect(b->dirty(),"unsaved test drawing");
        click("updateBadge");mock.manifest();mock.ready();click("applyUpdate");settle(180);
        expect(prop("modal")=="confirm"&&u->state()=="ready"&&b->dirty(),"protect unsaved changes");
        click("Отмена");expect(b->dirty()&&prop("modal").isEmpty(),"user kept drawing");
        click("updateBadge");mock.manifest();click("applyUpdate");settle(120);
        expect(prop("modal")=="confirm"&&b->dirty(),"second try protects changes too");
        click("Не сохранять");settle(160);
        expect(u->state()=="installing"&&mock.net.unexpected==0,"verified without starting an installer");
        mock.reset();b->example(0);settle(120);
        mock.skipped();mock.earlier();mock.latest();mock.ready();
        show("settings");click("checkUpdates");settle(110);
        expect(offer()&&u->version()=="1.0.1","notification appeared before another release");
        auto requests=mock.net.calls.size();
        click("applyUpdate");settle(200);
        expect(u->state()=="installing"&&mock.net.unexpected==0,"clean project has only one confirmation");

        expect(u->version()=="1.10.0"&&mock.net.calls.size()==requests+2&&
               mock.net.calls[requests].url().fileName()=="stable.json"&&
               mock.net.calls.last().url().fileName()=="NetTracer-1.10.0-Setup-x64.exe",
               "one click jumps from 1.0.0 to the latest build, skipping 1.0.1");

        qInfo()<<"update checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--service-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto action=[&](QString label){return item(label)&&item(label)->isVisible();};
        auto show=[&](QString name){QMetaObject::invokeMethod(w,"review",Q_ARG(QVariant,name));settle(275);};
        auto server=[&](){return b->info(6)["services"].toMap();};
        show("issueGateway");
        expect(prop("selected")=="1"&&action("suggestGateway"),"target affected adapter");
        click("suggestGateway");expect(str(b->info(1),"gateway")=="192.168.10.222","suggestion waits for confirmation");
        click("Применить");
        expect(str(b->info(1),"gateway")=="192.168.10.1","use proposal");
        click("recheckProblem");expect(prop("pane")=="issues"&&b->diagnose().isEmpty(),"problem cleared");
        show("issueDNS");
        expect(prop("selected")=="6"&&prop("section")=="services"&&action("dnsService"),"target DNS role");
        expect(!flag(server(),"dnsOn")&&flag(server(),"http"),"DNS stopped and HTTP running");
        click("dnsService");click("dnsAssist");click("fieldИмя сайта");type("second.local");click("addRecord");click("saveService");
        expect(flag(server(),"dnsOn")&&flag(server(),"http")&&str(server(),"zone").contains("A second.local 192.168.20.10"),"apply zone preserving other services");
        click("recheckProblem");expect(b->diagnose().isEmpty(),"DNS restored");
        show("utility");
        expect(prop("section")=="tools"&&action("runUtility"),"open trace");
        click("runUtility");b->advance(5*SEC);settle();
        expect(b->output(1).contains("tracert 192.168.20.10")&&action("utilityResult"),"interactive traceroute result");
        show("ntpTool");click("runUtility");settle();
        expect(b->info(1)["utilities"].toMap()["peer"]=="192.168.20.10","interactive time source");
        qInfo()<<"Service checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--rf-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto graph=w->property("board").value<QObject*>();
        auto configured=[&](){return b->info(2)["radio"].toMap();};
        auto choose=[&](QString name,int index){
            click(name);key(Qt::Key_Home,"");
            for(int i=0;i<index;++i)key(Qt::Key_Down,"");
            key(Qt::Key_Return,"\\r");settle(95);
        };
        expect(b->openPreset("14-echo"),"open workshop");settle(250);
        expect(graph&&item("node2"),"radio scene");
        if(!graph||!item("node2"))return 7;
        click("node2");settle(175);
        expect(item("apBand")&&item("apBand")->isVisible(),"transmitter");
        click("echoToggle");
        expect(!graph->property("showEchoes").toBool()&&flag(configured(),"reflections"),"display only");
        click("startMeter");clickAt(center("node3"));
        expect(graph->property("locked").toBool(),"pin readings");
        click("meterPage1");settle();
        expect(graph->property("showEchoes").toBool()&&graph->property("pathsPage").toBool(),"show reflected paths");
        expect(item("reflectionChoice")&&item("reflectionChoice")->property("count").toInt()==2,"two echoes");
        choose("reflectionChoice",1);
        expect(graph->property("echoIndex").toInt()==1,"pick glass route");
        if(auto chart=item("fadeChart")){
            auto pt=center("fadeChart");
            mouse(pt+QPointF(40,0),QEvent::MouseMove,Qt::NoButton);settle();
            expect(chart->property("index").toInt()>55,"sample graph by mouse");
            auto data=chart->property("profile").toMap();
            expect(data["values"].toList().size()==101&&data["average"].toList().size()==101,"chart resolution");
        }else expect(false,"no profile");
        click("startMeter");click("node2");settle();
        click("wifiMode");click("enableReflections");click("saveWireless");settle();
        expect(!flag(configured(),"reflections")&&b->measure(125,45,2)[0].toMap()["echoes"].toList().empty(),"disable reflections");
        choose("apBand",2);choose("apWidth",3);
        click("saveWireless");settle();
        expect(num(configured(),"band")==60&&num(configured(),"width")==160&&str(configured(),"auth")=="wpa3","switch to 6E");
        b->undo(false);settle();
        expect(num(configured(),"band")==24,"undo 6E");
        b->advance(SEC);settle();
        expect(!flag(configured(),"reflections")&&str(b->info(3)["radio"].toMap(),"state")=="Сеть вне зоны покрытия",
               "no link through brick without reflected path");
        b->undo(false);b->advance(SEC);settle(200);
        expect(flag(configured(),"reflections")&&str(b->info(3)["radio"].toMap(),"state")=="Подключено",
               "restoring echoes recovers the link");
        click("node3");settle();
        expect(prop("selected")=="3","laptop selected for handshake");
        if(prop("section")!="radio")click("radioStationTab");
        settle(230);
        expect(prop("section")=="radio"&&item("saveWireless"),"open station settings");
        auto info=b->info(3)["radio"].toMap();
        expect(info["management"].toList().size()>=5,"management frames reached station");
        click("joinDetails");settle();
        expect(item("joinAccessPoint")&&item("joinEntry0")&&item("joinEntry4"),"management handshake in radio pane");
        qInfo()<<"Radio checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--feedback-check")){
        auto item=[&](QString label){return findItem(w->contentItem(),label);};
        auto fitsScroll=[&](QString key){
            auto obj=item(key);auto pane=item("inspectorScroll");
            if(!obj||!pane)return false;
            auto rect=obj->mapRectToItem(pane,obj->boundingRect());
            return rect.top()>=-1&&rect.bottom()<=pane->height()+1&&rect.left()>=-1&&rect.right()<=pane->width()+1;
        };
        auto audio=w->property("feedbackStats").value<QObject*>();
        auto played=[&](){return audio?audio->property("count").toInt():0;};
        auto last=[&](){return audio?audio->property("latest").toString():QString();};
        b->example(0);settle(300);click("node1");expect(last()=="pc","computer sound");
        click("node4");expect(last()=="router","router sound");
        click("Параметры редактора");settle();expect(last()=="tap","button sound");
#ifdef Q_OS_WIN
        click("soundEnabled");expect(!w->property("sounds").toBool(),"sound off");
        auto count=played();
        click("startFullscreen");click("startFullscreen");expect(count==played(),"no sound when disabled");
        click("soundEnabled");expect(played()>count&&last()=="preview","enable preview");
        click("soundPreview");expect(last()=="preview","preview");
        auto slider=item("soundLevel");if(slider){slider->forceActiveFocus();key(Qt::Key_Right,"");settle();}
        expect(w->property("volume").toInt()==33,"keyboard volume");
#endif
        click("Закрыть  ·  Esc");
        w->setProperty("pendingNote",QVariantMap{{"x",100},{"y",100},{"w",0},{"h",0}});
        QMetaObject::invokeMethod(w,"openModal",Q_ARG(QVariant,"note"));settle(160);
        type("Lab");settle();
        const auto beforeNote=played();
        click("Добавить");
        expect(prop("pane")=="note"&&last()=="page"&&played()==beforeNote+1,"one paper cue for note");
        const int noteId=prop("selected").toInt();
        const auto beforeRemove=played();
        click("Удалить выбранное  ·  Delete");
        expect(noteId>0&&b->info(noteId).isEmpty(),"toolbar removed the note");
        expect(last()=="remove"&&played()==beforeRemove+1,"one removal cue from toolbar");
        b->example(26);settle();click("storyManual");click("walkLink");
        auto walk=item("arpWalk");expect(walk&&prop("modal")=="arp","walk opens");
        if(walk){
            click("walkRemote");expect(walk->property("remote").toBool(),"remote example");
            for(int i=1;i<6;++i){click("walkNext");expect(walk->property("step").toInt()==i,"walk step");}
            click("walkNext");expect(prop("modal").isEmpty()&&prop("pane")=="lab","return after ARP");
        }
        b->example(7);settle();click("hint0");settle(130);
        expect(fitsScroll("hintLink0-1"),"hint scrolls into view");
        click("hintLink0-0");expect(prop("section")=="services"&&prop("selected")=="2","DNS server link");
        click("backToLesson");settle(125);expect(fitsScroll("hintLink0-1"),"retains hint on return");
        auto before=b->history(1);
        click("hintLink0-1");settle(100);
        auto input=item("consoleInput");
        expect(input&&input->property("text").toString()=="nslookup lab.local"&&b->history(1)==before,"DNS command is a draft");
        expect(fitsScroll("consoleInput"),"draft input visible");
        click("backToLesson");expect(b->lesson()["used"].toList().size()==1,"revisit costs nothing");
        b->example(16);settle(125);click("coachAction");settle();
        expect(item("stpPriority"),"STP from lesson");
        if(auto p=item("stpPriority")){
            p->setProperty("currentIndex",1);
            click("rapidTree");click("applyTree");
            auto sw=b->info(5)["switching"].toMap();
            expect(num(sw,"priority")==4096&&flag(sw,"rapid"),"apply STP");
        }
        b->example(17);settle();click("coachAction");settle();
        click("memberGi0/1");click("memberGi0/2");click("applyGroup");
        int members=0;
        for(auto raw:b->info(3)["ports"].toList())if(num(raw.toMap(),"group")==1)++members;
        expect(members==2,"select two members once");
        b->example(21);settle();click("coachNext");click("coachAction");settle();
        auto tag=item("fieldТег VLAN");
        expect(tag&&tag->property("text")=="10"&&prop("section")=="subinterfaces","dot1q direct link");
        if(tag){
            auto field=item("fieldIPv4 шлюза");
            if(field)field->setProperty("text","10.1.0.1");
            click("saveSub");
            auto ports=b->info(4)["ports"].toList();
            expect(num(ports.last().toMap(),"vlan")==10&&flag(ports.first().toMap(),"up"),"create VLAN gateway");
        }
        struct RouteCase {int code,index,id;const char* section;const char* proto;};
        for(auto test:std::vector<RouteCase>{
            {10,0,3,"protocols","rip"},{12,0,3,"protocols","nat"},{23,4,3,"protocols","acl"},
            {23,1,4,"protocols","ospf"},{34,1,4,"protocols","hsrp"},{35,0,3,"protocols","nat"},
            {36,0,3,"physical",""},{37,2,3,"protocols","bgp"},{38,0,3,"protocols","tunnel"},
            {39,2,3,"protocols","tunnel"},{40,0,4,"protection",""},{41,1,3,"protection",""},
            {42,0,3,"protection",""},{43,2,3,"protocols","eigrp"},{44,0,5,"protocols","dhcp"}
        }){
            b->example(test.code);settle(75);
            auto key=QString::number(test.index);
            click("hint"+key);settle(110);
            click("hintLink"+key+"-0");
            expect(prop("section")==test.section&&prop("selected").toInt()==test.id&&prop("protocolPage")==test.proto,
                   "guide "+QString::number(test.code)+"."+key+" "+prop("section")+" "+prop("protocolPage"));
        }
        qInfo()<<"Feedback checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--quiz-check")){
        int lessons=0,exams=0;
        for(int id=1;id<b->library().size();++id){
            if(!b->example(id)){expect(false,"open lesson "+QString::number(id));continue;}
            settle(45);
            auto toggle=findItem(w->contentItem(),"Вопрос для себя");
            if(flag(b->lesson(),"exam")){
                ++exams;expect(!toggle&&findItem(w->contentItem(),"examPanel"),"exam has no guided quiz");
                continue;
            }
            if(!toggle)continue;
            ++lessons;
            click("Вопрос для себя");
            if(id==26){
                // Scrolling can put the answer under the previous hover point.
                // Enter it from outside once the text has laid out its fragments.
                mouse(center("board"),QEvent::MouseMove,Qt::NoButton);
                center("answer1");settle();
                auto macTerm=[&](){
                    auto answer=findItem(w->contentItem(),"answer1");
                    return answer?findItem(answer,"quizTerm-mac"):nullptr;
                };
                auto term=macTerm();
                expect(term,"underlined MAC in quiz");
                if(term){
                    auto p=term->mapToScene(term->boundingRect().center());
                    mouse(p,QEvent::MouseMove,Qt::NoButton);
                    settle(350);
                    auto bubble=findItem(w->contentItem(),"termBubble");
                    auto current=macTerm();
                    expect(current&&current->contains(current->mapFromScene(p))&&bubble&&
                           bubble->property("owner").value<QObject*>()==current&&
                           bubble->property("entry").toMap()["key"]=="mac","MAC tooltip on second quiz answer");
                    clickAt(p);
                    expect(marked(1),"click directly on a term");
                    mouse(center("board"),QEvent::MouseMove,Qt::NoButton);
                }
            }
            for(int i=0;i<3;++i){
                auto label="answer"+QString::number(i);
                auto item=findItem(w->contentItem(),label);
                if(!item){expect(false,"visible "+label);break;}
                auto point=center(label);
                auto rect=item->mapRectToScene(item->boundingRect());
                auto scroll=findItem(w->contentItem(),"inspectorScroll");
                auto frame=scroll->mapRectToScene(scroll->boundingRect());
                if(!frame.contains(point)){expect(false,"clipped quiz "+QString::number(id));break;}
                clickAt(point);
                expect(marked(i),"center of "+label+" in lesson "+QString::number(id));
                auto j=(i+1)%3;
                auto other="answer"+QString::number(j);
                click(other);
                expect(marked(j)&&!marked(i),"switch to "+other+" in lesson "+QString::number(id));
                center(label);
                rect=item->mapRectToScene(item->boundingRect());
                point=QPointF(rect.left()+rect.width()*.22,rect.center().y());
                mouse(point,QEvent::MouseMove,Qt::NoButton);
                if(id==26)settle(300);
                clickAt(point);
                expect(marked(i)&&!marked(j),"answer text "+label+" in lesson "+QString::number(id));
                j=(i+2)%3;other="answer"+QString::number(j);
                auto next=findItem(w->contentItem(),other);
                if(next){
                    center(other);next->forceActiveFocus();
                    key(Qt::Key_Space," ");settle(15);
                    expect(marked(j)&&!marked(i),"keyboard "+other+" in lesson "+QString::number(id));
                }
            }
        }
        expect(lessons==50&&exams==3&&lessons+exams==b->library().size()-1,"all lessons and finals available");
        qInfo()<<"Quiz lessons"<<lessons<<"checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    if(QCoreApplication::arguments().contains("--layouts")){
        auto available=startingScreen->availableGeometry();
        auto checkRow=[&](QString key){
            auto row=findItem(w->contentItem(),key);
            if(!row){expect(false,"layout "+key);return;}
            qreal edge=0;
            for(auto item:row->childItems()){
                if(!item->isVisible()||item->width()<1||item->height()<1)continue;
                if(item->x()<-1||item->x()+item->width()>row->width()+1||item->x()<edge-1){
                    qWarning()<<key<<item->objectName()<<w->size()<<edge<<item->x()<<item->width()<<row->width();
                    expect(false,"row overflow");return;
                }
                edge=item->x()+item->width();
            }
            expect(true,key);
        };
        auto max=windowSizing::limit(available.size());
        for(int width:{1050,1090,1120,1150,1180,1210,1250,1280,1320,1366,1440,1500,1610,1680,1800,1880}){
            auto size=QSize(width,width<1280?660:900).boundedTo(max).expandedTo(expectedMinimum);
            w->setGeometry(available.x()+(available.width()-size.width())/2,available.y()+(available.height()-size.height())/2+12,size.width(),size.height());
            settle(55);
            if(w->screen()!=startingScreen||!available.contains(w->geometry()))return 8;
            for(bool expanded:{false,true}){
                b->example(0);
                b->configure(0,{{"op","title"},{"title",QString(110,QChar(0x0416))}});
                b->add("pc",680,380);b->undo(false);
                w->setProperty("fullPanel",expanded);w->setProperty("pane","device");
                w->setProperty("selected",4);w->setProperty("simulation",true);
                w->setProperty("filterWire",8);w->setProperty("widePanel",expanded);
                w->setProperty("paletteMode",expanded?0:-1);
                settle(65);
                expect(fits(),"workspace extent");
                checkRow("titleControls");checkRow("editControls");checkRow("packetControls");
                b->play(false,1);b->probe(2,7);b->advance(SEC);
                auto frames=b->events("ICMP",0);
                auto sid=frames.isEmpty()?0:num(frames.first().toMap(),"serial");
                expect(sid&&b->setTraceMask({{"exchange",sid}}).isEmpty(),"apply exchange to layout");
                w->setProperty("protocol","Rapid PVST+");
                w->setProperty("filterWire",12345);settle(65);
                expect(findItem(w->contentItem(),"clearExchange"),"both selection chips present");
                checkRow("packetControls");
                auto board=findItem(w->contentItem(),"board");
                expect(board&&board->width()>=490&&board->height()>250,"usable board with large inspector");
            }
        }
        qInfo()<<"Layout checks"<<passed<<"failed"<<failed;
        return failed?7:0;
    }
    click("fullscreen");settle(300);
    expect(w->visibility()==QWindow::FullScreen&&w->screen()==startingScreen&&fits(),"full screen on selected display");
    click("fullscreen");settle(300);
    expect(w->visibility()==QWindow::Windowed&&w->screen()==startingScreen&&qAbs(w->width()-startingSize.width())<3&&
           qAbs(w->height()-startingSize.height())<3&&fits(),"restore full-screen geometry");
    w->showMaximized();settle(300);
    expect(w->visibility()==QWindow::Maximized&&w->screen()==startingScreen&&fits(),"maximize on selected display");
    click("fullscreen");settle(300);
    expect(w->visibility()==QWindow::FullScreen&&w->screen()==startingScreen&&fits(),"enter full screen from maximized window");
    click("fullscreen");settle(300);
    expect(w->visibility()==QWindow::Maximized&&w->screen()==startingScreen&&fits(),"restore maximized state");
    w->showNormal();settle(300);
    expect(w->size()==startingSize&&w->screen()==startingScreen&&fits(),"restore normal size after maximize");
    auto centeredPopup=[&](){
        auto body=findItem(w->contentItem(),"dialogBody");
        if(!body)return false;
        auto rect=body->mapRectToScene(body->boundingRect());
        return qAbs(rect.center().x()-w->width()/2.)<3&&qAbs(rect.center().y()-w->height()/2.)<3&&
               rect.left()>0&&rect.top()>0&&rect.right()<w->width()&&rect.bottom()<w->height();
    };
    auto scaleBefore=w->property("requestedPercent");
    click("Параметры редактора");settle(150);
    expect(centeredPopup(),"window settings fit");
    click("startFullscreen");expect(w->property("startFullscreen").toBool(),"enable full screen at launch");
    click("startFullscreen");expect(!w->property("startFullscreen").toBool(),"disable full screen at launch");
    click("interfaceScale");key(Qt::Key_End,"");key(Qt::Key_Return,"\r");settle(180);
    expect(w->property("requestedPercent")==160&&centeredPopup()&&fits(),"large interface zoom during popup");
    click("interfaceScale");key(Qt::Key_Home,"");key(Qt::Key_Return,"\r");settle(180);
    expect(w->property("requestedPercent")==80&&centeredPopup()&&fits(),"small interface zoom during popup");
    w->setProperty("requestedPercent",scaleBefore);settle(125);click("Закрыть  ·  Esc");
    click("Файл");click("Стартовое окно");expect(prop("modal")=="welcome","welcome");
    expect(centeredPopup(),"centered welcome dialog");
    click("beginStudy");expect(b->practiceId()==1&&prop("modal").isEmpty(),"start course");
    mouse(center("term-network"),QEvent::MouseMove,Qt::NoButton);settle(300);
    auto bubble=findItem(w->contentItem(),"termBubble");
    expect(bubble&&bubble->property("entry").toMap()["key"]=="network","term hover");
    mouse(center("board"),QEvent::MouseMove,Qt::NoButton);settle();
    expect(!findItem(w->contentItem(),"termBubble"),"term hides");
    click("coachAction");expect(prop("sourceId")=="1","guided cable");
    click("node2");expect(b->links().size()==1,"guided target");
    click("backToLesson");click("coachNext");click("coachAction");
    expect(prop("section")=="cli"&&prop("selected")=="1","guided terminal");
    click("backToLesson");
    b->example(-1);settle();
    click("Практикум");expect(prop("modal")=="library","library open");
    click("practiceSearch");type("zzz_nonexistent");settle(85);
    expect(!findItem(w->contentItem(),"lesson1")&&findItem(w->contentItem(),"clearPracticeSearch"),
           "practice search exposes reset after an empty result");
    click("clearPracticeSearch");settle(115);
    expect(findItem(w->contentItem(),"lesson1")&&w->activeFocusItem()==findItem(w->contentItem(),"practiceSearch"),
           "clearing practice search restores lessons and input focus");
    click("lesson1");expect(b->title()=="Первый кабель","load first lab");
    click("hint0");expect(b->lesson()["used"].toList().size()==1,"reveal free hint");
    click("hint0");click("hint0");expect(b->lesson()["used"].toList().size()==1,"repeat hint");
    click("Кабель");click("node1");expect(prop("sourceId")=="1","first cable endpoint");
    click("node2");expect(b->links().size()==1,"second cable endpoint");
    click("Снять выделение");click("Проверить решение");
    auto results=w->property("results");
    if(results.canConvert<QJSValue>())results=results.value<QJSValue>().toVariant();

    expect(results.toList().size()==2&&!results.toList().contains(false),"lab grading");
    expect(prop("modal")=="success","complete exercise");
    click("successStay");
    auto stars=findItem(w->contentItem(),"earnedStars");
    expect(stars&&stars->property("value").toInt()==3,"award three stars");
    click("answer0");expect(marked(0),"click wrong answer text");expect(b->bestResult()["stars"]==3,"wrong quiz answer doesn't affect stars");
    click("answer1");expect(marked(1)&&!marked(0),"change answer by clicking its text");expect(b->bestResult()["stars"]==3,"quiz solved");
    click("Практикум");
    expect(findItem(w->contentItem(),"lesson1")==nullptr,"completed task is hidden");
    click("doneLessons");settle(120);
    expect(findItem(w->contentItem(),"lesson1")!=nullptr,"open completed tasks");
    click("lesson1");expect(b->links().size()==1&&b->practiceId()==1,"restore best network");
    click("nextLesson");expect(b->practiceId()==24&&prop("modal").isEmpty(),"advance to unsolved task");
    b->example(2);settle();
    b->configure(1,{{"op","host"},{"ip","192.168.1.111"},{"prefix",24}});
    settle();click("Практикум");click("resumeCourse");
    expect(b->practiceId()==2&&b->info(1)["ip"]=="192.168.1.111","resume draft");
    b->example(-1);settle();
    QPointF pos=center("board");
    drag(center("palettepc"),pos-QPointF(170*workspace->scale(),0));expect(b->devices().size()==1,"palette drag");
    click("palettepc");clickAt(pos+QPointF(170*workspace->scale(),0));expect(b->devices().size()==2,"palette click");
    click("node1");expect(prop("selected")=="1","select host");
    auto original=center("node1");
    drag(original,original+QPointF(0,90*workspace->scale()));
    expect(center("node1").y()>original.y()+45*workspace->scale(),"move host");
    click("fieldIPv4");type("192.168.10.1");click("Применить");
    expect(b->info(1).value("ip")=="192.168.10.1","IP from form");
    click("Терминал");click("consoleInput");type("ipconfig");key(Qt::Key_Return,"\r");settle();
    expect(b->output(1).contains("192.168.10.1"),"terminal typing");
    auto readField=[&](QString label){
        auto item=findItem(w->contentItem(),label);return item?item->property("text").toString():QString();
    };
    expect(readField("terminalText").startsWith("Введите help"),"host terminal intro");
    type("pi");key(Qt::Key_Tab,"\t");settle();
    expect(readField("consoleInput")=="ping ","tab completion");
    key(Qt::Key_Up,"");settle();expect(readField("consoleInput")=="ipconfig","command history");
    key(Qt::Key_Down,"");settle();expect(readField("consoleInput")=="ping ","command draft");
    click("terminalHelp");auto menu=findItem(w->contentItem(),"commandList");
    expect(menu&&menu->property("count").toInt()>=1,"context command list");
    click("terminalHelp");click("searchTerminal");type("192.168");settle();
    auto screen=findItem(w->contentItem(),"terminalText");
    expect(screen&&screen->property("selectedText").toString()=="192.168","terminal search");
    click("Закрыть поиск");expect(!findItem(w->contentItem(),"terminalQuery"),"hide search");
    b->example(0);settle();click("node4");click("CLI");click("consoleInput");
    expect(readField("terminalText").startsWith("Введите ?"),"router terminal intro");
    key(Qt::Key_Question,"?");settle();expect(b->output(4).contains("enable"),"router help key");
    type("en");key(Qt::Key_Return,"\r");settle();expect(b->prompt(4).endsWith("#"),"enabled mode");
    type("conf t");key(Qt::Key_Return,"\r");settle();expect(b->prompt(4).contains("config"),"config mode");
    key(Qt::Key_Z,"z",Qt::ControlModifier);settle();expect(!b->prompt(4).contains("config"),"leave config");
    b->example(26);settle();click("storyManual");click("coachAction");settle(150);click("coachNext");click("coachAction");
    expect(prop("modal")=="packet"&&b->lesson()["inspected"].toList().size()==1,"guided ARP");
    click("Закрыть  ·  Esc");click("coachNext");click("coachAction");
    expect(prop("modal")=="packet"&&b->lesson()["inspected"].toList().size()==2,"guided ICMP");
    click("Закрыть  ·  Esc");click("Проверить решение");
    expect(b->bestResult()["complete"].toBool(),"grade actual frame visits");
    b->example(-1);b->add("pc",0,0);b->add("laptop",350,0);settle();
    click("suggest");
    for(int i=0;i<80&&b->planning();++i)settle(25);
    settle(80);
    expect(b->links().empty()&&findItem(w->contentItem(),"applyPlan"),"planner preview doesn't edit");
    click("applyPlan");expect(!b->links().empty()&&!b->info(1)["ip"].toString().isEmpty(),"apply auto configuration");
    click("Отменить изменение  ·  Ctrl+Z");expect(b->links().empty()&&b->info(1)["ip"].toString().isEmpty(),"undo auto configuration");
    b->example(16);settle();click("wire"+b->links().at(0).toMap()["id"].toString());
    click("openFault");click("runFault");
    for(int i=0;i<160&&b->analyzing();++i)settle(30);
    settle(100);
    expect(findItem(w->contentItem(),"lossPlot")!=nullptr,"real failover chart");
    b->example(0);settle();
    click("Отправить ping");expect(!b->running()&&b->count()==1,"paused first hop");
    click("timelineStep");expect(b->count()>=2,"step");
    auto rows=b->events("",0);
    if(!rows.empty()){
        click("event"+rows.front().toMap()["serial"].toString());expect(prop("modal")=="packet","inspect from list");
        click("Байты");click("Закрыть  ·  Esc");
    }
    expect(prop("modal").isEmpty(),"close PDU");
    click("Реальное время");expect(b->running(),"resume");
    b->example(0);settle();
    click("probeTool");click("node2");expect(prop("sourceId")=="2","select ICMP source");
    click("node7");settle(125);
    expect(b->probeStatus()["received"]==1&&b->probeStatus()["target"]==7,"live ICMP between campuses");
    click("probeSteps");expect(!b->running()&&b->paced(),"animated to single step");
    b->example(5);settle();click(w->property("compact").toBool()?"Диагностика":"Почему не работает?");expect(prop("pane")=="issues","diagnostics");
    click("Перейти");expect(prop("selected")=="3","jump to router");
    b->example(-1);settle();click("palettepc");clickAt(center("board"));click("Новая схема");
    expect(prop("modal")=="confirm","unsaved warning");
    click("Отмена");expect(b->devices().size()==1,"cancel new");
    b->example(0);settle();
    auto socket=center("jack3-Fa0/1");
    mouse(socket,QEvent::MouseMove,Qt::NoButton);settle(300);
    expect(findItem(w->contentItem(),"portTip")!=nullptr,"hover over occupied port");
    clickAt(socket);expect(prop("selected")=="3"&&prop("desiredPort")=="Fa0/1","open exact port");
    click("Кабель");click("jack3-Fa0/7");expect(prop("sourcePort")=="Fa0/7","choose free port");
    click("jack5-Fa0/6");
    auto wire=b->links().last().toMap();
    expect(wire["pa"]=="Fa0/7"&&wire["pb"]=="Fa0/6","manual jacks in auto cable mode");
    auto endpoint=center("wireLed"+wire["id"].toString()+"-1");
    mouse(endpoint,QEvent::MouseMove,Qt::NoButton);settle(275);
    expect(findItem(w->contentItem(),"portTip")!=nullptr,"hover over cable lamp");
    clickAt(endpoint);expect(prop("selected")=="5"&&prop("desiredPort")=="Fa0/6","jump from cable end");
    b->example(-1);settle();
    int ap=b->add("ap",0,0);b->add("laptop",180,0);settle();
    click("node"+QString::number(ap));settle();
    expect(prop("section")=="radio","radio panel");
    click("startWall");expect(prop("tool")=="wall","wall tool");
    auto centerPoint=center("board");
    drag(centerPoint+QPointF(65,-91),centerPoint+QPointF(65,92));
    expect(b->walls().size()==1&&prop("pane")=="wall","place brick wall");
    if(!b->walls().isEmpty()){
        auto wall=b->walls().front().toMap();
        expect(wall["material"]=="brick"&&wall["specimen"]==1&&wall["db24"]==5,"reference brick attenuation");
        click("startMeter");settle();clickAt(centerPoint+QPointF(120,-10));
        expect(prop("pane")=="meter"&&findItem(w->contentItem(),"board")->property("locked").toBool(),"pin meter");
        click("compareSignal");settle(110);
        expect(prop("tool")=="select"&&findItem(w->contentItem(),"radioMonitor"),"pin radio comparison");
        drag(center("node1"),center("node1")+QPointF(35,0));settle(140);
        auto mon=findItem(w->contentItem(),"radioMonitor");
        expect(mon&&mon->property("delta").toInt()!=0,"measure after moving access point");
        click("closeRadioMonitor");expect(!findItem(w->contentItem(),"radioMonitor"),"release comparison");
        click("startMeter");key(Qt::Key_Escape,"");settle();expect(prop("tool")=="select","finish measurement");
    }
    b->example(0);settle();click("node6");
    mouse(center("board"),QEvent::MouseMove,Qt::NoButton);settle();
    mouse(center("actionFinder"),QEvent::MouseMove,Qt::NoButton);
    // The QML delay is 415 ms. Wait for this button's tip across render ticks.
    auto actionTipVisible=[&](){
        auto bubble=findItem(w->contentItem(),"tipBubble");
        if(!bubble)return false;
        auto button=findItem(w->contentItem(),"actionFinder");
        return button&&button->property("hovered").toBool()&&
               bubble->property("owner").value<QObject*>()==button;
    };
    for(int sample=0;sample<50&&!actionTipVisible();++sample)settle(16);
    expect(actionTipVisible(),"action description on hover");
    click("actionFinder");settle();click("actionInput");type(QString::fromUtf8("добавить порт"));settle();
    key(Qt::Key_Return,"\r");settle(125);
    expect(prop("section")=="physical"&&prop("selected")=="6","open hardware from action search");
    click("Выключить питание");click("addCard");click("Включить питание");settle();
    expect(b->info(6)["ports"].toList().size()==2,"install network card");
    click("IPv4");expect(findItem(w->contentItem(),"adapterChoice"),"choose network card");
    // The full hit area contains the device label. Its center lies precisely
    // between Gi0/1 and Gi0/2, so fractional scale can select either port.
    auto selectRouterBody=[&](int router){
        auto hit=findItem(w->contentItem(),"node"+QString::number(router));
        auto body=hit&&hit->parentItem()?hit->parentItem()->property("equipment").value<QQuickItem*>():nullptr;
        if(!body){expect(false,"locate router body");return;}
        clickAt(body->mapToScene(body->boundingRect().center()));
        expect(prop("selected").toInt()==router&&prop("desiredPort").isEmpty(),"select router body without a port");
    };
    b->example(12);settle();selectRouterBody(3);click("routerProtocols");click("newNatRule");settle();
    expect(!b->info(3)["nat"].toMap()["dynamic"].toString().isEmpty(),"make PAT rule");
    expect(!b->grade().contains(false),"check PAT end to end");
    b->example(44);settle();
    click("jack5-Gi0/1");expect(prop("desiredPort")=="Gi0/1","select the other subnet explicitly");
    click("routerProtocols");settle();
    auto manualPort=findItem(w->contentItem(),"dhcpPort");
    expect(manualPort&&manualPort->property("currentText").toString().startsWith("Gi0/1"),
           "DHCP honors the explicitly selected interface");
    selectRouterBody(5);
    click("routerProtocols");settle();
    auto dhcpPort=findItem(w->contentItem(),"dhcpPort");
    expect(dhcpPort&&dhcpPort->property("currentText").toString().startsWith("Gi0/0"),"DHCP on active client port");
    click("autoPool");settle();
    expect(b->dhcpInfo(5)["excluded"].toList().size()==2,"automatic DHCP protects printer and DNS");
    expect(!b->grade().contains(false),"check pool and two web clients");
    waitLease(1,12);waitLease(2,12);click("dhcpTab1");settle();
    Map live{{"mode","live"},{"name","LAN1"}};expect(num(b->dhcpInfo(5,live),"bound")==2,"show both leases in pool");
    click("dhcpTab0");click("editPool");click("fieldАренда, мин");key(Qt::Key_A,"",Qt::ControlModifier);type("60");click("savePool");settle();
    expect(num(b->dhcpInfo(5),"minutes")==60,"change lease time");
    click("node1");settle();click("leaseTimes");click("releaseLease");b->advance(SEC);settle();
    expect(num(b->dhcpInfo(5,live),"bound")==1&&str(b->info(1),"ip").isEmpty(),"release current address");
    click("requestLease");waitLease(1);
    expect(num(b->dhcpInfo(5,live),"bound")==2&&!str(b->info(1),"ip").isEmpty(),"obtain new address");
    b->example(20);settle();
    selectRouterBody(3);
    click("routerProtocols");click("exampleAcl");click("createAcl");settle();
    expect(b->accessInfo(3,"OFFICE")["entries"].toList().size()==2,"create preview ACL");
    click("aclTab2");settle();
    auto result=findItem(w->contentItem(),"aclResult");
    expect(result&&result->property("label")=="Будет отклонён","probe denies ping");
    click("aclProbeKind");key(Qt::Key_Home,"");key(Qt::Key_Down,"");key(Qt::Key_Down,"");key(Qt::Key_Return,"\r");settle();
    expect(result&&result->property("label")=="Пройдёт","probe allows HTTP");
    expect(!b->accessInfo(3,"OFFICE",{{"mode","counters"}})["hits"].toList().value(0).toInt(),"probe did not increment ACL counters");
    click("aclTab1");settle();
    auto aclPort=findItem(w->contentItem(),"aclPort");
    expect(aclPort&&aclPort->property("currentText").toString().startsWith("Gi0/0"),"suggest active ingress for echo rule");
    click("jack3-Gi0/1");expect(prop("desiredPort")=="Gi0/1","select configured jack");
    click("routerProtocols");click("aclTab1");settle();
    aclPort=findItem(w->contentItem(),"aclPort");
    expect(aclPort&&aclPort->property("currentText").toString().startsWith("Gi0/1"),"honor explicit ACL port selection");
    click("Выбрать вход Gi0/0");
    expect(aclPort&&aclPort->property("currentText").toString().startsWith("Gi0/0"),"accept recommended ingress");
    click("jack3-Gi0/2");expect(prop("desiredPort")=="Gi0/2","select unused jack");
    click("routerProtocols");click("aclTab1");settle();
    aclPort=findItem(w->contentItem(),"aclPort");
    expect(aclPort&&aclPort->property("currentText").toString().startsWith("Gi0/0"),"suggest active ingress instead of unused jack");
    click("aclPort");key(Qt::Key_Home,"");key(Qt::Key_Return,"\r");settle();
    click("bindAcl");settle();
    expect(!b->grade().contains(false),"rule on ingress blocks ping only");
    click("aclTab0");click("editAcl0");click("saveAclRule");settle();
    expect(!b->grade().contains(false),"modify and preserve filter");
    b->example(11);settle();selectRouterBody(3);click("routerProtocols");click("igpApply");settle();
    expect(b->routingInfo(3,"ospf").value("selectors").toList().size()==1,"select OSPF area in inspector");
    click("igpEdit");click("igpApply");settle();
    expect(b->routingInfo(3,"ospf").value("selectors").toList().size()==2,"add second OSPF port");
    b->example(43);settle();selectRouterBody(5);click("routerProtocols");click("igpEdit");
    click("fieldAS");key(Qt::Key_A,"",Qt::ControlModifier);type("120");click("igpApply");settle();
    expect(num(b->routingInfo(5,"eigrp"),"process")==120,"repair EIGRP AS");
    b->advance(5*SEC);click("inspectDual");settle();
    expect(num(b->routingInfo(5,"eigrp",true),"count")>=2,"learn EIGRP route");
    expect(!b->grade().contains(false),"check delivery on a replacement route");
    b->example(34);settle();click("node4");click("routerProtocols");settle();
    click("fieldГруппа");key(Qt::Key_A,"",Qt::ControlModifier);type("7");
    click("fieldВиртуальный IP");type("10.16.0.1");click("applyStandby");settle();
    expect(b->info(4)["standby"].toList().size()==1,"configure standby from UI");
    b->example(37);settle();click("node3");click("routerProtocols");settle();
    click("fieldМоя AS");type("65001");click("startBgp");settle();
    expect(b->info(3)["bgp"].toMap()["asn"]=="65001","start BGP");
    click("fieldIP соседа");type("192.0.2.2");click("fieldAS соседа");type("64550");click("applyBgpPeer");settle();
    expect(b->info(3)["bgp"].toMap()["peers"].toList().size()==1,"create neighbor");
    click("Сети");click("fieldАдрес сети");type("10.37.1.0");click("applyBgpNetwork");settle();
    expect(b->info(3)["bgp"].toMap()["networks"].toList().size()==1,"announce BGP prefix");
    b->advance(5*SEC);click("Пути");settle();
    expect(b->info(3)["bgp"].toMap()["paths"].toList().size()==1,"read BGP paths");
    expect(!b->grade().contains(false),"BGP across cities");
    b->example(38);settle();click("node3");click("routerProtocols");settle();
    click("tunnelDestination");key(Qt::Key_End,"");key(Qt::Key_Return,"\r");settle(125);
    click("suggestSite");click("mirrorSite");settle();click("saveTunnel");settle();
    expect(b->info(5)["tunnels"].toMap()["profiles"].toList().size()==1,"build both tunnel endpoints");
    b->probe(1,2);b->advance(SEC);settle();
    expect(b->info(3)["tunnels"].toMap()["profiles"].toList().value(0).toMap()["ready"].toBool(),"establish site session");
    expect(!b->grade().contains(false),"secure site lab");
    b->example(39);settle();click("node3");click("routerProtocols");click("editTunnel");click("tunnelAdvanced");
    click("clampTunnel");click("saveTunnel");settle();
    expect(!b->grade().contains(false),"restore large HTTP requests via MSS");
    b->example(42);settle();click("node3");click("protectionTab");settle();click("Проверка");click("runInspection");settle();
    expect(findItem(w->contentItem(),"inspection4"),"all five isolated cases");
    click("Правила");click("bpduProtection");click("fieldЛимит Broadcast, кадров/с");
    key(Qt::Key_A,"",Qt::ControlModifier);type("16");click("applyProtection");settle();
    expect(!b->grade().contains(false),"guard user port");
    b->example(41);settle();click("node3");click("protectionTab");settle();click("protectArp");click("sourceGuard");click("applyProtection");
    click("protectionPort");key(Qt::Key_Home,"");key(Qt::Key_Down,"");key(Qt::Key_Return,"\r");settle(125);
    click("trustArp");click("applyProtection");settle();
    expect(!b->grade().contains(false),"preserve employee DHCP and ping");
    b->example(38);settle();click("node3");click("routerProtocols");settle();
    for(auto title:{"fieldСвой внешний IP","fieldВнешний IP соседа","fieldСвоя сеть","fieldУдалённая сеть"}){
        auto field=findItem(w->contentItem(),title);
        expect(field&&field->width()>109,"readable field "+QString(title));
    }
    if(auto cidr=findItem(w->contentItem(),"fieldСвоя сеть")){
        cidr->setProperty("text","192.168.254.128/25");settle();
        expect(readableInput("fieldСвоя сеть","192.168.254.128/25"),"tunnel network shows the complete prefix");
    }
    b->example(-1);settle();
    click("Файл");click("Стартовое окно");click("startGallery");
    expect(prop("modal")=="gallery","open bundled gallery");
    expect(centeredPopup(),"centered gallery");
    click("galleryQuery");type("vless");settle();click("launchPreset");settle(125);
    expect(b->presetKey()=="11-proxy"&&prop("modal").isEmpty(),"search and open the virtual library");
    click("sampleStep0");b->advance(SEC);settle();
    expect(b->webPage(1).contains("Библиотека")&&prop("section")=="web","browser through a second network");
    click("proxyToggle");b->advance(SEC);settle();
    expect(b->webPage(1).contains("Нет пути"),"turn off the virtual proxy");
    click("proxyTab");settle();click("proxyImport");key(Qt::Key_Home,"");key(Qt::Key_Down,"");key(Qt::Key_Return,"\r");settle();
    const auto uuid=findItem(w->contentItem(),"fieldУчебный UUID");
    expect(uuid&&uuid->property("text").toString().size()==36&&readableInput("fieldУчебный UUID",uuid->property("text").toString()),
           "imported classroom UUID fits in the inspector");
    click("Включён");click("proxySave");settle();
    expect(prop("section")=="web"&&flag(b->info(1)["proxy"].toMap(),"enabled"),"import the classroom profile");
    click("webUrl");key(Qt::Key_Return,"\r");b->advance(SEC);settle();
    expect(b->webPage(1).contains("Библиотека"),"retry proxy after import");
    expect(b->openPreset("12-home"),"home template");settle();
    click("sampleStep1");b->advance(SEC);settle();
    expect(str(b->webStatus(2),"state")=="wait"&&!flag(b->info(2),"bound"),"Wi-Fi browser waits for address checks");
    waitLease(2);b->advance(SEC);settle();
    expect(b->webPage(2).contains("Домашний кинотеатр"),"first Wi-Fi request while DHCP is starting");
    click("Снять выделение");settle();click("sampleStep2");settle();
    expect(prop("section")=="protocols"&&prop("protocolPage")=="nat","inspect home NAT");
    b->openPreset("03-reserve");settle();click("sampleStep0");settle();
    expect(prop("pane")=="reserve","run gallery failover");
    qInfo()<<"UI checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
