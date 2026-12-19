#pragma once
#include "native.h"
#include <QtGui/QImage>
#include <QtCore/QJsonArray>
namespace Foldera {
FOLDERA_API QImage thumbnailImage(const QImage& image,int bound);
FOLDERA_API QJsonArray imagePalette(const QImage& image);
}
