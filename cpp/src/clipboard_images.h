#pragma once
#include "file_operations.h"
#include <QtGui/QImage>
class QMimeData;
namespace Foldera {
struct ClipboardImage {QString url,name;QImage image;};
class FOLDERA_API ClipboardImages {
public:
    static QStringList links(const QMimeData& mime);
    static QJsonObject indexExisting(Catalog& catalog,const QString& path,const QString& base,qint64 root,const QString& source,const QString& note,const QString& logical={});
    static QJsonObject importImages(Catalog& catalog,const QList<ClipboardImage>& items,const QString& target,qint64 root,const FileTask& task={});
};
}
