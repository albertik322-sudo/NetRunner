#include "ReportService.h"
#include "Bridge.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QFile>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QScreen>
#include <QSysInfo>
#include <QThread>
#include <QWindow>
#include <cmath>

namespace {
// Only short identifiers supplied by simulator code. Never pass a UI label,
// free text, an exception message or an arbitrary model object to the report.
QString token(const QString& s) {
    static const QRegularExpression allowed(R"(\A[A-Za-z0-9_-]{1,48}\z)");
    return allowed.match(s).hasMatch()?s:QString();
}
QString versionPart(const QString& s) {
    static const QRegularExpression allowed(R"(\A[A-Za-z0-9._+-]{1,64}\z)");
    return allowed.match(s).hasMatch()?s:QStringLiteral("unknown");
}
double finiteValue(double v) {
    return std::isfinite(v) ? qBound(-1.e12,v,1.e12) : 0.;
}
int portIndex(Port* port) {
    const auto& ports=port->owner->ports;
    for(size_t i=0;i<ports.size();++i)if(ports[i].get()==port)return int(i)+1;
    return 0;
}
}

// Read the living network directly. The serializer also contains credentials,
// application data and instructor notes, so do not serialize and redact it.
QJsonObject Bridge::diagnosticTopology(int selected,int focusWire,int frameId) const {
    QJsonArray nodes,links,walls,frames;
    QSet<int> included,added;
    const auto* anchor=record(frameId);
    const auto& cables=net_->cables;
    auto insertNode=[&](int id){
        auto it=net_->devices.find(id);
        if(it==net_->devices.end()||included.contains(id)||nodes.size()>=192)return;
        const auto& d=it->second;
        const auto& node=*d.node;
        included.insert(id);
        QJsonObject row{{"id",id},{"type",token(d.type)},{"x",finiteValue(node.x)},{"y",finiteValue(node.y)},
                        {"power",node.powered},{"ports",int(node.ports.size())},{"ipv6",bool(d.ipv6)}};
        if(auto h=d.host())row["ipv4Configured"]=bool(h->targetFor().v);
        if(d.type=="ap"||d.radioClient()){
            const auto& r=d.radio;
            row["radio"]=QJsonObject{{"enabled",r.enabled},{"band",r.band},{"channel",r.channel},
                {"width",r.width},{"dbm",finiteValue(r.power)},{"ap",r.ap},{"reflections",r.reflections},
                {"signal",finiteValue(r.signal)},{"snr",finiteValue(r.snr)}};
        }
        nodes.append(row);
    };
    auto insertWire=[&](int id){
        auto it=cables.find(id);
        if(it==cables.end()||added.contains(id)||links.size()>=256)return;
        const auto& c=it->second;
        insertNode(c.a);insertNode(c.b);
        if(!included.contains(c.a)||!included.contains(c.b))return;
        auto p=c.link->end[0],q=c.link->end[1];
        added.insert(id);
        links.append(QJsonObject{{"id",id},{"a",c.a},{"b",c.b},{"portA",portIndex(p)},{"portB",portIndex(q)},
              {"type",token(c.kind)},{"metres",finiteValue(c.link->lengthM)},{"signal",c.link->signal&&c.link->reach()},
              {"left",token(portState(p))},{"right",token(portState(q))},
              {"mbps",int(p->negotiated()/1000000)}});
    };
    // A large topology is sampled around the actual selection and the inspected packet.
    insertNode(selected);insertWire(selected);insertWire(focusWire);
    if(anchor)insertWire(anchor->wire);
    if(selected>0)for(const auto& [id,c]:cables)if(c.a==selected||c.b==selected)insertWire(id);
    for(const auto& [id,c]:cables){if(links.size()>=256)break;insertWire(id);}
    for(const auto& [id,d]:net_->devices){if(nodes.size()>=192)break;insertNode(id);}
    for(bool priority:{true,false})for(const auto& item:net_->walls){
        if(walls.size()>=96)break;
        const auto wall=item.toMap();
        if((wall.value("id").toInt()==selected)!=priority)continue;
        QJsonObject row{{"material",token(wall.value("material").toString())}};
        for(auto key:{"id","x","y","x2","y2","db24","db5","db6","rough","specimen"})
            if(wall.contains(key))row[key]=finiteValue(wall.value(key).toDouble());
        walls.append(row);
    }
    auto frameInfo=[&](const Record& r){
        frames.append(QJsonObject{{"serial",r.serial},{"wire",r.wire},{"a",r.a},{"b",r.b},
            {"protocol",token(r.protocol)},{"bytes",int(r.bytes.size())},{"received",r.received},
            {"time",finiteValue(double(r.time)/SEC)}});
    };
    if(anchor)frameInfo(*anchor);
    for(auto it=captureOrder.crbegin();it!=captureOrder.crend()&&frames.size()<16;++it)if(*it!=anchor)frameInfo(**it);
    return {{"nodes",nodes},{"links",links},{"walls",walls},{"frames",frames},
            {"partial",nodes.size()!=int(net_->devices.size())||links.size()!=int(cables.size())||walls.size()!=net_->walls.size()}};
}

void ReportService::setWindow(QWindow* win,const QString& backend) {
    window=win;renderer=token(backend);
}

QJsonObject ReportService::environment() const {
    QJsonObject env{{"version",versionPart(QCoreApplication::applicationVersion())},{"qt",qVersion()},
        {"os",versionPart(QSysInfo::productType())},{"release",versionPart(QSysInfo::productVersion())},
        {"kernel",versionPart(QSysInfo::kernelVersion())},{"arch",versionPart(QSysInfo::currentCpuArchitecture())},
        {"appArch",versionPart(QSysInfo::buildCpuArchitecture())},{"threads",QThread::idealThreadCount()},
        {"locale",token(QLocale::system().name())},{"renderer",renderer},{"uptimeMs",uptime.elapsed()}};
    if(window){
        env["width"]=window->width();env["height"]=window->height();
        env["dpr"]=window->devicePixelRatio();
        if(auto s=window->screen()){
            env["screenWidth"]=s->size().width();env["screenHeight"]=s->size().height();
            env["dpi"]=qRound(s->logicalDotsPerInch());
        }
    }
    return env;
}

void ReportService::eventCode(const QString& event,const QString& code,int number) {
    static const QSet<QString> events{"start","project","edit","pane","section","selection","tool","dialog",
        "step","assess","knowledge","simulation","playback","probe","protocol","warning","notice","update",
        "theme","error","qml","binding","reference","type","quiz","radio","planner","diagnose","action",
        "button","choice","check","reject"};
    if(!events.contains(event)||phase!="idle")return;
    if(recent.size()==40)recent.pop_front();
    recent.push_back({uptime.elapsed(),event,token(code),number});
}

// Resolve click locations against literals in the embedded application, never
// against the user's files. Only a source unit and line number leave this method.
// A repeated caption is ambiguous, so prefer an objectName or a parent component.
void ReportService::control(QObject* item,const QString& kind) {
    if(!item||phase!="idle"||(kind!="button"&&kind!="choice"&&kind!="check"))return;
    if(item->objectName().startsWith("report"))return;
    static QHash<QString,QHash<QString,int>> literals;
    static const QRegularExpression field(
        R"nt(\b(objectName|text|symbol)\s*:\s*"([^"\\\r\n]{1,72})"(?=\s*[;}]|\s*$))nt");
    const QStringList keys{"objectName:"+item->objectName(),"text:"+item->property("text").toString(),
                           "symbol:"+item->property("symbol").toString()};
    QString fallback;
    for(auto owner=item->parent();owner;owner=owner->parent()){
        auto name=QString::fromLatin1(owner->metaObject()->className()).section("_QML",0,0);
        if(name.startsWith("QQuick")||name.startsWith("QML")||name.isEmpty()||name.size()>48)continue;
        if(!literals.contains(name)){
            QFile file(":/qt/qml/NetTracer/"+name+".qml");
            auto& index=literals[name];
            if(!file.open(QIODevice::ReadOnly))continue;
            int n=0;
            while(!file.atEnd()){
                ++n;
                const auto row=QString::fromUtf8(file.readLine());
                auto match=field.globalMatch(row);
                while(match.hasNext()){
                    auto hit=match.next();
                    const auto key=hit.captured(1)+":"+hit.captured(2);
                    index[key]=index.contains(key)?0:n;
                }
            }
        }
        const auto index=literals.value(name);
        if(index.isEmpty())continue;
        if(fallback.isEmpty())fallback=name;
        for(const auto& key:keys)if(const int line=index.value(key)){
            eventCode(kind,name,line);return;
        }
    }
    if(!fallback.isEmpty())eventCode(kind,fallback,0);
}

void ReportService::qmlWarning(const QUrl& source,int line,const QString& text) {
    if(source.scheme()!="qrc"||!source.path().startsWith("/qt/qml/NetTracer/"))return;
    const auto file=source.fileName();
    if(!file.endsWith(".qml"))return;
    const auto type=text.contains("Binding loop")?"binding":text.contains("ReferenceError")?"reference":
                    text.contains("TypeError")?"type":"qml";
    eventCode(type,file.chopped(4),line);
}

bool ReportService::capture(const QVariantMap& view) {
    if(phase!="idle")return false;
    const auto at=uptime.elapsed();
    const auto captured=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QJsonObject ui;
    for(auto key:{"pane","section","dialog","tool","protocol","palette","topic","sample","update","radioView","tab"})
        ui[key]=token(view.value(key).toString());
    for(auto key:{"dark","fullscreen","advanced","collapsed","simulation","grid","snap","knowledge","manual",
                  "practicing","archive","demo","stream","errorVisible","showDistances","tuning","motion"})
        ui[key]=view.value(key).toBool();
    for(auto key:{"selected","selectionCount","source","target","filterWire","frame","libraryLevel",
                  "question","meter","receiver","controller","sampleStep","panelStep","selectedPort","protocolStep"})
        ui[key]=view.value(key).toInt();
    for(auto key:{"scale","zoom","panX","panY"})
        ui[key]=finiteValue(view.value(key).toDouble());
    const auto task=sim.lesson();
    const int id=sim.practiceId();
    QJsonObject course{{"id",id},{"custom",!id&&!task.isEmpty()}};
    if(id){
        const auto builtIn=sim.library().at(id).toMap();
        course["title"]=builtIn.value("name").toString().left(160);
        course["level"]=builtIn.value("level").toInt();
    }
    if(!task.isEmpty()){
        for(auto key:{"step","done","steps","stars"})course[key]=view.value(key).toInt();
        for(auto key:{"complete","quiz","guided"})course[key]=view.value(key).toBool();
        course["hints"]=int(task.value("used").toList().size());
        QJsonArray checks;
        for(const auto& item:view.value("checks").toList()){
            if(checks.size()>=128)break;
            checks.append(item.toBool());
        }
        course["checks"]=checks;
    }
    QJsonArray history;
    for(const auto& item:recent)if(at-item.time<=15*60*1000)
        history.append(QJsonObject{{"agoMs",at-item.time},{"event",item.name},{"code",item.code},{"number",item.number}});
    const auto env=environment();
    QJsonObject network{{"nodes",int(sim.devices().size())},{"links",int(sim.links().size())},
        {"walls",int(sim.walls().size())},{"notes",int(sim.notes().size())},{"frames",sim.count()},
        {"preset",token(sim.presetKey())},{"running",sim.running()},{"speed",sim.speed()},
        {"seconds",finiteValue(sim.seconds())},{"dirty",sim.dirty()},{"fileOpen",!sim.path().isEmpty()}};
    topology=sim.diagnosticTopology(ui["selected"].toInt(),ui["filterWire"].toInt(),ui["frame"].toInt());
    // The meter may show an uncommitted power/channel preview. Keep its actual
    // displayed reading separate from the configured nodes, inside the opt-in diagram.
    auto sample=view.value("reading").toMap();
    if(ui["tool"]=="meter"&&sample["id"].toInt()>0){
        QJsonObject reading;
        for(auto key:{"id","x","y","metres","signal","sinr","noise","mbps","tx","receiverPower","band","channel","width"})
            if(sample.contains(key))reading[key]=finiteValue(sample.value(key).toDouble());
        reading["available"]=sample["available"].toBool();
        reading["locked"]=sample["locked"].toBool();
        topology["reading"]=reading;
    }
    snapshot={{"schema",1},{"capturedAt",captured},{"environment",env},{"view",ui},
              {"course",course},{"network",network},{"events",history}};
    overview={{"course",course.toVariantMap()},{"network",network.toVariantMap()},{"view",ui.toVariantMap()},
              {"events",int(history.size())},{"partial",topology["partial"].toBool()},
              {"environment",env.toVariantMap()}};
    phase="draft";
    emit changed();
    return true;
}

QJsonObject ReportService::diagnostic(bool diagram) const {
    auto info=snapshot;
    if(diagram&&!info.isEmpty()&&!updateDraft())info["diagram"]=topology;
    return info;
}

QString ReportService::preview(bool diagram) const {
    return QString::fromUtf8(QJsonDocument(diagnostic(diagram)).toJson(QJsonDocument::Indented));
}
