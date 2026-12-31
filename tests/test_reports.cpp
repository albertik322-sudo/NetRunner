#include "ReportHarness.h"
#include "UpdateHarness.h"
#include "Bridge.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QFile>
#include <iostream>

static void waitForReply(ReportService& reporter){
    if(reporter.state()!="sending")return;
    QEventLoop events;
    QObject::connect(&reporter,&ReportService::changed,&events,&QEventLoop::quit);
    QTimer::singleShot(1500,&events,&QEventLoop::quit);events.exec();
}

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    app.setApplicationVersion(NETTRACER_TEST_VERSION);
    int checks=0,fails=0;
    auto expect=[&](bool ok,const char* why){++checks;if(!ok){qCritical()<<"FAIL"<<why;++fails;}};
    QTemporaryDir tmp;
    Bridge sim(nullptr,true,tmp.path());
    ReportService s(sim);
    ReportHarness transport(s);
    auto exportFixture=[&](const QString& name){
        if(!app.arguments().contains("--report-fixtures"))return;
        QDir().mkpath(".work/report-fixtures");
        QFile f(".work/report-fixtures/"+name+".json");
        expect(f.open(QIODevice::WriteOnly)&&f.write(transport.posted)==transport.posted.size(),"write fixture");
    };
    expect(sim.openPreset("26-air"),"open wireless lab");
    const QString secret="MarkerPrivate90";
    expect(sim.configure(0,{{"op","title"},{"title",secret}}),"project title");
    expect(sim.configure(1,{{"op","name"},{"name",secret}}),"device hostname");
    expect(sim.annotate(secret,8,2,0,0)>0,"note");
    sim.execute(1,secret);
    for(int i=0;i<80;i++)s.eventCode("selection","",i);
    sim.problem(secret);
    expect(!sim.configure(1,{{"op","name"},{"name",""}}),"generate input error");
    s.eventCode("secret",secret,0);
    s.qmlWarning(QUrl("qrc:/qt/qml/NetTracer/MeterPanel.qml"),62,"TypeError "+secret);
    s.qmlWarning(QUrl("file:///private/"+secret+".qml"),0,secret);
    const Map view{{"pane","meter"},{"tool","meter"},{"selected",2},{"unknown",secret},
                  {"reading",Map{{"id",2},{"signal",-62},{"sinr",18.1},{"tx",22.},{"ssid",secret}}},
                  {"topic","arp"},{"panX",5},{"zoom",2.0},{"source",1},{"password",secret}};
    expect(s.capture(view)&&s.state()=="draft"&&!s.capture({}),"freeze draft");
    const auto frozen=s.preview(true);
    auto obj=QJsonDocument::fromJson(frozen.toUtf8()).object();
    const auto diagram=obj["diagram"].toObject();
    expect(frozen.contains("\"reject\"")&&frozen.contains("\"Bridge\"")&&frozen.contains("configure-name"),"error location and operation");
    expect(!frozen.contains(secret)&&!frozen.contains("10.5.0.")&&!frozen.contains("Студия")&&
           !frozen.contains("Мастерская")&&!frozen.contains("password"),"no private fields");
    expect(obj["view"].toObject()["pane"]=="meter"&&obj["network"].toObject()["preset"]=="26-air","active workspace");
    expect(obj["environment"].toObject()["version"]==NETTRACER_TEST_VERSION&&obj["capturedAt"].isString(),"launch details");
    expect(obj["events"].toArray().size()==40&&obj["events"].toArray().last().toObject()["code"]=="MeterPanel","bounded safe breadcrumbs");
    expect(diagram["reading"].toObject()["signal"]==-62&&diagram["reading"].toObject()["tx"]==22,"actual meter preview");
    expect(diagram["nodes"].toArray().size()==sim.devices().size()&&diagram["nodes"].toArray().first().toObject()["id"]==2&&
           diagram["nodes"].toArray().first().toObject()["radio"].toObject().contains("dbm")&&
           diagram["walls"].toArray().size()==sim.walls().size()&&!diagram["partial"].toBool(),"radio layout");
    expect(!QJsonDocument::fromJson(s.preview(false).toUtf8()).object().contains("diagram"),"opt out");
    sim.example(26);
    expect(frozen==s.preview(true)&&transport.calls==0,"no network or changes before sending");
    for(auto invalid:{QString("   "),QString(3001,'x'),QString("a")+QChar(1)})s.send(invalid,true);
    expect(transport.calls==0,"invalid comments rejected");
    QString comment="Перемещаю стену.\nПоказания не меняются.";
    transport.status=0;
    s.send(comment,true);s.send(comment,true);
    expect(s.state()=="sending"&&transport.calls==1&&transport.postOnly,"single in-flight POST");
    expect(transport.request.url().toString()=="https://entingof.space/nettracer-reports/v1"&&
        transport.request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt()==QNetworkRequest::ManualRedirectPolicy&&
        transport.request.attribute(QNetworkRequest::CookieLoadControlAttribute)==QNetworkRequest::Manual&&
        transport.request.rawHeader("X-NetTracer-Report")=="1","fixed HTTPS endpoint without redirects or cookies");
    auto body=transport.data();
    expect(body.take("comment")==comment&&body.take("id").toString().size()==32&&body==obj,"preview exactly matches diagnostics");
    exportFixture("radio");
    const auto first=transport.posted;
    transport.expire();waitForReply(s);
    expect(s.state()=="error"&&s.preview(true)==frozen,"timeout retains snapshot");
    expect(s.detail().contains("15"),"timeout states the actual wait");
    const auto normalFile=tmp.filePath("normal.json");
    const auto normalUrl=QUrl::fromLocalFile(normalFile);
    const int beforeExport=transport.calls;
    expect(!s.saveUpdate(normalUrl,comment)&&!s.saveReport(QUrl("https://example.invalid/a.json"),comment,true)&&
           !s.saveReport(QUrl::fromLocalFile(tmp.filePath("net.ntt")),comment,true)&&!s.saveReport(normalUrl,"  ",true),
           "regular report requires a local JSON path and valid comment");
    expect(s.saveReport(normalUrl,comment,true),"user can export a failed regular report");
    QFile normalCopy(normalFile);
    expect(normalCopy.open(QIODevice::ReadOnly)&&normalCopy.readAll()==first&&
           transport.calls==beforeExport&&s.state()=="error"&&s.receipt().isEmpty(),
           "export matches the failed POST and never sends or confirms");
    normalCopy.close();
#ifdef Q_OS_WIN
    auto stopped=std::make_shared<std::atomic_bool>(true);
    auto full=first+QByteArray(ntupdate::maxReportBytes-first.size(),' ');
    expect(ntupdate::windowsRequest(full,stopped)["code"]=="timeout"&&
           ntupdate::windowsRequest(full+' ',stopped)["step"]=="request","Windows and Qt share the report size limit");
    transport.simulateWindowsFailure({{"code","network"},{"winError",12007}});
    expect(s.detail().contains("DNS")&&s.detail().contains("12007")&&s.detail().contains("«Повторить»")&&transport.qtRetry()&&
           transport.calls==beforeExport,"Windows DNS failure offers manual fallback only");
    transport.simulateWindowsFailure({{"code","network"},{"winError",12175}});
    expect(s.detail().contains("TLS")&&s.detail().contains("12175")&&transport.qtRetry()&&
           transport.calls==beforeExport,"Windows TLS failure offers manual fallback only");
#endif
    for(auto error:{QNetworkReply::HostNotFoundError,QNetworkReply::SslHandshakeFailedError}){
        transport.failure=error;
        const auto count=transport.calls;
        s.send(comment,true);waitForReply(s);
        expect(s.state()=="error"&&s.detail().contains(error==QNetworkReply::HostNotFoundError?"DNS":"TLS")&&
               !s.detail().contains("private-network-marker"),"diagnose DNS and TLS without raw errors");
        expect(transport.calls==count+1&&transport.posted==first,"no silent retry or new receipt");
        expect(!transport.qtRetry(),"failure of the fallback restores the normal route");
    }
    transport.failure=QNetworkReply::NoError;
    s.send(comment,true);s.cancel();
    expect(s.state()=="error"&&transport.posted==first,"cancel then retry same id");
    for(auto code:{302,400,413,429,503}){
        transport.status=code;s.send(comment,true);waitForReply(s);
        expect(s.state()=="error"&&transport.posted==first,"unsuccessful HTTP reply");
        expect(s.detail().contains("HTTP "+QString::number(code)),"report keeps the HTTP status");
    }
    transport.status=200;
    for(const auto& bad:{QByteArray("{}"),QByteArray("{\"accepted\":true,\"id\":\"other\"}"),QByteArray(4096,'x')}){
        transport.answer=bad;s.send(comment,true);waitForReply(s);
        expect(s.state()=="error"&&s.receipt().isEmpty(),"wrong acknowledgment");
        expect(s.detail().contains("подтвержден"),"invalid receipt identified separately");
    }
    transport.answer.clear();s.send(comment,true);waitForReply(s);
    expect(s.state()=="sent"&&transport.posted==first&&s.receipt().size()==15,"deduplicated success");
    const int calls=transport.calls;s.send("again",false);expect(transport.calls==calls,"sent report cannot resubmit");
    s.discard();expect(s.state()=="idle"&&s.summary().isEmpty()&&s.receipt().isEmpty(),"discard");

    const Map lab{{"dialog","letter"},{"step",2},{"steps",4},{"done",1},{"guided",true},{"stars",1},
                  {"checks",List{true,false,false,false}}};
    expect(s.capture(lab),"capture assignment");
    const auto course=s.summary()["course"].toMap();
    expect(course["id"].toInt()==26&&course["step"].toInt()==2&&course["title"].toString().size()&&
           course["checks"].toList().size()==4,"course progress, title and step");
    transport.status=503;s.send(comment,true);waitForReply(s);
    auto previous=transport.data()["id"].toString();
    expect(s.saveReport(normalUrl,comment,false)&&normalCopy.open(QIODevice::ReadOnly)&&
           !QJsonDocument::fromJson(normalCopy.readAll()).object().contains("diagram"),"export honors diagram opt-out");
    normalCopy.close();
    transport.status=201;s.send(comment+"!",false);waitForReply(s);
    expect(s.state()=="sent"&&transport.data()["id"].toString()!=previous&&!transport.data().contains("diagram"),"changed retry has fresh id");
    exportFixture("course");s.discard();
    auto doc=sim.snapshot();auto assignment=doc["lesson"].toMap();
    assignment["goal"]=secret;doc["lesson"]=assignment;
    expect(sim.load(doc,secret+".ntt")&&sim.practiceId()==0,"custom lesson with copied id");
    expect(s.capture(lab)&&s.summary()["course"].toMap()["custom"].toBool()&&!s.preview(true).contains(secret),"no instructor text or filename");s.discard();
    sim.benchmarkNetwork(1200);
    const int selected=sim.devices().last().toMap()["id"].toInt();
    expect(s.capture({{"selected",selected}}),"large topology");
    s.send(QString(3000,QChar(0x415)),true);waitForReply(s);
    const auto sampled=transport.data()["diagram"].toObject();
    expect(s.state()=="sent"&&sampled["partial"].toBool()&&transport.posted.size()<=196608&&
        sampled["nodes"].toArray().first().toObject()["id"]==selected&&sampled["links"].toArray().size()>0,"bound size and keep selection");
    exportFixture("large");s.discard();
    sim.example(-1);
    expect(s.capture({}),"empty topology");s.send("Пустая схема",false);waitForReply(s);
    expect(s.state()=="sent"&&transport.data()["network"].toObject()["nodes"]==0,"empty report");exportFixture("empty");
    s.discard();
#if defined(Q_OS_WIN) && defined(NETTRACER_WIREGUARD)
    sim.example(26);
    s.setDraftRoot(tmp.path());
    UpdateService updates(true);
    UpdateHarness network(&updates);
    network.installed(NETTRACER_TEST_VERSION);
    QObject::connect(&updates,&UpdateService::issueRecorded,&s,&ReportService::setUpdateFailures);
    QObject::connect(&updates,&UpdateService::catalogVerified,&s,&ReportService::setVerifiedCatalog);
    auto runCheck=[&](UpdateResponse response,QString expected="error"){
        network.net.responses<<response;updates.check();
        QEventLoop loop;
        QObject::connect(&updates,&UpdateService::changed,&loop,[&](){if(updates.state()!="checking")loop.quit();});
        QTimer::singleShot(900,&loop,&QEventLoop::quit);
        if(updates.state()=="checking")loop.exec();
        if(updates.state()!=expected)qWarning()<<"Update check expected"<<expected<<"got"<<updates.state();
        expect(updates.state()==expected,"injected check result");
    };
    expect(!s.captureUpdate(true)&&!s.captureUpdate(false)&&!s.deferred(),"no draft without update failure");
    network.installed("1.10.0");
    runCheck({updateFixture::good},"current");
    expect(s.captureUpdate(false)&&s.canCompare()&&s.summary()["count"]==0,"diagnose from a working copy");
    expect(s.previewUpdate(QString(QChar(0xd800))).isEmpty(),"reject unpaired surrogate in comment");
    const auto success=QJsonDocument::fromJson(s.previewUpdate("Проблема на 1.0.0").toUtf8()).object();
    const auto verified=success["verified"].toObject();
    expect(success["failures"].toArray().isEmpty()&&verified["target"]=="1.10.0"&&
       !verified.contains("reason")&&verified["http"]==200&&verified["bytes"].toInt()>0&&!success.contains("diagram"),
       "successful check has independent evidence");
    expect(s.deferUpdate("Проблема на 1.0.0"),"postpone successful comparison");
    s.discard();
    expect(s.captureUpdate(true)&&!s.summary()["broken"].toBool(),"recover working comparison");
    s.send("Проблема на 1.0.0",false);waitForReply(s);
    expect(s.state()=="sent"&&transport.data()==success&&!s.deferred(),"send exact comparison");
    exportFixture("update-ok");s.discard();
    const auto requests=transport.calls;
    // The signed fixture always offers 1.10.0. Simulate a previous client
    // throughout the failure and recovery, independently of the QA build.
    network.installed("1.9.1");
    UpdateResponse dns;dns.failure=QNetworkReply::HostNotFoundError;
    runCheck(dns);
    expect(s.captureUpdate(false)&&s.canCompare()&&s.summary()["updateOnly"].toBool(),"dedicated update form");
    const auto empty=QJsonDocument::fromJson(s.previewUpdate("").toUtf8()).object();
    expect(empty.value("comment")==""&&empty.value("schema")==2&&empty.size()==6&&
           empty["failures"].toArray().last().toObject()["reason"]=="dns","no comment needed for update");
    expect(!empty.contains("network")&&!empty.contains("view")&&!empty.contains("course")&&
           !empty.contains("events")&&!empty.contains("diagram")&&!s.preview(true).contains("diagram")&&
           !s.preview(true).contains("synthetic-private-host")&&!s.preview(true).contains("User:P@ss"),"no private scene or OS strings");
    runCheck({{},403});
    expect(QJsonDocument::fromJson(s.previewUpdate("").toUtf8()).object()==empty,"later failure does not alter report");
    s.compareWindows();s.cancel();
    expect(s.state()=="draft"&&s.canCompare(),"cancel comparison");
    s.compareWindows();
    QEventLoop delay;QTimer::singleShot(190,&delay,&QEventLoop::quit);delay.exec();
    expect(!s.canCompare()&&s.summary()["comparedOk"].toBool()&&transport.calls==requests,"compare with Windows no upload");
    const QString note="Проверка компьютера\n"+secret;
    const auto pending=QJsonDocument::fromJson(s.previewUpdate(note).toUtf8()).object();
    const auto local=tmp.filePath("report.json");
    expect(!s.saveUpdate(QUrl("https://example.invalid/a.json"),note)&&!s.saveUpdate(QUrl::fromLocalFile(tmp.filePath("setup.exe")),note)&&
           !s.saveUpdate(QUrl::fromLocalFile(tmp.filePath("test.ntt")),note)&&!s.saveUpdate(QUrl::fromLocalFile(local),QString(3001,'z')),"no invalid export");
    expect(s.saveUpdate(QUrl::fromLocalFile(local),note)&&transport.calls==requests,"save offline only");
    QFile exported(local);
    expect(exported.open(QIODevice::ReadOnly)&&QJsonDocument::fromJson(exported.readAll()).object()==pending,"exact exported JSON");
    transport.status=503;s.send(note,true);waitForReply(s);
    expect(s.state()=="error"&&transport.data()==pending&&s.receipt().isEmpty(),"offline retains update data");
    expect(s.deferUpdate(note)&&s.deferred()&&!s.deferUpdate(note)&&!s.canDefer(),"single opt-in deferred draft");
    const auto encrypted=tmp.filePath("Reports/update.draft");
    QFile draft(encrypted);
    expect(draft.open(QIODevice::ReadOnly)&&!draft.readAll().contains(secret.toUtf8()),"no plaintext in deferred report");draft.close();
    s.discard();
    {
        ReportService next(sim);ReportHarness retry(next);
        next.setDraftRoot(tmp.path());
        expect(next.deferred()&&retry.calls==0&&next.captureUpdate(true)&&next.summary()["comment"]==note,"new process profile, manual only");
        expect(!next.canCompare()&&next.summary()["comparedOk"].toBool()&&
               QJsonDocument::fromJson(next.previewUpdate(note).toUtf8()).object()==pending,"immutable original after restart");
        next.send(note,false);waitForReply(next);
        expect(next.state()=="sent"&&retry.data()==pending&&!next.deferred()&&!QFileInfo::exists(encrypted),"same key, confirmed then removed");
    }
    s.setDraftRoot(tmp.path());
    expect(!s.deferred()&&s.captureUpdate(false),"another report");
    transport.status=201;s.send("",false);waitForReply(s);
    expect(s.state()=="sent"&&transport.data()["comment"]==""&&transport.data()["failures"].toArray().size()==2,"automatic diagnostics without text");
    exportFixture("update");s.discard();
    expect(s.captureUpdate(false)&&s.deferUpdate("")&&s.deferred(),"store second draft");
    s.discard();
    expect(draft.open(QIODevice::WriteOnly|QIODevice::Truncate)&&draft.write("invalid")==7,"tamper private draft");draft.close();
    expect(s.captureUpdate(true)&&s.summary()["broken"].toBool(),"tampered draft rejected");
    const auto sentCount=transport.calls;s.send("changed",false);
    expect(transport.calls==sentCount&&s.removeDeferred()&&!QFileInfo::exists(encrypted),"reject corrupt replay and allow deletion");
    s.discard();
    UpdateResponse tls;tls.failure=QNetworkReply::SslHandshakeFailedError;tls.certificate=QSslError::CertificateExpired;tls.started=true;
    runCheck(tls);
    expect(s.captureUpdate(false),"tls capture");
    s.compareWindows();
    QEventLoop doneCompare;QTimer::singleShot(200,&doneCompare,&QEventLoop::quit);doneCompare.exec();
    s.send("В браузере работает",false);waitForReply(s);exportFixture("update-win");
    expect(s.state()=="sent"&&transport.data()["windows"].toObject()["code"]=="ok"&&
            transport.data()["failures"].toArray().last().toObject()["reason"]=="certificateDate","tls and windows comparison");
    s.discard();
    runCheck({updateFixture::good},"available");
    expect(updates.version()=="1.10.0","recovery offers the signed 1.10.0 update to a 1.9.1 client");
    expect(s.captureUpdate(false)&&s.canCompare(),"check after recovery");
    s.send("Повтор успешен",false);waitForReply(s);
    expect(s.state()=="sent"&&transport.data()["verified"].toObject()["http"]==200&&
           transport.data()["failures"].toArray().size()==3,"separate errors and verified check");
    exportFixture("update-recovered");s.discard();
#endif
    std::cout<<"Reports checks "<<checks<<" failed "<<fails<<std::endl;
    return fails?1:0;
}
