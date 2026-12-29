#include "UpdateHarness.h"
#include "WindowsChannel.h"
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QDebug>
#include <algorithm>
#include <iostream>

using namespace ntupdate;
static void waitUntilIdle(UpdateService& updates,int ms=2000) {
    QEventLoop loop;
    auto active=[&]{return updates.state()=="checking"||updates.state()=="downloading";};
    QObject::connect(&updates,&UpdateService::changed,&loop,[&]{if(!active())loop.quit();});
    QTimer::singleShot(ms,&loop,&QEventLoop::quit);
    if(active())loop.exec();
}

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    app.setApplicationVersion(NETTRACER_TEST_VERSION);
    auto args=app.arguments();
    int n=0,fails=0;
    auto ok=[&](bool success,QString name){
        ++n;
        if(!success){++fails;qCritical()<<"FAIL"<<name;}
    };
    ntupdate::Release r;
    constexpr auto time=UpdateHarness::epoch;
    using namespace updateFixture;
    auto decodeTest=[&](QByteArray input){return decode(input,key,time,r);};
    QNetworkAccessManager publicSite;
    UpdateService u(true);
    UpdateHarness mock(&u);
    if(args.contains("--windows-live")){
        const auto result=ntupdate::windowsRequest({},std::make_shared<std::atomic_bool>(false));
        qInfo()<<result;
        const auto expected=args.indexOf("--expect");
        return result.value("code")=="ok"&&(expected<0||result.value("version")==args.value(expected+1))?0:8;
    }
    if (args.contains("--live")) {
        // This path exists only in the test binary, never in the distributed app.
        mock.live(publicSite);
        if(args.contains("--trace"))QObject::connect(&u,&UpdateService::catalogVerified,&u,
            [](const QJsonObject& result){qInfo()<<"Check evidence"<<result;});
        if(args.contains("--older"))mock.installed("0.9.3");
        int from=args.indexOf("--from"),expected=args.indexOf("--expect");
        if(from>=0)mock.installed(args.value(from+1));
        u.check();
        waitUntilIdle(u,18000);
        qInfo()<<u.state()<<u.version()<<u.size()<<u.detail();
        if (u.state()!="available" && u.state()!="current"){
            qInfo()<<"Failure evidence"<<u.failures();return 2;
        }
        if(expected>=0&&u.version()!=args.value(expected+1))return 6;
        if(args.contains("--download")){
            if(!u.available())return 3;
            u.download();
            waitUntilIdle(u,180000);
            qInfo()<<u.state()<<u.version()<<u.received()<<u.detail();
            if(expected>=0&&u.version()!=args.value(expected+1))return 6;
            if(u.state()!="ready")return 4;
            if(u.install()||u.state()!="installing")return 5;
            qInfo()<<"Verified signed setup on disk. No process created.";
        }
        return 0;
    }
    for (const auto& v:QStringList{"1","01.2.3","1.000.3","1.2.3.4","../1.2.3","+1.2.3","1.2.3\n",
                                          "1.2.99999","-1.0.2","1.2.3-beta","1.2.3/","a.b.c","１.２.３",""})
        ok(!validVersion(v),"bad version "+v);
    ok(validVersion("0.0.0")&&validVersion("1.11.99")&&validVersion("9999.9999.9999"),"version range");
    ok(compare("1.10.0","1.9.99")>0&&compare("1.99.0","2.0.0")<0&&compare("1.0.0","1.0.0")==0,"numeric order");
    ok(releaseKey().size()==32&&releaseKey()!=key,"production key is independent");
#ifdef NETTRACER_WIREGUARD
    ok(decodeTest(good)==Invalid::None&&r.version=="1.10.0"&&r.notes.size()==3&&r.setup.size==binary().size(),"signed metadata");
    ok(monotonic(r,"1.9.0","1.10.0",r.setup.sha256,r.issued)==Invalid::None,"stable replay of same immutable release");
    ok(monotonic(r,"1.11.0",{}, {},0)==Invalid::Rollback,"local rollback");
    ok(monotonic(r,"1.8.0","1.12.0",{},0)==Invalid::Rollback,"history rollback");
    ok(monotonic(r,"1.9.0","1.10.0",QByteArray(32,'x'),0)==Invalid::Rollback,"reissue under same name");
    ok(monotonic(r,"1.9.0","1.10.0",r.setup.sha256,r.issued+1)==Invalid::Rollback,"expired history");
    ok(decode(good,releaseKey(),time,r)==Invalid::Signature&&!r.setup.size,"foreign signer");
    ok(decode(good,key,time+validity,r)==Invalid::Stale,"expired");
    ok(decode(good,key,time-86402,r)==Invalid::Future,"too new");
    auto env=QJsonDocument::fromJson(good).object();
    for(QString part:{"manifest","signature"}){
        auto obj=env;
        auto raw=QByteArray::fromBase64(obj[part].toString().toLatin1());
        raw[5]=char(raw[5]^0x1);
        obj[part]=QString::fromLatin1(raw.toBase64());
        ok(decodeTest(QJsonDocument(obj).toJson())==Invalid::Signature,"tamper "+part);
    }
    for(auto raw:{path,wrongHost,unbounded,command,noNotes,QByteArray(),QByteArray(maxFeed+1,' '),QByteArray("{\"signature\":\"invalid\"}")})
        ok(decodeTest(raw)==Invalid::Malformed&&r.version.isEmpty(),"malformed release");
    ok(location("stable.json").toString()=="https://entingof.space/nettracer-updates/windows-x64/stable.json","constant target");
#endif
#if defined(Q_OS_WIN) && defined(NETTRACER_WIREGUARD)
    int offered=0,downloaded=0;
    QObject::connect(&u,&UpdateService::offered,[&]{++offered;});
    QObject::connect(&u,&UpdateService::downloaded,[&]{++downloaded;});
    ok(u.enabled()&&u.state()=="idle"&&!u.available(),"starts without network");
    ok(u.property("statistics").isValid()&&!u.property("statistics").toBool(),
       "version statistics requires explicit opt-in");
    ok(u.property("statisticsSaveFailed").isValid()&&!u.property("statisticsSaveFailed").toBool(),
       "no version preference error at startup");
    {
        int changes=0;
        UpdateService client(true);
        UpdateHarness transport(&client);
        transport.installed("1.8.0");
        const QStringList restart{"NetRunner.exe","--updated-from=1.7.3"};
        transport.restarted(restart);
        client.start();
        ok(transport.versionHeader()=="NetTracer-Updater" && transport.versionHeader(true)=="NetTracer-Updater",
           "normal traffic reveals no version without opt-in, even after restart");
        client.setAutomatic(false);
        QObject::connect(&client,&UpdateService::changed,&client,[&changes]{++changes;});
        ok(client.setProperty("statistics",true)&&client.statistics(),"opt in through the QML property");
        client.setStatistics(true);
        ok(changes==1 && !client.automatic() && transport.net.calls.isEmpty(),
           "statistics independent from automatic checks, no extra requests");
        bool saved=false;
        ok(QMetaObject::invokeMethod(&client,"saveStatistics",Qt::DirectConnection,Q_RETURN_ARG(bool,saved))&&saved&&
           !client.property("statisticsSaveFailed").toBool()&&changes==1&&client.statistics()&&
           !client.automatic()&&transport.net.calls.isEmpty(),"retry after success is a no-op");
        ok(transport.versionHeader(true)=="NetRunner-Updater/1.8.0","no transition on an EXE download");
        ok(transport.versionHeader()=="NetRunner-Updater/1.8.0 (from 1.7.3)" &&
           transport.versionHeader()=="NetRunner-Updater/1.8.0","first opted-in catalog check, once per restart");
        transport.restarted(restart);
        client.setStatistics(false);
        ok(transport.versionHeader()=="NetTracer-Updater","withdraw before check");
        client.setStatistics(true);
        ok(transport.versionHeader()=="NetRunner-Updater/1.8.0","withdrawal clears pending prior version");
        transport.restarted(restart);
        transport.clockOffset(24*60*60);
        ok(transport.versionHeader()=="NetRunner-Updater/1.8.0","no transition after a day");
        transport.resetClock();
        transport.restarted(restart);
        transport.clockOffset(-1);
        ok(transport.versionHeader()=="NetRunner-Updater/1.8.0","discard transition on clock rollback");
        transport.resetClock();
        transport.restarted(restart);
        transport.clockOffset(24*60*60-1);
        ok(transport.versionHeader()=="NetRunner-Updater/1.8.0 (from 1.7.3)","opted-in check within one day");
        transport.resetClock();
        for(const auto& arguments:QList<QStringList>{{"NetRunner.exe"},
                {"NetRunner.exe","--updated-from=1.8.0"},{"NetRunner.exe","--updated-from=1.9.9"},
                {"NetRunner.exe","--updated-from=01.7.3"},{"NetRunner.exe","--updated-from=1.2.3\r\nX-Test: secret"},
                {"NetRunner.exe","--updated-from=1.0.0","--updated-from=1.2.0"},{"NetRunner.exe","private.ntt"}}){
            transport.restarted(arguments);
            ok(transport.versionHeader()=="NetRunner-Updater/1.8.0","ignore malformed or unrelated launch input");
        }
        transport.installed("bad\nversion");
        transport.restarted(restart);
        ok(transport.versionHeader()=="NetTracer-Updater","no unvalidated text in version headers");
        transport.installed("1.9.9");
        transport.restarted(restart);
        transport.manifest();client.check();waitUntilIdle(client);
        ok(transport.net.calls.size()==1 && transport.net.calls.first().rawHeader("User-Agent")=="NetRunner-Updater-QA",
           "QA transport is separate even after user consent");
    }
    u.start();ok(mock.net.calls.empty(),"review never schedules checks");
    auto feed=[&](UpdateResponse response){
        mock.net.responses.append(response);u.check();waitUntilIdle(u);
    };
    auto file=[&](UpdateResponse response){
        mock.manifest();mock.net.responses.append(response);u.download();waitUntilIdle(u);
    };
    auto clean=[&]{return QDir(mock.tmp.path()).entryList(QDir::AllEntries|QDir::NoDotAndDotDot).empty();};
    mock.net.responses.append(UpdateResponse({},200,true));
    mock.background();waitUntilIdle(u);
    ok(u.state()=="error"&&offered==0&&!u.available(),"offline no interruption");
    mock.net.responses.append(UpdateResponse({},200,false,true));
    u.check();u.check();ok(mock.net.calls.size()==2&&u.state()=="checking","no duplicate request");
    mock.timeout();waitUntilIdle(u);ok(u.state()=="error"&&!u.available(),"bounded response");
    mock.net.responses.append(UpdateResponse({},200,false,true));u.check();u.cancel();
    ok(u.state()=="idle"&&offered==0,"cancel check");
    for(auto reply:QList<UpdateResponse>{{good,302},{good,404},{good,206},{path},{unbounded},{QByteArray(maxFeed+10,'X')},
         {QByteArray(maxFeed+10,'X'),200,false,false,true},{good,200,false,false,false,1,"deflate"}}){
        feed(reply);
        ok(u.state()=="error"&&offered==0&&!u.available()&&!u.install(),"reject HTTP response or malformed data");
    }
    mock.installed("1.10.0");feed({good});
    ok(u.state()=="current"&&!u.available()&&!u.install(),"same version");
    mock.installed("1.11.0");feed({good});
    ok(!u.available()&&u.state()=="error"&&!u.install(),"no downgrade");
    mock.installed("1.9.9");mock.manifest();mock.background();waitUntilIdle(u);
    ok(u.state()=="available"&&offered==1&&u.notes().size()==3&&!u.install(),"only announces");
    auto count=mock.net.calls.size();
    mock.manifest();mock.background();waitUntilIdle(u);
    ok(count+1==mock.net.calls.size()&&u.state()=="available"&&offered==1,"look for a newer version without nagging");
    mock.net.responses.append(UpdateResponse({},200,true));mock.background();waitUntilIdle(u);
    ok(u.state()=="available"&&u.version()=="1.10.0"&&offered==1,"keep valid offer on temporary connection loss");
    mock.net.responses.append(UpdateResponse({},200,false,true));mock.background();u.cancel();
    ok(u.state()=="available"&&offered==1,"cancel background refresh without losing the previous offer");
    const auto request=mock.net.calls.last();
    ok(request.url()==location("stable.json")&&request.attribute(QNetworkRequest::RedirectPolicyAttribute)==QNetworkRequest::ManualRedirectPolicy,"exact origin and redirect policy");
    ok(!request.hasRawHeader("Cookie")&&!request.hasRawHeader("Authorization")&&request.rawHeader("Accept-Encoding")=="identity","no credentials or compression");
    ok(request.rawHeader("Cache-Control")=="no-cache","revalidate manifest");
    mock.net.responses.append(UpdateResponse({},200,false,true));u.download();u.cancel();
    ok(u.state()=="available"&&clean(),"cancel recheck");
    for(auto invalid:QList<UpdateResponse>{{{},200,true},{path},{good,302},{skippedFixture::latest}}) {
        auto before=mock.net.calls.size();
        mock.net.responses.append(invalid);u.download();waitUntilIdle(u);
        ok(u.state()=="error"&&u.available()&&mock.net.calls.size()==before+1&&clean()&&!u.install(),
           "failed recheck does not install an earlier offer");
    }
    mock.manifest();mock.net.responses.append(UpdateResponse(binary(),200,false,true));
    u.download();waitUntilIdle(u,85);
    ok(u.state()=="downloading","rechecked before requesting file");
    u.cancel();
    ok(u.state()=="available"&&clean(),"cancel file, no residue");
    auto bad=binary();bad[23]='z';
    for(auto reply:QList<UpdateResponse>{{bad},{binary(),301},{binary(),206},{binary(),500},{binary().chopped(1)},
            {binary().chopped(1),200,false,false,true},{binary()+"xyz",200,false,false,true},{binary(),200,true}}){
        file(reply);
        ok(u.state()=="error"&&downloaded==0&&clean()&&!u.install(),"reject damaged or redirected file");
    }
    file({binary()});
    ok(u.state()=="ready"&&u.received()==binary().size()&&downloaded==1,"verified file");
    ok(mock.net.calls.last().url()==location("NetTracer-1.10.0-Setup-x64.exe"),"local filename pattern");
    {
        QFile q(mock.file());ok(q.open(QIODevice::ReadWrite)&&q.write("!") == 1,"test post-download replacement");
    }
    ok(!u.install()&&u.state()=="error"&&clean(),"changed after save dialog");
    file({binary()});mock.expire();
    ok(!u.install()&&u.state()=="error"&&!u.available()&&clean(),"expired during prompt");
    mock.resetClock();
    feed({good});file({binary(),200,false,false,true});
    ok(u.state()=="ready"&&downloaded==3,"chunked trusted download");
    ok(!u.install()&&u.state()=="installing","verified read lock, never spawn in QA");
    ok(mock.net.unexpected==0&&mock.net.responses.empty(),"all requests accounted for");
    mock.skipped();const auto previousOffers=offered;
    mock.earlier();mock.background();waitUntilIdle(u);
    mock.earlier();mock.background();waitUntilIdle(u);
    ok(offered==previousOffers+1&&u.version()=="1.0.1","deferred offer announced once");
    mock.latest();mock.background();waitUntilIdle(u);
    ok(offered==previousOffers+2&&u.version()=="1.10.0"&&mock.net.calls.last().url().fileName()=="stable.json",
       "only notify once when a newer release supersedes a deferred one");
    mock.earlier();mock.background();waitUntilIdle(u);
    ok(offered==previousOffers+2&&u.version()=="1.10.0"&&!u.install(),"keep new offer if an older feed is replayed");
    for(bool oldBanner:{false,true}){
        mock.skipped();
        if(oldBanner)mock.earlier();else mock.latest();
        mock.background();waitUntilIdle(u);
        ok(u.available()&&u.version()==(oldBanner?"1.0.1":"1.10.0"),"offer for a client several versions behind");
        auto before=mock.net.calls.size();
        mock.latest();mock.ready();u.download();u.download();waitUntilIdle(u);
        ok(u.state()=="ready"&&u.version()=="1.10.0"&&u.notes().value(0).contains("19")&&
           mock.net.calls.size()==before+2&&mock.net.calls[before].url()==location("stable.json")&&
           mock.net.calls.last().url()==location("NetTracer-1.10.0-Setup-x64.exe"),
           "no chain of intermediate downloads, even after a double click");
        auto saved=mock.file();before=mock.net.calls.size();
        mock.latest();u.download();waitUntilIdle(u);
        ok(u.state()=="ready"&&mock.file()==saved&&mock.net.calls.size()==before+1&&
           !u.install()&&u.state()=="installing","reuse verified payload after cancelled save");
    }
    mock.skipped();mock.earlier();mock.background();waitUntilIdle(u);
    mock.earlier();mock.net.responses.append(UpdateResponse(skippedFixture::previousFile()));
    u.download();waitUntilIdle(u);
    auto previous=mock.file();
    ok(u.state()=="ready"&&u.version()=="1.0.1"&&QFile::exists(previous),"previous package staged");
    mock.latest();mock.ready();u.download();waitUntilIdle(u);
    ok(!QFile::exists(previous)&&u.state()=="ready"&&u.version()=="1.10.0"&&
       !u.install()&&u.state()=="installing","new release while saving replaces staged copy");
    mock.skipped();mock.latest();mock.background();waitUntilIdle(u);
    mock.earlier();u.download();waitUntilIdle(u);
    ok(u.state()=="error"&&clean()&&!u.install(),"cannot replace new offer with a signed older file");
    mock.skipped();mock.earlier();mock.background();waitUntilIdle(u);
    mock.expire();mock.latest();u.download();waitUntilIdle(u);
    ok(u.state()=="error"&&clean()&&!u.install(),"cannot install expired metadata after a long pause");
    mock.resetClock();
    ok(mock.net.unexpected==0&&mock.net.responses.empty(),"all rechecks accounted for");
    mock.reset();mock.resetClock();mock.installed("1.0.0");
    auto last=[&]{return u.failures().last().toObject();};
    auto trouble=[&](QNetworkReply::NetworkError error,QString reason,QSslError::SslError cert=QSslError::NoError){
        UpdateResponse r;
        r.failure=error;r.certificate=cert;
        r.started=cert!=QSslError::NoError;
        feed(r);
        const auto info=last();
        ok(u.state()=="error"&&info["stage"]=="check"&&info["reason"]==reason&&info["networkError"].toInt()==int(error)
           &&info["line"].toInt()>0&&!info.contains("http")&&!info.contains("tlsErrors")==bool(cert==QSslError::NoError),
           "transport "+reason);
        const auto bytes=QJsonDocument(info).toJson();
        ok(!bytes.contains("synthetic-private-host")&&!bytes.contains("User:P@ss")&&!bytes.contains("ntt")
          &&!bytes.contains("https://")&&!bytes.contains("Cookie")&&!bytes.contains("Authorization"),"sanitized "+reason);
    };
    trouble(QNetworkReply::HostNotFoundError,"dns");
    trouble(QNetworkReply::ConnectionRefusedError,"refused");
    trouble(QNetworkReply::RemoteHostClosedError,"closed");
    trouble(QNetworkReply::TimeoutError,"timeout");
    trouble(QNetworkReply::OperationCanceledError,"interrupted");
    trouble(QNetworkReply::ProxyTimeoutError,"proxy");
    trouble(QNetworkReply::ProxyNotFoundError,"proxyDns");
    trouble(QNetworkReply::ProxyAuthenticationRequiredError,"proxyAuth");
    trouble(QNetworkReply::SslHandshakeFailedError,"tls");
    trouble(QNetworkReply::SslHandshakeFailedError,"certificateName",QSslError::HostNameMismatch);
    trouble(QNetworkReply::SslHandshakeFailedError,"certificateDate",QSslError::CertificateExpired);
    trouble(QNetworkReply::SslHandshakeFailedError,"certificate",QSslError::SelfSignedCertificate);
    ok(u.failures().size()==3&&last()["tlsErrors"].toArray().contains(9)&&last().contains("connectMs"),"bounded recent failures");
    const auto frozen=u.failures();
    mock.net.responses.append(UpdateResponse({},200,false,true));u.check();u.cancel();
    ok(u.failures()==frozen,"cancellation is not a failure");
    mock.net.responses.append(UpdateResponse({},200,false,true));u.check();mock.timeout();waitUntilIdle(u);
    ok(last()["reason"]=="timeout"&&last()["timeoutMs"]==12000&&last()["bytes"]==0,"absolute timeout");
    mock.net.responses.append(UpdateResponse({},200,false,true));u.check();mock.idleTimeout();waitUntilIdle(u);
    ok(last()["reason"]=="idleTimeout"&&last()["idleMs"]==8000&&last().contains("headersMs"),"stalled after headers");
    UpdateResponse headers(good,403);headers.started=true;headers.date="Wed, 15 Jan 2025 13:15:00 GMT";
    headers.contentType="text/html; private=test-hidden";
    mock.net.responses.append(headers);mock.background();waitUntilIdle(u);
    if(args.contains("--trace"))qInfo()<<last();
    ok(last()["reason"]=="http"&&last()["http"]==403&&last()["content"]=="html"&&last()["automatic"].toBool()&&
       last().contains("headersMs")&&last().contains("sentMs")&&last().contains("tlsMs")&&last().contains("clockSkewSec")&&
       !QJsonDocument(last()).toJson().contains("test-hidden"),"HTTP evidence with times and sanitized headers");
    for(auto status:{401,404,429,503}){
        feed({{},status});
        ok(last()["reason"]=="http"&&last()["http"]==status&&u.detail().contains(QString::number(status)),"specific HTTP issue");
    }
    feed({{},407});ok(last()["reason"]=="proxyAuth","proxy challenge");
    feed({{},302});ok(last()["reason"]=="redirect","redirect target excluded");
    feed({good,200,false,false,false,1,"deflate"});ok(last()["reason"]=="encoding","unexpected content encoding");
    feed({" <html>private-marker"});ok(last()["stage"]=="catalog"&&last()["reason"]=="html"&&
       !QJsonDocument(last()).toJson().contains("private-marker"),"web page instead of JSON");
    feed({QByteArray(maxFeed+100,'z')});ok(last()["reason"]=="oversize","size limit");
    feed({"bad"});ok(last()["reason"]=="malformed","invalid schema");
    mock.skipped();feed({good});ok(last()["reason"]=="signature","foreign signature");
    mock.latest();u.check();waitUntilIdle(u);
    auto previousIssues=u.failures();
    ok(u.state()=="available"&&previousIssues.last().toObject()["reason"]=="signature","success preserves last failure for reporting");
    mock.earlier();u.download();waitUntilIdle(u);
    ok(last()["reason"]=="rollback"&&last()["target"]=="1.0.1"&&last()["highest"]=="1.10.0","rollback details");
    mock.latest();mock.net.responses.append(UpdateResponse(binary().chopped(1)));
    u.download();waitUntilIdle(u);
    ok(last()["reason"]=="length"&&last()["request"]=="setup"&&last()["stage"]=="download"&&
       last()["expected"].toInteger()==binary().size()&&last()["announced"].toInteger()==binary().size()-1,"setup length mismatch");
    mock.latest();mock.net.responses.append(UpdateResponse(bad,200,false,false,false,1));
    u.download();waitUntilIdle(u);
    ok(last()["stage"]=="verify"&&last()["reason"]=="hash"&&last()["bytes"].toInteger()==bad.size()&&last().contains("firstByteMs"),"bytes recorded before cleanup");
    mock.latest();mock.ready();u.download();waitUntilIdle(u);
    {
        QFile f(mock.file());
        ok(f.open(QIODevice::NewOnly|QIODevice::WriteOnly)==false,"guard fixture before tamper");
        ok(f.open(QIODevice::WriteOnly|QIODevice::Truncate)&&f.write("x")==1,"replace installer");
    }
    ok(!u.install()&&last()["stage"]=="launch"&&last()["reason"]=="fileCheck"&&!last().contains("http"),"post-download verification");
    ok(!mock.net.unexpected&&mock.net.responses.isEmpty(),"no unexpected network probes");
    ok(std::all_of(mock.net.calls.cbegin(),mock.net.calls.cend(),[](const auto& req){
        return req.rawHeader("User-Agent")=="NetRunner-Updater-QA";
    }),"mark QA calls independently of version consent");
    auto installed=UpdateHarness::args(false),portable=UpdateHarness::args(true);
    ok(installed.contains("/SILENT")&&installed.contains("/NORESTART")&&installed.contains("/NTPORTABLE=0")&&
       installed.contains("/NTRESTART=1")&&installed.contains("/NOCLOSEAPPLICATIONS"),"in-place install arguments");
    ok(portable.contains("/NTPORTABLE=1")&&!portable.contains("/NTPORTABLE=0"),"portable mode");
    QTemporaryDir d;
    ok(UpdateHarness::isPortable(d.path()),"fresh portable");
    for(QString name:{"unins000.dat","unins000.exe"}){
        QFile f(d.filePath(name));ok(f.open(QIODevice::NewOnly|QIODevice::WriteOnly),"uninstaller fixture");
    }
    ok(!UpdateHarness::isPortable(d.path()),"detect installed legacy copy");
#else
    ok(!u.enabled(),"unsupported target remains offline");
#endif
    std::cout<<n<<" update checks, "<<fails<<" failures\n";
    return fails?1:0;
}
