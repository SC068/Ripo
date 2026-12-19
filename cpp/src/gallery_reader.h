#pragma once
#include "library.h"
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtCore/QTimer>
namespace Foldera {
// Only disposable, read-only work runs here. Abandoned reads cannot block navigation or shutdown.
class FOLDERA_API GalleryReader final:public QObject {
    Q_OBJECT
    QPointer<QProcess> process;
    QTimer deadline;
    QByteArray output;
    int requestId=0;
    bool busy=false;
    void ensureProcess();
    void fail(const QString& message);
public:
    explicit GalleryReader(QObject* parent=nullptr,int timeoutMs=10000);
    ~GalleryReader() override;
    void start(int id,const QJsonObject& request);
    void cancel();
    static bool isWorker(int argc,char** argv);
    static int runWorker(int argc,char** argv);
signals:
    void finished(int id,const Rows& rows,const QString& error);
};
}
