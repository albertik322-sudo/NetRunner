#include "ReportService.h"
#include "Bridge.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUuid>

namespace {
constexpr int maxResponse=2048;
const QString unconfirmed=QStringLiteral("Неверное подтверждение сервера. Доставка не проверена.");
const QString timedOut=QStringLiteral("Нет ответа за 15 секунд.");
}

ReportService::ReportService(Bridge& bridge,QObject* parent):QObject(parent),sim(bridge) {
    uptime.start();
    eventCode("start","",0);
    connect(&sim,&Bridge::reset,this,[this]{eventCode("project",sim.presetKey(),sim.practiceId());});
    connect(&sim,&Bridge::edited,this,[this]{eventCode("edit","",int(sim.devices().size()));});
    connect(&sim,&Bridge::playback,this,[this]{eventCode("playback",sim.running()?"play":"pause",qRound(sim.speed()*100));});
    // Error messages may contain a server response, command, hostname or path.
    connect(&sim,&Bridge::problemSite,this,[this](const QString& unit,int line){eventCode("reject",unit,line);});
    connect(&sim,&Bridge::operation,this,[this](const QString& kind,int target){eventCode("action",kind,target);});
    connect(&sim,&Bridge::problem,this,[this]{eventCode("error","simulator",0);});
    connect(&sim,&Bridge::notice,this,[this]{eventCode("notice","simulator",0);});
    timeout.setSingleShot(true);
    connect(&timeout,&QTimer::timeout,this,[this]{
        if(phase=="comparing"){
            resetRequest();
            comparisonDone({{"code","timeout"},{"step","wait"},{"ms",15000},
                            {"at",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}});
        }else if(phase=="sending")deliveryError(timedOut,bool(operation));
    });
}

ReportService::~ReportService(){resetRequest();}

void ReportService::resetRequest() {
    timeout.stop();
    if(operation){operation->store(true);operation.reset();}
    if(!active)return;
    auto reply=active.data();
    active=nullptr;
    reply->disconnect(this);
    if(!reply->isFinished())reply->abort();
    reply->deleteLater();
}

void ReportService::discard() {
    resetRequest();
    overview.clear();snapshot={};topology={};
    requestId.clear();lastDigest.clear();ticket.clear();message.clear();
    resumed=false;useQtRetry=false;deferredDigest.clear();localMessage.clear();
    phase="idle";emit changed();
}

void ReportService::fail(const QString& text) {
    resetRequest();
    phase="error";message=text;
    emit changed();
}

// Only the next explicit press can submit again. Both HTTPS transports use
// the same body and receipt id, even if a response was lost after acceptance.
void ReportService::deliveryError(const QString& reason,bool viaWindows){
#ifdef Q_OS_WIN
    useQtRetry=viaWindows;
    fail(reason+" Нажмите «Повторить», чтобы сменить способ подключения.");
#else
    Q_UNUSED(viaWindows);
    fail(reason+" Повторите позже или сохраните файл.");
#endif
}

void ReportService::httpError(int status){
    QString next;
    if(status==429)next="Слишком много запросов. Подождите несколько минут.";
    else if(status==413)next=updateDraft()?"Сократите комментарий или сохраните файл.":"Отчёт слишком большой. Попробуйте без схемы.";
    else if(status==400||status==422)next="Данные отчёта отклонены. Сохраните файл.";
    else if(status==403)next="Доступ запрещён. Проверьте сеть или сохраните файл.";
    else if(status>=300&&status<400)next="Перенаправление заблокировано. Сохраните файл.";
    else next="Отчёт не принят. Повторите позже или сохраните файл.";
    fail(QString("HTTP %1. ").arg(status)+next);
}

void ReportService::windowsDelivery(const QJsonObject& result){
    const auto code=result.value("code").toString();
    if(code=="ok"){confirm();return;}
    const int http=result.value("http").toInt();
    if(http>=300){httpError(http);return;}
    const int error=result.value("winError").toInt();
    QString why;
    if(code=="timeout"||error==12002)why="Истекло время ожидания.";
    else if(error==12007)why="DNS не нашёл сервер отчётов.";
    else if(error==12175)why="Не удалось установить соединение TLS.";
    else if(error==12029)why="Не удалось подключиться к серверу.";
    else if(code=="invalid"||code=="oversize")why=unconfirmed;
    else why="Соединение с сервером прервано.";
    if(error)why+=QString(" Код Windows %1.").arg(error);
    deliveryError(why,true);
}

void ReportService::cancel() {
    if(phase=="comparing"){resetRequest();phase="draft";emit changed();return;}
    if(phase=="sending")fail("Отправка остановлена. Если сервер уже принял отчёт, повторная попытка сохранит его номер.");
}

QByteArray ReportService::compose(const QString& input,bool diagram) {
    if((phase!="draft"&&phase!="error")||snapshot.isEmpty())return {};
    if(input.size()>3000||!input.isValidUtf16()||(!updateDraft()&&input.trimmed().isEmpty()))return {};
    const auto comment=input.trimmed();
    for(const auto ch:comment)
        if((ch.unicode()<32&&ch!='\n'&&ch!='\r'&&ch!='\t')||ch.unicode()==127)return {};
    auto doc=diagnostic(diagram);
    doc["comment"]=comment;
    // The same snapshot, options and comment share an idempotency key even
    // when the response was lost. Editing a retry makes a new report.
    const auto digest=QCryptographicHash::hash(QJsonDocument(doc).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256);
    if(digest!=lastDigest){
        requestId=QUuid::createUuid().toString(QUuid::Id128);lastDigest=digest;
    }
    doc["id"]=requestId;
    return QJsonDocument(doc).toJson(QJsonDocument::Compact);
}

void ReportService::send(const QString& input,bool diagram) {
    if((phase!="draft"&&phase!="error")||snapshot.isEmpty())return;
    localMessage.clear();
    const auto body=compose(input,diagram);
    if(body.isEmpty()){fail("Проверьте комментарий. Допустимо до 3000 символов без служебных знаков.");return;}
    if(body.size()>ntupdate::maxReportBytes){fail(updateDraft()?"Отчёт слишком большой. Сократите комментарий.":"Отчёт слишком большой. Отключите подробности схемы и повторите отправку.");return;}
#ifdef NETTRACER_QA
    if(isolated&&!manager){fail(unconfirmed);return;}
#endif
#ifdef Q_OS_WIN
    if(!useQtRetry
#ifdef NETTRACER_QA
       &&!isolated
#endif
    ){
        windowsOperation(body);return;
    }
#endif
    if(!manager)manager=new QNetworkAccessManager(this);
    QNetworkRequest req(QUrl(QStringLiteral("https://entingof.space/nettracer-reports/v1")));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute,QNetworkRequest::AlwaysNetwork);
    req.setAttribute(QNetworkRequest::CacheSaveControlAttribute,false);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
    req.setRawHeader("Content-Type","application/json");
    req.setRawHeader("X-NetTracer-Report","1");
    req.setRawHeader("User-Agent","NetTracer-Reports");
    req.setRawHeader("Accept-Encoding","identity");
    req.setRawHeader("Accept","application/json");
    req.setRawHeader("Cache-Control","no-store");
    active=manager->post(req,body);
    active->setReadBufferSize(maxResponse+1);
    connect(active,&QNetworkReply::readyRead,this,[this]{
        if(!active||active->bytesAvailable()<=maxResponse)return;
        const auto status=active->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if(status>=300)httpError(status);
        else deliveryError(unconfirmed,false);
    });
    connect(active,&QNetworkReply::finished,this,&ReportService::finished);
    timeout.start(15000);
    phase="sending";message.clear();emit changed();
}

void ReportService::finished() {
    if(!active||active!=sender())return;
    const auto status=active->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if(status>=300){httpError(status);return;}
    if(active->error()!=QNetworkReply::NoError){
        QString why;
        switch(active->error()){
        case QNetworkReply::HostNotFoundError:why="DNS не нашёл сервер отчётов.";break;
        case QNetworkReply::SslHandshakeFailedError:why="Не удалось установить соединение TLS.";break;
        case QNetworkReply::TimeoutError:why="Истекло время ожидания.";break;
        case QNetworkReply::ConnectionRefusedError:why="Сервер отклонил соединение.";break;
        case QNetworkReply::ProxyNotFoundError:
        case QNetworkReply::ProxyConnectionRefusedError:why="Прокси-сервер недоступен.";break;
        default:why=QString("Ошибка соединения. Код Qt %1.").arg(int(active->error()));break;
        }
        deliveryError(why,false);return;
    }
    if((status!=201&&status!=200)||
       active->bytesAvailable()>maxResponse||
       active->rawHeader("Content-Type").split(';').first().trimmed().toLower()!="application/json"){
        deliveryError(unconfirmed,false);return;
    }
    const auto ack=QJsonDocument::fromJson(active->read(maxResponse+1)).object();
    if(!ack["accepted"].toBool()||ack["id"].toString()!=requestId){deliveryError(unconfirmed,false);return;}
    confirm();
}

void ReportService::confirm() {
    resetRequest();
    ticket="NT-"+requestId.left(12).toUpper();phase="sent";message.clear();
    if(resumed)removeDeferred();
    emit changed();
}
