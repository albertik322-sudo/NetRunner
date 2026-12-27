#pragma once
#include "ReportService.h"
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <cstring>

class ReportResponse final : public QNetworkReply {
    QByteArray payload;
    qint64 offset=0;
public:
    ReportResponse(const QNetworkRequest& req, int status, const QByteArray& response, QObject* parent)
        :QNetworkReply(parent),payload(response) {
        setRequest(req);setUrl(req.url());setOperation(QNetworkAccessManager::PostOperation);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute,status);
        setHeader(QNetworkRequest::ContentTypeHeader,QStringLiteral("application/json"));
        open(QIODevice::ReadOnly|QIODevice::Unbuffered);
        if(status!=0)QTimer::singleShot(40,this,[this]{
            if(isFinished())return;
            emit readyRead();
            if(!isFinished()){setFinished(true);emit finished();}
        });
    }
    void abort() override {
        if(isFinished())return;
        setError(QNetworkReply::OperationCanceledError,"cancelled");setFinished(true);emit finished();
    }
    qint64 bytesAvailable() const override{return payload.size()-offset+QNetworkReply::bytesAvailable();}
protected:
    qint64 readData(char* target,qint64 maximum)override{
        const qint64 count=qMin(maximum,payload.size()-offset);
        if(count<=0)return -1;
        std::memcpy(target,payload.constData()+offset,size_t(count));offset+=count;return count;
    }
};

class ReportHarness final : public QNetworkAccessManager {
public:
    explicit ReportHarness(ReportService& s):service(s) {
        service.isolate();
        service.manager=this;
    }
    ~ReportHarness()override{service.discard();service.manager=nullptr;}
    void useTransport(QNetworkAccessManager& transport){service.manager=&transport;}
    void useWindows(){service.isolated=false;}
    void expire(){service.timeout.start(1);}
    QJsonObject data()const{return QJsonDocument::fromJson(posted).object();}
    ReportService& service;
    int status=201, calls=0;
    bool postOnly=true;
    QNetworkRequest request;
    QByteArray posted,answer;
protected:
    QNetworkReply* createRequest(Operation op,const QNetworkRequest& req,QIODevice* outgoing)override{
        postOnly&=op==PostOperation&&outgoing;
        ++calls;request=req;posted=outgoing?outgoing->readAll():QByteArray();
        const auto ack=QJsonDocument(QJsonObject{{"accepted",true},{"id",data()["id"]}}).toJson();
        return new ReportResponse(req,status,answer.isEmpty()?ack:answer,this);
    }
};
