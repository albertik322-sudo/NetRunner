#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include "WindowSizing.h"
#include "Feedback.h"
#include "UpdateService.h"
#include "ReportService.h"
#include <QSGRendererInterface>
#include <QFontDatabase>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QQuickImageProvider>
#include "HardwareArt.h"
#include "NetCatArt.h"
#include <QSvgRenderer>
#include <QPainter>
#include <QPainterPath>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QTimer>
#include <QIcon>
#include <QLibraryInfo>
#include <QTranslator>
#include <QLocale>
#include <cmath>
#include <utility>
#include "Bridge.h"
#include "Glossary.h"
#include "Knowledge.h"
#include <QKeyEvent>
#include "Paragraph.h"
#include "RadioImage.h"
#include "RoomView.h"
#if defined(Q_OS_WIN) && defined(NETTRACER_QA)
#include <windows.h>
#endif

// Handle window-scoped help and reporting even when a text field owns focus.
class WindowShortcuts final : public QObject {
    bool eventFilter(QObject* obj,QEvent* event) override {
        if(event->type()!=QEvent::KeyPress)return false;
        const auto* key=static_cast<QKeyEvent*>(event);
        const bool help=key->key()==Qt::Key_F1&&key->modifiers()==Qt::NoModifier;
        const bool report=key->key()==Qt::Key_F12&&key->modifiers()==Qt::ControlModifier;
        if(!help&&!report)return false;
        if(!key->isAutoRepeat())QMetaObject::invokeMethod(obj,report?"reportProblem":"showKnowledge");
        event->accept();
        return true;
    }
};

class Icons final : public QQuickImageProvider {
    // Both layers use the same rounded path. Qt Quick caches each size
    // and tint, so animating progress never redraws the artwork.
    static QImage award(const QSize& px,const QColor& ink,bool outline){
        QPainterPath star;
        star.moveTo(50,8);
        star.cubicTo(57,8,60,20,64,27);
        star.quadTo(65.5,30.5,69.5,31);
        star.cubicTo(78,32.5,91,32,93,39);
        star.cubicTo(95,46,85,52.5,79.5,58);
        star.quadTo(76.5,61,77.5,65);
        star.cubicTo(79,74,83,86,76.5,89.5);
        star.cubicTo(70,93,61,85.5,54,82.5);
        star.quadTo(50,80,46,82.5);
        star.cubicTo(39,85.5,30,93,23.5,89.5);
        star.cubicTo(17,86,21,74,22.5,65);
        star.quadTo(23.5,61,20.5,58);
        star.cubicTo(15,52.5,5,46,7,39);
        star.cubicTo(9,32,22,32.5,30.5,31);
        star.quadTo(34.5,30.5,36,27);
        star.cubicTo(40,20,43,8,50,8);
        star.closeSubpath();

        QImage image(px,QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(px.width()/100.,px.height()/100.);
        QLinearGradient light(37,12,60,88);
        light.setColorAt(0,ink.lighter(outline?111:127));
        light.setColorAt(.55,ink);
        light.setColorAt(1,ink.darker(outline?112:120));
        if(outline){
            painter.strokePath(star,QPen(light,6.1,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        }else{
            painter.fillPath(star,light);
            painter.setClipPath(star);
            QLinearGradient edge(45,12,55,89);
            edge.setColorAt(0,QColor(255,255,255,100));
            edge.setColorAt(.48,QColor(255,255,255,12));
            edge.setColorAt(1,QColor(55,17,95,58));
            painter.strokePath(star,QPen(edge,16,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            // Reserve the small accent for the larger completion screen.
            if(px.width()>=72){
                QPainterPath glint;
                glint.moveTo(43,27);
                glint.quadTo(46,19,49.5,18);
                painter.strokePath(glint,QPen(QColor(255,255,255,160),4,Qt::SolidLine,Qt::RoundCap));
            }
        }
        painter.end();
        return image;
    }

    // Both palettes in NetCat-Kit use the same paths as our 338 Phosphor
    // glyphs. Keep just the two inks and layer opacity for each treatment.
    static QByteArray themed(QByteArray svg,const QString& name,bool dark){
        const auto key=name.endsWith("-duotone")?name.chopped(8):name;
        const bool alert=key=="bug"||key=="lightning"||key=="shield-warning"||
                         key=="speaker-slash"||key=="trash"||key=="warning"||key=="wifi-slash";
        const char* ink=dark?(alert?"#FF709F":"#46F5FA"):(alert?"#AF004E":"#07334B");
        const char* fill=dark?(alert?"#34F5FF":"#FF1880"):(alert?"#00B9CE":"#FF0076");
        svg.replace("currentColor",ink);
        svg.replace("opacity=\"0.2\"",QByteArray("fill=\"")+fill+"\" opacity=\""+(dark?"0.55":"0.35")+"\"");
        return svg;
    }
public:
    Icons():QQuickImageProvider(QQuickImageProvider::Image){}
    QImage requestImage(const QString& id,QSize* size,const QSize& requested)override{
        QString name=id.section('/',0,0);
        const auto color=QColor::fromString("#"+id.section('/',1,1));
        if(name=="award-face"||name=="award-rim"){
            const QSize px=requested.isEmpty()?QSize(48,48):requested;
            if(size)*size=px;
            return award(px,color,name=="award-rim");
        }
        if(name=="dotted"){
            QImage pattern(3,1,QImage::Format_ARGB32_Premultiplied);
            pattern.fill(Qt::transparent);
            pattern.setPixelColor(0,0,color);
            *size=pattern.size();
            return pattern;
        }
        if(name.contains('.'))return {};
        const auto variant=id.section('/',2,2);
        if(variant.endsWith("-duo")&&QFile::exists(":/art/icons/"+name+"-duotone.svg"))name+="-duotone";
        QFile f(":/art/icons/"+name+".svg");
        if(!f.open(QIODevice::ReadOnly)){qWarning()<<"Missing icon"<<name;return {};}
        auto data=f.readAll();
        if(variant.isEmpty())data.replace("currentColor",color.name().toLatin1());
        else data=themed(std::move(data),name,variant.startsWith("dark"));
        QSvgRenderer svg(data);
        QSize px=requested.isValid()?requested:QSize(48,48);*size=px;
        QImage image(px,QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);QPainter painter(&image);svg.render(&painter);
        return image;
    }
};
#ifdef NETTRACER_QA
static bool samsung(QScreen* screen){
    if(!screen||screen==QGuiApplication::primaryScreen())return false;
#ifdef Q_OS_WIN
    DISPLAY_DEVICEW d{};d.cb=sizeof(d);
    for(DWORD i=0;EnumDisplayDevicesW(reinterpret_cast<LPCWSTR>(screen->name().utf16()),i,&d,0);++i){
        if((d.StateFlags&DISPLAY_DEVICE_ACTIVE) && QString::fromWCharArray(d.DeviceID).contains("SAM0C12",Qt::CaseInsensitive))return true;
    }
#endif
    return screen->model().contains("S24E391",Qt::CaseInsensitive);
}
int runInteractions(QQuickWindow*,Bridge*);
#endif
int main(int argc,char** argv){
    QQuickStyle::setStyle("Basic");
    QGuiApplication app(argc,argv);
#ifdef Q_OS_LINUX
    app.setDesktopFileName("nettracer");
#endif
    // The existing application/organization IDs own the user's QSettings,
    // draft files, and progress. Change only the product shown to the user.
    app.setApplicationName("NetTracer");app.setApplicationDisplayName(">_NetRunner");
    app.setApplicationVersion(NETTRACER_VERSION);
    QLocale::setDefault(QLocale(QLocale::Russian,QLocale::Russia));
    QTranslator base,declarative;
    auto translate=[&](QTranslator& translator,QString package){
        auto path=QCoreApplication::applicationDirPath()+"/translations";
        if(translator.load(package,path)||translator.load(package,QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
            app.installTranslator(&translator);
    };
    translate(base,"qtbase_ru");translate(declarative,"qtdeclarative_ru");
    // The launcher has hand-picked faces at small sizes and a full cat
    // with an Ethernet cable at large sizes. PNG covers Qt kits without ICO.
    const QIcon launcher(":/app/NetTracer.ico");
    app.setWindowIcon(launcher.availableSizes().isEmpty()?QIcon(":/app/nettracer.png"):launcher);
    app.setOrganizationName("NetTracer");
    const auto args=app.arguments();
#ifdef NETTRACER_QA
    // Load the ordinary packaged QML with isolated services. No test
    // window, recorded actions, settings, network or special screen.
    const bool startup=args.contains("--qml-startup");
    if(startup&&QGuiApplication::platformName()!="offscreen")return 8;
    bool strict=args.contains("--samsung");
    QScreen* display=nullptr;
    for(auto s:app.screens()){
        if(args.contains("--screens"))qInfo()<<s->name()<<s->model()<<s->geometry()<<samsung(s);
        if(samsung(s))display=s;
    }
    if(args.contains("--screens"))return 0;
    if(strict&&!display){qCritical()<<"Samsung S24E391 unavailable. No window created.";return 3;}
    if(!display)display=app.primaryScreen();
    bool qaDisplay=strict;
#ifdef Q_OS_LINUX
    // A CI guest uses an isolated Xvfb screen, with no physical display.
    qaDisplay|=args.contains("--virtual-display")&&qEnvironmentVariable("NETTRACER_XVFB")==qEnvironmentVariable("DISPLAY")
        &&qEnvironmentVariable("DISPLAY").startsWith(':')&&QGuiApplication::platformName()=="xcb";
#endif
    const bool automated=startup||(qaDisplay && (args.contains("--pan-test")||args.contains("--test-ui")||args.contains("--capture")));
#else
    QScreen* display=app.primaryScreen();
    constexpr bool automated=false;
#endif
    for(const auto* file:{":/art/Manrope.ttf",":/art/Exo2.ttf",":/art/JetBrainsMono.ttf"}){
        if(QFontDatabase::addApplicationFont(QString::fromLatin1(file))<0)qWarning()<<"Font missing"<<file;
    }
    QFont font("Manrope");font.setWeight(QFont::Normal);font.setPixelSize(14);app.setFont(font);
    Bridge bridge(nullptr,automated);
#ifdef NETTRACER_QA
    Feedback feedbackPlayer(automated);
    UpdateService updates(automated);
    QTimer reviewClock;
    if(automated){QObject::connect(&reviewClock,&QTimer::timeout,&bridge,&Bridge::pump);reviewClock.start(20);}
#else
    Feedback feedbackPlayer;
    UpdateService updates;
#endif
    ReportService reports(bridge);
    QObject::connect(&updates,&UpdateService::catalogVerified,&reports,&ReportService::setVerifiedCatalog);
    QObject::connect(&updates,&UpdateService::issueRecorded,&reports,&ReportService::setUpdateFailures);
#ifdef NETTRACER_QA
    if(automated)reports.isolate();
#endif
    if(!automated)reports.setDraftRoot(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    bridge.example(0);
    QString error;
    for(auto argument:args.mid(1))if(!automated&&argument.endsWith(".ntt",Qt::CaseInsensitive)){
        auto connection=QObject::connect(&bridge,&Bridge::problem,[&](QString msg){error=msg;});
        bridge.open(QUrl::fromLocalFile(QFileInfo(argument).absoluteFilePath()));
        QObject::disconnect(connection);break;
    }
    QString vocabulary=":/art/terms.txt";
#ifdef NETTRACER_QA
    if(automated&&args.contains("--dev-ui"))vocabulary=QDir::current().absoluteFilePath("src/ui/assets/terms.txt");
#endif
    Glossary glossary(vocabulary);
    Knowledge topics(vocabulary.left(vocabulary.lastIndexOf('/')+1)+"questions.txt",glossary.entries(),automated);
    Paragraph paragraph;
    qmlRegisterType<RoomView>("NetRunner.Room",1,0,"RoomView");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("incident",&reports);
    QObject::connect(&engine,&QQmlEngine::warnings,&reports,[&reports](const QList<QQmlError>& warnings){
        for(const auto& item:warnings)reports.qmlWarning(item.url(),item.line(),item.description());
    });
    engine.rootContext()->setContextProperty("updater",&updates);
    engine.rootContext()->setContextProperty("uiAudio",&feedbackPlayer);
    engine.rootContext()->setContextProperty("lexicon",&glossary);
    engine.rootContext()->setContextProperty("topics",&topics);
    engine.rootContext()->setContextProperty("paragraphs",&paragraph);
    engine.addImageProvider("symbols",new Icons);
    engine.addImageProvider("hardware",new HardwareArt);
    auto* catArt=new NetCatArt;
    engine.addImageProvider("netcat",catArt);
    engine.rootContext()->setContextProperty("netCatArt",catArt);
    engine.addImageProvider("radioloss",new RadioImage);
    engine.rootContext()->setContextProperty("sim",&bridge);
    engine.rootContext()->setContextProperty("persistentSettings",!automated);
    engine.rootContext()->setContextProperty("startupError",error);
    engine.rootContext()->setContextProperty("targetDisplay",display);
#ifdef NETTRACER_QA
    if(automated&&!startup){
        // Keep the production QML tree free of scenario setup and scripted clicks.
        // Load additional window members only for an isolated test session.
        const bool dev=args.contains("--dev-ui");
        const QString path=dev?QDir::current().absoluteFilePath("src/ui/qml/Main.qml")
                              :QStringLiteral(":/qt/qml/NetTracer/Main.qml");
        QFile windowSource(path),scenes(":/tests/Review.qml.inc");
        if(!windowSource.open(QIODevice::ReadOnly)||!scenes.open(QIODevice::ReadOnly))return 10;
        auto code=windowSource.readAll().trimmed();
        if(!code.endsWith('}'))return 10;
        code.chop(1);
        code+=scenes.readAll();
        code+="}\n";
        engine.loadData(code,dev?QUrl::fromLocalFile(path):QUrl("qrc"+path));
    }else
#endif
    engine.loadFromModule("NetTracer","Main");
    if(engine.rootObjects().isEmpty())return 1;
    auto window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if(!window)return 2;
#ifdef NETTRACER_QA
    if(startup)return window->isVisible()?9:0;
#endif
    const auto api=window->rendererInterface()->graphicsApi();
#ifdef Q_OS_WIN
    // Do this on our own window before the swap chain is created. Qt
    // then drives animations by timers on mixed refresh rate desktops.
    // The packet engine runs on a separate virtual clock.
    if(api==QSGRendererInterface::Direct3D11&&!qEnvironmentVariableIsSet("QSG_NO_VSYNC")){
        QList<qreal> rates;
        for(auto screen:app.screens())rates.append(screen->refreshRate());
        if(windowSizing::mixedRefresh(rates)){
            auto format=window->requestedFormat();
            format.setSwapInterval(0);window->setFormat(format);
        }
    }
#endif
    const QStringList graphics{"unknown","software","openvg","opengl","d3d11","vulkan","metal","null","d3d12"};
    reports.setWindow(window,graphics.value(int(api),"unknown"));
    WindowShortcuts windowShortcuts;
    window->installEventFilter(&windowShortcuts);
    window->setScreen(display);
    QRect available=display->availableGeometry();
    windowSizing::apply(window,display);
    QObject::connect(window,&QWindow::screenChanged,window,[window](QScreen* s){windowSizing::apply(window,s);});
    auto watchArea=[window](QScreen* s){
        auto refresh=[window,s](){if(s==window->screen())windowSizing::apply(window,s);};
        QObject::connect(s,&QScreen::availableGeometryChanged,window,refresh);
        QObject::connect(s,&QScreen::logicalDotsPerInchChanged,window,refresh);
    };
    for(auto screen:app.screens())watchArea(screen);
    QObject::connect(&app,&QGuiApplication::screenAdded,window,watchArea);
    QSettings preferences;
    bool maximize=!automated&&preferences.value("Window/maximized",true).toBool();
    QSize size=windowSizing::initial(available.size(),automated?QSize():preferences.value("Window/size").toSize());
    if(!automated){
        // Keep the last restored size even when closing from a maximized
        // or full-screen window. Defer the sample until native state changes
        // settle. Saving coordinates can strand a window on a missing screen.
        auto restored=new QTimer(window);
        restored->setSingleShot(true);
        restored->setInterval(160);
        auto changed=[restored](){restored->start();};
        QObject::connect(window,&QWindow::widthChanged,window,changed);
        QObject::connect(window,&QWindow::heightChanged,window,changed);
        QObject::connect(window,&QWindow::visibilityChanged,window,changed);
        QObject::connect(restored,&QTimer::timeout,window,[window](){
            if(window->visibility()==QWindow::Windowed)
                QSettings().setValue("Window/size",window->size());
        });
        QObject::connect(&app,&QCoreApplication::aboutToQuit,window,[window](){
            QSettings storage;
            const auto state=window->windowState();
            if(state==Qt::WindowNoState)storage.setValue("Window/size",window->size());
            if(state!=Qt::WindowMinimized)
                storage.setValue("Window/maximized",state==Qt::WindowMaximized||
                    (state==Qt::WindowFullScreen&&window->property("fromMaximized").toBool()));
        });
    }
#ifdef NETTRACER_QA
    if(qaDisplay){
        auto pos=args.indexOf("--size");
        if(pos>0&&args.size()>pos+2){size=QSize(args[pos+1].toInt(),args[pos+2].toInt());maximize=false;}
        if(size.width()+20>available.width()||size.height()+50>available.height()||
           size.width()<window->minimumWidth()||size.height()<window->minimumHeight()){
            qCritical()<<"Window does not fit"<<size<<"minimum"<<window->minimumSize()<<"available"<<available;
            return 4;
        }
        window->setFlag(Qt::WindowDoesNotAcceptFocus,automated);
        QObject::connect(&app,&QGuiApplication::screenRemoved,window,[&](QScreen* removed){if(removed==display){window->hide();app.exit(3);}});
        QObject::connect(window,&QWindow::screenChanged,window,[&](QScreen* s){if(s!=display){window->hide();app.exit(3);}});
    }
#endif
    window->resize(size);
    window->setPosition(available.x()+(available.width()-size.width())/2,available.y()+(available.height()-size.height())/2+12);
#ifdef NETTRACER_QA
    if(strict&&(!samsung(window->screen())||!available.contains(window->geometry())))return 4;
#endif
    if(!automated&&window->property("startFullscreen").toBool()){
        window->setProperty("fromMaximized",maximize);
        window->showFullScreen();
    }else if(maximize)window->showMaximized();else window->show();
#ifdef NETTRACER_QA
    if(automated){
        int scaleAt=args.indexOf("--ui-percent");
        if(scaleAt>0&&args.size()>scaleAt+1)window->setProperty("requestedPercent",std::clamp(args[scaleAt+1].toInt(),80,160));
        qInfo()<<"Screen"<<display->name()<<"DPR"<<display->devicePixelRatio()<<"work"<<available
               <<"min"<<window->minimumSize()<<"client"<<window->geometry();
    }
#ifdef Q_OS_WIN
    if(automated){
        auto handle=reinterpret_cast<HWND>(window->winId());
        RECT box{}; MONITORINFO monitor{sizeof(MONITORINFO),{},{},0};
        auto id=MonitorFromWindow(handle,MONITOR_DEFAULTTONULL);
        if(!id||!samsung(window->screen())||!GetMonitorInfoW(id,&monitor)||(monitor.dwFlags&MONITORINFOF_PRIMARY)
             ||!GetWindowRect(handle,&box)||box.left<monitor.rcMonitor.left||box.top<monitor.rcMonitor.top||
              box.right>monitor.rcMonitor.right||box.bottom>monitor.rcMonitor.bottom)return 4;
        ShowWindow(handle,SW_SHOWNOACTIVATE);
    }
#endif
#endif
    updates.start();
    QTimer::singleShot(30,window,[window]{QMetaObject::invokeMethod(window,"ready");});
#ifdef NETTRACER_QA
#include "WindowChecks.inc"
#endif
    return app.exec();
}
