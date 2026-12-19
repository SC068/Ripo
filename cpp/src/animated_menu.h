#pragma once
#include "native.h"
#include <QtWidgets/QMenu>
#include <memory>
class QMenuBar;
namespace Foldera {
class FOLDERA_API AnimatedMenu final:public QMenu {
    struct State;
    std::unique_ptr<State> motion;
public:
    explicit AnimatedMenu(QWidget* parent=nullptr);
    AnimatedMenu(const QString& title,QWidget* parent=nullptr);
    ~AnimatedMenu() override;
    using QMenu::addMenu;
    QMenu* addMenu(const QString& title);
    QAction* execAt(QWidget* anchor);
    QAction* addControlAction(const QString& text,QWidget* control);
    QRect shortcutColumnRect(QAction* action) const;
private:
    int shortcutColumnWidth() const;
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
};
FOLDERA_API QMenu* addAnimatedMenu(QMenuBar* bar,const QString& title);
FOLDERA_API QMenu* addAnimatedSubmenu(QMenu& parent,const QString& title);
}
