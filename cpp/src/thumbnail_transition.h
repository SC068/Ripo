#pragma once
#include <QtWidgets/QStyleOptionViewItem>
#include <QtGui/QPixmap>
#include <QtCore/QList>
namespace Foldera {
// Internal paint option; the public gallery ABI still accepts ordinary options.
struct ThumbnailStyleOption:QStyleOptionViewItem {
    static constexpr int TransitionType=QStyleOption::SO_CustomBase+42;
    QPixmap previous;
    qreal mix=1,appearance=1;
    qreal favoriteHover=0;
    bool favoritePressed=false;
    QList<qreal> previewAppearances;
    explicit ThumbnailStyleOption(const QStyleOptionViewItem& base):QStyleOptionViewItem(base) {type=TransitionType;}
};
}
