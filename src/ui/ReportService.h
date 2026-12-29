#pragma once
#include <QObject>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QJsonArray>
#include <QUrl>
#include "WindowsChannel.h"
#include <QPointer>
#include <QTimer>
#include <QVariantMap>
#include <deque>

class Bridge;
class QNetworkAccessManager;
class QNetworkReply;
class QWindow;

// In-memory navigation codes only. No project serialization, log scraping,
// background submission or persistent device identifier. Only a deliberate
// user action can save a local update report for review after a restart.
class ReportService final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
    Q_PROPERTY(QString receipt READ receipt NOTIFY changed)
    Q_PROPERTY(QVariantMap summary READ summary NOTIFY changed)
    Q_PROPERTY(bool deferred READ deferred NOTIFY changed)
    Q_PROPERTY(bool canCompare READ canCompare NOTIFY changed)
    Q_PROPERTY(bool canDefer READ canDefer NOTIFY changed)
    Q_PROPERTY(QString localDetail READ localDetail NOTIFY changed)
public:
    explicit ReportService(Bridge& bridge, QObject* parent=nullptr);
    ~ReportService() override;
#ifdef NETTRACER_QA
    void isolate(){isolated=true;}
#endif
    void setDraftRoot(const QString& path);
    void setVerifiedCatalog(const QJsonObject& check){verified=check;}
    void setUpdateFailures(const QJsonArray& issues, const QString& stage, const QString& text);
    bool deferred() const { return pending; }
    bool canDefer() const { return !draftPath.isEmpty()&&!pending; }
    QString localDetail() const { return localMessage; }
    Q_INVOKABLE bool captureUpdate(bool resume);
    bool canCompare() const;
    Q_INVOKABLE void compareWindows();
    Q_INVOKABLE bool saveUpdate(const QUrl& file, const QString& comment);
    Q_INVOKABLE bool saveReport(const QUrl& file, const QString& comment, bool diagram);
    Q_INVOKABLE bool deferUpdate(const QString& comment);
    Q_INVOKABLE bool removeDeferred();
    Q_INVOKABLE QString previewUpdate(const QString& comment);
    void setWindow(QWindow* window, const QString& renderer);
    void qmlWarning(const QUrl& source, int line, const QString& message);
    QString state() const { return phase; }
    QString detail() const { return message; }
    QString receipt() const { return ticket; }
    QVariantMap summary() const { return overview; }
    Q_INVOKABLE void control(QObject* item, const QString& kind);
    Q_INVOKABLE void eventCode(const QString& event, const QString& code, int number);
    Q_INVOKABLE bool capture(const QVariantMap& view);
    Q_INVOKABLE QString preview(bool diagram) const;
    Q_INVOKABLE void send(const QString& comment, bool diagram);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void discard();
signals:
    void changed();
private:
#ifdef NETTRACER_QA
    friend class ReportHarness;
    bool isolated = false;
#endif
    struct Event {
        qint64 time;
        QString name, code;
        int number;
    };
    void fail(const QString& text);
    void deliveryError(const QString& reason, bool viaWindows);
    void httpError(int status);
    void windowsDelivery(const QJsonObject& result);
    void confirm();
    void windowsOperation(const QByteArray& payload);
    void comparisonDone(const QJsonObject& result);
    ntupdate::CancelFlag operation;
    bool useQtRetry=false;
    void resetRequest();
    void finished();
    QJsonObject diagnostic(bool diagram) const;
    QJsonObject environment() const;
    QByteArray compose(const QString& input, bool diagram);
    bool localResult(bool ok, const QString& text);
    bool updateDraft() const { return snapshot["schema"].toInt()==2; }
    bool resumed=false, pending=false;
    QString draftPath, localMessage, updateStage, updateText;
    QJsonArray lastFailures;
    QJsonObject verified;
    QByteArray deferredDigest;
    Bridge& sim;
    QPointer<QWindow> window;
    QString renderer;
    QElapsedTimer uptime;
    std::deque<Event> recent;
    QJsonObject snapshot, topology;
    QVariantMap overview;
    QString phase="idle", message, ticket;
    QByteArray lastDigest;
    QString requestId;
    QNetworkAccessManager* manager=nullptr;
    QPointer<QNetworkReply> active;
    QTimer timeout;
};
