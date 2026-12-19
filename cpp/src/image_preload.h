#pragma once
#include "native.h"
#include <QtCore/QFuture>
#include <QtGui/QImage>
#include <optional>
namespace Foldera {
// GUI-thread API. Speculative decoding has one worker, no waiting queue.
FOLDERA_API void preloadImage(const QString &path);
FOLDERA_API std::optional<QFuture<QImage>> preloadedImage(const QString &path);
} // namespace Foldera
