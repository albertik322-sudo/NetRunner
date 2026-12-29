#pragma once
#include "UpdateService.h"
#include "updates-data.inc"
#include "updates-skipped.inc"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTemporaryDir>
#include <QCoreApplication>
#include <QTimer>
#include <QSslError>
#include <cstring>

struct UpdateResponse {
    QByteArray bytes;
    int status=200;
    bool drop=false, hold=false, chunked=false;
    int delay=1;
    QByteArray encoding;
    QNetworkReply::NetworkError failure=QNetworkReply::NoError;
    QSslError::SslError certificate=QSslError::NoError;
    QByteArray contentType,date;
    bool started=false;
    UpdateResponse(QByteArray data={},int code=200,bool fail=false,bool hang=false,bool stream=false,int ms=1,QByteArray coding={})
        :bytes(std::move(data)),status(code),drop(fail),hold(hang),chunked(stream),delay(ms),encoding(std::move(coding)){}
};
class UpdateReply final : public QNetworkReply {
    UpdateResponse info;
    qsizetype start=0,limit=0;
    void complete() { if (isFinished()) return; setFinished(true);emit finished(); }
    void deliver() {
        if (isFinished()) return;
        if(!limit&&info.started)emit socketStartedConnecting();
        if(info.certificate!=QSslError::NoError)emit sslErrors({QSslError(info.certificate)});
        if (info.drop||info.failure!=QNetworkReply::NoError) {
            setError(info.drop?QNetworkReply::ConnectionRefusedError:info.failure,"synthetic-private-host User:P@ss");
            emit errorOccurred(error());
            complete();
            return;
        }
        if(!limit&&info.started){emit encrypted();emit requestSent();}
        if (!limit) emit metaDataChanged();
        if (isFinished()||info.hold) return;
        limit=qMin(info.bytes.size(),limit+32768);
        if (limit>start) emit readyRead();
        if (limit==info.bytes.size()) complete();
        else QTimer::singleShot(info.delay,this,&UpdateReply::deliver);
    }
public:
    UpdateReply(QNetworkRequest req,UpdateResponse response,QObject* parent)
        :QNetworkReply(parent),info(std::move(response)) {
        setRequest(req);
        setUrl(req.url());
        setOperation(QNetworkAccessManager::GetOperation);
        open(QIODevice::ReadOnly|QIODevice::Unbuffered);
        if(!info.drop&&info.failure==QNetworkReply::NoError)
            setAttribute(QNetworkRequest::HttpStatusCodeAttribute,info.status);
        if(!info.contentType.isEmpty())setRawHeader("Content-Type",info.contentType);
        if(!info.date.isEmpty())setRawHeader("Date",info.date);
        if (!info.chunked) setHeader(QNetworkRequest::ContentLengthHeader,info.bytes.size());
        if (!info.encoding.isEmpty()) setRawHeader("Content-Encoding",info.encoding);
        if (info.status==302) setAttribute(QNetworkRequest::RedirectionTargetAttribute,QUrl("https://example.invalid/"));
        QTimer::singleShot(info.delay,this,&UpdateReply::deliver);
    }
    void abort() override {
        if (!isFinished()) {setError(QNetworkReply::OperationCanceledError,"aborted");complete();}
    }
    qint64 bytesAvailable() const override {return limit-start+QNetworkReply::bytesAvailable();}
protected:
    qint64 readData(char* dest,qint64 len) override {
        auto n=qMin<qint64>(len,limit-start);
        if (n>0) std::memcpy(dest,info.bytes.constData()+start,size_t(n));
        start+=n;
        return n;
    }
};
class UpdateTransport final:public QNetworkAccessManager {
public:
    QList<UpdateResponse> responses;
    QList<QNetworkRequest> calls;
    int unexpected=0;
protected:
    QNetworkReply* createRequest(Operation op,const QNetworkRequest& req,QIODevice* data) override {
        calls<<req;
        if (op!=GetOperation || data || responses.isEmpty()) {
            ++unexpected;
            return new UpdateReply(req,{{},403},this);
        }
        return new UpdateReply(req,responses.takeFirst(),this);
    }
};

class UpdateHarness {
public:
    UpdateTransport net;
    QTemporaryDir tmp;
    UpdateService* view;
    static constexpr qint64 epoch=1800000001;
    explicit UpdateHarness(UpdateService* service):view(service) {
        if (!view || !view->reviewMode || !tmp.isValid()) qFatal("Isolated update fixture required");
        view->base=tmp.path();
        view->manager=&net;
        view->installed="1.9.9";
        view->anchor=updateFixture::key;
        view->reviewTime=epoch;
        view->standalone=false;
    }
    ~UpdateHarness(){view->stop();view->manager=nullptr;}
    void manifest(){net.responses.append(UpdateResponse(updateFixture::good));}
    void skipped(){
        reset();view->installed="1.0.0";view->anchor=skippedFixture::key;
        view->highest.clear();view->highestHash.clear();view->newest=0;
    }
    void earlier(){net.responses.append(UpdateResponse(skippedFixture::earlier));}
    void latest(){net.responses.append(UpdateResponse(skippedFixture::latest));}
    void background(){view->begin(true);}
    void ready(int ms=1){net.responses.append(UpdateResponse(updateFixture::binary(),200,false,false,false,ms));}
    void expire(){view->reviewTime=epoch+ntupdate::validity;}
    void resetClock(){view->reviewTime=epoch;}
    void clockOffset(qint64 seconds){view->reviewTime=epoch+seconds;}
    void installed(QString version){view->installed=version;}
    void restarted(const QStringList& args){
        view->previousVersion=UpdateService::updatedFrom(args,view->installed);
        view->restartedAt=view->now();
    }
    QByteArray versionHeader(bool file=false){return view->takeUserAgent(file);}
    QString file() const {return view->staging?view->staging->filePath("update.exe"):QString();}
    void timeout(){view->timeout.start(1);}
    void idleTimeout(){view->inactivity.start(5);}
    void standalone(){view->standalone=true;}
    void reset(){
        view->stop();view->release={};view->change("idle");
    }
    void live(QNetworkAccessManager& real){
        view->manager=&real;view->anchor=ntupdate::releaseKey();view->reviewTime=0;
        view->installed=QCoreApplication::applicationVersion();
    }
    static QStringList args(bool loose){return UpdateService::arguments("C:/Program Files/Тест","0.9.4",loose);}
    static bool isPortable(const QString& dir){return UpdateService::isPortable(dir);}
};
