#pragma once
#include "native.h"
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QPoint>
#include <QtCore/QMimeData>
#include <QtWidgets/QWidget>
namespace Foldera {
// Lives only for the native drag loop; no hook remains installed afterwards.
class FOLDERA_API DragScrollGuard final : public QObject {
    QPointer<QWidget> root;
    const QMimeData* mime;
    Qt::DropActions actions;
    void* hook=nullptr;
    DragScrollGuard* previous=nullptr;
    bool cancelled=false;
public:
    DragScrollGuard(QWidget* source,const QMimeData* data,Qt::DropActions supported);
    ~DragScrollGuard() override;
    void cancel();
    bool scrollAt(const QPoint& globalPosition,const QPoint& angleDelta,const QPoint& pixelDelta={});
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
};
}
