#include "dds_image.h"
#include <QtCore/QFile>
#include <QtCore/QtEndian>
#include <algorithm>
#include <cmath>
extern "C" void foldera_decode_bcn(int, const unsigned char *, unsigned char *, int);
namespace Foldera {
namespace {
quint32 number(const QByteArray &bytes, int offset) {
    return qFromLittleEndian<quint32>(bytes.constData() + offset);
}
int component(quint32 value, quint32 mask, int fallback) {
    if (!mask)
        return fallback;
    while (!(mask & 1)) {
        mask >>= 1;
        value >>= 1;
    }
    return int((quint64(value & mask) * 255) / mask);
}
} // namespace
QImage readDdsImage(const QString &path, QSize *dimensions, bool dimensionsOnly) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const auto header = file.read(128);
    if (header.size() != 128 || header.first(4) != "DDS " || number(header, 4) != 124)
        return {};
    const auto width = number(header, 16), height = number(header, 12);
    if (!width || !height || width > 300000 || height > 300000)
        return {};
    if (dimensions)
        *dimensions = QSize(int(width), int(height));
    if (dimensionsOnly)
        return {};
    if (quint64(width) * height > 180000000)
        return {};
    const auto flags = number(header, 80), bits = number(header, 88);
    auto code = header.sliced(84, 4);
    int compression = 0;
    bool signedMode = false, rawRgba = false;
    const bool palette = (flags & 32) != 0, luminance = (flags & 0x20000) != 0, alpha = (flags & 1) != 0;
    if (flags & 4) {
        if (code == "DXT1")
            compression = 1;
        else if (code == "DXT3")
            compression = 2;
        else if (code == "DXT5")
            compression = 3;
        else if (code == "BC4U" || code == "ATI1")
            compression = 4;
        else if (code == "BC5U" || code == "ATI2" || code == "BC5S") {
            compression = 5;
            signedMode = code == "BC5S";
        } else if (code == "DX10") {
            const auto extra = file.read(20);
            if (extra.size() != 20)
                return {};
            const auto format = number(extra, 0);
            if (format >= 70 && format <= 72)
                compression = 1;
            else if (format >= 73 && format <= 75)
                compression = 2;
            else if (format >= 76 && format <= 78)
                compression = 3;
            else if (format == 79 || format == 80)
                compression = 4;
            else if (format >= 82 && format <= 84) {
                compression = 5;
                signedMode = format == 84;
            } else if (format == 95 || format == 96) {
                compression = 6;
                signedMode = format == 96;
            } else if (format >= 97 && format <= 99)
                compression = 7;
            else if (format >= 27 && format <= 29)
                rawRgba = true;
            else
                return {};
        } else
            return {};
    }
    if (!compression) {
        if (palette) {
            const auto table = file.read(1024);
            if (table.size() != 1024)
                return {};
            QImage result(int(width), int(height), QImage::Format_Indexed8);
            if (result.isNull())
                return {};
            QList<QRgb> colors;
            for (int i = 0; i < 256; ++i)
                colors.append(qRgba(uchar(table[i * 4]), uchar(table[i * 4 + 1]), uchar(table[i * 4 + 2]),
                                    uchar(table[i * 4 + 3])));
            result.setColorTable(colors);
            for (quint32 y = 0; y < height; ++y)
                if (file.read(reinterpret_cast<char *>(result.scanLine(int(y))), width) != width)
                    return {};
            return result;
        }
        const int bytes = rawRgba ? 4 : int(bits / 8);
        if (bytes < 1 || bytes > 4 || (!rawRgba && !(flags & 64) && !luminance))
            return {};
        QImage result(int(width), int(height),
                      luminance && bytes == 1 ? QImage::Format_Grayscale8
                      : rawRgba || alpha      ? QImage::Format_RGBA8888
                                              : QImage::Format_RGBX8888);
        if (result.isNull())
            return {};
        quint32 masks[4]{number(header, 92), number(header, 96), number(header, 100), number(header, 104)};
        for (quint32 y = 0; y < height; ++y) {
            const auto line = file.read(qint64(width) * bytes);
            if (line.size() != qint64(width) * bytes)
                return {};
            auto *out = result.scanLine(int(y));
            if (luminance && bytes == 1) {
                std::copy_n(reinterpret_cast<const uchar *>(line.constData()), width, out);
                continue;
            }
            for (quint32 x = 0; x < width; ++x) {
                const auto *pixel = reinterpret_cast<const uchar *>(line.constData() + quint64(x) * bytes);
                if (rawRgba)
                    std::copy_n(pixel, 4, out + x * 4);
                else if (luminance && bytes == 2) {
                    out[x * 4] = out[x * 4 + 1] = out[x * 4 + 2] = pixel[0];
                    out[x * 4 + 3] = pixel[1];
                } else {
                    quint32 value = 0;
                    for (int i = 0; i < bytes; ++i)
                        value |= quint32(pixel[i]) << (8 * i);
                    for (int i = 0; i < 4; ++i)
                        out[x * 4 + i] = uchar(component(value, masks[i], i == 3 ? 255 : 0));
                    if (!alpha)
                        out[x * 4 + 3] = 255;
                }
            }
        }
        return result;
    }
    const int blockSize = compression == 1 || compression == 4 ? 8 : 16;
    const qint64 blocksX = (width + 3) / 4, blocksY = (height + 3) / 4;
    if (blocksX * blocksY * blockSize > file.size() - file.pos())
        return {};
    QImage result(int(width), int(height),
                  compression == 4                       ? QImage::Format_Grayscale8
                  : compression == 5 || compression == 6 ? QImage::Format_RGBX8888
                                                         : QImage::Format_RGBA8888);
    if (result.isNull())
        return {};
    for (quint32 by = 0; by < height; by += 4) {
        const auto row = file.read(blocksX * blockSize);
        if (row.size() != blocksX * blockSize)
            return {};
        for (quint32 bx = 0; bx < width; bx += 4) {
            const auto *input = row.constData() + quint64(bx / 4) * blockSize;
            alignas(8) uchar output[64]{};
            foldera_decode_bcn(compression, reinterpret_cast<const uchar *>(input), output, signedMode);
            for (quint32 y = 0; y < 4 && by + y < height; ++y) {
                auto *out = result.scanLine(int(by + y));
                for (quint32 x = 0; x < 4 && bx + x < width; ++x) {
                    const int index = int(y * 4 + x);
                    if (compression == 4)
                        out[bx + x] = output[index];
                    else {
                        std::copy_n(output + index * 4, 4, out + (bx + x) * 4);
                        if (compression == 5 || compression == 6)
                            out[(bx + x) * 4 + 3] = 255;
                    }
                }
            }
        }
    }
    return result;
}
} // namespace Foldera
