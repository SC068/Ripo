#include "asset_view.h"
#include "ui_theme.h"
#include "hover_animation.h"
#include <QtWidgets/QtWidgets>
#include <QtCore/QJsonDocument>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGui/QDrag>
#include <QtGui/QPainter>
#include <utility>
namespace Foldera {
namespace {constexpr auto orderMime="application/x-foldera-order";}
QString GalleryView::cardKey(const QJsonObject& row) const {return row.value("id").toVariant().toString();}
QRectF GalleryView::animatedRect(int at) const {
    const auto target=QRectF(visualRect(model()->index(at,0))).translated(0,verticalScrollBar()->value());
    const auto it=cardMotions.constFind(cardKey(rows[at]));if(it==cardMotions.cend()) return target;
    const auto& m=it.value();const qreal t=QEasingCurve(QEasingCurve::OutCubic).valueForProgress(qBound(0.0,(reorderClock.elapsed()-m.delay)/qreal(m.duration),1.0));
    return QRectF(m.from.topLeft()+(m.to.topLeft()-m.from.topLeft())*t,m.from.size()+(m.to.size()-m.from.size())*t);
}
QPair<int,int> GalleryView::nearbyRowRange() const {
    const auto visible=viewport()->rect().adjusted(0,-viewport()->height(),0,viewport()->height());
    int low=0,high=rows.size();while(low<high) {const auto mid=(low+high)/2;if(visualRect(model()->index(mid,0)).bottom()<visible.top()) low=mid+1;else high=mid;}
    int end=low;while(end<rows.size()&&visualRect(model()->index(end,0)).top()<=visible.bottom()) ++end;
    return {low,end};
}
QHash<QString,QRectF> GalleryView::cardPositions() const {
    QHash<QString,QRectF> result;const auto [first,end]=nearbyRowRange();
    for(int i=first;i<end;++i) result.insert(cardKey(rows[i]),animatedRect(i));return result;
}
void GalleryView::animateRows(Rows value,const QHash<QString,QRectF>& origins,bool deal) {
    const auto scroll=verticalScrollBar()->value();QSet<QString> selected;for(const auto& id:dragIds) selected.insert(id.toVariant().toString());
    applyRows(std::move(value),{});verticalScrollBar()->setValue(scroll);cardMotions.clear();
    const auto [first,end]=nearbyRowRange();
    QHash<qint64,int> ranks;for(int i=0;i<dragIds.size();++i) ranks.insert(dragIds[i].toInteger(),i);
    for(int i=0;i<rows.size();++i) {
        const auto key=cardKey(rows[i]);if((i<first||i>=end)&&!origins.contains(key)) continue;
        const auto r=visualRect(model()->index(i,0));
        const QRectF target=QRectF(r).translated(0,scroll);auto from=origins.value(key,target);int delay=0,duration=deal?220:150;
        if(deal && draggedIds.contains(rows[i].value("id").toInteger())) {
            const auto gap=origins.value("reorder-gap",target);from=QRectF(gap.center()-QPointF(target.width()*.38,target.height()*.38),target.size()*.76);
            const auto span=qMin<qsizetype>(440,(dragIds.size()-1)*38);
            delay=dragIds.size()>1?int(double(span)*ranks.value(rows[i].value("id").toInteger())/(dragIds.size()-1)):0;duration=240;
        }
        if(from!=target||delay) cardMotions.insert(key,{from,target,delay,duration});
    }
    reorderClock.restart();reorderTimer.start();viewport()->update();
    if(deal) for(int i=0;i<rows.size();++i) if(selected.contains(cardKey(rows[i]))) selectionModel()->select(model()->index(i,0),QItemSelectionModel::Select);
}
void GalleryView::removeImmediately(const QJsonArray& ids) {
    auto& removing=pendingRemovals[currentFilters.value("root_id").toInteger()];
    for(const auto& id:ids) removing.insert(id.toInteger());
    cancelHover();++pageGeneration;loadingPages.clear();
    applyRefreshedRows(rows,verticalScrollBar()->value(),true);
}
void GalleryView::finishRemoval(qint64 root,const QJsonArray& ids) {
    auto it=pendingRemovals.find(root);
    if(it!=pendingRemovals.end()) {
        for(const auto& id:ids) it->remove(id.toInteger());
        if(it->isEmpty()) pendingRemovals.erase(it);
    }
    // A read started before the deletion committed must not resurrect its cards.
    if(currentFilters.value("root_id").toInteger()==root) {
        ++pageGeneration;loadingPages.clear();if(loadingLayout)load(currentFilters);
    }
}
void GalleryView::applyRefreshedRows(Rows value,int scroll,bool samePage) {
    QSet<QString> selected;
    if(samePage) for(const auto& index:selectionModel()->selectedIndexes()) selected.insert(cardKey(rows[index.row()]));
    if(currentFilters.value("view")!="removed") {
        const auto removing=pendingRemovals.value(currentFilters.value("root_id").toInteger());
        value.removeIf([&removing](const QJsonObject& row){return !row.value("is_folder").toBool()&&removing.contains(row.value("id").toInteger());});
    }
    if(samePage) {
        QHash<QString,QJsonObject> enriched;for(const auto& row:rows) if(!row.value("_basic").toBool()) enriched.insert(cardKey(row),row);
        for(auto& row:value) if(row.value("_basic").toBool()&&enriched.contains(cardKey(row))) {
            auto retained=enriched.value(cardKey(row));
            const auto width=row.value("width").toInt(),height=row.value("height").toInt();
            const auto previousWidth=retained.value("width").toInt(),previousHeight=retained.value("height").toInt();
            // The layout cache stores a reduced ratio, not the image's pixel dimensions.
            if(width>0&&height>0&&(previousWidth<=0||previousHeight<=0||qint64(width)*previousHeight!=qint64(height)*previousWidth)) {
                retained["width"]=width;retained["height"]=height;
            }
            retained["_refresh_metadata"]=true;row=std::move(retained);
        }
    }
    overlayFavorites(value);
    if(currentFilters.value("view")=="favorites") value.removeIf([this](const QJsonObject& row){const auto it=pendingFavorites.constFind(row.value("id").toInteger());return it!=pendingFavorites.cend()&&!it->value("favorite").toInt();});
    QSet<QString> remaining;for(const auto& row:value) remaining.insert(cardKey(row));
    bool reordered=false;if(samePage&&rows.size()==value.size()) for(int i=0;i<rows.size();++i) if(cardKey(rows[i])!=cardKey(value[i])) {reordered=true;break;}
    departingCards.removeIf([&remaining](const DepartingCard& card){return remaining.contains(card.key);});
    const auto origins=samePage?cardPositions():QHash<QString,QRectF>();
    const int previousScroll=verticalScrollBar()->value();
    const auto [previousFirst,previousEnd]=nearbyRowRange();bool removed=false;
    if(samePage) for(int i=0;i<rows.size();++i) {
        if(remaining.contains(cardKey(rows[i]))) continue;
        removed=true;if(i<previousFirst||i>=previousEnd) continue;
        const auto rect=animatedRect(i).translated(0,-previousScroll);
        if(!rect.intersects(viewport()->rect())) continue;
        const auto dpr=devicePixelRatioF();QPixmap image(QSize(qCeil(rect.width()*dpr),qCeil(rect.height()*dpr)));image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
        QPainter painter(&image);QStyleOptionViewItem option;initViewItemOption(&option);option.rect=QRect(QPoint(),rect.size().toSize());option.state&=~QStyle::State_MouseOver;
        if(selectionModel()->isSelected(model()->index(i,0))) option.state|=QStyle::State_Selected;
        paintCard(&painter,option,model()->index(i,0));painter.end();
        departingCards.append({cardKey(rows[i]),image,rect.translated(0,previousScroll),thumbnailClock.elapsed()});
    }
    applyRows(std::move(value),selected);verticalScrollBar()->setValue(scroll);
    const int actualScroll=verticalScrollBar()->value(),shift=actualScroll-previousScroll;
    for(auto& card:departingCards) card.rect.translate(0,shift);
    if(removed||reordered) {
        cardMotions.clear();const auto [first,end]=nearbyRowRange();
        for(int i=0;i<rows.size();++i) {
            const auto key=cardKey(rows[i]);if((i<first||i>=end)&&!origins.contains(key)) continue;
            const auto rect=visualRect(model()->index(i,0));
            const QRectF target=QRectF(rect).translated(0,actualScroll);const auto from=origins.value(key,target).translated(0,shift);
            if(from!=target) cardMotions.insert(key,{from,target,removed?RemovalDelay:70,removed?RemovalDuration:220});
        }
        reorderClock.restart();reorderTimer.start();
    }
    viewport()->update();
}
bool GalleryView::canReorder(const QMimeData* mime) const {
    return !loadingLayout&&!orderPending&&currentFilters.value("root_id").toInteger()>0&&mime->hasFormat("application/x-foldera-assets")&&mime->data(orderMime)==QByteArray::number(reinterpret_cast<quintptr>(this));
}
bool GalleryView::beginReorder(const QJsonArray& ids) {
    if(reorderPreview) return true;
    QSet<qint64> wanted;for(const auto& id:ids) wanted.insert(id.toInteger());
    dragIds={};draggedIds.clear();for(const auto& row:rows) if(!row.value("is_folder").toBool()&&wanted.contains(row.value("id").toInteger())) {dragIds.append(row.value("id"));draggedIds.insert(row.value("id").toInteger());}
    if(dragIds.isEmpty()) return false;
    cancelHover();++pageGeneration;loadingPages.clear();dragBaseline=rows;reorderPreview=true;insertionRow=-1;return true;
}
void GalleryView::previewReorder(const QPoint& point) {
    if(!reorderPreview) return;dragPointer=point;
    Rows remaining;for(const auto& row:dragBaseline) if(!draggedIds.contains(row.value("id").toInteger())) remaining.append(row);
    const auto index=indexAt(point);int target=remaining.size();
    if(index.isValid()) {
        const auto& hit=rows[index.row()];if(hit.value("_reorder_gap").toBool()) return;
        const auto rect=visualRect(index);bool after=point.x()>rect.center().x();
        if(hit.value("is_folder").toBool()) after=true;
        if(draggedIds.contains(hit.value("id").toInteger())) {
            target=0;for(const auto& row:dragBaseline) {if(cardKey(row)==cardKey(hit)) break;if(!draggedIds.contains(row.value("id").toInteger())) ++target;}
        } else {
            const auto key=cardKey(hit);target=0;for(;target<remaining.size();++target) if(cardKey(remaining[target])==key) break;
            if(target<remaining.size()&&after) ++target;
        }
    } else {
        // Empty space to the right belongs to the end of that visual row.
        for(int i=0;i<rows.size();++i) {const auto r=visualRect(model()->index(i,0));if(r.top()>point.y()) {const auto key=cardKey(rows[i]);for(int j=0;j<remaining.size();++j) if(cardKey(remaining[j])==key) {target=j;break;}break;}}
    }
    int folders=0;while(folders<remaining.size()&&remaining[folders].value("is_folder").toBool()) ++folders;target=qBound(folders,target,int(remaining.size()));
    if(target==insertionRow) return;
    const auto origins=cardPositions();auto gap=dragBaseline.first();for(const auto& row:dragBaseline) if(draggedIds.contains(row.value("id").toInteger())) {gap=row;break;}
    gap["id"]="reorder-gap";gap["_reorder_gap"]=true;gap.remove("_basic");gap["thumb"]="";remaining.insert(target,gap);insertionRow=target;
    animateRows(std::move(remaining),origins);edgeScrollTimer.start();
}
void GalleryView::cancelReorder() {
    edgeScrollTimer.stop();if(!reorderPreview) return;
    const auto origins=cardPositions();const auto selection=dragIds;reorderPreview=false;insertionRow=-1;
    animateRows(std::move(dragBaseline),origins,true);
    QSet<qint64> selected;for(const auto& id:selection) selected.insert(id.toInteger());for(int i=0;i<rows.size();++i) if(selected.contains(rows[i].value("id").toInteger())) selectionModel()->select(model()->index(i,0),QItemSelectionModel::Select);
    draggedIds.clear();dragIds={};
}
bool GalleryView::commitReorder() {
    if(!reorderPreview||insertionRow<0) {cancelReorder();return false;}
    const auto reason=Catalog::assetOrderBlockReason(currentFilters);
    if(!reason.isEmpty()) {cancelReorder();emit dragOrderBlocked(reason);return false;}
    edgeScrollTimer.stop();const auto origins=cardPositions();Rows result,moving;
    for(const auto& row:dragBaseline) if(draggedIds.contains(row.value("id").toInteger())) moving.append(row);
    for(const auto& row:rows) {if(row.value("_reorder_gap").toBool()) result+=moving;else result.append(row);}
    QJsonArray ids;for(const auto& row:result) if(!row.value("is_folder").toBool()) ids.append(row.value("id"));
    const auto previous=dragBaseline;const auto previousFilters=currentFilters;
    reorderPreview=false;insertionRow=-1;animateRows(std::move(result),origins,true);dragBaseline.clear();draggedIds.clear();dragIds={};
    writeOrder(previous,previousFilters,ids);
    return true;
}
void GalleryView::writeOrder(const Rows& previous,const QJsonObject& previousFilters,const QJsonArray& ids) {
    const auto reason=Catalog::assetOrderBlockReason(previousFilters);
    if(!reason.isEmpty()) {const auto origins=cardPositions();animateRows(previous,origins);currentFilters=previousFilters;emit dragOrderBlocked(reason);return;}
    orderPending=true;
    const auto directory=catalog.dataDirectory;
    QJsonArray before;for(const auto& row:previous) if(!row.value("is_folder").toBool()) before.append(row.value("id"));
    currentFilters["sort"]="manual";currentFilters["ascending"]=true;
    disconnect(&orderWriter,nullptr,this,nullptr);
    connect(&orderWriter,&QFutureWatcher<QString>::finished,this,[this,previous,previousFilters,before,ids] {
        const auto error=orderWriter.result();
        if(!error.isEmpty()) {const auto origins=cardPositions();animateRows(previous,origins);currentFilters=previousFilters;emit orderSaveFailed(error,previousFilters);}
        else if(before!=ids) emit assetOrderSaved(previousFilters,before,ids);
        orderPending=false;
        emit orderSaveSettled(error.isEmpty());
        if(!deferredFilters.isEmpty()) {const auto next=deferredFilters;deferredFilters={};load(next);}else if(foldersDirty)refreshFolders();
    });
    orderWriter.setFuture(QtConcurrent::run([directory,previousFilters,ids] {try {Catalog worker(directory);worker.saveAssetOrder(previousFilters,ids);return QString();}catch(const std::exception& e) {return QString::fromUtf8(e.what());}}));
    emit customOrderChanged();
}
void GalleryView::paintMotionCard(QPainter& painter,int at,const QRectF& rect) {
    const auto key=cardKey(rows[at]);const auto index=model()->index(at,0);
    const auto size=visualRect(index).size();const bool selected=selectionModel()->isSelected(index);
    const auto hover=itemHoverProgress(this,index);
    const auto transitioning=[this](const QString& name) {
        const auto it=thumbnailMotions.constFind(name);
        return it!=thumbnailMotions.cend()&&(thumbnailProgress(it->appeared)<1||thumbnailProgress(it->changed)<1);
    };
    bool changing=transitioning(thumbnailName(rows[at]));
    for(const auto& preview:rows[at].value("preview_thumbs").toArray()) changing|=transitioning(preview.toString());
    auto* cached=motionImages.object(key);
    const auto dpr=devicePixelRatioF();
    if(changing||!cached||cached->size!=size||cached->selected!=selected||cached->hover!=hover||cached->image.devicePixelRatio()!=dpr) {
        QPixmap image(QSize(qCeil(size.width()*dpr),qCeil(size.height()*dpr)));image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
        QPainter card(&image);QStyleOptionViewItem option;initViewItemOption(&option);option.rect=QRect(QPoint(),size);option.state&=~QStyle::State_MouseOver;
        option.state.setFlag(QStyle::State_Selected,selected);paintCard(&card,option,index);card.end();
        changing|=transitioning(thumbnailName(rows[at]));
        for(const auto& preview:rows[at].value("preview_thumbs").toArray()) changing|=transitioning(preview.toString());
        // Rasterize at the final size once; motion only translates/scales this card.
        painter.drawPixmap(rect,image,QRectF(image.rect()));
        const auto cost=qMax<qint64>(1,(qint64(image.width())*image.height()*4+1023)/1024);
        if(!changing) motionImages.insert(key,new MotionImage{image,size,selected,hover},int(qMin<qint64>(cost,INT_MAX)));
    } else painter.drawPixmap(rect,cached->image,QRectF(cached->image.rect()));
}
void GalleryView::paintReorder(QPaintEvent* event) {
    QPainter painter(viewport());painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.setClipRegion(event->region());painter.fillRect(viewport()->rect(),QColor(Theme::color("bg")));const auto scroll=verticalScrollBar()->value();
    const auto visible=viewport()->rect();
    int low=0,high=rows.size();while(low<high) {const auto mid=(low+high)/2;if(visualRect(model()->index(mid,0)).bottom()<visible.top()-visible.height()) low=mid+1;else high=mid;}
    for(int i=low;i<rows.size();++i) {
        const auto destination=visualRect(model()->index(i,0));if(destination.top()>visible.bottom()+visible.height()) break;
        const auto rect=animatedRect(i).translated(0,-scroll);if(!rect.intersects(visible)) continue;
        if(rows[i].value("_reorder_gap").toBool()) {
            painter.save();painter.setRenderHint(QPainter::Antialiasing);QColor color(Theme::color("accent"));color.setAlpha(22);painter.setBrush(color);color.setAlpha(160);painter.setPen(QPen(color,1.5,Qt::DashLine));painter.drawRoundedRect(rect.adjusted(6,6,-6,-6),8,8);painter.restore();continue;
        }
        painter.save();const auto motion=cardMotions.constFind(cardKey(rows[i]));if(motion!=cardMotions.cend()&&motion.value().delay>reorderClock.elapsed()&&motion.value().duration==240) painter.setOpacity(0);
        else if(motion!=cardMotions.cend()&&motion.value().duration==240) painter.setOpacity(qBound(0.0,(reorderClock.elapsed()-motion.value().delay)/100.0,1.0));
        paintMotionCard(painter,i,rect);painter.restore();
    }
    for(const auto& card:departingCards) {
        const auto progress=qBound(0.0,(thumbnailClock.elapsed()-card.began)/qreal(RemovalDuration),1.0);
        const auto rise=QEasingCurve(QEasingCurve::OutCubic).valueForProgress(progress)*qMin(56.0,card.rect.height()*.35);
        const auto rect=card.rect.translated(0,-scroll-rise);painter.save();painter.setOpacity(1-QEasingCurve(QEasingCurve::InCubic).valueForProgress(progress));painter.drawPixmap(rect.topLeft(),card.image);painter.restore();
    }
}
}
