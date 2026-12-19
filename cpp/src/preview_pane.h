#pragma once
#include "library.h"
#include <QtWidgets/QWidget>
#include <QtCore/QPointer>
#include <atomic>
#include <memory>
class QStackedWidget;
class QGraphicsView;
class QLabel;
class QPushButton;
class QToolButton;
class QPropertyAnimation;
namespace Foldera {
class VideoPlayer;
class FOLDERA_API PreviewPane final:public QWidget {
    Q_OBJECT
    Catalog& catalog;
    Rows rows;
    int position=0,generation=0;
    QJsonObject row;
    QStackedWidget* stack;
    QGraphicsView* canvas;
    QWidget *unsupported,*imageTools;
    VideoPlayer* video;
    QLabel *positionLabel;
    QPushButton *externalButton,*recoverButton;
    QToolButton *previousButton,*nextButton;
    QLabel *details,*zoomLabel,*fallback;
    QToolButton *rotate,*flipVertical,*flipHorizontal;
    bool transformBusy=false;
    QToolButton *sidePrevious=nullptr,*sideNext=nullptr;
    QPropertyAnimation *previousFade,*nextFade;
    int hoveredSide=0;
    void updateSideNavigation(int side);
    void positionSideNavigation();
    std::shared_ptr<std::atomic_bool> decodeCancelled;
    void showCurrent();
    void command(int action,double factor=1);
    void openExternal();
    void reveal();
    void decodeImage(const QString& path,const QString& thumbnail,QSize size);
public:
    PreviewPane(Catalog& catalog,const Rows& rows,int current=0,QWidget* parent=nullptr);
    ~PreviewPane() override;
    void release();
    void navigate(int step);
    void refreshMetadata();
    void reloadImage() {showCurrent();}
    void setTransformBusy(bool busy);
    qint64 currentId() const {return row.value("id").toInteger();}
signals:
    void exitRequested();
    void relinkRequested();
    void transformRequested(qint64 id,int operation);
    void currentChanged(qint64 id);
    void metadataRequested(qint64 id);
private slots:
    void imageFailed(const QString& message);
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
};
}
