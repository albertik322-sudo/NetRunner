#pragma once
#include "ReleaseCatalog.h"
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

// This is the editor's only contact with the update site. It does not own
// or receive a Bridge, a topology, a user ID, a path or simulation data.
class UpdateService final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
    Q_PROPERTY(QString failureStage READ failureStage NOTIFY changed)
    Q_PROPERTY(QString failureCode READ failureCode NOTIFY changed)
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(QStringList notes READ notes NOTIFY changed)
    Q_PROPERTY(qint64 size READ size NOTIFY changed)
    Q_PROPERTY(qint64 received READ received NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled CONSTANT)
    Q_PROPERTY(bool portable READ portable CONSTANT)
    Q_PROPERTY(bool automatic READ automatic WRITE setAutomatic NOTIFY changed)
    Q_PROPERTY(bool statistics READ statistics WRITE setStatistics NOTIFY changed FINAL)
    Q_PROPERTY(bool statisticsSaveFailed READ statisticsSaveFailed NOTIFY changed FINAL)
public:
#ifdef NETTRACER_QA
    explicit UpdateService(bool review, QObject* parent=nullptr);
#else
    explicit UpdateService(QObject* parent=nullptr);
#endif
    ~UpdateService() override;
    QString state() const { return current; }
    QString detail() const { return message; }
    QString failureStage() const;
    QString failureCode() const;
    QJsonArray failures() const { return issues; }
    QString version() const { return release.version; }
    QStringList notes() const { return release.notes; }
    qint64 size() const { return release.setup.size; }
    qint64 received() const { return done; }
    bool available() const;
    bool enabled() const;
    bool automatic() const { return autoCheck; }
    bool statistics() const { return shareVersions; }
    bool statisticsSaveFailed() const { return pendingStatistics.has_value(); }
    bool portable() const { return standalone; }
    void setAutomatic(bool on);
    void setStatistics(bool on);
    Q_INVOKABLE bool saveStatistics();
    void start();
    Q_INVOKABLE void check();
    Q_INVOKABLE void download();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE bool install();
signals:
    void changed();
    void offered();
    void downloaded();
    void catalogVerified(const QJsonObject& check);
    void issueRecorded(const QJsonArray& issues, const QString& stage, const QString& explanation);
private:
#ifdef NETTRACER_QA
    friend class UpdateHarness;
    bool reviewMode;
    qint64 reviewTime = 0;
#else
    static constexpr bool reviewMode=false;
#endif
    bool standalone = false, autoCheck = true, background = false;
    bool shareVersions = false;
    std::optional<bool> pendingStatistics = std::nullopt;
    QString previousVersion;
    qint64 restartedAt = 0;
    bool gettingFile = false, pendingDownload = false;
    QString current = "idle", message;
    QString installed;
    ntupdate::Release release;
    QByteArray anchor;
    QString highest;
    QByteArray highestHash;
    qint64 newest = 0;
    qint64 now() const;
    QNetworkAccessManager* manager = nullptr;
    QPointer<QNetworkReply> active;
    QFile output;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    QTimer timeout, inactivity, nextCheck;
    QElapsedTimer progress;
    QByteArray document;
    qint64 done = 0;
    QString base;
    std::unique_ptr<QTemporaryDir> staging;
    void change(QString state, QString text={});
    void cleanup();
    void begin(bool automatic, bool forDownload=false);
    void fetchSetup();
    void fetch(const QString& file);
    void inspectHeaders();
    void consume();
    void finish();
    void stop();
    // Only allowlisted codes and counters. No raw Qt messages, peer addresses,
    // paths, server response text, proxy configuration or certificate contents.
    QJsonObject attempt;
    QJsonArray issues;
    QElapsedTimer watch;
    void startEvidence(const QString& step);
    void observe(QNetworkReply* reply);
    void sampleReply();
    void finishEvidence();
    void failedTransport(int line=__builtin_LINE());
    void fail(const QString& reason, int line=__builtin_LINE());
    void ioFailure(const QString& reason, QFileDevice::FileError code, int line=__builtin_LINE());
    bool writable();
    void processFeed();
    static QString updatedFrom(const QStringList& arguments, const QString& installed);
    QByteArray takeUserAgent(bool file);
    QNetworkRequest request(const QString& filename, bool file);
    static bool isPortable(const QString& dir);
    static QStringList arguments(const QString& dir, const QString& version, bool standalone);
    bool runVerified();
};
