#include "ReportService.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QCoreApplication>
#include <QFutureWatcher>
#include <QtConcurrentRun>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dpapi.h>
#endif

namespace {
QString checkedByWindows(const QJsonObject& result);
constexpr int draftLimit=48*1024;
QByteArray fingerprint(const QByteArray& data){
    return QCryptographicHash::hash(data,QCryptographicHash::Sha256);
}

QByteArray protect(const QByteArray& input,bool seal) {
#ifdef Q_OS_WIN
    if(input.isEmpty()||input.size()>draftLimit)return {};
    DATA_BLOB value{DWORD(input.size()),reinterpret_cast<BYTE*>(const_cast<char*>(input.constData()))},out{};
    // Domain separation only. Protection is provided by the user's Windows profile.
    static BYTE label[]="NetTracer update report v1";
    DATA_BLOB purpose{sizeof(label)-1,label};
    const BOOL ok=seal?
        CryptProtectData(&value,L"NetTracer",&purpose,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out):
        CryptUnprotectData(&value,nullptr,&purpose,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);
    if(!ok)return {};
    QByteArray bytes(reinterpret_cast<const char*>(out.pbData),out.cbData);
    SecureZeroMemory(out.pbData,out.cbData);
    LocalFree(out.pbData);
    return bytes;
#else
    Q_UNUSED(input);Q_UNUSED(seal);
    return {};
#endif
}

QByteArray readDraft(const QString& path){
    QFileInfo info(path);
    if(!info.isFile()||info.isSymLink()||info.size()>draftLimit)return {};
    QFile file(path);
    return file.open(QIODevice::ReadOnly)?file.read(draftLimit+1):QByteArray();
}
}

void ReportService::setDraftRoot(const QString& root) {
#ifdef Q_OS_WIN
    if(!root.isEmpty()&&QDir::isAbsolutePath(root)){
        draftPath=QDir(root).filePath("Reports/update.draft");
        pending=QFileInfo::exists(draftPath);
    }
#else
    Q_UNUSED(root);
#endif
}

void ReportService::setUpdateFailures(const QJsonArray& issues,const QString& stage,const QString& text) {
    verified={};lastFailures=issues;updateStage=stage;updateText=text;
}

bool ReportService::localResult(bool ok,const QString& text){
    localMessage=text;emit changed();
    return ok;
}

bool ReportService::captureUpdate(bool resume) {
    if(phase!="idle"||(resume?!pending:lastFailures.isEmpty()&&verified.isEmpty()))return false;
    QString stage=updateStage,detail=updateText,comment;
    if(resume){
        const auto sealed=readDraft(draftPath);
        deferredDigest=fingerprint(sealed);
        const auto saved=QJsonDocument::fromJson(protect(sealed,false)).object();
        auto doc=saved["body"].toObject();
        stage=saved["stage"].toString();
        detail=saved["detail"].toString();
        comment=doc.take("comment").toString();
        requestId=doc.take("id").toString();
        // A saved report never chooses a target, a path or an operation.
        const auto failures=doc["failures"].toArray();
        const auto success=doc.value("verified").toObject();
        if(doc.size()!=4+int(doc.contains("windows"))+int(doc.contains("verified"))||doc["schema"]!=2||
           doc["environment"].toObject().isEmpty()||!doc["capturedAt"].isString()||!doc["failures"].isArray()||
           (failures.isEmpty()&&success.isEmpty())||failures.size()>3||
           !QRegularExpression(R"(\A[a-f0-9]{32}\z)").match(requestId).hasMatch()||
           stage.isEmpty()||detail.isEmpty()||comment.size()>3000){
            resumed=true;
            phase="draft";overview={{"broken",true},{"resumed",true},{"updateOnly",true}};
            emit changed();return true;
        }
        snapshot=doc;
        doc["comment"]=comment;
        lastDigest=fingerprint(QJsonDocument(doc).toJson(QJsonDocument::Compact));
    }else{
        // Intentionally skip capture(view): no diagram, course, editor actions or user fields.
        auto env=environment();
        for(const auto key:{"width","height","dpr","screenWidth","screenHeight","dpi","renderer","threads","locale"})
            env.remove(key);
        snapshot={{"schema",2},{"capturedAt",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                  {"environment",env},{"failures",lastFailures}};
        if(!verified.isEmpty()){
            snapshot["verified"]=verified;
            const auto version=verified.value("target").toString();
            if(lastFailures.isEmpty()){
                stage="Проверка обновлений";
                detail="Эта копия получила и проверила список версий. На сервере версия "+version+". Если сбой был в другой копии, укажите её версию в комментарии.";
            }else{
                detail+=" Позже NetTracer получил подписанный список версий ("+version+").";
            }
        }
    }
    const auto errors=snapshot["failures"].toArray();
    const auto result=errors.isEmpty()?snapshot.value("verified").toObject():errors.last().toObject();
    resumed=resume;
    overview={{"updateOnly",true},{"resumed",resume},{"comment",comment},{"stage",stage},{"explanation",detail},
              {"result",result.toVariantMap()},{"count",int(errors.size())},
              {"environment",snapshot["environment"].toObject().toVariantMap()}};
    if(snapshot.contains("windows")){
        const auto result=snapshot.value("windows").toObject();
        overview["comparison"]=checkedByWindows(result);
        overview["comparedOk"]=result.value("code")=="ok";
    }
    phase="draft";
    emit changed();
    return true;
}

QString ReportService::previewUpdate(const QString& comment){
    if(!updateDraft())return {};
    const auto bytes=compose(comment,false);
    return QString::fromUtf8(QJsonDocument::fromJson(bytes).toJson(QJsonDocument::Indented));
}

bool ReportService::saveUpdate(const QUrl& file,const QString& comment){
    if(!updateDraft()||!file.isLocalFile()||!file.host().isEmpty()||file.hasQuery()||file.hasFragment())return false;
    const auto path=file.toLocalFile();
    if(!QDir::isAbsolutePath(path)||path.startsWith("//")||!path.endsWith(".json",Qt::CaseInsensitive)||
       QFileInfo(path).fileName().contains(':')||QFileInfo(path).isSymLink())
        return localResult(false,"Выберите локальный файл с расширением .json.");
    const auto data=compose(comment,false);
    if(data.isEmpty())return localResult(false,"Проверьте текст комментария.");
    QSaveFile dest(path);
    if(!dest.open(QIODevice::WriteOnly)||dest.write(data)!=data.size()||!dest.commit())
        return localResult(false,"Не удалось записать файл. Выберите другую папку.");
    return localResult(true,"Файл JSON сохранён на компьютере.");
}

bool ReportService::deferUpdate(const QString& comment) {
    if(!updateDraft()||!canDefer()||resumed)return false;
    const auto body=compose(comment,false);
    if(body.isEmpty())return localResult(false,"Проверьте текст комментария.");
    const auto saved=QJsonObject{{"body",QJsonDocument::fromJson(body).object()},
                                 {"stage",overview["stage"].toString()},
                                 {"detail",overview["explanation"].toString()}};
    const auto encrypted=protect(QJsonDocument(saved).toJson(QJsonDocument::Compact),true);
    if(encrypted.isEmpty()||encrypted.size()>draftLimit||!QDir().mkpath(QFileInfo(draftPath).absolutePath()))
        return localResult(false,"Не удалось защитить черновик. Можно сохранить открытый файл JSON.");
    QLockFile lock(draftPath+".lock");
    if(!lock.tryLock(0))return localResult(false,"Черновик занят другим окном. Повторите позже.");
    if(QFileInfo::exists(draftPath)){
        pending=true;
        return localResult(false,"В другом окне уже сохранён отчёт. Он доступен в настройках.");
    }
    QSaveFile dest(draftPath);
    if(!dest.open(QIODevice::WriteOnly)||dest.write(encrypted)!=encrypted.size()||!dest.commit())
        return localResult(false,"Не удалось сохранить черновик. Проверьте свободное место.");
    pending=true;
    return localResult(true,{});
}

bool ReportService::removeDeferred() {
    if(!resumed||draftPath.isEmpty()||!pending||deferredDigest.isEmpty()||phase=="sending")return false;
    QLockFile lock(draftPath+".lock");
    if(!lock.tryLock(0))return localResult(false,"Черновик занят другим окном.");
    if(QFileInfo::exists(draftPath)){
        if(fingerprint(readDraft(draftPath))!=deferredDigest)
            return localResult(false,"В другом окне уже сохранён другой отчёт. Он оставлен в настройках.");
        if(!QFile::remove(draftPath))
            return localResult(false,"Не удалось удалить локальную копию. Удалите её позже в настройках.");
    }
    pending=false;resumed=false;deferredDigest.clear();
    return localResult(true,{});
}

namespace {
QString checkedByWindows(const QJsonObject& result){
    const auto code=result.value("code").toString();
    if(code=="ok")return "Через Windows получен подписанный список. Версия на сервере "+result.value("version").toString()+".";
    if(code=="http")return QString("Windows получила ответ HTTP %1.").arg(result.value("http").toInt());
    const int error=result.value("winError").toInt();
    if(error==12007)return "Windows не нашла адрес сервера (DNS).";
    if(error==12029)return "Windows не смогла подключиться к серверу.";
    const auto flags=result.value("secureFlags").toInteger();
    if(flags&0x20)return "Windows отклонила срок действия сертификата. Проверьте дату и время.";
    if(flags&0x10)return "Windows получила сертификат для другого имени сайта.";
    if(flags&0x08)return "Windows не доверяет центру, выдавшему сертификат сайта.";
    if(flags&0x04)return "По данным Windows, сертификат сайта отозван.";
    if(flags&0x01)return "Windows не удалось проверить, отозван ли сертификат сайта.";
    if(error==12175)return "Не удалось подтвердить защищённое соединение через Windows.";
    if(error==12002||code=="timeout")return "Время ожидания ответа через Windows истекло.";
    if(error)return "Не удалось подключиться через Windows. Код "+QString::number(error)+".";
    return "Windows получила ответ, но не смогла подтвердить список версий.";
}
}

bool ReportService::canCompare() const {
#ifdef Q_OS_WIN
    if(!updateDraft()||resumed||phase!="draft"||snapshot.contains("windows"))return false;
    if(snapshot.contains("verified"))return true;
    const auto last=snapshot.value("failures").toArray().last().toObject();
    return last.contains("request")&&last.value("stage")!="verify"&&!last.contains("fileError");
#else
    return false;
#endif
}

void ReportService::compareWindows(){
    if(!canCompare())return;
#ifdef NETTRACER_QA
    if(isolated){
        // Isolated UI runs use a deterministic response, never the public host.
        phase="comparing";emit changed();
        operation=std::make_shared<std::atomic_bool>(false);
        QTimer::singleShot(115,this,[this,flag=operation]{
            if(flag!=operation)return;
            operation.reset();
            comparisonDone({{"at",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},{"code","ok"},
                {"http",200},{"ms",115},{"version",QCoreApplication::applicationVersion()},
                {"bytes",1424},{"step","verify"}});
        });
        return;
    }
#endif
    windowsOperation({});
}

void ReportService::comparisonDone(const QJsonObject& result){
    snapshot["windows"]=result;
    overview["comparison"]=checkedByWindows(result);
    overview["comparedOk"]=result.value("code")=="ok";
    phase="draft";
    emit changed();
}

void ReportService::windowsOperation(const QByteArray& payload){
    const bool sending=!payload.isEmpty();
    auto flag=std::make_shared<std::atomic_bool>(false);
    auto* future=new QFutureWatcher<QJsonObject>(this);
    operation=flag;
    connect(future,&QFutureWatcher<QJsonObject>::finished,this,[this,future,flag,sending]{
        future->deleteLater();
        if(operation!=flag)return; // A cancelled or timed-out job cannot finish a later report.
        const auto result=future->result();
        timeout.stop();operation.reset();
        if(!sending){comparisonDone(result);return;}
        if(result.value("code")=="ok"){confirm();return;}
        const int http=result.value("http").toInt();
        const int error=result.value("winError").toInt();
        if(http==429){fail("Слишком много запросов. Повторите отправку через несколько минут.");return;}
        if(http>=300){fail(QString("Сервер отчётов ответил HTTP %1. Сохраните отчёт или повторите позже.").arg(http));return;}
        useQtRetry=true;
        fail((error?QString("Код Windows %1. ").arg(error):QString())+
             "Нет подтверждения доставки. Можно повторить через NetTracer или отложить отчёт.");
    });
    phase=sending?"sending":"comparing";message.clear();localMessage.clear();
    timeout.start(15000);
    future->setFuture(QtConcurrent::run([payload,flag]{return ntupdate::windowsRequest(payload,flag);}));
    emit changed();
}

