#pragma once
#include "file_operations.h"
#include <QtGui/QImage>
class QScreen;
class QWidget;
namespace Foldera {
class FOLDERA_API Screenshots {
public:
    static QJsonObject save(Catalog& catalog,qint64 root,const QImage& image,const FileTask& task={});
    static QWidget* showFeedback(QScreen* screen,QWidget* owner);
};
}
