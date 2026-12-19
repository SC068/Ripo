#include "quick_preview.h"
#include "ui_theme.h"
#include "image_preload.h"
#include "media_metadata.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QtCore/QFutureWatcher>
#include <QtCore/QThreadPool>
#include <QtWidgets/QVBoxLayout>
namespace Foldera {
namespace {
QThreadPool &quickPool() {
    static QThreadPool pool;
    static const bool configured = [] {
        pool.setMaxThreadCount(2);
        return true;
    }();
    Q_UNUSED(configured);
    return pool;
}
} // namespace
QuickImagePreview::QuickImagePreview(QWidget *parent) : QFrame(parent) {
    setObjectName("quickImagePreview");

    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    canvas = static_cast<QGraphicsView *>(foldera_canvas_create(this, Theme::color("canvas").toUtf8().constData()));
    canvas->setProperty("uiCanvas",true);
    canvas->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(canvas);
    error = new QLabel;
    error->setAlignment(Qt::AlignCenter);
    error->setWordWrap(true);
    error->hide();
    layout->addWidget(error);
    connect(canvas, SIGNAL(loadFailed(QString)), this, SLOT(failed(QString)));
    hide();
}
QuickImagePreview::~QuickImagePreview() { release(); }
void QuickImagePreview::failed(const QString &message) {
    canvas->hide();
    error->setText(message);
    error->show();
}
void QuickImagePreview::reposition() {
    const auto bounds = parentWidget()->rect();
    const auto width = qRound(bounds.width() * .72), height = qRound(bounds.height() * .78);
    setGeometry((bounds.width() - width) / 2, (bounds.height() - height) / 2, width, height);
}
void QuickImagePreview::showImage(const QString &path, const QString &thumbnail) {
    release();
    error->hide();
    canvas->show();
    reposition();
    show();
    raise();

    const auto preload=preloadedImage(path);
    foldera_canvas_prepare(canvas, path.toUtf8().constData(),
        preload.has_value() && preload->isFinished() ? "" : thumbnail.toUtf8().constData(), 0, 0, 1);
    if(preload.has_value()) {
        if(preload->isFinished()) {auto image=preload->result();foldera_canvas_decoded(canvas,&image,"");return;}
        const auto current=generation;
        auto* watcher=new QFutureWatcher<QImage>(this);
        connect(watcher,&QFutureWatcher<QImage>::finished,this,[this,watcher,current,path,thumbnail] {
            auto image=watcher->result();watcher->deleteLater();
            if(current!=generation) return;
            if(image.isNull()) showImage(path,thumbnail);
            else foldera_canvas_decoded(canvas,&image,"");
        });
        watcher->setFuture(*preload);return;
    }
    const auto current = generation;
    cancelled = std::make_shared<std::atomic_bool>(false);
    const auto token = cancelled;
    auto *watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, current, watcher] {
        auto image = watcher->result();
        watcher->deleteLater();
        if (current == generation)
            foldera_canvas_decoded(canvas, &image, "");
    });
    watcher->setFuture(QtConcurrent::run(&quickPool(), [path, token] {
        if (token->load())
            return QImage();
        auto *image = static_cast<QImage *>(foldera_read_image(path.toUtf8().constData(), 14000, 14000, 1));
        auto result = image ? *image : QImage();
        foldera_image_destroy(image);
        if (result.isNull() && !token->load())
            result = readCompositePsd(path);
        return result;
    }));
}
void QuickImagePreview::release() {
    ++generation;
    if (cancelled)
        cancelled->store(true);
    hide();
    foldera_canvas_clear(canvas);
}
} // namespace Foldera
