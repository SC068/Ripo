#include "image_algorithms.h"
#include "../third_party/pillow/Imaging.h"
#include <algorithm>
#include <cmath>
#include <memory>
namespace Foldera {
namespace {
using Image = std::unique_ptr<ImagingMemoryInstance, decltype(&ImagingDelete)>;
int divide255(int value) {
    const auto adjusted = value + 128;
    return ((adjusted >> 8) + adjusted) >> 8;
}
QSize thumbnailSize(QSize size, int bound) {
    if (size.width() <= bound && size.height() <= bound)
        return size;
    int x = bound, y = bound;
    const double aspect = double(size.width()) / size.height();
    if (aspect <= 1) {
        const double value = y * aspect;
        const int low = int(std::floor(value)), high = int(std::ceil(value));
        x = qMax(1, std::abs(aspect - double(low) / y) <= std::abs(aspect - double(high) / y) ? low : high);
    } else {
        const double value = x / aspect;
        const int low = int(std::floor(value)), high = int(std::ceil(value));
        const double lowError = low == 0 ? 0 : std::abs(aspect - double(x) / low),
                     highError = std::abs(aspect - double(x) / high);
        y = qMax(1, lowError <= highError ? low : high);
    }
    return {x, y};
}
} // namespace
QImage thumbnailImage(const QImage &source, int bound) {
    if (source.isNull() || bound <= 0)
        return {};
    const auto size = thumbnailSize(source.size(), bound);
    if (size == source.size())
        return source;
    if (source.format() == QImage::Format_Indexed8 || source.format() == QImage::Format_Mono ||
        source.format() == QImage::Format_MonoLSB) {
        QImage result(size, QImage::Format_RGBA8888);
        for (int y = 0; y < size.height(); ++y) {
            auto *output = result.scanLine(y);
            const int sy = qMin(source.height() - 1, int((y + 0.5) * source.height() / size.height()));
            for (int x = 0; x < size.width(); ++x) {
                const auto pixel = source.pixel(
                    qMin(source.width() - 1, int((x + 0.5) * source.width() / size.width())), sy);
                output[x * 4] = qRed(pixel);
                output[x * 4 + 1] = qGreen(pixel);
                output[x * 4 + 2] = qBlue(pixel);
                output[x * 4 + 3] = qAlpha(pixel);
            }
        }
        return result;
    }
    const bool alpha = source.hasAlphaChannel();
    const auto input = source.convertToFormat(QImage::Format_RGBA8888);
    Image original(
        ImagingNewDirty(alpha ? IMAGING_MODE_RGBA : IMAGING_MODE_RGB, input.width(), input.height()),
        ImagingDelete);
    if (!original)
        return {};
    for (int y = 0; y < input.height(); ++y) {
        const auto *src = input.constScanLine(y);
        auto *dst = reinterpret_cast<uchar *>(original->image[y]);
        for (int x = 0; x < input.width(); ++x) {
            const int a = alpha ? src[x * 4 + 3] : 255;
            for (int c = 0; c < 3; ++c)
                dst[x * 4 + c] = uchar(alpha ? divide255(src[x * 4 + c] * a) : src[x * 4 + c]);
            dst[x * 4 + 3] = uchar(a);
        }
    }
    float box[4]{0, 0, float(input.width()), float(input.height())};
    const int factorX = alpha ? 1 : qMax(1, int(double(input.width()) / size.width() / 2)),
              factorY = alpha ? 1 : qMax(1, int(double(input.height()) / size.height() / 2));
    if (factorX > 1 || factorY > 1) {
        int region[4]{0, 0, input.width(), input.height()};
        Image reduced(ImagingReduce(original.get(), factorX, factorY, region), ImagingDelete);
        if (!reduced)
            return {};
        original = std::move(reduced);
        box[2] /= factorX;
        box[3] /= factorY;
    }
    Image resized(
        ImagingResample(original.get(), size.width(), size.height(), IMAGING_TRANSFORM_BICUBIC, box),
        ImagingDelete);
    if (!resized)
        return {};
    QImage result(size, alpha ? QImage::Format_RGBA8888 : QImage::Format_RGBX8888);
    for (int y = 0; y < size.height(); ++y) {
        const auto *src = reinterpret_cast<const uchar *>(resized->image[y]);
        auto *dst = result.scanLine(y);
        for (int x = 0; x < size.width(); ++x) {
            const int a = alpha ? src[x * 4 + 3] : 255;
            for (int c = 0; c < 3; ++c)
                dst[x * 4 + c] = uchar(alpha && a != 0 && a != 255 ? qMin(255, int(src[x * 4 + c]) * 255 / a)
                                                                   : src[x * 4 + c]);
            dst[x * 4 + 3] = uchar(a);
        }
    }
    return result;
}
QJsonArray imagePalette(const QImage &image) {
    if (image.isNull())
        return {};
    const auto rgba = image.convertToFormat(QImage::Format_RGBA8888);
    QImage composite(image.size(), QImage::Format_RGBX8888);
    const int background[3]{50, 52, 58};
    for (int y = 0; y < rgba.height(); ++y) {
        const auto *src = rgba.constScanLine(y);
        auto *dst = composite.scanLine(y);
        for (int x = 0; x < rgba.width(); ++x) {
            const int alpha = src[x * 4 + 3];
            for (int c = 0; c < 3; ++c)
                dst[x * 4 + c] = uchar(divide255(background[c] * (255 - alpha) + src[x * 4 + c] * alpha));
            dst[x * 4 + 3] = 255;
        }
    }
    const auto sample = thumbnailImage(composite, 80);
    if (sample.isNull())
        return {};
    QByteArray pixels;
    pixels.reserve(sample.width() * sample.height() * 4);
    for (int y = 0; y < sample.height(); ++y)
        pixels.append(reinterpret_cast<const char *>(sample.constScanLine(y)), sample.width() * 4);
    unsigned char palette[15]{};
    int counts[5]{};
    const auto length = foldera_quantize_palette(reinterpret_cast<const unsigned char *>(pixels.constData()),
                                                 sample.width() * sample.height(), palette, counts);
    QList<int> order;
    for (int i = 0; i < length; ++i)
        if (counts[i])
            order.append(i);
    std::sort(order.begin(), order.end(),
              [&](int a, int b) { return counts[a] == counts[b] ? a > b : counts[a] > counts[b]; });
    QJsonArray result;
    for (const auto i : order)
        result.append(QColor(palette[i * 3], palette[i * 3 + 1], palette[i * 3 + 2]).name());
    return result;
}
} // namespace Foldera
