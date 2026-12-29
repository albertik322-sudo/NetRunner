#pragma once
#include "RadioModel.h"
#include <QVariantMap>

namespace room {
// A point response for the channel inspector and the interactive OFDM lesson.
QVariantMap channelResponse(const net::rf::Site& ap, const net::rf::Path& path);
} // namespace room
