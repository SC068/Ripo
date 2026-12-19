#include "image_preload.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QtCore/QCache>
#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QFileInfo>
#include <QtCore/QFutureWatcher>
#include <QtCore/QThreadPool>
#include <QtGui/QImageReader>

namespace Foldera {
namespace {
QString keyFor(const QString &path) {
    const QFileInfo info(path);
    return info.absoluteFilePath() + '\n' + QString::number(info.size()) + '/' +
           QString::number(info.lastModified().toMSecsSinceEpoch());
}
struct Preloads {
    QCache<QString, QImage> cache{96 * 1024}; // KiB, decoded pixels.
    QString activeKey;
    QFuture<QImage> active;
    QThreadPool pool;
    Preloads() {
        pool.setMaxThreadCount(1);
        pool.setThreadPriority(QThread::LowestPriority);
    }
};
Preloads &state() {
    static Preloads value;
    return value;
}
} // namespace
std::optional<QFuture<QImage>> preloadedImage(const QString &path) {
    auto &s = state();
    const auto key = keyFor(path);
    if (auto *image = s.cache.object(key))
        return QtFuture::makeReadyValueFuture(*image);
    if (s.activeKey == key && s.active.isStarted() && (!s.active.isFinished() || !s.active.result().isNull()))
        return s.active;
    return {};
}
void preloadImage(const QString &path) {
    auto &s = state();
    // Do not queue speculative work or perform network I/O on hover.
    if (path.startsWith("//") || path.startsWith("\\"))
        return;
    if (!s.activeKey.isEmpty())
        return;
    const auto key = keyFor(path);
    if (s.cache.contains(key))
        return;
    s.activeKey = key;
    auto *watcher = new QFutureWatcher<QImage>(QCoreApplication::instance());
    QObject::connect(watcher, &QFutureWatcher<QImage>::finished, watcher, [watcher, key, path] {
        auto &s = state();
        const auto image = watcher->result();
        const auto cost = (image.sizeInBytes() + 1023) / 1024;
        if (!image.isNull() && cost <= s.cache.maxCost() && keyFor(path) == key)
            s.cache.insert(key, new QImage(image), int(cost));
        s.activeKey.clear();
        s.active = {};
        watcher->deleteLater();
    });
    s.active = QtConcurrent::run(&s.pool, [path] {
        const QFileInfo info(path);
        if (!info.isFile() || info.size() > 32 * 1024 * 1024)
            return QImage();
        QImageReader reader(path);
        const auto size = reader.size();
        // Unknown/large formats remain demand-loaded; no reduced-quality cache.
        if (!size.isValid() || qint64(size.width()) * size.height() > 16 * 1024 * 1024)
            return QImage();
        auto *decoded = static_cast<QImage *>(foldera_read_image(path.toUtf8().constData(), 14000, 14000, 1));
        const auto image = decoded ? *decoded : QImage();
        foldera_image_destroy(decoded);
        return image;
    });
    watcher->setFuture(s.active);
}
} // namespace Foldera
