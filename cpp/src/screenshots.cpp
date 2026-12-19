#include "screenshots.h"
#include "clipboard_images.h"
#include "main_window.h"
#include "ui_language.h"
#include "ui_theme.h"
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QVariantAnimation>
#include <QtGui/QCursor>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtGui/QResizeEvent>
namespace Foldera {
namespace {
class ScreenshotFeedback final : public QWidget {
    QVariantAnimation flash;
    qreal opacity=0;
public:
    ScreenshotFeedback():QWidget(nullptr,Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::WindowTransparentForInput|Qt::WindowDoesNotAcceptFocus) {
        setObjectName("screenshotFeedback");
        setAttribute(Qt::WA_TranslucentBackground);setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);setAttribute(Qt::WA_DeleteOnClose);setFocusPolicy(Qt::NoFocus);
        const int fade=Theme::metric("screenshot_flash_fade_ms"),duration=fade*2+Theme::metric("screenshot_flash_hold_ms");
        flash.setDuration(duration);flash.setStartValue(0.0);flash.setKeyValueAt(qreal(fade)/duration,1.0);flash.setKeyValueAt(1-qreal(fade)/duration,1.0);flash.setEndValue(0.0);
        connect(&flash,&QVariantAnimation::valueChanged,this,[this](const QVariant& value){opacity=value.toReal();update();});
        connect(&flash,&QVariantAnimation::finished,this,&QWidget::close);
    }
    void start() {show();flash.start();}
protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);const int width=Theme::metric("screenshot_flash_width");
        setMask(QRegion(rect()).subtracted(QRegion(rect().adjusted(width,width,-width,-width))));
    }
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);painter.setOpacity(opacity);
        const int width=Theme::metric("screenshot_flash_width");const QColor blue(Theme::color("screenshot_flash"));
        painter.fillRect(QRect(0,0,this->width(),width),blue);painter.fillRect(QRect(0,height()-width,this->width(),width),blue);
        painter.fillRect(QRect(0,width,width,height()-width*2),blue);painter.fillRect(QRect(this->width()-width,width,width,height()-width*2),blue);
    }
};
}
QWidget* Screenshots::showFeedback(QScreen* screen,QWidget* owner) {
    if(!screen)return nullptr;
    // Keep the flash independent of a hidden or minimized main window.
    auto* feedback=new ScreenshotFeedback;feedback->winId();feedback->windowHandle()->setScreen(screen);feedback->setGeometry(screen->geometry());
    if(owner)QObject::connect(owner,&QObject::destroyed,feedback,&QWidget::close);
    QObject::connect(screen,&QObject::destroyed,feedback,&QWidget::close);
    feedback->start();return feedback;
}
QJsonObject Screenshots::save(Catalog& catalog,qint64 root,const QImage& image,const FileTask& task) {
    if(image.isNull()) throw Error(I18n::text("screenshot.failed"));
    QString base;for(const auto& library:catalog.roots())if(library.value("id").toInteger()==root)base=library.value("path").toString();
    if(base.isEmpty()) throw Error(I18n::text("screenshot.library_required"));
    ClipboardImage item;item.image=image;item.name=I18n::text("screenshot.name")+' '+QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss-zzz");
    auto result=ClipboardImages::importImages(catalog,{item},base,root,task);
    if(result.value("count").toInt()!=1) {
        const auto errors=result.value("errors").toArray();
        throw Error(errors.isEmpty()?I18n::text("screenshot.failed"):errors.first().toObject().value("error").toString());
    }
    try {
        const auto file=result.value("files").toArray().first().toObject();auto id=file.value("id");
        if(id.isUndefined()) {
            const auto rows=catalog.query("SELECT id FROM assets WHERE root_id=? AND rel_path=?",{root,QDir(base).relativeFilePath(file.value("path").toString())});
            if(rows.isEmpty()) throw Error(I18n::text("screenshot.failed"));id=rows.first().value("id");
        }
        catalog.execute("UPDATE assets SET screenshot=1 WHERE id=? AND root_id=?",{id,root});catalog.commit();result["id"]=id;
    } catch(...) {FileOperations(catalog).undoImport(result);throw;}
    return result;
}
void MainWindow::takeScreenshot() {
    if(exiting||closed||screenshotPending) return;
    if(!session.activeLibrary()) {restore();notice->display(I18n::text("screenshot.library_required"));return;}
    auto* target=QGuiApplication::screenAt(QCursor::pos());
    if(!target) {reportError(I18n::text("screenshot.failed"));return;}
    const QPointer<QScreen> screen=target;const auto root=session.activeLibrary();screenshotPending=true;
    // Remove the previous success flash before another capture can sample it.
    const bool hadFeedback=screenshotFeedback&&screenshotFeedback->isVisible();
    if(screenshotFeedback) {screenshotFeedback->hide();screenshotFeedback->deleteLater();screenshotFeedback=nullptr;}
    auto* popup=QApplication::activePopupWidget();if(popup)popup->close();
    auto failed=[this](const QString& message) {
        screenshotPending=false;reportError(message,I18n::text("screenshot.failed"));
        if(!isVisible()&&tray)tray->showMessage(I18n::text("screenshot.name"),I18n::text("screenshot.failed"),QSystemTrayIcon::Warning,4000);
    };
    QTimer::singleShot(popup||hadFeedback?100:0,this,[this,screen,root,failed] {
        if(exiting||closed) {screenshotPending=false;return;}
        const auto image=screen?screen->grabWindow(0).toImage():QImage();
        if(image.isNull()) {failed(I18n::text("screenshot.failed"));return;}
        session.enqueue([root,image](Catalog& catalog,const FileTask& task){return Screenshots::save(catalog,root,image,task);},
            [this,root,screen](const QJsonObject&){screenshotPending=false;if(!exiting&&!closed)screenshotFeedback=Screenshots::showFeedback(screen,this);if(root==session.activeLibrary())notice->display(I18n::text("screenshot.saved"));if(!isVisible()&&tray)tray->showMessage(I18n::text("screenshot.name"),I18n::text("screenshot.saved"),QSystemTrayIcon::Information,2500);},
            I18n::text("screenshot.name"),root,false,false,failed);
    });
}
}
