#pragma once
#include "native.h"
#include <QtGui/QImage>
namespace Foldera { FOLDERA_API QImage readAvifImage(const QString& path,QSize* dimensions=nullptr,bool dimensionsOnly=false); }
