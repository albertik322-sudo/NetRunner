// Normal tests never contact the production receiver. The opt-in delivery path
// requires an isolated copy without Qt TLS support and an empty project.
if(QCoreApplication::arguments().contains("--update-report-check")||
   QCoreApplication::arguments().contains("--update-current-check")||
   QCoreApplication::arguments().contains("--update-isolation-check")||
   QCoreApplication::arguments().contains("--update-delivery-check")){
    const auto args=QCoreApplication::arguments();
    const bool currentCheck=args.contains("--update-current-check");
    const bool deliver=args.contains("--update-delivery-check");
    const bool live=deliver||args.contains("--update-isolation-check");
    auto* context=QQmlEngine::contextForObject(w);
    auto* r=qobject_cast<ReportService*>(context->contextProperty("incident").value<QObject*>());
    auto* u=qobject_cast<UpdateService*>(context->contextProperty("updater").value<QObject*>());
    if(!u||!r||!u->enabled()||!allowedDisplay||!b->example(-1)||!b->path().isEmpty())return 7;
    QTemporaryDir root;
    if(!root.isValid())return 7;
    r->setDraftRoot(root.path());
    QNetworkAccessManager publicSite;
    UpdateHarness mock(u);ReportHarness fake(*r);
    mock.installed(QCoreApplication::applicationVersion());
    auto item=[&](QString label){return findItem(w->contentItem(),label);};
    auto val=[&](QString label,const char* key){auto e=item(label);return e?e->property(key):QVariant();};
    auto photo=[&](QString name){
        if(!args.contains("--report-images")||live)return;
        if(!allowedDisplay||w->screen()!=startingScreen||!startingScreen->availableGeometry().contains(w->geometry())){expect(false,"screen");return;}
        settle(140);QDir().mkpath(".work/preview131");
        expect(w->grabWindow().save(".work/preview131/"+name+".png"),"image "+name);
    };
    auto settings=[&]{QMetaObject::invokeMethod(w,"openModal",Q_ARG(QVariant,"settings"));settle(150);};
    auto escape=[&](){key(Qt::Key_Escape,"");settle(135);};
    auto diagnose=[&]{return r->state()=="draft"&&item("reportInput")&&item("sendReport")&&!item("reportDiagram")&&r->summary()["updateOnly"].toBool();};
    auto error=[&](QNetworkReply::NetworkError code){
        UpdateResponse offline;offline.failure=code;mock.net.responses<<offline;
    };
    settings();
    if(currentCheck){
        if(!QSslSocket::supportsSsl()||deliver||args.contains("--update-isolation-check"))return 7;
        mock.live(publicSite);mock.standalone();
        click("checkUpdates");
        QElapsedTimer clock;clock.start();
        while(u->state()=="checking"&&clock.elapsed()<17000)settle(55);
        settle(140);
        const auto version=QCoreApplication::applicationVersion();
        expect(u->state()=="current"&&u->version()==version&&item("reportUpdateCheck"),"live signed current release");
        if(failed)return 7;
        photo("latest");
        click("reportUpdateCheck");settle(160);
        expect(diagnose()&&r->summary()["count"].toInt()==0,"no error in this copy");
        if(failed)return 7;
        photo("diagnosis");fake.useWindows();click("windowsCheck");
        clock.restart();
        while(r->state()=="comparing"&&clock.elapsed()<17000)settle(55);
        const auto check=QJsonDocument::fromJson(r->previewUpdate("").toUtf8()).object();
        const auto qt=check["verified"].toObject(),win=check["windows"].toObject();
        expect(qt["target"]==version&&qt["http"]==200&&qt["bytes"]==win["bytes"]&&
               win["version"]==version&&win["code"]=="ok"&&check["failures"].toArray().isEmpty(),
               "two independent clients see the same version");
        photo("confirmed");
        expect(fake.calls==0&&!check.contains("network")&&!check.contains("events")&&r->state()=="draft",
               "GET only and no unrelated data");
        qInfo()<<"Verified catalog"<<qt<<win;
        escape();expect(r->state()=="idle","close without sending");
        qInfo()<<"Current checks"<<passed<<"failed"<<failed;return failed?7:0;
    }
    if(!live){
        mock.installed("1.10.0");mock.manifest();click("checkUpdates");settle(175);
        expect(u->state()=="current"&&item("reportUpdateCheck")&&!item("reportUpdateFailure"),"report after successful check");
        photo("current");click("reportUpdateCheck");settle(160);
        const auto checked=QJsonDocument::fromJson(r->previewUpdate("").toUtf8()).object();
        expect(diagnose()&&checked["failures"].toArray().isEmpty()&&checked["verified"].toObject()["target"]=="1.10.0"&&
               r->canCompare()&&fake.calls==0&&!checked.contains("diagram"),"portable supports earlier issue without inventing a failure");
        photo("verified");escape();click("laterUpdate");settle(160);
        // The signed synthetic manifest is frozen at 1.10.0. Exercise the
        // retry from a previous client regardless of the QA build version.
        mock.reset();mock.installed("1.9.1");
    }
    if(live){
        if(QSslSocket::supportsSsl())return 7;
        mock.live(publicSite);
    }else error(QNetworkReply::HostNotFoundError);
    click("checkUpdates");settle(150);
    QElapsedTimer checking;checking.start();
    while(u->state()=="checking"&&checking.elapsed()<17000)settle(55);
    expect(u->state()=="error"&&item("reportUpdateFailure")&&u->failureCode()==(live?"TLS":"DNS")&&
           val("updateDetail","text").toString().contains(live?"HTTPS":"entingof.space"),"specific error with action");
    photo("dns");
    if(failed)return 7;
    click("reportUpdateFailure");settle(160);
    expect(diagnose()&&fake.calls==0&&!item("reportInDialog")&&r->summary()["result"].toMap()["reason"]==(live?"tlsMissing":"dns"),
           "isolated update draft without topology or upload");
    if(!diagnose())return 7;
    photo("report");
    if(live){
        fake.useWindows();
        click("windowsCheck");
        QElapsedTimer compareTime;compareTime.start();
        while(r->state()=="comparing"&&compareTime.elapsed()<17500)settle(55);
        expect(r->summary()["comparedOk"].toBool(),"production read only Windows comparison");
        const auto text=QString("NetTracer %1 • Проверка отчёта о сбое обновления. Изолированная копия без TLS Qt.").arg(QCoreApplication::applicationVersion());
        item("reportInput")->setProperty("text",text);settle(80);
        const auto check=QJsonDocument::fromJson(r->previewUpdate(text).toUtf8()).object();
        if(failed||check.size()!=7||check["windows"].toObject()["code"]!="ok"||check["schema"]!=2||check["failures"].toArray().size()!=1||
           check.contains("diagram")||check["comment"]!=text||check["environment"].toObject()["version"]!=QCoreApplication::applicationVersion())return 7;
        const auto failure=check["failures"].toArray().first().toObject();
        expect(failure["backend"]=="missing"&&!failure.contains("tls")&&check["windows"].toObject()["http"]==200,
               "actual Qt HTTPS failure, Windows signed response");
        qInfo()<<"Isolated"<<failure["reason"]<<check["windows"].toObject()["version"];
        if(!deliver||failed){qInfo()<<"Isolation checks"<<passed<<"failed"<<failed;return failed?7:0;}
        click("sendReport");
        QElapsedTimer clock;clock.start();
        while(r->state()=="sending"&&clock.elapsed()<18000)settle(40);
        expect(r->state()=="sent"&&r->receipt().startsWith("NT-"),"production update report");
        qInfo()<<"Delivery"<<r->state()<<r->receipt()<<r->detail();
        if(r->state()=="sent"){click("reportDone");settle(100);}
        expect(prop("modal")=="updates"&&u->state()=="error","return to original error");
        qInfo()<<"Delivery checks"<<passed<<"failed"<<failed;return failed?7:0;
    }
    click("windowsCheck");settle(200);
    expect(r->summary()["comparedOk"].toBool()&&fake.calls==0&&!item("windowsCheck"),"comparison does not submit");
    photo("compared");
    type("Browser OK");settle();
    click("reportPreview");settle(100);
    expect(item("diagnosticSummary")&&fake.calls==0,"preview, no network");
    photo("summary");
    click("reportRaw");settle(120);photo("raw");
    const auto preview=QJsonDocument::fromJson(r->previewUpdate("Browser OK").toUtf8()).object();
    expect(item("diagnosticPreview")&&preview["schema"]==2&&preview["failures"].toArray().size()==1&&
        !preview.contains("diagram")&&!preview.contains("events")&&!preview.contains("course")&&!preview.contains("view")&&
        !r->previewUpdate("Browser OK").contains("synthetic-private-host"),"no unrelated context or diagnostic strings");
    click("reportBack");settle();
    fake.status=503;click("sendReport");settle(140);
    expect(r->state()=="error"&&fake.calls==1&&fake.data()==preview&&item("exportUpdateReport")&&
           val("reportInput","text").toString()=="Browser OK","receive failure keeps same report");
    photo("offline");
#ifdef Q_OS_WIN
    click("deferUpdateReport");settle(140);
    expect(r->deferred()&&item("postponedDone")&&fake.calls==1,"save protected draft");
    photo("saved");click("postponedDone");settle(140);
    expect(prop("modal")=="updates"&&u->state()=="error"&&r->state()=="idle","close preserves failure");
    mock.manifest();click("applyUpdate");settle(175);
    expect(u->state()=="available"&&u->version()=="1.10.0"&&fake.calls==1,
           "retry finds 1.10.0 from 1.9.1, report not sent automatically");
    click("laterUpdate");settle(150);
    expect(prop("modal")=="settings"&&item("lastUpdateIssue")&&item("pendingUpdateIssue"),"both settings actions");
    photo("settings");
    click("pendingUpdateIssue");settle(120);
    expect(diagnose()&&val("reportInput","text").toString()=="Browser OK"&&val("reportInput","readOnly").toBool(),"load draft");
    click("removeUpdateDraft");settle();click("keepReport");settle();
    expect(diagnose()&&r->deferred(),"delete confirmation");
    fake.status=201;click("sendReport");settle(180);
    expect(r->state()=="sent"&&fake.calls==2&&fake.data()==preview&&!r->deferred(),"confirm same report, remove draft");
    photo("receipt");click("reportDone");settle(150);
    expect(prop("modal")=="settings"&&!item("pendingUpdateIssue"),"stay in settings");
    click("lastUpdateIssue");settle(150);
    expect(diagnose()&&val("reportInput","text").toString().isEmpty()&&
           QJsonDocument::fromJson(r->previewUpdate("").toUtf8()).object().contains("verified"),"last failure available after success");
    escape();expect(r->state()=="idle","empty comment optional");
#else
    click("reportCancel");click("discardReport");settle(130);click("laterUpdate");settle(150);
#endif
    QMetaObject::invokeMethod(w,"toggleTheme");settle(100);
    mock.reset();UpdateResponse cert;cert.failure=QNetworkReply::SslHandshakeFailedError;
    cert.certificate=QSslError::HostNameMismatch;cert.started=true;mock.net.responses<<cert;
    click("checkUpdates");settle(175);
    expect(u->failureCode()=="TLS"&&u->detail().contains("Сертификат"),"certificate error");
    photo("tls");key(Qt::Key_F12,"",Qt::ControlModifier);settle(160);
    expect(diagnose()&&r->summary()["count"].toInt()==2,"keyboard targets same context");
    photo("dark");fake.status=201;click("sendReport");settle(170);
    expect(r->state()=="sent"&&fake.data()["comment"]==""&&fake.data()["failures"].toArray().last().toObject()["reason"]=="certificateName","send without comment");
    click("reportDone");settle(150);expect(prop("modal")=="updates"&&u->state()=="error","back after sending");
    mock.net.responses.append(UpdateResponse({},403));click("applyUpdate");settle(130);
    expect(u->failureCode()=="HTTP 403"&&item("reportUpdateFailure"),"http status action");photo("http");
    qInfo()<<"Update report checks"<<passed<<"failed"<<failed;
    return failed?7:0;
}
