#pragma once
#include "library.h"
#include "gallery_reader.h"
#include <QtWidgets/QListView>
#include <QtWidgets/QStyledItemDelegate>
#include <QtCore/QThreadPool>
#include <QtCore/QSet>
#include <QtCore/QCache>
#include <QtCore/QQueue>
#include <QtCore/QTimer>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFutureWatcher>
#include <QtCore/QVariantAnimation>
#include <QtGui/QPixmap>
namespace Foldera {
inline constexpr int AssetRole=Qt::UserRole+1;
class FOLDERA_API GalleryView final:public QListView {
    Q_OBJECT
    QAbstractItemModel* records;
    void* gallery;
    Catalog& catalog;
    Rows rows;
    QList<QSize> sizes;
    int cardWidth=182;
    bool pureMode=false,middlePreview=false;
    qint64 favoriteHoverId=0,favoritePressId=0;
    QHash<qint64,qreal> favoriteHoverLevels,favoriteHoverFrom;
    QVariantAnimation favoriteHoverMotion;
    QHash<qint64,QJsonObject> pendingFavorites;
    QModelIndex favoriteAt(const QPoint& point) const;
    void setFavoriteHover(const QModelIndex& index);
    void clearFavoriteInteraction();
    void overlayFavorites(Rows& value) const;
    QString selectionAnchor;
    bool restoringSelection=false,extendingSelection=false,rangePress=false;
    void selectRangeTo(const QModelIndex& index,bool additive);
    QPoint dropPoint{-1,-1};
    QJsonObject currentFilters,deferredFilters;
    Rows dragBaseline;
    QSet<qint64> draggedIds;
    QJsonArray dragIds;
    bool reorderPreview=false;
    int insertionRow=-1;
    QPoint dragPointer;
    QTimer reorderTimer,edgeScrollTimer;
    QElapsedTimer reorderClock;
    struct CardMotion {QRectF from,to;int delay=0,duration=150;};
    QHash<QString,CardMotion> cardMotions;
    struct MotionImage {QPixmap image;QSize size;bool selected=false;qreal hover=0;};
    QCache<QString,MotionImage> motionImages{32*1024};
    struct DepartingCard {QString key;QPixmap image;QRectF rect;qint64 began=0;};
    QList<DepartingCard> departingCards;
    static constexpr int RemovalDuration=147;
    static constexpr int RemovalDelay=47;
    QHash<qint64,QSet<qint64>> pendingRemovals;
    QFutureWatcher<QString> orderWriter;
    bool orderPending=false;
    QString cardKey(const QJsonObject& row) const;
    QRectF animatedRect(int row) const;
    QPair<int,int> nearbyRowRange() const;
    QHash<QString,QRectF> cardPositions() const;
    void paintMotionCard(QPainter& painter,int row,const QRectF& rect);
    void animateRows(Rows value,const QHash<QString,QRectF>& origins,bool deal=false);
    bool beginReorder(const QJsonArray& ids);
    void previewReorder(const QPoint& point);
    void cancelReorder();
    bool commitReorder();
    void writeOrder(const Rows& previous,const QJsonObject& previousFilters,const QJsonArray& ids);
    bool canReorder(const QMimeData* mime) const;
    void paintReorder(QPaintEvent* event);
    QThreadPool pool;
    QCache<QString,QPixmap> cache{96*1024};
    int thumbnailExtent(const QJsonObject& row,const QRect& rect) const;
    QHash<QString,int> loadedExtents;
    QSet<QString> failedLevels;
    struct ThumbnailMotion {QPixmap previous;qint64 changed=0,appeared=0;};
    QHash<QString,ThumbnailMotion> thumbnailMotions;
    QSet<QString> presentedThumbnails;
    QElapsedTimer thumbnailClock;
    QTimer thumbnailTimer;
    qreal thumbnailProgress(qint64 began) const;
    qreal thumbnailAppearance(const QString& name);
    void transitionThumbnail(const QString& name);
    QQueue<QJsonObject> pending;
    QSet<QString> active,requested,revealed;
    QTimer pumpTimer;
    QFutureWatcher<Rows> pageWatcher;
    struct LayoutRequest {QJsonObject filters;int generation=0,scroll=0;bool samePage=false,foldersOnly=false;};
    GalleryReader reader;
    LayoutRequest activeLayout;
    int layoutGeneration=0;
    bool foldersDirty=false;
    QString loadError;
    void startLayout(const QJsonObject& filters,int scroll,bool samePage,bool foldersOnly=false);
    bool loadingLayout=false;
    int reloadScroll=0;
    void applyRows(Rows value,const QSet<QString>& selection);
    void applyRefreshedRows(Rows value,int scroll,bool samePage);
    int pageGeneration=0;
    int aiEpoch=0;
    QSet<qint64> aiBadges;
    QJsonObject aiPage;
    QSet<int> loadingPages;
    void requestMetadata(int row);
    QTimer hoverTimer;
    QPersistentModelIndex hoverIndex;
    void cancelHover();
    struct Band {QSet<int> indices;QSet<QString> names;};
    QList<Band> bands;
    QSet<int> visibleRows,revealedRows;
    int lastScroll=-1;
    QSize lastViewport;
    void configure();
    void prepareLayout();
    void scheduleThumbnails();
    void pump();
    void revealBands();
    void requestThumbnail(const QJsonObject& row,const QString& name,int target);
    QString thumbnailName(const QJsonObject& row) const;
    QJsonObject folderAt(const QPoint& point,bool placement=false) const;
    void paintCard(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index);
    friend class GalleryDelegate;
public:
    QJsonObject dropTarget;
    explicit GalleryView(Catalog& catalog,QWidget* parent=nullptr);
    ~GalleryView() override;
    void load(const QJsonObject& filters);
    void refreshFolders();
    void updateMetadata(qint64 root,const QJsonArray& ids);
    void updateFolderAppearance(qint64 root,const QStringList& paths,const QString& field,const QString& value);
    void removeImmediately(const QJsonArray& ids);
    void finishRemoval(qint64 root,const QJsonArray& ids);
    void applyAiResult(qint64 id,double score);
    void applyFavorites(qint64 root,const QJsonArray& states);
    int aiResultEpoch() const {return aiEpoch;}
    void setPureMode(bool pure);
    void setCardWidth(int width);
    Rows selectedRows(bool folders=false) const;
    const Rows& allRows() const {return rows;}
    bool isLoading() const {return loadingLayout;}
    const QString& lastLoadError() const {return loadError;}
    bool hasRemovalAnimation() const {return !departingCards.isEmpty();}
    bool isAnimatingRows() const {return !cardMotions.isEmpty()||!departingCards.isEmpty();}
    bool isSavingOrder() const {return orderPending;}
    QRect titleRect(const QModelIndex& index) const;
signals:
    void favoriteClicked(qint64 id);
    void rowsReady();
    void thumbnailReady(const QString& name,int extent,const QSize& pixels);
    void layoutReady();
    void loadFailed(const QString& error);
    void previewRequested();
    void quickPreviewRequested(const QJsonObject& row);
    void quickPreviewFinished();
    void foldersDropped(const QJsonArray& folders,const QJsonObject& target);
    void assetsDropped(const QJsonArray& ids,const QJsonObject& target);
    void externalDropped(const QStringList& paths,const QJsonObject& target);
    void zoomRequested(int delta);
    void customOrderChanged();
    void dragOrderBlocked(const QString& message);
    void assetOrderSaved(const QJsonObject& filters,const QJsonArray& before,const QJsonArray& after);
    void orderSaveSettled(bool success);
    void orderSaveFailed(const QString& message,const QJsonObject& previousFilters);
protected:
    QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex& index,const QEvent* event=nullptr) const override;
    bool viewportEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void changeEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx,int dy) override;
    void doItemsLayout() override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void startDrag(Qt::DropActions actions) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
};
}
