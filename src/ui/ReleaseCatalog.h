#pragma once
#include <QByteArray>
#include <QStringList>
#include <QUrl>

namespace ntupdate {
constexpr qsizetype maxFeed = 16 * 1024;
constexpr qint64 maxFile = 200 * 1024 * 1024;
constexpr qint64 validity = 180LL * 24 * 3600;

struct Package {
    QByteArray sha256;
    qint64 size = 0;
    bool operator==(const Package& b) const { return size == b.size && sha256 == b.sha256; }
};

struct Release {
    QString version;
    QStringList notes;
    qint64 issued = 0;
    qint64 expires = 0;
    Package setup, portable;
    QString filename() const;
};

enum class Invalid { None, Malformed, Signature, Stale, Future, Rollback };

QByteArray releaseKey();
QUrl location(QString filename);
bool validVersion(const QString& version);
int compare(const QString& a, const QString& b);
Invalid decode(const QByteArray& bytes, const QByteArray& publicKey, qint64 now, Release& result);
Invalid monotonic(const Release& release, const QString& installed, const QString& highest,
                  const QByteArray& seenHash, qint64 lastIssued);
}
