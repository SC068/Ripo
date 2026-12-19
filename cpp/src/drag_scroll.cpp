#include "drag_scroll.h"
#include "asset_view.h"
#include "navigation_tree.h"
#include <QtWidgets/QApplication>
#include <QtWidgets/QScrollBar>
#include <QtGui/QWheelEvent>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDrag>
#include <QtGui/QMouseEvent>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace Foldera {
namespace {
thread_local DragScrollGuard* activeDrag=nullptr;
#ifdef Q_OS_WIN
LRESULT CALLBACK dragMouseHook(int code,WPARAM message,LPARAM parameter) {
    if(code==HC_ACTION&&activeDrag&&(message==WM_RBUTTONDOWN||message==WM_NCRBUTTONDOWN)) {
        activeDrag->cancel();return 1;
    }
    if(code==HC_ACTION&&activeDrag&&(message==WM_MOUSEWHEEL||message==WM_MOUSEHWHEEL)) {
        const auto* event=reinterpret_cast<MOUSEHOOKSTRUCTEX*>(parameter);const int delta=short(HIWORD(event->mouseData));
        const QPoint angle=message==WM_MOUSEWHEEL?QPoint(0,delta):QPoint(delta,0);
        if(activeDrag->scrollAt(QPoint(event->pt.x,event->pt.y),angle)) return 1;
    }
    return CallNextHookEx(nullptr,code,message,parameter);
}
#endif
}
DragScrollGuard::DragScrollGuard(QWidget* source,const QMimeData* data,Qt::DropActions supported):root(source->window()),mime(data),actions(supported) {
    previous=activeDrag;activeDrag=this;qApp->installEventFilter(this);
#ifdef Q_OS_WIN
    // OLE consumes mouse input before Qt sees it. Cancel on right press before
    // OLE can interpret the changed button state as a completed drop.
    hook=SetWindowsHookExW(WH_MOUSE,dragMouseHook,nullptr,GetCurrentThreadId());
#endif
}
DragScrollGuard::~DragScrollGuard() {
#ifdef Q_OS_WIN
    if(hook) UnhookWindowsHookEx(static_cast<HHOOK>(hook));
#endif
    qApp->removeEventFilter(this);activeDrag=previous;
}
void DragScrollGuard::cancel() {
    if(cancelled) return;
    cancelled=true;
    // Restore reorder previews and clear folder highlights immediately, including
    // when the native drag loop does not deliver another Qt drag-leave event.
    auto views=root?root->findChildren<QAbstractScrollArea*>():QList<QAbstractScrollArea*>{};
    if(auto* view=qobject_cast<QAbstractScrollArea*>(root.data())) views.prepend(view);
    for(auto* view:views) {
        if(!qobject_cast<GalleryView*>(view)&&!qobject_cast<NavigationTree*>(view)) continue;
        QDragLeaveEvent leave;QApplication::sendEvent(view->viewport(),&leave);
    }
    QDrag::cancel();
}
bool DragScrollGuard::scrollAt(const QPoint& globalPosition,const QPoint& angleDelta,const QPoint& pixelDelta) {
    if(cancelled||!root||!root->isVisible()) return false;
    auto* widget=QApplication::widgetAt(globalPosition);
    if(!widget) widget=root->childAt(root->mapFromGlobal(globalPosition));
    QAbstractScrollArea* target=nullptr;
    for(auto* current=widget;current;current=current->parentWidget()) {
        if(current->window()!=root) return false;
        if(qobject_cast<GalleryView*>(current)||qobject_cast<NavigationTree*>(current)) {target=static_cast<QAbstractScrollArea*>(current);break;}
    }
    if(!target) return false;
    const int delta=pixelDelta.y()?pixelDelta.y():angleDelta.y();if(!delta) return false;
    auto* bar=target->verticalScrollBar();
    int amount=pixelDelta.y()?delta:qRound(delta/120.0*qMax(1,bar->singleStep())*QApplication::wheelScrollLines());
    if(!pixelDelta.y()) if(auto* gallery=qobject_cast<GalleryView*>(target)) {
        auto index=gallery->indexAt(gallery->viewport()->rect().center());if(!index.isValid()) index=gallery->model()->index(0,0);
        const int height=index.isValid()?gallery->visualRect(index).height():64;amount=qRound(delta/120.0*qMax(1,height)*1.5);
    }
    bar->setValue(bar->value()-amount);
    if(mime) {
        const auto position=target->viewport()->mapFromGlobal(globalPosition);
        QDragMoveEvent move(position,actions,mime,Qt::LeftButton,QApplication::keyboardModifiers());
        QApplication::sendEvent(target->viewport(),&move);
    }
    target->viewport()->update();return true;
}
bool DragScrollGuard::eventFilter(QObject*,QEvent* event) {
    if(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick) {
        if(static_cast<QMouseEvent*>(event)->button()==Qt::RightButton) {cancel();event->accept();return true;}
    }
    if(cancelled&&(event->type()==QEvent::ContextMenu||event->type()==QEvent::MouseButtonRelease)) {
        event->accept();return true;
    }
    if(event->type()==QEvent::Drop||event->type()==QEvent::DragEnter||event->type()==QEvent::DragMove) {
        auto* drop=static_cast<QDropEvent*>(event);
        if(drop->mimeData()==mime&&(cancelled||drop->buttons().testFlag(Qt::RightButton))) {
            cancel();drop->ignore();return true;
        }
    }
    if(event->type()!=QEvent::Wheel) return false;
    auto* wheel=static_cast<QWheelEvent*>(event);
    if(scrollAt(wheel->globalPosition().toPoint(),wheel->angleDelta(),wheel->pixelDelta())) {wheel->accept();return true;}return false;
}
}
