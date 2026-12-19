#pragma once
#include "native.h"
#include <QtGui/QImage>
namespace Foldera {
FOLDERA_API QImage readDdsImage(const QString& path,QSize* size=nullptr,bool dimensionsOnly=false);
}
