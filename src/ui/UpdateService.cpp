#include "UpdateService.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QNetworkInformation>
#include <QProcess>
#include <QRandomGenerator>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryFile>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace ntupdate;

#ifndef NETTRACER_QA
static bool consentToShareVersions() {
    QSettings pref;
    pref.setFallbacksEnabled(false);
    pref.sync();
    const auto value=pref.value("Updates/statistics");
    return pref.status()==QSettings::NoError && value.toString()=="true" && pref.isWritable();
}
#endif

qint64 UpdateService::now() const {
#ifdef NETTRACER_QA
    if(reviewMode && reviewTime>0)return reviewTime;
#endif
    return QDateTime::currentSecsSinceEpoch();
}

#ifdef NETTRACER_QA
UpdateService::UpdateService(bool review, QObject* parent)
    : QObject(parent), reviewMode(review), installed(QCoreApplication::applicationVersion()), anchor(releaseKey()) {
#else
UpdateService::UpdateService(QObject* parent)
    : QObject(parent), installed(QCoreApplication::applicationVersion()), anchor(releaseKey()) {
#endif
    if (!reviewMode && enabled()) {
        QSettings pref;
        pref.beginGroup("Updates");
        autoCheck = pref.value("automatic",true).toBool();
#ifndef NETTRACER_QA
        shareVersions=consentToShareVersions();
        previousVersion=updatedFrom(QCoreApplication::arguments(),installed);
        restartedAt=now();
#endif
        highest = pref.value("version").toString();
        highestHash = QByteArray::fromHex(pref.value("sha256").toByteArray());
        newest = pref.value("issued").toLongLong();
        standalone = isPortable(QCoreApplication::applicationDirPath());
        auto root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (!root.isEmpty()) base = root + "/Updates";
    }
    timeout.setSingleShot(true);
    connect(&timeout,&QTimer::timeout,this,[this]{if(active)fail("timeout");});
    // A caller cancellation should never look like a connection stalled in transit.
    inactivity.setSingleShot(true);
    connect(&inactivity,&QTimer::timeout,this,[this]{if(active)fail("idleTimeout");});
    nextCheck.setSingleShot(true);
    connect(&nextCheck,&QTimer::timeout,this,[this]{
        if (autoCheck && !reviewMode) {
            begin(true);
            nextCheck.start((6*3600+QRandomGenerator::global()->bounded(600))*1000);
        }
    });
}
UpdateService::~UpdateService() {
    stop();
}
bool UpdateService::enabled() const {
#if defined(Q_OS_WIN) && defined(NETTRACER_WIREGUARD)
    return true;
#else
    return false;
#endif
}
bool UpdateService::available() const {
    return !release.version.isEmpty() && compare(release.version,installed)>0;
}
void UpdateService::change(QString state, QString text) {
    current=std::move(state);
    message=std::move(text);
    emit changed();
}
void UpdateService::setAutomatic(bool on) {
    if (autoCheck==on) return;
    autoCheck=on;
    if (!reviewMode) {
        QSettings().setValue("Updates/automatic",on);
        if (on) nextCheck.start(2000);
        else {
            nextCheck.stop();
            if (background && current=="checking") cancel();
        }
    }
    emit changed();
}
void UpdateService::setStatistics(bool on) {
    if (shareVersions==on && !pendingStatistics.has_value()) return;
    pendingStatistics=on;
    saveStatistics();
}
bool UpdateService::saveStatistics() {
    if (!pendingStatistics.has_value()) return true;
    // A failed opt-in and a failed withdrawal both disable transmission now.
    // Keep only the requested value in memory so Retry cannot reverse it.
    const bool requested=*pendingStatistics;
    shareVersions=false;
    bool saved=true;
#ifndef NETTRACER_QA
    QSettings pref;
    pref.setFallbacksEnabled(false);
    saved=pref.isWritable();
    if (saved) {
        pref.setValue("Updates/statistics",requested);
        pref.sync();
        const auto stored=pref.value("Updates/statistics");
        saved=pref.status()==QSettings::NoError &&
              stored.toString()==(requested?QStringLiteral("true"):QStringLiteral("false"));
    }
#endif
    if (saved) {
        pendingStatistics.reset();
        shareVersions=requested;
    }
    if (!shareVersions) previousVersion.clear();
    emit changed();
    return saved;
}
void UpdateService::start() {
    if (!enabled() || reviewMode) return;
    QTimer::singleShot(3000,this,&UpdateService::cleanup);
    if (autoCheck) nextCheck.start(1050);
}
void UpdateService::cleanup() {
    if (reviewMode || base.isEmpty() || !QFileInfo::exists(base)) return;
    QDir root(base);
    // Never use a path from the network, settings or a project for deletion.
    // Only the known file in our private staging directory can be reclaimed.
    for (const auto& entry: root.entryInfoList({"stage-??????"},QDir::Dirs|QDir::NoSymLinks|QDir::NoDotAndDotDot)) {
        if (entry.lastModified().toSecsSinceEpoch() > now()-600) continue;
        QDir work(entry.absoluteFilePath());
        for (const auto& name: {"update.exe","update.part"}) {
            QFileInfo file(work.filePath(name));
            if (file.isFile() && !file.isSymLink()) QFile::remove(file.filePath());
        }
        root.rmdir(entry.fileName());
    }
}

QString UpdateService::updatedFrom(const QStringList& arguments, const QString& installed) {
    // The setup program passes just this argument on a successful in-place
    // restart. Do not copy any other part of the command line into a request.
    const auto flag=QStringLiteral("--updated-from=");
    if (arguments.size()!=2 || !arguments.last().startsWith(flag)) return {};
    const auto old=arguments.last().mid(flag.size());
    if (!validVersion(old) || !validVersion(installed) || compare(old,installed)>=0) return {};
    return old;
}

QByteArray UpdateService::takeUserAgent(bool file) {
    if (!previousVersion.isEmpty()) {
        const auto age=now()-restartedAt;
        if (age<0 || age>=24*60*60) previousVersion.clear();
    }
    if (!shareVersions || !validVersion(installed)) return "NetTracer-Updater";
#ifndef NETTRACER_QA
    // Another running copy may have withdrawn consent since startup.
    if (!consentToShareVersions()) {
        shareVersions=false;
        previousVersion.clear();
        // Defer QML callbacks until fetch() has registered its reply.
        QTimer::singleShot(0,this,&UpdateService::changed);
        return "NetTracer-Updater";
    }
#endif
    auto agent=QByteArrayLiteral("NetRunner-Updater/")+installed.toLatin1();
    if (!file && !previousVersion.isEmpty()) {
        // In memory only, and only on the first opted-in catalog GET in this
        // process. No retries, extra requests, installation IDs or paths.
        agent+=" (from "+previousVersion.toLatin1()+')';
        previousVersion.clear();
    }
    return agent;
}

QNetworkRequest UpdateService::request(const QString& filename, bool file) {
    QNetworkRequest req(location(filename));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute,QNetworkRequest::AlwaysNetwork);
    req.setAttribute(QNetworkRequest::CacheSaveControlAttribute,false);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
    if (!file) req.setRawHeader("Cache-Control","no-cache");
    req.setRawHeader("Accept-Encoding","identity");
#ifdef NETTRACER_QA
    req.setRawHeader("User-Agent","NetRunner-Updater-QA");
#else
    req.setRawHeader("User-Agent",takeUserAgent(file));
#endif
    req.setRawHeader("Accept",file?"application/octet-stream":"application/json");
    return req;
}
void UpdateService::check() {
    begin(false);
}
void UpdateService::begin(bool automatic, bool forDownload) {
    if (!enabled() || active || current=="installing" || current=="checking" || (current=="ready" && !forDownload) ||
        current=="downloading" || (reviewMode && !manager)) return;
    // A deferred offer is still useful if the next scheduled check goes offline.
    // Continue polling the signed catalog so a newer release can replace it.
    const bool retainOffer=automatic && available() && release.expires>now();
    background=automatic;
    pendingDownload=forDownload;
    gettingFile=false;
    done=0;
    document.clear();
    if (!forDownload && !retainOffer) release={};
    startEvidence(forDownload?"refresh":"check");
    change("checking");
    if (current=="checking") fetch("stable.json");
}
void UpdateService::fetch(const QString& file) {
    if (!manager) {
        QNetworkInformation::loadDefaultBackend();
        manager=new QNetworkAccessManager(this);
        manager->setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
    }
    active=manager->get(request(file,gettingFile));
    auto* reply=active.data();
    observe(reply);
    reply->setReadBufferSize(gettingFile?262144:maxFeed+1);
    connect(reply,&QNetworkReply::metaDataChanged,this,&UpdateService::inspectHeaders);
    connect(reply,&QIODevice::readyRead,this,&UpdateService::consume);
    connect(reply,&QNetworkReply::finished,this,&UpdateService::finish);
}
void UpdateService::inspectHeaders() {
    if (!active) return;
    const auto code=active->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto expected=location(gettingFile?release.filename():"stable.json");
    const auto encoding=active->rawHeader("Content-Encoding").trimmed().toLower();
    if (active->url()!=expected || (code>=300&&code<400) ||
        active->attribute(QNetworkRequest::RedirectionTargetAttribute).isValid()) {
        fail("redirect");return;
    }
    if(code!=200){
        if(code==407)fail("proxyAuth");
        else if(code>=100&&code<=599)fail("http");
        else failedTransport();
        return;
    }
    if(!encoding.isEmpty()&&encoding!="identity"){fail("encoding");return;}
    const auto length=active->header(QNetworkRequest::ContentLengthHeader);
    if(length.isValid()&&gettingFile&&length.toLongLong()!=release.setup.size){fail("length");return;}
    if(length.isValid()&&!gettingFile&&length.toLongLong()>maxFeed)fail("oversize");
}
void UpdateService::consume() {
    if (!active) return;
    inspectHeaders();
    while (active && active->bytesAvailable()>0) {
        const auto chunk=active->read(128*1024);
        if (chunk.isEmpty()) { fail("readReply"); return; }
        done+=chunk.size();
        if (gettingFile) {
            if (done>release.setup.size) { fail("length"); return; }
            if (output.write(chunk)!=chunk.size()) { ioFailure("write",output.error()); return; }
            hash.addData(chunk);
            if (progress.elapsed()>=65) { progress.restart(); emit changed(); }
        } else {
            if (done>maxFeed) { fail("oversize"); return; }
            document.append(chunk);
        }
    }
}
void UpdateService::finish() {
    if (!active) return;
    if (active->error()!=QNetworkReply::NoError) {
        const auto status=active->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if(status>=300&&status<=599)inspectHeaders();
        else failedTransport();
        return;
    }
    consume();
    if (!active) return;
    timeout.stop();inactivity.stop();
    sampleReply();
    active->deleteLater();
    active.clear();
    if (!gettingFile) { processFeed(); return; }
    attempt["stage"]="verify";
    if (release.expires<=now()) { fail("expired"); return; }
    if (done!=release.setup.size) { fail("length"); return; }
    if (hash.result()!=release.setup.sha256) { fail("hash"); return; }
    if (!output.flush()) { ioFailure("flush",output.error()); return; }
    output.close();
    if (!staging || !output.rename(staging->filePath("update.exe"))) { ioFailure("rename",output.error()); return; }
    change("ready");
    emit downloaded();
}

void UpdateService::stop() {
    pendingDownload=false;
    gettingFile=false;
    timeout.stop();inactivity.stop();
    if (active) {
        auto* reply=active.data();
        active.clear();
        disconnect(reply,nullptr,this,nullptr);
        if (reply->isRunning()) reply->abort();
        reply->deleteLater();
    }
    output.close();
    staging.reset();
    done=0;
}
void UpdateService::cancel() {
    if (current!="checking" && current!="downloading") return;
    stop();
    change(available()?"available":"idle");
}
void UpdateService::processFeed() {
    attempt["stage"]="catalog";
    Release candidate;
    auto error=decode(document,anchor,now(),candidate);
    if (error==Invalid::None)
        error=monotonic(candidate,installed,highest,highestHash,newest);
    if(error!=Invalid::None){
        if(validVersion(candidate.version))attempt["target"]=candidate.version;
        if(error==Invalid::Stale)fail("expired");
        else if(error==Invalid::Future)fail("future");
        else if(error==Invalid::Signature)fail("signature");
        else if(error==Invalid::Rollback){
            if(highest==candidate.version&&compare(candidate.version,installed)>=0)fail("reissue");else fail("rollback");
        }else if(attempt.value("content")=="html"||document.trimmed().startsWith('<'))fail("html");
        else fail("malformed");
        return;
    }
    // A user trying a portable copy after a problem on an older install may
    // see a successful check here. Keep this result distinct from failures.
    attempt["target"]=candidate.version;
    finishEvidence();
    emit catalogVerified(attempt);
    done=0;
    const bool newer=release.version!=candidate.version;
    const bool start=pendingDownload;
    pendingDownload=false;
    const bool reuse=staging && release.version==candidate.version &&
                     release.setup.size==candidate.setup.size && release.setup.sha256==candidate.setup.sha256;
    release=std::move(candidate);
    highest=release.version;
    highestHash=release.setup.sha256;
    newest=release.issued;
    if (!reviewMode) {
        QSettings store;
        store.setValue("Updates/version",highest);
        store.setValue("Updates/sha256",highestHash.toHex());
        store.setValue("Updates/issued",newest);
    }
    if (!available()) { staging.reset(); change("current"); return; }
    if (start) {
        if (reuse) {
            // The user returned from the save dialog. install() still re-reads the file.
            done=release.setup.size;
            change("ready");
            emit downloaded();
        } else {
            staging.reset();
            fetchSetup();
        }
        return;
    }
    change("available");
    if (background && newer) emit offered();
}

bool UpdateService::isPortable(const QString& dir) {
#ifdef Q_OS_WIN
    // RegGetValue only reads. QSettings(path, NativeFormat) can otherwise
    // create an empty uninstall key merely by opening a portable copy.
    constexpr auto subkey=LR"(Software\Microsoft\Windows\CurrentVersion\Uninstall\{57481443-4460-4A25-AE23-741E40889642}_is1)";
    wchar_t location[32768]{};
    DWORD bytes=sizeof(location);
    if (RegGetValueW(HKEY_CURRENT_USER,subkey,L"InstallLocation",RRF_RT_REG_SZ,
                     nullptr,location,&bytes)==ERROR_SUCCESS &&
        location[0] && QDir(QString::fromWCharArray(location))==QDir(dir)) return false;
#endif
    // Also recognize per-user installs made by older releases.
    QDir app(dir);
    for (auto file: app.entryList({"unins???.exe"}, QDir::Files|QDir::NoSymLinks))
        if (app.exists(file.chopped(3)+"dat")) return false;
    return true;
}
bool UpdateService::writable() {
    if (reviewMode) return true;
    const auto dir = QCoreApplication::applicationDirPath();
    if (!QFileInfo::exists(dir+"/qt.conf") ||
        (!QFileInfo::exists(dir+"/NetRunner.exe") && !QFileInfo::exists(dir+"/NetTracer.exe")) ||
        !QFileInfo::exists(dir+"/nettracer_wire.dll")) {fail("components");return false;}
    QTemporaryFile test(dir+"/.update-XXXXXX");
    if(test.open())return true;
    ioFailure("folder",test.error());return false;
}
void UpdateService::download() {
    if (!available() || (current!="available" && current!="error" && current!="ready")) return;
    // The open banner may be several releases old. Only the newly authenticated
    // stable manifest can select the complete installer, even on a retry.
    begin(false,true);
}
void UpdateService::fetchSetup() {
    startEvidence("prepare");
    if (!writable())return;
    if(base.isEmpty() || !QDir().mkpath(base)){ioFailure("cache",QFileDevice::NoError);return;}
    staging=std::make_unique<QTemporaryDir>(base+"/stage-XXXXXX");
    if (!staging->isValid()) { ioFailure("staging",QFileDevice::NoError); return; }
    output.setFileName(staging->filePath("update.part"));
    if (!output.open(QIODevice::WriteOnly|QIODevice::NewOnly)) { ioFailure("create",output.error()); return; }
    done=0;
    gettingFile=true;
    progress.start();
    hash.reset();
    startEvidence("download");
    change("downloading");
    if (current=="downloading") fetch(release.filename());
}
QStringList UpdateService::arguments(const QString& dir, const QString& version, bool standalone) {
    return {"/SILENT","/SP-","/NORESTART","/NOCLOSEAPPLICATIONS","/NORESTARTAPPLICATIONS",
            "/DIR="+QDir::toNativeSeparators(dir),"/NTUPGRADE=1","/NTRESTART=1",
            "/NTPARENT="+QString::number(QCoreApplication::applicationPid()),
            "/NTFROM="+version,QString("/NTPORTABLE=")+(standalone?"1":"0")};
}

bool UpdateService::runVerified() {
#ifdef Q_OS_WIN
    if (!staging || !staging->isValid()) {fail("fileOpen");return false;}
    auto path = QDir::toNativeSeparators(staging->filePath("update.exe"));
    // Re-read the exact saved bytes and deny writes and renames through
    // CreateProcess. This matters when a save dialog delayed installation.
    HANDLE handle=CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),GENERIC_READ,FILE_SHARE_READ,
                              nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if (handle==INVALID_HANDLE_VALUE) {
        const DWORD error=GetLastError();
        attempt["winError"]=qint64(error);fail("fileOpen");return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const bool inspected=GetFileInformationByHandle(handle,&info);
    if(!inspected){const DWORD error=GetLastError();attempt["winError"]=qint64(error);}
    bool good=inspected &&
              !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) &&
              !info.nFileSizeHigh && info.nFileSizeLow==release.setup.size;
    QCryptographicHash check(QCryptographicHash::Sha256);
    QByteArray data(256*1024,Qt::Uninitialized);
    qint64 read=0;
    bool readFailed=false;
    while (good && read<release.setup.size) {
        DWORD n=0;
        good=ReadFile(handle,data.data(),DWORD(data.size()),&n,nullptr);
        if(!good){const DWORD error=GetLastError();attempt["winError"]=qint64(error);}
        if(!good||!n){readFailed=true;break;}
        if (good) { check.addData(QByteArrayView(data.constData(),n)); read+=n; }
    }
    good=good && read==release.setup.size && check.result()==release.setup.sha256;
    const bool checked=good;
    if (checked && !reviewMode) {
        auto args = arguments(QCoreApplication::applicationDirPath(),installed,standalone);
        good=QProcess::startDetached(path,args,staging->path());
        if (good) staging->setAutoRemove(false);
    }
    CloseHandle(handle);
    if(!good){
        if(readFailed)fail("fileRead");
        else if(!checked)fail("fileCheck");
        else fail("launch");
    }
    return good;
#else
    fail("launch");return false;
#endif
}
bool UpdateService::install() {
    if (current!="ready" || !available()) return false;
    startEvidence("launch");
    if (release.expires<=now()) { release={}; fail("expired"); return false; }
    if (!runVerified())return false;
    change("installing");
    return !reviewMode;
}
