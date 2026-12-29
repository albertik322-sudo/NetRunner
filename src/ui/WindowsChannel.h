#pragma once
#include <QJsonObject>
#include <atomic>
#include <memory>

namespace ntupdate {
using CancelFlag=std::shared_ptr<std::atomic_bool>;
// Matches the report receiver and its Apache request limit. This is separate
// from the smaller size limit on encrypted, deferred update drafts.
inline constexpr int maxReportBytes=192*1024;
// Fixed destinations only. No user URL, no ambient credentials, no redirects.
// An empty payload checks the signed catalog, a report only accepts an exact receipt.
QJsonObject windowsRequest(const QByteArray& payload, const CancelFlag& cancelled);
}
