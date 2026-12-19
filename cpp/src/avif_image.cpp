#include "deployment.h"
#include "avif_image.h"
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QLibrary>
#include <limits>
namespace Foldera {
namespace {
struct Codec {
    QLibrary library{Deployment::packaged()?Deployment::root()+"/libvips-42.dll":QString::fromUtf8(FOLDERA_AVIF_LIBRARY)};
    using Init = int (*)(const char *);
    using Load = void *(*)(const char *, ...);
    using Get = int (*)(void *);
    using Write = int (*)(void *, const char *, void **, size_t *, ...);
    using Free = void (*)(void *);
    Load load = nullptr;
    Get width = nullptr, height = nullptr;
    Write write = nullptr;
    Free unref = nullptr, free = nullptr;
    Codec() {
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load())
            return;
        const auto init = reinterpret_cast<Init>(library.resolve("vips_init"));
        load = reinterpret_cast<Load>(library.resolve("vips_image_new_from_file"));
        width = reinterpret_cast<Get>(library.resolve("vips_image_get_width"));
        height = reinterpret_cast<Get>(library.resolve("vips_image_get_height"));
        write = reinterpret_cast<Write>(library.resolve("vips_image_write_to_buffer"));
        unref = reinterpret_cast<Free>(library.resolve("g_object_unref"));
        free = reinterpret_cast<Free>(library.resolve("g_free"));
        if (!init || !load || !width || !height || !write || !unref || !free || init("Foldera"))
            load = nullptr;
    }
};
} // namespace
QImage readAvifImage(const QString &path, QSize *dimensions, bool dimensionsOnly) {
    static Codec codec;
    if (!codec.load)
        return {};
    void *image = codec.load(path.toUtf8().constData(), nullptr);
    if (!image)
        return {};
    const QSize size(codec.width(image), codec.height(image));
    if (dimensions)
        *dimensions = size;
    QImage result;
    if (!dimensionsOnly && size.width() > 0 && size.height() > 0 &&
        quint64(size.width()) * size.height() <= 180000000) {
        void *bytes = nullptr;
        size_t length = 0;
        if (codec.write(image, ".png", &bytes, &length, nullptr) == 0 &&
            length <= size_t(std::numeric_limits<int>::max()))
            result = QImage::fromData(static_cast<const uchar *>(bytes), int(length), "PNG");
        if (bytes)
            codec.free(bytes);
    }
    codec.unref(image);
    return result;
}
} // namespace Foldera
