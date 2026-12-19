#include "ui_language.h"
#include "native.h"
#include <QtWidgets/QGraphicsView>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QGraphicsPixmapItem>
#include <QtGui/QImageReader>
#include <QtGui/QMovie>
#include <QtGui/QWheelEvent>
#include <QtGui/QKeyEvent>
#include <QtCore/QFileInfo>
#include <cmath>

class ImageCanvas final:public QGraphicsView {
    Q_OBJECT
public:
    QGraphicsPixmapItem* item=new QGraphicsPixmapItem;
    QMovie* movie=nullptr;
    bool fitted=true,allowUpscale=false;
    int rotation=0;
    QString path;
    explicit ImageCanvas(QWidget* parent,const QColor& background):QGraphicsView(parent) {
        setScene(new QGraphicsScene(this));scene()->addItem(item);item->setTransformationMode(Qt::SmoothTransformation);
        setFrameShape(QFrame::NoFrame);setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
        setDragMode(QGraphicsView::ScrollHandDrag);setTransformationAnchor(QGraphicsView::AnchorUnderMouse);setResizeAnchor(QGraphicsView::AnchorViewCenter);setBackgroundBrush(background);
    }
    void clear() {
        if(movie) {movie->stop();movie->deleteLater();movie=nullptr;}
        item->setPixmap(QPixmap());item->setTransform(QTransform());rotation=0;resetTransform();
    }
    void prepare(const QString& source,const QString& thumbnail,QSize size,bool allow) {
        path=source;allowUpscale=allow;fitted=true;
        if(QFileInfo::exists(thumbnail)) {
            const QPixmap pix(thumbnail);
            if(!pix.isNull()) {
                if(!size.isValid()||size.isEmpty()) {QImageReader reader(source);size=reader.size();if(reader.transformation().testFlag(QImageIOHandler::TransformationRotate90)) size.transpose();}
                if(size.isValid()&&!size.isEmpty()) {item->setPixmap(pix);item->setTransform(QTransform::fromScale(double(size.width())/pix.width(),double(size.height())/pix.height()));scene()->setSceneRect(item->sceneBoundingRect());fit();}
            }
        }
        emit zoomChanged(Foldera::I18n::text("ui.d04fcbda737f"));
    }
    void decoded(const QImage& image,const QString& error) {
        if(image.isNull()) {emit loadFailed(error.isEmpty()?Foldera::I18n::text("ui.7729964d786e"):error);return;}
        const bool wasFitted=fitted;const double oldWidth=std::max(1.0,item->sceneBoundingRect().width());item->setTransform(QTransform());item->setPixmap(QPixmap::fromImage(image));scene()->setSceneRect(item->sceneBoundingRect());
        if(wasFitted) fit();else {const double factor=oldWidth/std::max(1,image.width());scale(factor,factor);notify();}
        const auto suffix=QFileInfo(path).suffix().toLower();
        if(suffix=="gif"||suffix=="webp") {
            auto* candidate=new QMovie(path,QByteArray(),this);
            if(candidate->isValid()&&candidate->frameCount()>1) {movie=candidate;connect(movie,&QMovie::frameChanged,this,[this](int){if(movie) item->setPixmap(movie->currentPixmap());});movie->start();}
            else candidate->deleteLater();
        }
    }
    void fit() {
        if(item->pixmap().isNull()) return;
        resetTransform();rotate(rotation);fitInView(item->sceneBoundingRect().adjusted(-12,-12,12,12),Qt::KeepAspectRatio);
        if(!allowUpscale&&std::abs(transform().m11())>1&&rotation%180==0) {resetTransform();rotate(rotation);}
        fitted=true;notify();
    }
    void actual() {resetTransform();rotate(rotation);fitted=false;notify();}
    void zoom(double factor) {const auto t=transform();const double current=std::hypot(t.m11(),t.m12());if(.015<current*factor&&current*factor<32) {scale(factor,factor);fitted=false;notify();}}
    void rotateImage() {rotation=(rotation+90)%360;fit();}
    void notify() {const auto t=transform();emit zoomChanged(QString::number(qint64(std::nearbyint(std::hypot(t.m11(),t.m12())*100)))+"%");}
signals:
    void zoomChanged(const QString& text);
    void loadFailed(const QString& error);
protected:
    void wheelEvent(QWheelEvent* event) override {zoom(event->angleDelta().y()>0?1.15:1/1.15);event->accept();}
    void resizeEvent(QResizeEvent* event) override {QGraphicsView::resizeEvent(event);if(fitted) fit();}
    void mouseDoubleClickEvent(QMouseEvent* event) override {if(fitted) actual();else fit();event->accept();}
    void keyPressEvent(QKeyEvent* event) override {event->ignore();}
};
extern "C" {
void* foldera_canvas_create(void* parent,const char* background) {return new ImageCanvas(static_cast<QWidget*>(parent),QColor(QString::fromUtf8(background)));}
void foldera_canvas_destroy(void* canvas) {delete static_cast<ImageCanvas*>(canvas);}
void* foldera_canvas_item(void* canvas) {return static_cast<ImageCanvas*>(canvas)->item;}
void* foldera_canvas_movie(void* canvas) {return static_cast<ImageCanvas*>(canvas)->movie;}
int foldera_canvas_state(void* canvas) {const auto* c=static_cast<ImageCanvas*>(canvas);return (c->fitted?1:0)|(c->rotation<<8);}
void foldera_canvas_clear(void* canvas) {static_cast<ImageCanvas*>(canvas)->clear();}
void foldera_canvas_prepare(void* canvas,const char* path,const char* thumbnail,int width,int height,int allowUpscale) {static_cast<ImageCanvas*>(canvas)->prepare(QString::fromUtf8(path),QString::fromUtf8(thumbnail),QSize(width,height),allowUpscale!=0);}
void foldera_canvas_decoded(void* canvas,void* image,const char* error) {static_cast<ImageCanvas*>(canvas)->decoded(*static_cast<QImage*>(image),QString::fromUtf8(error));}
void foldera_canvas_command(void* canvas,int command,double factor,int allowUpscale) {auto* c=static_cast<ImageCanvas*>(canvas);c->allowUpscale=allowUpscale!=0;switch(command) {case 0:c->fit();break;case 1:c->actual();break;case 2:c->zoom(factor);break;case 3:c->rotateImage();break;case 4:c->notify();break;}}
}
#include "preview.moc"
