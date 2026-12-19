#include "animated_menu.h"
#include "hover_animation.h"
#include "ui_theme.h"
#include <QtWidgets/QWidgetAction>
#include <QtWidgets/QMenuBar>
#include <QtWidgets/QStyleOptionMenuItem>
#include <QtWidgets/QStyle>
#include <QtWidgets/QApplication>
#include <QtGui/QPainter>
#include <QtGui/QMouseEvent>
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <QtCore/QPointer>
#include <QtCore/QEasingCurve>
namespace Foldera {
struct AnimatedMenu::State {
    struct Level {qreal from=0,target=0;qint64 began=0;};
    AnimatedMenu* menu;
    QHash<QAction*,Level> levels;
    QHash<QAction*,QPointer<QWidget>> controls;
    QPointer<QAction> current;
    QPointer<QWidget> anchor;
    QElapsedTimer clock;
    QTimer timer;
    explicit State(AnimatedMenu* owner):menu(owner) {
        clock.start();timer.setInterval(16);
        QObject::connect(&timer,&QTimer::timeout,menu,[this] {
            bool running=false;
            for(auto it=levels.begin();it!=levels.end();) {
                const bool done=clock.elapsed()-it.value().began>=HoverDuration;
                if(done&&it.value().target==0) it=levels.erase(it);
                else {running|=!done;++it;}
            }
            menu->update();if(!running) timer.stop();
        });
    }
    qreal value(const Level& level) const {
        const auto t=qBound(0.0,(clock.elapsed()-level.began)/qreal(HoverDuration),1.0);
        return level.from+(level.target-level.from)*QEasingCurve(QEasingCurve::InOutCubic).valueForProgress(t);
    }
    qreal opacity(QAction* action) const {const auto it=levels.constFind(action);return it==levels.cend()?0:value(it.value());}
    void target(QAction* action) {
        if(action&&(!action->isEnabled()||action->isSeparator())) action=nullptr;
        if(current==action) return;
        const auto now=clock.elapsed();
        if(current) {auto& old=levels[current];old={value(old),0,now};}
        current=action;
        if(action) {auto& next=levels[action];next={value(next),1,now};}
        menu->update();timer.start();
    }
    void reset() {timer.stop();levels.clear();current.clear();}
};
AnimatedMenu::AnimatedMenu(QWidget* parent):QMenu(parent),motion(std::make_unique<State>(this)) {
    setWindowFlags(windowFlags()|Qt::FramelessWindowHint|Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);setAutoFillBackground(false);setMouseTracking(true);
    connect(this,&QMenu::hovered,this,[this](QAction* action) {motion->target(action);});
    connect(this,&QMenu::aboutToShow,this,[this] {
        if(motion->controls.isEmpty()) return;
        setMinimumWidth(0);const auto natural=QMenu::sizeHint();
        QStyleOptionMenuItem option;initStyleOption(&option,actions().first());
        setMinimumWidth(natural.width()+shortcutColumnWidth()-option.reservedShortcutWidth);
    });
}
AnimatedMenu::AnimatedMenu(const QString& title,QWidget* parent):AnimatedMenu(parent) {setTitle(title);}
AnimatedMenu::~AnimatedMenu()=default;
QMenu* AnimatedMenu::addMenu(const QString& title) {return addAnimatedSubmenu(*this,title);}
QAction* AnimatedMenu::execAt(QWidget* anchor) {
    motion->anchor=anchor;
    qApp->installEventFilter(this);
    auto* result=exec(anchor?anchor->mapToGlobal(anchor->rect().bottomLeft()):QCursor::pos());
    qApp->removeEventFilter(this);
    motion->anchor.clear();
    return result;
}
QAction* AnimatedMenu::addControlAction(const QString& text,QWidget* control) {
    auto* action=new QWidgetAction(this);action->setText(text);
    auto* row=new QWidget;Theme::style(row,Theme::Role::Transparent);control->setParent(row);Theme::style(control,Theme::Role::Transparent);
    row->setMinimumSize(fontMetrics().horizontalAdvance(text)+Theme::metric("menu_item_left_padding")+Theme::metric("menu_item_right_padding"),control->sizeHint().height()+4);
    action->setDefaultWidget(row);motion->controls.insert(action,control);row->installEventFilter(this);addAction(action);return action;
}
int AnimatedMenu::shortcutColumnWidth() const {
    int width=0;
    for(auto* action:actions()) {QStyleOptionMenuItem option;initStyleOption(&option,action);width=qMax(width,option.reservedShortcutWidth);}
    for(auto control:motion->controls) if(control) width=qMax(width,control->sizeHint().width());
    return width;
}
QRect AnimatedMenu::shortcutColumnRect(QAction* action) const {
    auto rect=actionGeometry(action).adjusted(Theme::metric("menu_item_left_padding"),0,-Theme::metric("menu_item_right_padding"),0);
    rect.setLeft(rect.right()-shortcutColumnWidth());return QStyle::visualRect(layoutDirection(),actionGeometry(action),rect);
}
bool AnimatedMenu::eventFilter(QObject* watched,QEvent* event) {
    if(event->type()==QEvent::Resize||event->type()==QEvent::Show) {
        for(auto it=motion->controls.cbegin();it!=motion->controls.cend();++it) if(auto* control=it.value().data();control&&control->parentWidget()==watched) {
            const auto column=shortcutColumnRect(it.key());const auto size=control->sizeHint();
            control->setGeometry(column.x()-control->parentWidget()->x(),(column.height()-size.height())/2,size.width(),size.height());
        }
    }
    if(isVisible()&&motion->anchor&&event->type()==QEvent::MouseButtonPress) {
        auto* mouse=static_cast<QMouseEvent*>(event);
        if(mouse->button()==Qt::LeftButton&&motion->anchor->rect().contains(motion->anchor->mapFromGlobal(mouse->globalPosition().toPoint()))) {
            // Consume the closing press before QMenu can replay it onto its button.
            close();return true;
        }
    }
    return QMenu::eventFilter(watched,event);
}
QMenu* addAnimatedSubmenu(QMenu& parent,const QString& title) {
    auto* child=new AnimatedMenu(title,&parent);parent.QMenu::addMenu(child);return child;
}
QMenu* addAnimatedMenu(QMenuBar* bar,const QString& title) {
    auto* child=new AnimatedMenu(title,bar);bar->addMenu(child);return child;
}
void AnimatedMenu::paintEvent(QPaintEvent* event) {
    QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);painter.setClipRegion(event->region());
    QStyleOption panel;panel.initFrom(this);style()->drawPrimitive(QStyle::PE_PanelMenu,&panel,&painter,this);
    const int columnWidth=shortcutColumnWidth();
    for(auto* action:actions()) {
        if(!action->isVisible()) continue;
        QStyleOptionMenuItem normal;initStyleOption(&normal,action);normal.rect=actionGeometry(action);normal.reservedShortcutWidth=columnWidth;
        if(normal.rect.isEmpty()||!event->region().intersects(normal.rect)) continue;
        normal.state&=~QStyle::State_Selected;style()->drawControl(QStyle::CE_MenuItem,&normal,&painter,this);
        const auto amount=motion->opacity(action);
        if(amount>0&&action->isEnabled()&&!action->isSeparator()) {
            auto hovered=normal;hovered.state|=QStyle::State_Selected;
            painter.save();painter.setOpacity(amount);style()->drawControl(QStyle::CE_MenuItem,&hovered,&painter,this);painter.restore();
        }
    }
}
void AnimatedMenu::mouseMoveEvent(QMouseEvent* event) {
    QMenu::mouseMoveEvent(event);motion->target(actionAt(event->position().toPoint()));
}
void AnimatedMenu::leaveEvent(QEvent* event) {
    QMenu::leaveEvent(event);auto* active=activeAction();
    motion->target(active&&active->menu()&&active->menu()->isVisible()?active:nullptr);
}
void AnimatedMenu::hideEvent(QHideEvent* event) {motion->reset();QMenu::hideEvent(event);}
}
