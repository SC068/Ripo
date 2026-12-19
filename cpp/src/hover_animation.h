#pragma once
#include "native.h"
#include <QtCore/QModelIndex>
#include <QtGui/QPixmap>
class QWidget;
namespace Foldera {
inline constexpr int HoverDuration=150;
FOLDERA_API void installHoverAnimations();
FOLDERA_API QPixmap opacityPixmap(const QPixmap& source,qreal opacity);
FOLDERA_API qreal itemHoverProgress(const QWidget* view,const QModelIndex& index);
}
