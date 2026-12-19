#include "navigation_tree.h"
#include "drag_scroll.h"
#include "ui_theme.h"
#include "hover_animation.h"
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QHeaderView>
#include <QtCore/QMimeData>
#include <QtCore/QJsonDocument>
#include <QtGui/QPainter>
#include <QtGui/QMouseEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QDrag>
#include <QtGui/QDragEnterEvent>
namespace Foldera {
namespace {
constexpr auto foldersMime="application/x-foldera-folders";
constexpr auto assetsMime="application/x-foldera-assets";
class CountDelegate:public QStyledItemDelegate {
public:using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {auto padded=option;padded.rect.adjust(4,0,-14,0);QStyledItemDelegate::paint(painter,padded,index);}
};
QJsonObject itemData(QTreeWidgetItem* item) {return item?QJsonObject::fromVariantMap(item->data(0,Qt::UserRole).toMap()):QJsonObject();}
}
FolderTree::FolderTree(QWidget* parent):QTreeWidget(parent) {
    setProperty("folderTree",true);setMouseTracking(true);setHeaderHidden(true);setIndentation(15);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);setEditTriggers(NoEditTriggers);
}
void FolderTree::setFolderIcon(QTreeWidgetItem* item,const QString& color,const QString& glyph) {
    auto icon=Theme::folderIcon(glyph,color);
    const auto pixmap=icon.pixmap(QSize(20,20),2.0);
    icon.addPixmap(pixmap,QIcon::Selected);icon.addPixmap(pixmap,QIcon::Active);
    item->setIcon(0,icon);
}
NavigationTree::NavigationTree(QWidget* parent):FolderTree(parent) {setObjectName("navigationTree");setItemDelegateForColumn(1,new CountDelegate(this));setContextMenuPolicy(Qt::CustomContextMenu);setAcceptDrops(true);setDropIndicatorShown(true);setSelectionMode(ExtendedSelection);setDragEnabled(true);setDragDropMode(DragDrop);setEditTriggers(NoEditTriggers);setColumnCount(2);header()->setStretchLastSection(false);header()->setSectionResizeMode(0,QHeaderView::Stretch);header()->setSectionResizeMode(1,QHeaderView::Fixed);setColumnWidth(1,64);connect(model(),&QAbstractItemModel::modelAboutToBeReset,this,[this]{dropItem=nullptr;dropTarget={};});}
void NavigationTree::fitCountColumn() {ensurePolished();int width=64;std::function<void(QTreeWidgetItem*)> measure=[&](QTreeWidgetItem* parent){for(int i=0;i<parent->childCount();++i) {auto* item=parent->child(i);width=qMax(width,fontMetrics().horizontalAdvance(item->text(1))+30);measure(item);}};measure(invisibleRootItem());setColumnWidth(1,width);}
void FolderTree::drawRow(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const {
    const bool selected=selectionModel()->isRowSelected(index.row(),index.parent());
    const auto hover=itemHoverProgress(this,index);
    if(selected||hover>0) {auto color=QColor(Theme::color(selected?"selected":"hover"));if(!selected) color.setAlphaF(hover);painter->fillRect(QRect(0,option.rect.top(),viewport()->width(),option.rect.height()),color);}
    auto stable=option;stable.state&=~QStyle::State_MouseOver;QTreeWidget::drawRow(painter,stable,index);
}
QJsonObject NavigationTree::folderTarget(const QPoint& point,QTreeWidgetItem** anchor) const {
    auto* item=itemAt(point);
    // The space just below the last visible row is also an insertion target.
    if(!item) {auto* last=topLevelItem(topLevelItemCount()-1);while(last&&last->isExpanded()&&last->childCount()) last=last->child(last->childCount()-1);
        if(last&&point.y()>=visualItemRect(last).bottom()&&point.y()<=visualItemRect(last).bottom()+12) item=last;}
    auto data=itemData(item);if(data.isEmpty()||(data.value("type")!="folder"&&data.value("key")!="folders")) return {};
    if(data.value("type")=="folder") {
        const auto rect=visualItemRect(item);const auto margin=qMax(6,rect.height()/3);
        if(point.y()<rect.top()+margin) data["placement"]="before";
        else if(point.y()>rect.bottom()-margin) {
            if(item->isExpanded()&&item->childCount()) {item=item->child(0);data=itemData(item);data["placement"]="before";}
            else data["placement"]="after";
        }
    }
    if(anchor) *anchor=item;return data;
}
bool NavigationTree::acceptsFolderDrop(const QJsonArray& folders,const QJsonObject& target) const {
    if(folders.isEmpty()||target.isEmpty()) return false;
    const auto anchor=target.value("folder").toString();auto destination=anchor;
    if(!target.value("placement").toString().isEmpty()) destination=anchor.contains('/')?anchor.left(anchor.lastIndexOf('/')):QString();
    for(const auto& value:folders) {const auto folder=value.toObject();const auto path=folder.value("folder").toString();
        if(folder.value("type")!="folder"||path.isEmpty()) return false;
        if(target.contains("root_id")&&folder.value("root_id")!=target.value("root_id")) return false;
        if(destination==path||destination.startsWith(path+"/")) return false;
        if(!target.value("placement").toString().isEmpty()&&anchor==path) return false;
    }
    return true;
}
void NavigationTree::paintEvent(QPaintEvent* event) {
    QTreeWidget::paintEvent(event);if(!dropItem||dropTarget.isEmpty()) return;
    const auto itemRect=visualItemRect(dropItem);const auto placement=dropTarget.value("placement").toString();QPainter painter(viewport());
    if(placement.isEmpty()) Theme::paintDropTarget(painter,QRect(2,itemRect.top()+1,viewport()->width()-4,itemRect.height()-2));
    else {const auto y=qBound(2,placement=="before"?itemRect.top():itemRect.bottom()+1,viewport()->height()-2);Theme::paintInsertionIndicator(painter,QPointF(itemRect.left()+4,y),QPointF(viewport()->width()-8,y));}
}

void NavigationTree::mousePressEvent(QMouseEvent* event) {
    auto* item=itemAt(event->position().toPoint());if(event->button()==Qt::RightButton&&item&&item->isSelected()) {event->accept();return;}
    const auto type=itemData(item).value("type");QTreeWidget::mousePressEvent(event);
    if(type=="tag"||type=="folder") for(auto* selected:selectedItems()) if(itemData(selected).value("type")!=type) selected->setSelected(false);
}
void NavigationTree::keyPressEvent(QKeyEvent* event) {
    const auto before=currentIndex();
    QTreeWidget::keyPressEvent(event);
    const auto type=itemData(currentItem()).value("type");if(type=="tag"||type=="folder") for(auto* selected:selectedItems()) if(itemData(selected).value("type")!=type) selected->setSelected(false);
    if(event->modifiers()&(Qt::ControlModifier|Qt::ShiftModifier|Qt::AltModifier)) return;
    const auto key=event->key();
    if(currentIndex()!=before&&(key==Qt::Key_Up||key==Qt::Key_Down||key==Qt::Key_Home||key==Qt::Key_End||key==Qt::Key_PageUp||key==Qt::Key_PageDown)) {
        if(auto* item=currentItem();item&&item->flags().testFlag(Qt::ItemIsSelectable)) emit keyboardNavigationRequested(itemData(item),item->text(0));
    }
}
void NavigationTree::startDrag(Qt::DropActions) {QJsonArray folders;for(auto* item:selectedItems()) {auto data=itemData(item);if(data.value("type")=="folder") folders.append(data);}if(folders.isEmpty()) return;auto* mime=new QMimeData;mime->setData(foldersMime,QJsonDocument(folders).toJson(QJsonDocument::Compact));auto* drag=new QDrag(this);drag->setMimeData(mime);drag->setPixmap(Theme::icon("folder",{},32).pixmap(32,32));{DragScrollGuard scrolling(this,mime,Qt::MoveAction);drag->exec(Qt::MoveAction);}drag->deleteLater();}
void NavigationTree::dragEnterEvent(QDragEnterEvent* event) {const auto* mime=event->mimeData();if(mime->hasFormat(foldersMime)||mime->hasFormat(assetsMime)||mime->hasUrls()) event->acceptProposedAction();}
void NavigationTree::dragMoveEvent(QDragMoveEvent* event) {
    auto* item=itemAt(event->position().toPoint());const auto data=itemData(item);const auto* mime=event->mimeData();
    dropTarget={};dropItem=nullptr;
    if(mime->hasFormat(foldersMime)) {
        const auto target=folderTarget(event->position().toPoint(),&item);
        if(acceptsFolderDrop(QJsonDocument::fromJson(mime->data(foldersMime)).array(),target)) {dropTarget=target;dropItem=item;}
        if(dropItem) event->acceptProposedAction();else event->ignore();
    } else {
        if((mime->hasFormat(assetsMime)||mime->hasUrls())&&(data.value("type")=="folder"||data.value("key")=="folders")) {dropTarget=data;dropItem=item;}
        if(mime->hasFormat(assetsMime)&&(data.isEmpty()||(data.value("type")!="folder"&&data.value("type")!="tag"))) event->ignore();else event->acceptProposedAction();
    }
    viewport()->update();
}

void NavigationTree::dragLeaveEvent(QDragLeaveEvent* event) {dropItem=nullptr;dropTarget={};viewport()->update();QTreeWidget::dragLeaveEvent(event);}
void NavigationTree::dropEvent(QDropEvent* event) {
    const auto data=itemData(itemAt(event->position().toPoint()));dropItem=nullptr;dropTarget={};viewport()->update();const auto* mime=event->mimeData();
    if(mime->hasFormat(foldersMime)) {const auto folders=QJsonDocument::fromJson(mime->data(foldersMime)).array();const auto target=folderTarget(event->position().toPoint());
        if(!acceptsFolderDrop(folders,target)) {event->ignore();return;}emit foldersDropped(folders,target);event->acceptProposedAction();
    } else if(mime->hasFormat(assetsMime)&&(data.value("type")=="folder"||data.value("type")=="tag")) {emit assetsDropped(QJsonDocument::fromJson(mime->data(assetsMime)).array(),data);event->acceptProposedAction();
    } else if(mime->hasUrls()&&!mime->hasFormat(assetsMime)) {QStringList paths;for(const auto& url:mime->urls()) if(url.isLocalFile()) paths.append(url.toLocalFile());emit externalDropped(paths,data);event->acceptProposedAction();
    } else event->ignore();
}
}
