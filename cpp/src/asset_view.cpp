#include "ui_language.h"
#include "asset_view.h"
#include "drag_scroll.h"
#include "thumbnail_transition.h"
#include "hover_animation.h"
#include "image_preload.h"
#include "ui_theme.h"
#include "media_metadata.h"
#include <QtWidgets/QtWidgets>
#include <QtCore/QJsonDocument>
#include <QtCore/QCryptographicHash>
#include <QtCore/QFutureWatcher>
#include <QtCore/QSaveFile>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGui/QDrag>
#include <QtGui/QImageReader>
#include <QtGui/QMouseEvent>
#include <QtGui/QWheelEvent>
#include <QtGui/QPainter>

namespace Foldera {
namespace {constexpr auto assetMime="application/x-foldera-assets";constexpr auto folderMime="application/x-foldera-folders";}
class GalleryRecords final:public QAbstractListModel {
    Rows& rows;Catalog& catalog;
public:
    GalleryRecords(Rows& value,Catalog& source,QObject* parent):QAbstractListModel(parent),rows(value),catalog(source) {}
    int rowCount(const QModelIndex& parent={}) const override {return parent.isValid()?0:rows.size();}
    QVariant data(const QModelIndex& index,int role) const override {
        if(!index.isValid()||index.row()<0||index.row()>=rows.size()) return {};
        const auto& row=rows[index.row()];
        if(role==AssetRole) return row.toVariantMap();
        if(role==Qt::DisplayRole) return row.value("name").toString();
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex& index) const override {return index.isValid()?Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsDragEnabled|Qt::ItemIsDropEnabled:Qt::ItemIsDropEnabled;}
    bool replace(Rows value) {
        bool same=rows.size()==value.size();
        for(int i=0;same&&i<rows.size();++i) for(const auto* key:{"id","width","height","is_folder"}) if(rows[i].value(key)!=value[i].value(key)) {same=false;break;}
        if(same) {
            int first=-1,last=-1;for(int i=0;i<rows.size();++i) if(rows[i]!=value[i]) {if(first<0) first=i;last=i;}
            rows=std::move(value);if(first>=0) emit dataChanged(index(first,0),index(last,0));return false;
        }
        auto identity=[](const QJsonObject& a,const QJsonObject& b){return a.value("id")==b.value("id")&&a.value("is_folder")==b.value("is_folder");};
        int prefix=0;while(prefix<rows.size()&&prefix<value.size()&&identity(rows[prefix],value[prefix]))++prefix;
        int suffix=0;while(suffix<rows.size()-prefix&&suffix<value.size()-prefix&&identity(rows[rows.size()-1-suffix],value[value.size()-1-suffix]))++suffix;
        const int removed=rows.size()-prefix-suffix,inserted=value.size()-prefix-suffix;
        QList<int> changed;
        for(int i=0;i<prefix;++i)if(rows[i]!=value[i])changed.append(i);
        for(int i=0;i<suffix;++i)if(rows[rows.size()-suffix+i]!=value[value.size()-suffix+i])changed.append(value.size()-suffix+i);
        const bool reset=removed&&inserted;
        if(!removed&&inserted) {beginInsertRows({},prefix,prefix+inserted-1);rows=std::move(value);endInsertRows();}
        else if(removed&&!inserted) {beginRemoveRows({},prefix,prefix+removed-1);rows=std::move(value);endRemoveRows();}
        else {beginResetModel();rows=std::move(value);endResetModel();}
        if(!reset)for(int i:changed)emit dataChanged(index(i,0),index(i,0));return true;
    }
    void changed(int row) {emit dataChanged(index(row,0),index(row,0));}
    QStringList mimeTypes() const override {return {assetMime,folderMime,"text/uri-list"};}
    QMimeData* mimeData(const QModelIndexList& indices) const override {
        auto* mime=new QMimeData;QJsonArray ids,folders;QList<QUrl> urls;QSet<int> seen;
        for(const auto& index:indices) {
            if(!index.isValid()||seen.contains(index.row())) continue;seen.insert(index.row());
            auto row=rows[index.row()];
            if(row.value("is_folder").toBool()) {folders.append(row);continue;}
            ids.append(row.value("id"));
        }
        if(!folders.isEmpty()&&ids.isEmpty()) mime->setData(folderMime,QJsonDocument(folders).toJson(QJsonDocument::Compact));
        else if(folders.isEmpty()) {
            mime->setData(assetMime,QJsonDocument(ids).toJson(QJsonDocument::Compact));
            // Dragging a large selection only needs paths, never full annotations.
            for(const auto& row:catalog.query("SELECT a.id,a.storage_path,a.rel_path,r.path root_path FROM assets a JOIN roots r ON r.id=a.root_id WHERE a.id IN (SELECT value FROM json_each(?))",{QString::fromUtf8(QJsonDocument(ids).toJson(QJsonDocument::Compact))})) urls.append(QUrl::fromLocalFile(catalog.pathFor(row)));
            mime->setUrls(urls);
        }
        return mime;
    }
};
class GalleryDelegate final:public QStyledItemDelegate {
    GalleryView& view;
public:
    explicit GalleryDelegate(GalleryView& owner):QStyledItemDelegate(&owner),view(owner) {}
    QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex& index) const override {return index.row()>=0&&index.row()<view.sizes.size()?view.sizes[index.row()]:QSize(view.cardWidth,int(view.cardWidth*.75)+Theme::metric("gallery_caption_height"));}
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {view.paintCard(painter,option,index);}
};
GalleryView::GalleryView(Catalog& value,QWidget* parent):QListView(parent),records(nullptr),gallery(foldera_gallery_create()),catalog(value) {
    records=new GalleryRecords(rows,catalog,this);setModel(records);setItemDelegate(new GalleryDelegate(*this));setViewMode(IconMode);setResizeMode(Adjust);setMovement(Static);setSelectionMode(ExtendedSelection);setSelectionRectVisible(true);setUniformItemSizes(false);setSpacing(0);setMouseTracking(true);setDragEnabled(true);setAcceptDrops(true);setDropIndicatorShown(true);setDragDropMode(DragDrop);setEditTriggers(NoEditTriggers);setVerticalScrollMode(ScrollPerPixel);setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);setContextMenuPolicy(Qt::CustomContextMenu);Theme::style(this,Theme::Role::Gallery);pool.setMaxThreadCount(2);pumpTimer.setSingleShot(true);connect(&pumpTimer,&QTimer::timeout,this,[this]{pump();});
    connect(selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex& current) {
        if(!restoringSelection&&!extendingSelection) selectionAnchor=current.isValid()&&current.row()<rows.size()?cardKey(rows[current.row()]):QString();
    });
    thumbnailClock.start();thumbnailTimer.setInterval(16);
    connect(&thumbnailTimer,&QTimer::timeout,this,[this] {
        for(auto it=thumbnailMotions.begin();it!=thumbnailMotions.end();) {
            if(!cache.contains(it.key())||(thumbnailProgress(it.value().changed)>=1&&thumbnailProgress(it.value().appeared)>=1)) it=thumbnailMotions.erase(it);
            else ++it;
        }
        viewport()->update();if(thumbnailMotions.isEmpty()) thumbnailTimer.stop();
    });
    reorderClock.start();reorderTimer.setInterval(16);
    connect(&reorderTimer,&QTimer::timeout,this,[this] {
        const bool departing=!departingCards.isEmpty();
        departingCards.removeIf([this](const DepartingCard& card){return thumbnailClock.elapsed()-card.began>=RemovalDuration;});
        const auto elapsed=reorderClock.elapsed();
        for(auto it=cardMotions.begin();it!=cardMotions.end();) {
            if(elapsed>=it->delay+it->duration) it=cardMotions.erase(it);else ++it;
        }
        if(!isAnimatingRows()) {reorderTimer.stop();motionImages.clear();}
        viewport()->update();
        if(departing&&departingCards.isEmpty()&&rows.isEmpty()&&!loadingLayout) emit layoutReady();
    });
    edgeScrollTimer.setInterval(16);connect(&edgeScrollTimer,&QTimer::timeout,this,[this] {
        if(!reorderPreview) {edgeScrollTimer.stop();return;}
        const int edge=56,y=dragPointer.y(),h=viewport()->height();int delta=y<edge?-qMax(2,(edge-y)/3):y>h-edge?qMax(2,(y-h+edge)/3):0;
        if(delta) {verticalScrollBar()->setValue(verticalScrollBar()->value()+delta);previewReorder(dragPointer);}
    });
    connect(&reader,&GalleryReader::finished,this,[this](int generation,const Rows& loaded,const QString& error) {
        if(generation!=layoutGeneration)return;
        const auto request=activeLayout;loadingLayout=false;loadError=error;
        if(error.isEmpty()) {
            auto result=loaded;
            if(request.foldersOnly) {
                ++pageGeneration;loadingPages.clear();
                QSet<QString> selected;for(const auto& index:selectionModel()->selectedIndexes())selected.insert(cardKey(rows[index.row()]));
                for(const auto& row:rows)if(!row.value("is_folder").toBool())result.append(row);
                applyRows(std::move(result),selected);verticalScrollBar()->setValue(request.scroll);
            } else applyRefreshedRows(std::move(result),request.scroll,request.samePage);
        } else emit loadFailed(error);
        emit layoutReady();
        if(error.isEmpty()&&foldersDirty&&!loadingLayout)refreshFolders();
    });
    favoriteHoverMotion.setDuration(HoverDuration);favoriteHoverMotion.setStartValue(0.0);favoriteHoverMotion.setEndValue(1.0);favoriteHoverMotion.setEasingCurve(QEasingCurve::InOutCubic);
    connect(&favoriteHoverMotion,&QVariantAnimation::valueChanged,this,[this](const QVariant& value) {
        const auto amount=value.toReal();favoriteHoverLevels.clear();
        for(auto it=favoriteHoverFrom.cbegin();it!=favoriteHoverFrom.cend();++it) if(it.value()*(1-amount)>0) favoriteHoverLevels.insert(it.key(),it.value()*(1-amount));
        if(favoriteHoverId) favoriteHoverLevels.insert(favoriteHoverId,favoriteHoverFrom.value(favoriteHoverId)+(1-favoriteHoverFrom.value(favoriteHoverId))*amount);
        const auto [first,end]=nearbyRowRange();for(int i=first;i<end;++i) if(favoriteHoverFrom.contains(rows[i].value("id").toInteger())||rows[i].value("id").toInteger()==favoriteHoverId) {motionImages.remove(cardKey(rows[i]));viewport()->update(Theme::galleryFavoriteRect(visualRect(model()->index(i,0)),pureMode).adjusted(-1,-1,1,1));}
    });
    connect(verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{clearFavoriteInteraction();});
    connect(horizontalScrollBar(),&QScrollBar::valueChanged,this,[this]{clearFavoriteInteraction();});
    hoverTimer.setSingleShot(true);
    hoverTimer.setInterval(180);
    connect(&hoverTimer,&QTimer::timeout,this,[this] {
        if(!isVisible() || !hoverIndex.isValid() || QApplication::mouseButtons()!=Qt::NoButton) return;
        if(!active.isEmpty() || !pending.isEmpty()) {hoverTimer.start();return;}
        const auto row=QJsonObject::fromVariantMap(hoverIndex.data(AssetRole).toMap());
        if(!row.value("is_folder").toBool() && !row.value("missing").toBool() &&
           row.value("kind").toString()=="image") preloadImage(catalog.pathFor(row));
    });
}
void GalleryView::changeEvent(QEvent* event) {QListView::changeEvent(event);if(event->type()==QEvent::EnabledChange&&!isEnabled()) clearFavoriteInteraction();if(event->type()==QEvent::StyleChange||event->type()==QEvent::PaletteChange||event->type()==QEvent::FontChange) {configure();if(event->type()!=QEvent::PaletteChange) doItemsLayout();viewport()->update();}}
void GalleryView::cancelHover() {hoverTimer.stop();hoverIndex=QModelIndex();}
QModelIndex GalleryView::favoriteAt(const QPoint& point) const {
    const auto index=indexAt(point);if(!isEnabled()||!index.isValid()||rows[index.row()].value("is_folder").toBool()) return {};
    return Theme::galleryFavoriteRect(visualRect(index),pureMode).contains(point)?index:QModelIndex();
}
void GalleryView::setFavoriteHover(const QModelIndex& index) {
    const auto id=index.isValid()?rows[index.row()].value("id").toInteger():0;
    viewport()->setProperty("uiHoverHint",id?(rows[index.row()].value("favorite").toInt()?Foldera::I18n::text("ui.dca60869e7d2"):Foldera::I18n::text("ui.60a53514eb92")):QString());
    if(id) viewport()->setCursor(Qt::PointingHandCursor);else {viewport()->unsetCursor();QToolTip::hideText();}
    if(id==favoriteHoverId) return;
    favoriteHoverMotion.stop();favoriteHoverFrom=favoriteHoverLevels;favoriteHoverId=id;favoriteHoverMotion.start();
}
void GalleryView::clearFavoriteInteraction() {
    favoriteHoverMotion.stop();favoriteHoverId=0;favoritePressId=0;favoriteHoverLevels.clear();favoriteHoverFrom.clear();viewport()->unsetCursor();viewport()->setProperty("uiHoverHint",QString());QToolTip::hideText();motionImages.clear();viewport()->update();
}
void GalleryView::overlayFavorites(Rows& value) const {
    for(auto& row:value) {const auto it=pendingFavorites.constFind(row.value("id").toInteger());if(it==pendingFavorites.cend()||it->value("root_id")!=row.value("root_id")) continue;if(row.contains("uid")&&row.value("uid")!=it->value("uid")) continue;row["favorite"]=it->value("favorite");}
}
void GalleryView::applyFavorites(qint64 root,const QJsonArray& states) {
    QHash<qint64,QJsonObject> changes;
    for(const auto& value:states) {auto row=value.toObject();const auto id=row.value("id").toInteger();row["root_id"]=root;changes.insert(id,row);if(row.value("pending").toBool()) pendingFavorites.insert(id,row);else {const auto it=pendingFavorites.constFind(id);if(it!=pendingFavorites.cend()&&it->value("root_id")==root&&it->value("uid")==row.value("uid")) pendingFavorites.remove(id);}}
    if(currentFilters.value("root_id").toInteger()!=root) return;
    const bool reload=loadingLayout;++pageGeneration;loadingPages.clear();loadingLayout=false;lastScroll=-1;
    for(int i=0;i<rows.size();++i) {
        const auto it=changes.constFind(rows[i].value("id").toInteger());if(it==changes.cend()||rows[i].value("is_folder").toBool()) continue;
        if(rows[i].contains("uid")&&rows[i].value("uid")!=it->value("uid")) continue;
        rows[i]["favorite"]=it->value("favorite");motionImages.remove(cardKey(rows[i]));static_cast<GalleryRecords*>(records)->changed(i);viewport()->update(Theme::galleryFavoriteRect(visualRect(model()->index(i,0)),pureMode));
    }
    if(currentFilters.value("view")=="favorites") {auto remaining=rows;remaining.removeIf([&changes](const QJsonObject& row){const auto it=changes.constFind(row.value("id").toInteger());return it!=changes.cend()&&!it->value("favorite").toInt();});if(remaining.size()!=rows.size()) applyRefreshedRows(std::move(remaining),verticalScrollBar()->value(),true);}
    if(favoriteHoverId) for(int i=0;i<rows.size();++i) if(rows[i].value("id").toInteger()==favoriteHoverId) {setFavoriteHover(model()->index(i,0));break;}
    if(reload) load(currentFilters);
}
bool GalleryView::viewportEvent(QEvent* event) {if(event->type()==QEvent::ToolTip) {QToolTip::hideText();return true;}if(event->type()==QEvent::Leave) {cancelHover();setFavoriteHover({});}if(event->type()==QEvent::UngrabMouse) clearFavoriteInteraction();return QListView::viewportEvent(event);}
void GalleryView::hideEvent(QHideEvent* event) {clearFavoriteInteraction();cancelReorder();cancelHover();++aiEpoch;aiBadges.clear();configure();QListView::hideEvent(event);}
GalleryView::~GalleryView() {orderWriter.disconnect();orderWriter.waitForFinished();reader.cancel();pageWatcher.disconnect();pageWatcher.waitForFinished();pool.clear();pool.waitForDone();foldera_gallery_destroy(gallery);}
void GalleryView::configure() {motionImages.clear();viewport()->setAcceptDrops(true);QJsonArray badges;for(auto id:aiBadges) badges.append(id);foldera_gallery_bind_rows(gallery,&rows);const QJsonObject config{{"ai_badges",badges},{"pure_mode",pureMode},{"colors",Theme::colors()},{"paths",Theme::data().value("paths")}};const auto encoded=QJsonDocument(config).toJson(QJsonDocument::Compact);foldera_gallery_configure(gallery,encoded.constData());}
void GalleryView::applyAiResult(qint64 id,double score) {
    for(int i=0;i<rows.size();++i) if(rows[i].value("id").toInteger()==id) {
        aiBadges.insert(id);configure();rows[i]=catalog.asset(id);static_cast<GalleryRecords*>(records)->changed(i);const auto index=model()->index(i,0);
        selectionModel()->select(index,score>.6?QItemSelectionModel::Select:QItemSelectionModel::Deselect);viewport()->update(visualRect(index));break;
    }
}
void GalleryView::startLayout(const QJsonObject& filters,int scroll,bool samePage,bool foldersOnly) {
    loadingLayout=true;loadError.clear();
    activeLayout={filters,++layoutGeneration,scroll,samePage,foldersOnly};
    viewport()->update();
    reader.start(layoutGeneration,{{"directory",catalog.dataDirectory},{"filters",filters},{"color",Theme::color("muted")},{"folders_only",foldersOnly}});
}
void GalleryView::load(const QJsonObject& filters) {
    failedLevels.clear();foldersDirty=false;
    if(orderPending) {deferredFilters=filters;return;}
    const bool samePage=filters==currentFilters;
    if(!samePage) reloadScroll=0;
    else if(!loadingLayout) reloadScroll=verticalScrollBar()->value();
    const int scroll=reloadScroll;
    cancelReorder();clearFavoriteInteraction();currentFilters=filters;
    if(!samePage) {cardMotions.clear();departingCards.clear();motionImages.clear();reorderTimer.stop();}
    if(aiPage!=filters) {++aiEpoch;aiBadges.clear();aiPage=filters;}
    cancelHover();if(!samePage) {thumbnailTimer.stop();thumbnailMotions.clear();presentedThumbnails.clear();}
    ++pageGeneration;loadingPages.clear();
    if(!samePage) {static_cast<GalleryRecords*>(records)->replace({});configure();lastScroll=-1;doItemsLayout();}
    startLayout(filters,scroll,samePage);
}
void GalleryView::updateMetadata(qint64 root,const QJsonArray& ids) {
    if(currentFilters.value("root_id").toInteger()!=root)return;
    if(loadingLayout) {load(currentFilters);return;}
    QSet<qint64> wanted;for(const auto& id:ids)wanted.insert(id.toInteger());QJsonArray visible;
    for(const auto& row:rows)if(!row.value("is_folder").toBool()&&wanted.contains(row.value("id").toInteger()))visible.append(row.value("id"));
    if(visible.isEmpty())return;
    ++pageGeneration;loadingPages.clear();
    QHash<qint64,QJsonObject> updated;
    auto loaded=catalog.assets({{"root_id",root},{"ids",visible},{"view",currentFilters.value("view")}});overlayFavorites(loaded);
    for(const auto& row:loaded)updated.insert(row.value("id").toInteger(),row);
    for(int i=0;i<rows.size();++i)if(!rows[i].value("is_folder").toBool()&&updated.contains(rows[i].value("id").toInteger())) {
        const auto row=updated.value(rows[i].value("id").toInteger());
        if(!rows[i].value("_basic").toBool()&&row.value("instance_id")!=rows[i].value("instance_id"))continue;
        rows[i]=row;motionImages.remove(cardKey(row));static_cast<GalleryRecords*>(records)->changed(i);viewport()->update(visualRect(model()->index(i,0)));
    }
}
void GalleryView::refreshFolders() {
    if(loadingLayout||orderPending) {foldersDirty=true;return;}
    foldersDirty=false;
    if(!currentFilters.value("direct_children").toBool()||currentFilters.value("hide_subfolders").toBool()||!currentFilters.value("query").toString().trimmed().isEmpty())return;
    startLayout(currentFilters,verticalScrollBar()->value(),true,true);
}
void GalleryView::updateFolderAppearance(qint64 root,const QStringList& paths,const QString& field,const QString& value) {
    if(currentFilters.value("root_id").toInteger()!=root)return;
    for(int i=0;i<rows.size();++i)if(rows[i].value("is_folder").toBool()&&!rows[i].contains("trash_group")&&paths.contains(rows[i].value("folder").toString())) {
        rows[i][field]=field=="color"&&value.isEmpty()?Theme::color("muted"):value;
        motionImages.remove(cardKey(rows[i]));static_cast<GalleryRecords*>(records)->changed(i);viewport()->update(visualRect(model()->index(i,0)));
    }
    if(loadingLayout)foldersDirty=true;
}
void GalleryView::applyRows(Rows value,const QSet<QString>& selected) {
    const auto current=currentIndex();const auto currentKey=current.isValid()&&current.row()<rows.size()?cardKey(rows[current.row()]):QString();
    QSet<QString> previousSelection;for(const auto& index:selectionModel()->selectedIndexes()) previousSelection.insert(cardKey(rows[index.row()]));
    if(value==rows&&previousSelection==selected)return;
    QScopedValueRollback<bool> restoring(restoringSelection,true);
    const bool geometryChanged=static_cast<GalleryRecords*>(records)->replace(std::move(value));configure();lastScroll=-1;if(geometryChanged) doItemsLayout();
    if(geometryChanged||previousSelection!=selected) {
        QItemSelection selection;QModelIndex focus,anchor;
        for(int i=0;i<rows.size();++i) {
            const auto key=cardKey(rows[i]);const auto index=records->index(i,0);
            if(selected.contains(key)) selection.select(index,index);
            if(key==currentKey) focus=index;
            if(key==selectionAnchor) anchor=index;
        }
        if(geometryChanged) {
            if(!focus.isValid()&&!selection.isEmpty()) focus=selection.first().topLeft();
            if(!anchor.isValid()) anchor=focus;
            selectionModel()->setCurrentIndex(focus,QItemSelectionModel::NoUpdate);
            selectionAnchor=anchor.isValid()?cardKey(rows[anchor.row()]):QString();
        }
        selectionModel()->select(selection,QItemSelectionModel::ClearAndSelect);
    }
    viewport()->update();
}
QItemSelectionModel::SelectionFlags GalleryView::selectionCommand(const QModelIndex& index,const QEvent* event) const {
    return restoringSelection||extendingSelection?QItemSelectionModel::NoUpdate:QListView::selectionCommand(index,event);
}
void GalleryView::selectRangeTo(const QModelIndex& index,bool additive) {
    if(!index.isValid()) return;
    int anchor=index.row();
    for(int i=0;i<rows.size();++i) if(cardKey(rows[i])==selectionAnchor) {anchor=i;break;}
    if(selectionAnchor.isEmpty()) selectionAnchor=cardKey(rows[index.row()]);
    const QItemSelection selection(model()->index(qMin(anchor,index.row()),0),model()->index(qMax(anchor,index.row()),0));
    selectionModel()->select(selection,additive?QItemSelectionModel::Select:QItemSelectionModel::ClearAndSelect);
}

void GalleryView::setPureMode(bool pure) {if(pureMode==pure)return;lastScroll=-1;pureMode=pure;configure();doItemsLayout();viewport()->update();}
void GalleryView::setCardWidth(int width) {if(cardWidth==width)return;cardWidth=width;lastScroll=-1;doItemsLayout();viewport()->update();}
void GalleryView::prepareLayout() {QList<int> storage(rows.size()*2);if(!rows.isEmpty()) foldera_gallery_layout(gallery,qMax(1,viewport()->width()-frameWidth()),cardWidth,pureMode,storage.data(),int(storage.size()));sizes.clear();for(int i=0;i<rows.size();++i) sizes.append(QSize(storage[i*2],storage[i*2+1]));}
void GalleryView::doItemsLayout() {motionImages.clear();pending.clear();requested.clear();lastScroll=-1;prepareLayout();QListView::doItemsLayout();}
void GalleryView::resizeEvent(QResizeEvent* event) {QListView::resizeEvent(event);doItemsLayout();}
void GalleryView::scrollContentsBy(int dx,int dy) {cancelHover();pending.clear();requested.clear();lastScroll=-1;QListView::scrollContentsBy(dx,dy);viewport()->update();}
Rows GalleryView::selectedRows(bool folders) const {Rows result;auto indexes=selectionModel()->selectedIndexes();std::sort(indexes.begin(),indexes.end(),[](const QModelIndex& a,const QModelIndex& b){return a.row()<b.row();});for(const auto& index:indexes) {auto row=QJsonObject::fromVariantMap(index.data(AssetRole).toMap());if(row.value("is_folder").toBool()==folders) {if(!folders&&(row.value("_basic").toBool()||row.value("_refresh_metadata").toBool())) row=catalog.asset(row.value("id").toInteger());result.append(row);}}return result;}
QRect GalleryView::titleRect(const QModelIndex& index) const {const auto r=visualRect(index);const bool folder=index.data(AssetRole).toMap().value("is_folder").toBool();const auto image=QRect(r.x()+6,r.y()+6,qMax(1,r.width()-12),qMax(1,r.height()-(pureMode&&!folder?12:62)));return pureMode&&!folder?QRect(image.x(),image.bottom()-22,image.width(),22):QRect(image.x(),image.bottom()+8,image.width(),20);}
int GalleryView::thumbnailExtent(const QJsonObject& row,const QRect& rect) const {
    const QSize box=QSize(qMax(1,rect.width()-12),qMax(1,rect.height()-(pureMode?12:62)));
    const QSize source(row.value("width").toInt(),row.value("height").toInt());
    const auto fitted=!source.isEmpty()?source.scaled(box,Qt::KeepAspectRatio):box;
    int extent=qMax(1,qCeil(qMax(fitted.width(),fitted.height())*devicePixelRatioF()));
    if(!source.isEmpty()&&row.value("kind").toString()!="vector") extent=qMin(extent,qMax(source.width(),source.height()));
    return extent;
}
QString GalleryView::thumbnailName(const QJsonObject& row) const {if(row.value("_reorder_gap").toBool()) return {};const auto thumb=row.value("thumb").toString();if(!thumb.isEmpty()&&(row.value("kind")!="video"||thumb.startsWith("video-cover-v2-"))) return thumb;const auto kind=row.value("kind").toString();if(row.value("missing").toInt()||(kind!="image"&&kind!="design"&&kind!="vector"&&kind!="video")) return {};const auto key=QString::number(row.value("root_id").toInteger())+'/'+row.value("rel_path").toString()+'/'+QString::number(row.value("mtime_ns").toInteger())+'/'+QString::number(row.value("size").toInteger());return (kind=="video"?QString("video-cover-v2-"):QString())+QString::fromUtf8(QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256).toHex())+".webp";}
void GalleryView::requestThumbnail(const QJsonObject& row,const QString& name,int target) {
    if(row.value("_basic").toBool()||name.isEmpty()||active.contains(name)||requested.contains(name)) return;
    const int loaded=cache.contains(name)?loadedExtents.value(name):0;
    if(loaded>=target) return;
    int extent=target;
    for(const int level:{160,384,720,1440,2880}) if(level>loaded) {extent=qMin(target,level);break;}
    if(failedLevels.contains(name+":"+QString::number(extent))) return;
    auto item=row;item["thumbnail_name"]=name;item["source_path"]=catalog.pathFor(row);item["mip_extent"]=extent;
    pending.enqueue(item);requested.insert(name);if(!pumpTimer.isActive()) pumpTimer.start(0);
}
qreal GalleryView::thumbnailProgress(qint64 began) const {
    return QEasingCurve(QEasingCurve::InOutCubic).valueForProgress(qBound(0.0,(thumbnailClock.elapsed()-began)/qreal(HoverDuration),1.0));
}
qreal GalleryView::thumbnailAppearance(const QString& name) {
    if(name.isEmpty()||!cache.contains(name)) return 1;
    if(!presentedThumbnails.contains(name)) {
        presentedThumbnails.insert(name);const auto now=thumbnailClock.elapsed();
        thumbnailMotions.insert(name,ThumbnailMotion{QPixmap(),now,now});thumbnailTimer.start();
    }
    const auto it=thumbnailMotions.constFind(name);
    return it==thumbnailMotions.cend()?1:thumbnailProgress(it.value().appeared);
}
void GalleryView::transitionThumbnail(const QString& name) {
    if(!presentedThumbnails.contains(name)) return;
    const auto* current=cache.object(name);if(!current||current->isNull()) {presentedThumbnails.remove(name);thumbnailMotions.remove(name);return;}
    const auto now=thumbnailClock.elapsed();ThumbnailMotion next{*current,now,now-HoverDuration};
    const auto old=thumbnailMotions.constFind(name);
    if(old!=thumbnailMotions.cend()) {
        next.appeared=old.value().appeared;
        // A faster mip level can arrive during a fade. Start at the currently
        // visible blend, rather than jumping to the previous level's endpoint.
        if(!old.value().previous.isNull()&&thumbnailProgress(old.value().changed)<1) {
            QPixmap blend(current->size());blend.setDevicePixelRatio(current->devicePixelRatio());blend.fill(Qt::transparent);
            QPainter painter(&blend);painter.setRenderHint(QPainter::SmoothPixmapTransform);
            const auto mix=thumbnailProgress(old.value().changed);const QRectF area(QPointF(),current->deviceIndependentSize());
            painter.setOpacity(1-mix);painter.drawPixmap(area,old.value().previous,QRectF(old.value().previous.rect()));
            painter.setCompositionMode(QPainter::CompositionMode_Plus);painter.setOpacity(1);painter.drawPixmap(0,0,opacityPixmap(*current,mix));painter.end();next.previous=blend;
        }
    }
    thumbnailMotions.insert(name,next);thumbnailTimer.start();
}
void GalleryView::pump() {
    while(!pending.isEmpty()&&active.size()<2) {
        const auto row=pending.dequeue();const auto name=row.value("thumbnail_name").toString();requested.remove(name);
        const int extent=row.value("mip_extent").toInt();
        if((cache.contains(name)&&loadedExtents.value(name)>=extent)||active.contains(name)) continue;
        active.insert(name);const auto directory=catalog.dataDirectory;const auto destination=QDir(directory).filePath("thumbs/"+name);
        auto* watcher=new QFutureWatcher<QImage>(this);
        connect(watcher,&QFutureWatcher<QImage>::finished,this,[this,watcher,name,extent] {
            const auto image=watcher->result();watcher->deleteLater();active.remove(name);
            if(image.isNull()) failedLevels.insert(name+":"+QString::number(extent));
            else if(!cache.contains(name)||loadedExtents.value(name)<extent) {
                const auto cost=qMax<qint64>(1,(image.sizeInBytes()+1023)/1024);
                transitionThumbnail(name);
                cache.insert(name,new QPixmap(QPixmap::fromImage(image)),int(qMin<qint64>(cost,INT_MAX)));
                motionImages.clear();
                loadedExtents[name]=extent;emit thumbnailReady(name,extent,image.size());
            }
            lastScroll=-1;viewport()->update();pump();
        });
        watcher->setFuture(QtConcurrent::run(&pool,[destination,row,directory,name,extent] {
            if((!QFileInfo::exists(destination)||(row.value("kind")=="video"&&!QImageReader(destination).canRead()))&&!row.value("is_folder").toBool()) {
                const auto info=inspectMedia(row.value("source_path").toString(),destination,row.value("kind").toString(),false,!row.value("uid").toString().isEmpty());
                if(!info.value("thumb").toString().isEmpty()) {try {Catalog db(directory);const auto palette=info.value("palette").toArray();const QColor color(palette.isEmpty()?QString():palette.first().toString());db.execute("UPDATE assets SET width=?,height=?,palette=?,red=?,green=?,blue=?,thumb=? WHERE id=? AND mtime_ns=? AND size=?",{info.value("width"),info.value("height"),QString::fromUtf8(QJsonDocument(palette).toJson(QJsonDocument::Compact)),color.isValid()?color.red():-1,color.isValid()?color.green():-1,color.isValid()?color.blue():-1,name,row.value("id"),row.value("mtime_ns"),row.value("size")});db.commit();}catch(const std::exception&) {}}
            }
            // Only reusable pyramid levels go on disk; the exact display-sized final layer stays in RAM.
            const bool persistent=QList<int>{160,384,720,1440,2880}.contains(extent);
            const auto mip=destination+QString(".progressive2-%1.webp").arg(extent);
            QImage image;if(persistent) image.load(mip);
            if(image.isNull()) {
                QImageReader base(destination);const auto size=base.size();
                if(size.isValid()&&(qMax(size.width(),size.height())>=extent||row.value("is_folder").toBool()||row.value("kind")=="video")) {
                    if(qMax(size.width(),size.height())>extent) base.setScaledSize(size.scaled(extent,extent,Qt::KeepAspectRatio));
                    image=base.read();
                }
                if(image.isNull()&&!row.value("is_folder").toBool()&&row.value("kind")!="video") image=readThumbnailLayer(row.value("source_path").toString(),row.value("kind").toString(),extent);
                if(!image.isNull()&&(image.width()>extent||image.height()>extent)) image=image.scaled(extent,extent,Qt::KeepAspectRatio,Qt::SmoothTransformation);
                if(persistent&&!image.isNull()) {QSaveFile output(mip);if(output.open(QIODevice::WriteOnly)&&image.save(&output,"WEBP",90)) output.commit();}
            }
            return image;
        }));
    }
}
void GalleryView::scheduleThumbnails() {
    const auto viewportRect=viewport()->rect();if(lastScroll==verticalScrollBar()->value()&&lastViewport==viewportRect.size()) {revealBands();return;}lastScroll=verticalScrollBar()->value();lastViewport=viewportRect.size();pending.clear();requested.clear();bands.clear();visibleRows.clear();
    int low=0,high=int(rows.size());while(low<high) {const int middle=(low+high)/2;if(visualRect(records->index(middle,0)).bottom()<viewportRect.top()) low=middle+1;else high=middle;}
    QList<QPair<int,QRect>> wanted;int i=low;while(i<rows.size()) {const auto r=visualRect(records->index(i,0));if(r.top()>viewportRect.bottom()) break;if(r.intersects(viewportRect)) wanted.append({i,r});++i;}
    int upcoming=0;while(i<rows.size()&&upcoming<30) {if(!thumbnailName(rows[i]).isEmpty()) {wanted.append({i,visualRect(records->index(i,0))});++upcoming;}++i;}
    int top=INT_MIN;for(const auto& item:wanted) {auto row=rows[item.first];row["_thumbnail_visible"]=item.second.intersects(viewportRect);requestMetadata(item.first);visibleRows.insert(item.first);if(bands.isEmpty()||item.second.top()!=top) {bands.append(Band{});top=item.second.top();}auto& band=bands.last();band.indices.insert(item.first);const auto name=thumbnailName(row);if(!name.isEmpty()) {band.names.insert(name);requestThumbnail(row,name,item.second.intersects(viewportRect)?thumbnailExtent(row,item.second):160);}for(const auto& v:row.value("preview_thumbs").toArray()) {band.names.insert(v.toString());requestThumbnail(row,v.toString(),160);}}
    std::stable_sort(pending.begin(),pending.end(),[this](const QJsonObject& a,const QJsonObject& b) {
        const auto priority=[this](const QJsonObject& row) {return !row.value("_thumbnail_visible").toBool()?2:cache.contains(row.value("thumbnail_name").toString())?1:0;};
        return priority(a)<priority(b);
    });
    revealBands();
}
void GalleryView::requestMetadata(int at) {
    if(reorderPreview||loadingLayout||at<0||at>=rows.size()||(!rows[at].value("_basic").toBool()&&!rows[at].value("_refresh_metadata").toBool())||pageWatcher.isRunning()) return;
    constexpr int pageSize=96;const int page=at/pageSize;
    if(loadingPages.contains(page)) return;loadingPages.insert(page);
    const int generation=pageGeneration,start=page*pageSize;
    QJsonArray ids;QHash<qint64,int> positions;
    for(int i=start;i<qMin(start+pageSize,int(rows.size()));++i) if(rows[i].value("_basic").toBool()||rows[i].value("_refresh_metadata").toBool()) {
        const auto id=rows[i].value("id").toInteger();ids.append(id);positions[id]=i;
    }
    const auto directory=catalog.dataDirectory;
    disconnect(&pageWatcher,nullptr,this,nullptr);
    connect(&pageWatcher,&QFutureWatcher<Rows>::finished,this,[this,generation,page,positions] {
        loadingPages.remove(page);if(generation!=pageGeneration) {lastScroll=-1;viewport()->update();return;}
        auto loaded=pageWatcher.result();overlayFavorites(loaded);
        for(const auto& row:loaded) {
            const int i=positions.value(row.value("id").toInteger(),-1);if(i<0||i>=rows.size()) continue;
            rows[i]=row;motionImages.remove(cardKey(row));const auto encoded=QJsonDocument(row).toJson(QJsonDocument::Compact);
            static_cast<GalleryRecords*>(records)->changed(i);foldera_gallery_update(gallery,i,encoded.constData());
        }
        lastScroll=-1;viewport()->update();emit rowsReady();
    });
    pageWatcher.setFuture(QtConcurrent::run([directory,ids] {
        try {Catalog worker(directory,Catalog::OpenMode::ReadOnly);auto visible=worker.assets({{"ids",ids}});
            auto removed=worker.assets({{"ids",ids},{"view","removed"}});visible+=removed;return visible;
        }catch(const std::exception&) {return Rows();}
    }));
}
void GalleryView::revealBands() {revealedRows.clear();for(const auto& band:bands) {bool ready=true;for(const auto& name:band.names) if(!cache.contains(name)) {ready=false;break;}if(!ready) break;revealedRows.unite(band.indices);}}
void GalleryView::paintCard(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) {
    if(index.row()<0||index.row()>=rows.size()) return;const auto& row=rows[index.row()];if(row.value("_reorder_gap").toBool()) return;QPixmap pix;QList<QPixmap> previews;
    ThumbnailStyleOption style(option);style.widget=this;style.index=index;const auto name=thumbnailName(row);
    style.favoriteHover=favoriteHoverLevels.value(row.value("id").toInteger());style.favoritePressed=favoritePressId&&favoritePressId==row.value("id").toInteger()&&favoriteHoverId==favoritePressId;
    if(auto* cached=cache.object(name)) {pix=*cached;style.appearance=thumbnailAppearance(name);const auto motion=thumbnailMotions.constFind(name);if(motion!=thumbnailMotions.cend()) {style.previous=motion.value().previous;style.mix=thumbnailProgress(motion.value().changed);}}
    for(const auto& entry:row.value("preview_thumbs").toArray()) if(auto* picture=cache.object(entry.toString());picture&&!picture->isNull()) {previews.append(*picture);style.previewAppearances.append(thumbnailAppearance(entry.toString()));}
    QList<void*> pointers;for(auto& p:previews) pointers.append(&p);foldera_gallery_paint(gallery,painter,&style,index.row(),&pix,pointers.data(),int(pointers.size()));
}
QJsonObject GalleryView::folderAt(const QPoint& point,bool placement) const {const auto index=indexAt(point);const auto row=QJsonObject::fromVariantMap(index.data(AssetRole).toMap());if(!row.value("is_folder").toBool()) return placement?dropTarget:QJsonObject();auto result=row;if(placement) {const auto rect=visualRect(index);const auto coordinate=point.x(),start=rect.left(),extent=rect.width();if(coordinate-start<extent*.22) result["placement"]="before";else if(coordinate-start>extent*.78) result["placement"]="after";}return result;}
void GalleryView::paintEvent(QPaintEvent* event) {scheduleThumbnails();if(reorderPreview||!cardMotions.isEmpty()||!departingCards.isEmpty()) paintReorder(event);else QListView::paintEvent(event);if(loadingLayout&&rows.isEmpty()) {QPainter loading(viewport());loading.setPen(QColor(Theme::color("muted")));loading.setFont(Theme::font(Theme::Font::Body));loading.drawText(viewport()->rect(),Qt::AlignCenter,I18n::text("ui.d04fcbda737f"));}if(dropPoint.x()<0) return;const auto row=folderAt(dropPoint,true);if(!row.value("is_folder").toBool()) return;const auto r=visualRect(indexAt(dropPoint)).adjusted(3,3,-3,-3);QPainter painter(viewport());Theme::paintDropTarget(painter,r);const auto placement=row.value("placement").toString();if(placement.isEmpty()) return;else {const auto x=placement=="before"?r.left():r.right();painter.drawLine(x,r.top(),x,r.bottom());}}
void GalleryView::mousePressEvent(QMouseEvent* event) {cancelHover();if(event->button()==Qt::MiddleButton) {const auto row=QJsonObject::fromVariantMap(indexAt(event->position().toPoint()).data(AssetRole).toMap());if(!row.isEmpty()&&!row.value("is_folder").toBool()&&QStringList{"image","vector","design"}.contains(row.value("kind").toString())) {middlePreview=true;emit quickPreviewRequested(row);}event->accept();return;}
    if(event->button()==Qt::LeftButton) {const auto favorite=favoriteAt(event->position().toPoint());if(favorite.isValid()) {setFavoriteHover(favorite);favoritePressId=rows[favorite.row()].value("id").toInteger();motionImages.remove(cardKey(rows[favorite.row()]));viewport()->update(Theme::galleryFavoriteRect(visualRect(favorite),pureMode));event->accept();return;}}
    const auto index=indexAt(event->position().toPoint());
    rangePress=event->button()==Qt::LeftButton&&event->modifiers().testFlag(Qt::ShiftModifier)&&index.isValid();
    QScopedValueRollback<bool> extending(extendingSelection,rangePress);
    if(event->button()==Qt::LeftButton&&!extendingSelection) selectionAnchor=index.isValid()?cardKey(rows[index.row()]):QString();
    QListView::mousePressEvent(event);
    if(rangePress) selectRangeTo(index,event->modifiers().testFlag(Qt::ControlModifier));
}
void GalleryView::mouseDoubleClickEvent(QMouseEvent* event) {
    if(event->button()==Qt::LeftButton&&favoriteAt(event->position().toPoint()).isValid()) {mousePressEvent(event);return;}
    if(event->button()==Qt::RightButton) {mousePressEvent(event);return;}
    QListView::mouseDoubleClickEvent(event);
}
void GalleryView::mouseMoveEvent(QMouseEvent* event) {
    setFavoriteHover(favoriteAt(event->position().toPoint()));if(favoritePressId) {cancelHover();event->accept();return;}
    QScopedValueRollback<bool> extending(extendingSelection,rangePress);
    if(event->buttons()!=Qt::NoButton) cancelHover();
    else {const auto index=indexAt(event->position().toPoint());if(index!=hoverIndex) {cancelHover();hoverIndex=index;if(index.isValid()) hoverTimer.start();}}
if(middlePreview) event->accept();else QListView::mouseMoveEvent(event);}
void GalleryView::mouseReleaseEvent(QMouseEvent* event) {if(event->button()==Qt::LeftButton&&favoritePressId) {const auto pressed=favoritePressId;favoritePressId=0;const auto favorite=favoriteAt(event->position().toPoint());setFavoriteHover(favorite);motionImages.clear();viewport()->update();event->accept();if(favorite.isValid()&&rows[favorite.row()].value("id").toInteger()==pressed) emit favoriteClicked(pressed);return;}if(event->button()==Qt::MiddleButton) {middlePreview=false;emit quickPreviewFinished();event->accept();return;}QScopedValueRollback<bool> extending(extendingSelection,rangePress);QListView::mouseReleaseEvent(event);rangePress=false;}
void GalleryView::keyPressEvent(QKeyEvent* event) {
    const bool navigation=QList<int>{Qt::Key_Left,Qt::Key_Right,Qt::Key_Up,Qt::Key_Down,Qt::Key_Home,Qt::Key_End,Qt::Key_PageUp,Qt::Key_PageDown}.contains(event->key());
    QScopedValueRollback<bool> extending(extendingSelection,navigation&&event->modifiers().testFlag(Qt::ShiftModifier));
    if(extendingSelection&&selectionAnchor.isEmpty()&&currentIndex().isValid()) selectionAnchor=cardKey(rows[currentIndex().row()]);
    if(event->key()==Qt::Key_Space&&!event->modifiers()) {emit previewRequested();event->accept();}
    else {QListView::keyPressEvent(event);if(extendingSelection) selectRangeTo(currentIndex(),event->modifiers().testFlag(Qt::ControlModifier));}
}
void GalleryView::wheelEvent(QWheelEvent* event) {if(middlePreview) event->accept();else if(event->modifiers().testFlag(Qt::ControlModifier)) {emit zoomRequested(event->angleDelta().y()>0?12:-12);event->accept();}else if(event->pixelDelta().y()) {verticalScrollBar()->setValue(verticalScrollBar()->value()-event->pixelDelta().y());event->accept();}else if(event->angleDelta().y()) {auto index=indexAt({0,0});if(!index.isValid()) index=records->index(0,0);const auto height=index.isValid()?visualRect(index).height():64;verticalScrollBar()->setValue(verticalScrollBar()->value()-qRound(event->angleDelta().y()/120.0*qMax(1,height)*1.5));event->accept();}else QListView::wheelEvent(event);}
void GalleryView::startDrag(Qt::DropActions) {
    cancelHover();auto* drag=new QDrag(this);auto* mime=records->mimeData(selectedIndexes());drag->setMimeData(mime);const bool folder=mime->hasFormat(folderMime);
    if(!folder) mime->setData("application/x-foldera-order",QByteArray::number(reinterpret_cast<quintptr>(this)));
    QPixmap badge(144,120);badge.fill(Qt::transparent);QPainter painter(&badge);painter.setRenderHint(QPainter::Antialiasing);const auto ids=QJsonDocument::fromJson(mime->data(assetMime)).array();
    const int count=folder?selectedIndexes().size():ids.size();for(int i=qMin(3,count)-1;i>=0;--i) {const QRect rect(4+i*5,4+i*5,118,90);painter.setPen(QPen(QColor(Theme::color("line")),1));painter.setBrush(QColor(Theme::color("card")));painter.drawRoundedRect(rect,7,7);}
    QPixmap image;for(const auto& index:selectedIndexes()) {if(auto* cached=cache.object(thumbnailName(rows[index.row()]))) image=*cached;if(!image.isNull()) break;}
    if(!image.isNull()) {painter.save();QPainterPath clip;clip.addRoundedRect(QRectF(6,6,114,86),6,6);painter.setClipPath(clip);const auto fitted=image.size().scaled(QSize(114,86),Qt::KeepAspectRatio);painter.drawPixmap(QRect(QPoint(6+(114-fitted.width())/2,6+(86-fitted.height())/2),fitted),image);painter.restore();}
    else painter.drawPixmap(44,28,Theme::icon(folder?"folder":"image",{},36).pixmap(36,36));
    if(count>1) {painter.setPen(Qt::NoPen);painter.setBrush(QColor(Theme::color("accent")));painter.drawRoundedRect(QRect(94,81,42,26),13,13);painter.setPen(QColor(Theme::color("on_accent")));painter.drawText(QRect(94,81,42,26),Qt::AlignCenter,QString::number(count));}painter.end();drag->setPixmap(badge);drag->setHotSpot(QPoint(60,45));
    {DragScrollGuard scrolling(this,mime,folder?Qt::MoveAction:Qt::CopyAction|Qt::MoveAction);drag->exec(folder?Qt::MoveAction:Qt::CopyAction|Qt::MoveAction,folder?Qt::MoveAction:Qt::CopyAction);}cancelReorder();drag->deleteLater();
}
void GalleryView::dragEnterEvent(QDragEnterEvent* event) {
    const auto* mime=event->mimeData();
    dropPoint=!folderAt(event->position().toPoint()).isEmpty()?event->position().toPoint():QPoint(-1,-1);viewport()->update();
    if(canReorder(mime)&&folderAt(event->position().toPoint()).isEmpty()) {if(beginReorder(QJsonDocument::fromJson(mime->data(assetMime)).array())) {previewReorder(event->position().toPoint());event->setDropAction(Qt::MoveAction);event->accept();return;}}
    if(mime->hasFormat(folderMime)||mime->hasFormat(assetMime)||mime->hasUrls()) event->acceptProposedAction();else event->ignore();
}
void GalleryView::dragMoveEvent(QDragMoveEvent* event) {
    const auto point=event->position().toPoint();const auto* mime=event->mimeData();
    if(canReorder(mime)&&folderAt(point).isEmpty()) {if(beginReorder(QJsonDocument::fromJson(mime->data(assetMime)).array())) {previewReorder(point);event->setDropAction(Qt::MoveAction);event->accept();return;}}
    cancelReorder();dropPoint=(mime->hasFormat(folderMime)||mime->hasFormat(assetMime)||mime->hasUrls())&&!folderAt(point).isEmpty()?point:QPoint(-1,-1);viewport()->update();
    if(mime->hasFormat(assetMime)&&folderAt(point).isEmpty()) event->ignore();else if(mime->hasFormat(folderMime)||mime->hasFormat(assetMime)||mime->hasUrls()) event->acceptProposedAction();else event->ignore();
}
void GalleryView::dragLeaveEvent(QDragLeaveEvent* event) {cancelReorder();dropPoint={-1,-1};viewport()->update();QListView::dragLeaveEvent(event);}
void GalleryView::dropEvent(QDropEvent* event) {
    dropPoint={-1,-1};viewport()->update();const auto* mime=event->mimeData();
    if(canReorder(mime)&&reorderPreview&&folderAt(event->position().toPoint()).isEmpty()) {
        if(commitReorder()) {event->setDropAction(Qt::MoveAction);event->accept();}else event->ignore();return;
    }
    cancelReorder();const auto folder=folderAt(event->position().toPoint());
    if(mime->hasFormat(folderMime)) {emit foldersDropped(QJsonDocument::fromJson(mime->data(folderMime)).array(),folderAt(event->position().toPoint(),true));event->acceptProposedAction();}
    else if(mime->hasFormat(assetMime)&&!folder.isEmpty()) {emit assetsDropped(QJsonDocument::fromJson(mime->data(assetMime)).array(),folder);event->acceptProposedAction();}
    else if(mime->hasUrls()&&!mime->hasFormat(assetMime)) {QStringList paths;for(const auto& u:mime->urls()) if(u.isLocalFile()) paths.append(u.toLocalFile());emit externalDropped(paths,folder);event->acceptProposedAction();}else event->ignore();
}
}
