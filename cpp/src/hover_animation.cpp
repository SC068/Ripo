#include "hover_animation.h"
#include <QtWidgets/QtWidgets>
#include <QtCore/QElapsedTimer>
#include <QtCore/QVariantAnimation>
#include <QtGui/QMouseEvent>
#include <QtGui/QHoverEvent>
#include <QtGui/QPainter>

namespace Foldera {
namespace {
// Capture only small native controls. Gallery and navigation rows animate their
// paint parameters directly, so a large library never copies its viewport.
class ControlFade final:public QGraphicsEffect {
    QVariantAnimation animation;
    QPixmap last,from;
    QPoint lastOffset,fromOffset;
    bool transitioning=false;
public:
    explicit ControlFade(QWidget* owner):QGraphicsEffect(owner) {
        animation.setDuration(HoverDuration);animation.setStartValue(0.0);animation.setEndValue(1.0);
        animation.setEasingCurve(QEasingCurve::InOutCubic);
        connect(&animation,&QVariantAnimation::valueChanged,this,[this] {update();});
        connect(&animation,&QVariantAnimation::finished,this,[this] {transitioning=false;from=QPixmap();update();});
    }
    void transition() {
        if(last.isNull()) return;
        animation.stop();from=last;fromOffset=lastOffset;transitioning=true;animation.start();
    }
    void reset() {animation.stop();transitioning=false;from=last=QPixmap();update();}
protected:
    void draw(QPainter* painter) override {
        QPoint offset;const auto target=sourcePixmap(Qt::LogicalCoordinates,&offset,NoPad);
        if(target.isNull()) return;
        if(!transitioning||from.size()!=target.size()||fromOffset!=offset||from.devicePixelRatio()!=target.devicePixelRatio()) {
            last=target;lastOffset=offset;painter->drawPixmap(offset,target);return;
        }
        QPixmap blended(target.size());blended.setDevicePixelRatio(target.devicePixelRatio());blended.fill(Qt::transparent);
        QPainter mix(&blended);const auto t=animation.currentValue().toReal();
        mix.setOpacity(1-t);mix.drawPixmap(0,0,from);
        mix.setCompositionMode(QPainter::CompositionMode_Plus);mix.setOpacity(1);mix.drawPixmap(0,0,opacityPixmap(target,t));mix.end();
        last=blended;lastOffset=offset;painter->drawPixmap(offset,blended);
    }
};
struct Level {qreal from=0,target=0; qint64 began=0;};
class ItemFade final:public QObject {
    QAbstractItemView* view;
    QPointer<QWidget> surface;
    QHash<QPersistentModelIndex,Level> levels;
    QPersistentModelIndex current;
    QElapsedTimer clock;
    QTimer timer;
    qreal value(const Level& level) const {
        const auto t=qBound(0.0,(clock.elapsed()-level.began)/qreal(HoverDuration),1.0);
        return level.from+(level.target-level.from)*QEasingCurve(QEasingCurve::InOutCubic).valueForProgress(t);
    }
public:
    explicit ItemFade(QAbstractItemView* owner):QObject(owner),view(owner),surface(owner->viewport()) {
        clock.start();timer.setInterval(16);view->setMouseTracking(true);view->viewport()->setMouseTracking(true);view->viewport()->installEventFilter(this);
        connect(&timer,&QTimer::timeout,this,[this] {
            bool running=false;
            for(auto it=levels.begin();it!=levels.end();) {
                if(!it.key().isValid()||(it.value().target==0&&clock.elapsed()-it.value().began>=HoverDuration)) it=levels.erase(it);
                else {running|=clock.elapsed()-it.value().began<HoverDuration;++it;}
            }
            if(surface) surface->update();if(!running) timer.stop();
        });
        connect(view->model(),&QAbstractItemModel::modelAboutToBeReset,this,[this] {clear();});
        connect(view->verticalScrollBar(),&QScrollBar::valueChanged,this,[this] {clear();});
        connect(view->horizontalScrollBar(),&QScrollBar::valueChanged,this,[this] {clear();});
    }
    qreal progress(const QModelIndex& index) const {const auto it=levels.constFind(index.siblingAtColumn(0));return it==levels.cend()?0:value(it.value());}
    void clear() {levels.clear();current=QPersistentModelIndex();timer.stop();if(surface) surface->update();}
protected:
    bool eventFilter(QObject*,QEvent* event) override {
        if(event->type()==QEvent::Hide) clear();
        if(event->type()==QEvent::MouseMove||event->type()==QEvent::Leave) {
            QPersistentModelIndex next;
            if(event->type()==QEvent::MouseMove) {
                view->setProperty("folderaMouseHover",true);
                const auto at=view->indexAt(static_cast<QMouseEvent*>(event)->position().toPoint());
                if(at.isValid()&&at.flags().testFlag(Qt::ItemIsEnabled)&&at.flags().testFlag(Qt::ItemIsSelectable)) next=at.siblingAtColumn(0);
            }
            if(next!=current) {
                const auto now=clock.elapsed();
                if(current.isValid()) {auto& old=levels[current];old={value(old),0,now};}
                current=next;
                if(next.isValid()) {auto& entered=levels[next];entered={value(entered),1,now};}
                timer.start();if(surface) surface->update();
            }
        }
        return false;
    }
};
ItemFade* tracker(const QWidget* widget) {
    return static_cast<ItemFade*>(widget?widget->property("folderaItemFade").value<QObject*>():nullptr);
}
class HoverFilter final:public QObject {
public:using QObject::QObject;
protected:
    bool eventFilter(QObject* object,QEvent* event) override {
        auto* widget=qobject_cast<QWidget*>(object);if(!widget) return false;
        if(event->type()==QEvent::Polish||event->type()==QEvent::Show) {
            if(auto* view=qobject_cast<QAbstractItemView*>(widget);view&&view->model()&&!tracker(view)) {
                auto* fade=new ItemFade(view);view->setProperty("folderaItemFade",QVariant::fromValue(static_cast<QObject*>(fade)));
                // Standard popup/list/table delegates get the same row fade.
                if(!view->inherits("Foldera::GalleryView")&&!view->inherits("Foldera::FolderTree")) {
                    auto* delegate=view->itemDelegate();
                    class FadeDelegate final:public QStyledItemDelegate {
                        QPointer<QAbstractItemDelegate> base;QAbstractItemView* view;
                    public:
                        FadeDelegate(QAbstractItemDelegate* original,QAbstractItemView* owner):QStyledItemDelegate(owner),base(original),view(owner) {
                            connect(original,&QAbstractItemDelegate::commitData,this,&QAbstractItemDelegate::commitData);
                            connect(original,&QAbstractItemDelegate::closeEditor,this,&QAbstractItemDelegate::closeEditor);
                            connect(original,&QAbstractItemDelegate::sizeHintChanged,this,&QAbstractItemDelegate::sizeHintChanged);
                        }
                        void paint(QPainter* p,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
                            if(!base) {QStyledItemDelegate::paint(p,option,index);return;}
                            const bool popupMouse=view->window()->windowType()==Qt::Popup&&view->property("folderaMouseHover").toBool();
                            auto normal=option;normal.state&=~QStyle::State_MouseOver;if(popupMouse) normal.state&=~QStyle::State_Selected;
                            base->paint(p,normal,index);const auto amount=itemHoverProgress(view,index);
                            if(amount>0&&(popupMouse||!option.state.testFlag(QStyle::State_Selected))) {auto hover=option;hover.state|=QStyle::State_MouseOver;if(popupMouse) hover.state|=QStyle::State_Selected;p->save();p->setOpacity(p->opacity()*amount);base->paint(p,hover,index);p->restore();}
                        }
                        QSize sizeHint(const QStyleOptionViewItem& o,const QModelIndex& i) const override {return base?base->sizeHint(o,i):QStyledItemDelegate::sizeHint(o,i);}
                        QWidget* createEditor(QWidget* p,const QStyleOptionViewItem& o,const QModelIndex& i) const override {return base?base->createEditor(p,o,i):QStyledItemDelegate::createEditor(p,o,i);}
                        void setEditorData(QWidget* e,const QModelIndex& i) const override {if(base) base->setEditorData(e,i);}
                        void setModelData(QWidget* e,QAbstractItemModel* m,const QModelIndex& i) const override {if(base) base->setModelData(e,m,i);}
                        void updateEditorGeometry(QWidget* e,const QStyleOptionViewItem& o,const QModelIndex& i) const override {if(base) base->updateEditorGeometry(e,o,i);}
                        bool editorEvent(QEvent* e,QAbstractItemModel* m,const QStyleOptionViewItem& o,const QModelIndex& i) override {return base&&base->editorEvent(e,m,o,i);}
                    };
                    if(delegate) view->setItemDelegate(new FadeDelegate(delegate,view));
                }
            }
            const bool control=qobject_cast<QAbstractButton*>(widget)||qobject_cast<QComboBox*>(widget)||qobject_cast<QAbstractSlider*>(widget)||qobject_cast<QAbstractSpinBox*>(widget)||qobject_cast<QLineEdit*>(widget)||qobject_cast<QMenuBar*>(widget)||qobject_cast<QSplitterHandle*>(widget)||qobject_cast<QHeaderView*>(widget);
            if(control) {widget->setAttribute(Qt::WA_Hover);widget->setMouseTracking(true);}
            if(control&&!widget->graphicsEffect()&&!qobject_cast<QAbstractSpinBox*>(widget->parentWidget())&&!qobject_cast<QComboBox*>(widget->parentWidget())) widget->setGraphicsEffect(new ControlFade(widget));
        }
        if(event->type()==QEvent::KeyPress) {widget->setProperty("folderaMouseHover",false);widget->update();}
        if(auto* header=qobject_cast<QHeaderView*>(widget->parentWidget());header&&header->viewport()==widget) widget=header;
        if(auto* fade=dynamic_cast<ControlFade*>(widget->graphicsEffect())) {
            if(event->type()==QEvent::Enter||event->type()==QEvent::Leave) fade->transition();
            if(event->type()==QEvent::MouseMove||event->type()==QEvent::HoverMove) {
                qulonglong key=0;
                const auto point=event->type()==QEvent::MouseMove?static_cast<QMouseEvent*>(event)->position().toPoint():static_cast<QHoverEvent*>(event)->position().toPoint();
                if(auto* menu=qobject_cast<QMenu*>(widget)) key=reinterpret_cast<quintptr>(menu->actionAt(point));
                else if(auto* bar=qobject_cast<QMenuBar*>(widget)) key=reinterpret_cast<quintptr>(bar->actionAt(point));
                else if(auto* header=qobject_cast<QHeaderView*>(widget)) key=header->logicalIndexAt(point)+1;
                else if(auto* slider=qobject_cast<QAbstractSlider*>(widget)) {
                    QStyleOptionSlider option;option.initFrom(slider);option.orientation=slider->orientation();option.minimum=slider->minimum();option.maximum=slider->maximum();option.sliderPosition=slider->sliderPosition();option.sliderValue=slider->value();option.singleStep=slider->singleStep();option.pageStep=slider->pageStep();
                    key=widget->style()->hitTestComplexControl(qobject_cast<QScrollBar*>(widget)?QStyle::CC_ScrollBar:QStyle::CC_Slider,&option,point,widget);
                }
                if(widget->property("folderaHoverPart").toULongLong()!=key) {widget->setProperty("folderaHoverPart",key);fade->transition();}
            }
            if(event->type()==QEvent::Hide||event->type()==QEvent::Resize||event->type()==QEvent::EnabledChange||event->type()==QEvent::MouseButtonPress) fade->reset();
        }
        return false;
    }
};
}
QPixmap opacityPixmap(const QPixmap& source,qreal opacity) {
    if(opacity>=1) return source;
    QPixmap result(source.size());result.setDevicePixelRatio(source.devicePixelRatio());result.fill(Qt::transparent);
    QPainter painter(&result);painter.setOpacity(qBound(0.0,opacity,1.0));painter.drawPixmap(0,0,source);return result;
}
void installHoverAnimations() {
    static auto* filter=new HoverFilter(qApp);
    static const bool installed=[] {qApp->installEventFilter(filter);return true;}();Q_UNUSED(installed);
}
qreal itemHoverProgress(const QWidget* view,const QModelIndex& index) {
    if(auto* fade=tracker(view)) return fade->progress(index);
    return 0;
}
}
