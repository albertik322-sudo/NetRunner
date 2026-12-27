#include "UpdateService.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkInformation>
#include <QNetworkProxy>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QSslConfiguration>
#include <QSslError>
#include <QSslSocket>
#include <QStorageInfo>

namespace {
// Do not copy errorString(), headers, URLs or certificate data into diagnostics.
// These can include proxy credentials, local accounts, paths and third-party text.
QString proxyPolicy(const QNetworkAccessManager* manager) {
    if(!manager)return "unknown";
    if(manager->proxyFactory())return "factory";
    switch(manager->proxy().type()){
    case QNetworkProxy::NoProxy:return "direct";
    case QNetworkProxy::HttpProxy:case QNetworkProxy::HttpCachingProxy:return "http";
    case QNetworkProxy::Socks5Proxy:return "socks";
    default:return QNetworkProxyFactory::usesSystemConfiguration()?"system":"default";
    }
}
QString phaseName(const QString& step) {
    if(step=="check")return "Проверка обновлений";
    if(step=="refresh")return "Проверка перед загрузкой";
    if(step=="catalog")return "Проверка списка версий";
    if(step=="prepare")return "Подготовка папки";
    if(step=="download")return "Загрузка установщика";
    if(step=="verify")return "Проверка файла";
    if(step=="launch")return "Запуск установщика";
    return "Обновление NetRunner";
}
QString cause(const QJsonObject& item) {
    const auto code=item["reason"].toString();
    const auto http=item["http"].toInt();
    if(code=="dns")return "Не удалось найти адрес entingof.space. Проверьте, открывается ли сайт на этом компьютере.";
    if(code=="refused")return "В подключении к entingof.space отказано. Попробуйте позже или через другую сеть.";
    if(code=="timeout"||code=="idleTimeout"){
        if(item["bytes"].toInteger()>0)return "Передача данных остановилась. Проверьте соединение и повторите загрузку.";
        if(item.contains("sentMs"))return "Запрос отправлен, но ответ не пришёл вовремя. Повторите проверку позже.";
        return "Не удалось подключиться вовремя. Проверьте интернет или попробуйте через другую сеть.";
    }
    if(code=="proxyAuth")return "Прокси-сервер запросил авторизацию. Проверьте настройки прокси в Windows.";
    if(code=="proxyDns")return "Не удалось найти прокси-сервер. Проверьте настройки прокси в Windows.";
    if(code=="proxy")return "Не удалось подключиться через прокси-сервер. Проверьте его доступность и настройки в Windows.";
    if(code=="tlsMissing")return "В этой копии NetRunner нет работающего модуля HTTPS. Установите полный комплект программы.";
    if(code=="certificateDate")return "Сертификат не действует на дату этого компьютера. Проверьте дату и время. Если они верны, сообщите о проблеме.";
    if(code=="certificateName")return "Сертификат не соответствует имени entingof.space. Для безопасности проверка остановлена.";
    if(code=="certificate")return "Не удалось подтвердить сертификат entingof.space. Проверьте дату и время. Не отключайте защиту соединения.";
    if(code=="tls")return "Не удалось установить защищённое соединение с entingof.space. Проверьте дату и время на компьютере.";
    if(code=="redirect")return "Вместо обновления пришло перенаправление. Проверьте, не требуется ли вход в сеть через браузер.";
    if(code=="http"){
        if(http==429)return "Слишком много запросов (HTTP 429). Повторите проверку через несколько минут.";
        if(http==403||http==401)return QString("Доступ к обновлению отклонён (HTTP %1). Сообщите о проблеме.").arg(http);
        if(http==404)return "Файл обновления не найден (HTTP 404). Проверьте обновления немного позже.";
        return QString("Получен ответ HTTP %1. Попробуйте позже или сообщите о проблеме.").arg(http);
    }
    if(code=="encoding")return "Ответ пришёл с неожиданным сжатием. Обновление остановлено.";
    if(code=="html")return "Вместо обновления получена веб-страница. Проверьте, не требуется ли вход в сеть через браузер.";
    if(code=="closed")return "Соединение прервалось во время передачи. Проверьте подключение и повторите попытку.";
    if(code=="network"||code=="interrupted"||code=="readReply")return "Не удалось получить ответ от entingof.space. Проверьте подключение и повторите попытку.";
    if(code=="oversize"||code=="malformed")return "Получен некорректный список версий. Установка остановлена. Сообщите о проблеме.";
    if(code=="signature")return "Подпись списка обновлений не прошла проверку. Установка отменена. Сообщите о проблеме.";
    if(code=="future")return "Дата выпуска ещё не наступила по часам компьютера. Проверьте дату и время.";
    if(code=="expired")return "Срок действия списка обновлений истёк. Проверьте дату и время, затем повторите проверку.";
    if(code=="rollback"||code=="reissue")return "Список версий противоречит ранее проверенным данным. Установка остановлена. Сообщите о проблеме.";
    if(code=="components")return "В папке программы не хватает файлов. Распакуйте весь архив или установите NetRunner заново.";
    if(code=="folder")return "Нет доступа на запись в папку NetRunner. Для переносной копии выберите папку, где можно создавать файлы.";
    if(code=="length"||code=="hash")return "Размер или контрольная сумма файла не совпали с подписанными данными. Скачайте обновление заново.";
    if(code=="launch")return "Не удалось запустить проверенный установщик. Проверьте уведомления безопасности Windows.";
    if(code=="fileCheck"||code=="fileOpen"||code=="fileRead")return "Не удалось повторно проверить сохранённый установщик. Скачайте обновление ещё раз.";
    if(item["space"].toString()=="low")return "Для файла обновления не хватает места. Освободите место на диске и повторите попытку.";
    return "Не удалось сохранить обновление. Проверьте свободное место и права на папку.";
}
}

QString UpdateService::failureStage() const {
    return issues.isEmpty()?QString():phaseName(issues.last().toObject()["stage"].toString());
}
QString UpdateService::failureCode() const {
    if(issues.isEmpty())return {};
    const auto item=issues.last().toObject();
    const auto code=item["reason"].toString();
    if(code=="http")return "HTTP "+QString::number(item["http"].toInt());
    if(code=="dns")return "DNS";
    if(code.startsWith("tls")||code.startsWith("certificate"))return "TLS";
    if(code.startsWith("proxy"))return "Прокси";
    if(code=="idleTimeout"||code=="timeout")return "Тайм-аут";
    if(code=="hash")return "SHA-256";
    if(code=="signature")return "Подпись";
    if(code=="length")return "Размер";
    return {};
}

void UpdateService::startEvidence(const QString& stage) {
    watch.start();
    attempt={{"stage",stage},{"portable",standalone},{"autoCheck",autoCheck},{"automatic",background},
             {"target",ntupdate::validVersion(release.version)?release.version:QString()},
             {"highest",ntupdate::validVersion(highest)?highest:QString()}};
    if(stage=="download"||stage=="prepare"||stage=="launch")attempt["expected"]=release.setup.size;
}

void UpdateService::observe(QNetworkReply* reply) {
    attempt["request"]=gettingFile?"setup":"stable";
    attempt["proxy"]=proxyPolicy(manager);
    timeout.start(gettingFile?600000:12000);
    inactivity.start(gettingFile?25000:8000);
    attempt["timeoutMs"]=timeout.interval();
    attempt["idleMs"]=inactivity.interval();
    auto mark=[this,reply](const QString& name){
        if(active!=reply)return;
        inactivity.start();
        if(!attempt.contains(name))attempt[name]=watch.elapsed();
    };
    connect(reply,&QNetworkReply::socketStartedConnecting,this,[mark]{mark("connectMs");});
    connect(reply,&QNetworkReply::encrypted,this,[mark]{mark("tlsMs");});
    connect(reply,&QNetworkReply::requestSent,this,[mark]{mark("sentMs");});
    connect(reply,&QNetworkReply::metaDataChanged,this,[mark,reply]{
        if(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid())mark("headersMs");
    });
    connect(reply,&QIODevice::readyRead,this,[mark]{mark("firstByteMs");});
    connect(reply,&QNetworkReply::sslErrors,this,[this,reply](const QList<QSslError>& errors){
        if(active!=reply)return;
        auto codes=attempt.value("tlsErrors").toArray();
        for(const auto& item:errors){
            const int code=int(item.error());
            if(codes.size()<8&&code!=0&&!codes.contains(code))codes.append(code);
        }
        if(!codes.isEmpty())attempt["tlsErrors"]=codes;
    });
}

void UpdateService::sampleReply() {
    if(!active)return;
    const auto status=active->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if(status>=100&&status<=599)attempt["http"]=status;
    const auto length=active->header(QNetworkRequest::ContentLengthHeader);
    if(length.isValid())attempt["announced"]=qBound<qint64>(-1,length.toLongLong(),1LL<<40);
    const auto type=active->rawHeader("Content-Type").split(';').first().trimmed().toLower();
    if(!type.isEmpty())attempt["content"]=type=="text/html"?"html":type=="application/json"?"json":
                                          type=="application/octet-stream"?"binary":"other";
    auto stamp=QString::fromLatin1(active->rawHeader("Date")).trimmed();
    // HTTP IMF-fixdate carries a literal GMT. Qt's RFC 2822 parser expects a numeric offset.
    if(stamp.endsWith(" GMT"))stamp=stamp.chopped(3)+"+0000";
    const auto date=QDateTime::fromString(stamp,Qt::RFC2822Date);
    if(date.isValid())attempt["clockSkewSec"]=qBound<qint64>(-31557600000LL,now()-date.toSecsSinceEpoch(),31557600000LL);
    attempt["networkError"]=int(active->error());
    if(active->attribute(QNetworkRequest::ConnectionEncryptedAttribute).toBool()){
        const auto proto=active->sslConfiguration().sessionProtocol();
        if(proto!=QSsl::UnknownProtocol&&QSslSocket::supportsSsl())
            attempt["tls"]=proto==QSsl::TlsV1_3?"1.3":proto==QSsl::TlsV1_2?"1.2":"other";
    }
}

void UpdateService::failedTransport(int line) {
    if(!active)return;
    const auto error=active->error();
    const auto codes=attempt.value("tlsErrors").toArray();
    QString code;
    if(!QSslSocket::supportsSsl()||codes.contains(int(QSslError::NoSslSupport)))code="tlsMissing";
    else if(codes.contains(int(QSslError::HostNameMismatch)))code="certificateName";
    else if(codes.contains(int(QSslError::CertificateExpired))||codes.contains(int(QSslError::CertificateNotYetValid)))code="certificateDate";
    else if(!codes.isEmpty())code="certificate";
    else if(error==QNetworkReply::SslHandshakeFailedError)code="tls";
    else if(error==QNetworkReply::HostNotFoundError)code="dns";
    else if(error==QNetworkReply::ConnectionRefusedError)code="refused";
    else if(error==QNetworkReply::RemoteHostClosedError)code="closed";
    else if(error==QNetworkReply::TimeoutError)code="timeout";
    else if(error==QNetworkReply::ProxyNotFoundError)code="proxyDns";
    else if(error==QNetworkReply::ProxyAuthenticationRequiredError)code="proxyAuth";
    else if(error>=QNetworkReply::ProxyConnectionRefusedError&&error<=QNetworkReply::UnknownProxyError)code="proxy";
    else if(error==QNetworkReply::OperationCanceledError)code="interrupted";
    else code="network";
    fail(code,line);
}

void UpdateService::ioFailure(const QString& reason, QFileDevice::FileError code,int line) {
    if(code!=QFileDevice::NoError)attempt["fileError"]=int(code);
    if(!base.isEmpty()&&reason!="folder"&&!base.startsWith("//")){
        const QStorageInfo disk(base);
        if(disk.isValid()&&disk.isReady()&&disk.bytesAvailable()>=0)
            attempt["space"]=disk.bytesAvailable()<qMax<qint64>(0,release.setup.size-done)?"low":"enough";
    }
    fail(reason,line);
}

void UpdateService::finishEvidence() {
    attempt["at"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    attempt["elapsedMs"]=watch.isValid()?watch.elapsed():0;
    attempt["bytes"]=done;
    if(attempt.contains("request")){
        const auto backend=QSslSocket::activeBackend();
        attempt["backend"]=!QSslSocket::supportsSsl()?"missing":backend=="schannel"?"schannel":
                            backend=="openssl"?"openssl":backend=="securetransport"?"securetransport":"other";
        // Optional hints reported by the OS, never preconditions for network access.
        if(auto* info=QNetworkInformation::instance()){
            attempt["reachability"]=int(info->reachability());
            attempt["medium"]=int(info->transportMedium());
        }
    }
}

void UpdateService::fail(const QString& reason,int line) {
    sampleReply();
    finishEvidence();
    attempt["reason"]=reason;
    attempt["line"]=line;
    const auto description=cause(attempt);
    if(issues.size()>=3)issues.removeFirst();
    issues.append(attempt);
    const bool retainable=attempt.contains("request")&&attempt["stage"]=="check"&&
                          reason!="oversize"&&reason!="html";
    const bool keep=background&&current=="checking"&&retainable&&available()&&release.expires>now();
    stop();
    emit issueRecorded(issues,failureStage(),description);
    if(keep)change("available");
    else change("error",description);
}
