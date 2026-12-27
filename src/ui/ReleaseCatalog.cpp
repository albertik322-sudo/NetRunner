#include "ReleaseCatalog.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QVersionNumber>
#include <QSet>

#ifdef NETTRACER_WIREGUARD
extern "C" int nt_verify_release(const char* key,const char* signature,const char* payload,size_t length);
#endif

namespace ntupdate {
QString Release::filename() const {
    return "NetTracer-" + version + "-Setup-x64.exe";
}
QByteArray releaseKey() {
    return QByteArray::fromHex(NETTRACER_TRUST_ANCHOR);
}
QUrl location(QString filename) {
    // All paths come from the client. Never use a URL supplied by the feed.
    return QUrl("https://entingof.space/nettracer-updates/windows-x64/" + filename);
}
bool validVersion(const QString& v) {
    static const QRegularExpression syntax(R"(\A(?:0|[1-9][0-9]{0,3})(?:\.(?:0|[1-9][0-9]{0,3})){2}\z)");
    return syntax.match(v).hasMatch();
}
int compare(const QString& a, const QString& b) {
    return QVersionNumber::compare(QVersionNumber::fromString(a), QVersionNumber::fromString(b));
}

static QByteArray unbase(const QJsonValue& value) {
    if (!value.isString()) return {};
    auto bytes = value.toString().toLatin1();
    auto result = QByteArray::fromBase64(bytes, QByteArray::AbortOnBase64DecodingErrors);
    return result.toBase64() == bytes ? result : QByteArray();
}

static bool package(const QJsonValue& raw, Package& out) {
    auto obj = raw.toObject();
    auto hash = obj["sha256"].toString().toLatin1();
    out.size = obj["size"].toInteger(-1);
    out.sha256 = QByteArray::fromHex(hash);
    return obj.size() == 2 && out.size > 0 && out.size <= maxFile &&
           hash.size() == 64 && out.sha256.toHex() == hash;
}

Invalid decode(const QByteArray& bytes, const QByteArray& publicKey, qint64 now, Release& result) {
    result = {};
    if (bytes.isEmpty() || bytes.size() > maxFeed) return Invalid::Malformed;
    const auto env = QJsonDocument::fromJson(bytes).object();
    const auto raw = unbase(env["manifest"]);
    const auto sig = unbase(env["signature"]);
    if (env.size()!=2 || raw.isEmpty() || sig.size()!=64 || publicKey.size()!=32)
        return Invalid::Malformed;
#ifdef NETTRACER_WIREGUARD
    const auto msg = QByteArrayLiteral("NetTracer release v1\n") + raw;
    if (nt_verify_release(publicKey.constData(),sig.constData(),msg.constData(),size_t(msg.size()))!=1)
        return Invalid::Signature;
#else
    return Invalid::Signature;
#endif
    const auto doc = QJsonDocument::fromJson(raw);
    const auto data = doc.object();
    Release candidate;
    candidate.version = data["version"].toString();
    if (data.size()!=10 || data["schema"].toInteger()!=1 || data["product"].toString()!="NetTracer" ||
        data["channel"].toString()!="stable" || data["target"].toString()!="windows-x64" ||
        !validVersion(candidate.version) || !package(data["setup"],candidate.setup) ||
        !package(data["portable"],candidate.portable))
        return Invalid::Malformed;
    const auto changes = data["notes"].toArray();
    if (changes.size()<1 || changes.size()>5) return Invalid::Malformed;
    for (const auto& value: changes) {
        auto line = value.toString();
        if (line.isEmpty() || line.size()>180 || line.trimmed()!=line) return Invalid::Malformed;
        for (auto c: line)
            if (!c.isPrint() && !c.isSurrogate()) return Invalid::Malformed;
        candidate.notes.append(line);
    }
    candidate.issued = data["issued"].toInteger(-1);
    candidate.expires = data["expires"].toInteger(-1);
    if (candidate.issued<=0 || candidate.expires<=candidate.issued || candidate.expires-candidate.issued>validity)
        return Invalid::Malformed;
    if (candidate.issued>now+86400) return Invalid::Future;
    if (candidate.expires<=now) return Invalid::Stale;
    result = std::move(candidate);
    return Invalid::None;
}

Invalid monotonic(const Release& r, const QString& installed, const QString& highest,
                  const QByteArray& seenHash, qint64 lastIssued) {
    if (!validVersion(installed) || !validVersion(r.version)) return Invalid::Malformed;
    if (compare(r.version, installed) < 0) return Invalid::Rollback;
    if (validVersion(highest)) {
        const auto cmp = compare(r.version,highest);
        if (cmp<0 || (cmp==0 && ((!seenHash.isEmpty() && seenHash!=r.setup.sha256) || lastIssued>r.issued)))
            return Invalid::Rollback;
    }
    return Invalid::None;
}
}
