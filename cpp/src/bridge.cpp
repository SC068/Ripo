#include "native.h"
#include "dds_image.h"
#include "avif_image.h"
#include <QtGui/QImageReader>
#include <QtGui/QImage>
#include <QtCore/QSize>
#include <QtCore/QFileInfo>
#include <cstdlib>

extern "C" {
int foldera_abi_version() {return 1;}
const char* foldera_qt_version() {return QT_VERSION_STR;}
void foldera_free(void* memory) {std::free(memory);}
void* foldera_read_image(const char* source,int maxWidth,int maxHeight,int autoTransform) {
    QImageReader reader(QString::fromUtf8(source));reader.setAutoTransform(autoTransform!=0);
    const auto size=reader.size();
    if(maxWidth>0 && maxHeight>0 && size.isValid() && (size.width()>maxWidth||size.height()>maxHeight)) reader.setScaledSize(size.scaled({maxWidth,maxHeight},Qt::KeepAspectRatio));
    auto image=reader.read();if(image.isNull()&&QFileInfo(QString::fromUtf8(source)).suffix().compare("dds",Qt::CaseInsensitive)==0) {image=Foldera::readDdsImage(QString::fromUtf8(source));if(maxWidth>0&&maxHeight>0&&(image.width()>maxWidth||image.height()>maxHeight)) image=image.scaled(maxWidth,maxHeight,Qt::KeepAspectRatio,Qt::SmoothTransformation);}if(image.isNull()&&QFileInfo(QString::fromUtf8(source)).suffix().compare("avif",Qt::CaseInsensitive)==0) {image=Foldera::readAvifImage(QString::fromUtf8(source));if(maxWidth>0&&maxHeight>0&&(image.width()>maxWidth||image.height()>maxHeight)) image=image.scaled(maxWidth,maxHeight,Qt::KeepAspectRatio,Qt::SmoothTransformation);}return new QImage(std::move(image));
}
void foldera_image_destroy(void* image) {delete static_cast<QImage*>(image);}
}


#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <memory>
#include <QtCore/QTimer>

extern "C" void* foldera_server_create(void* parent,const char* name,FolderaRequest handler,void* user) {
    auto* server=new QLocalServer(static_cast<QObject*>(parent));
    server->setSocketOptions(QLocalServer::UserAccessOption);
    QObject::connect(server,&QLocalServer::newConnection,server,[server,handler,user]() {
        while(server->hasPendingConnections()) {
            auto* socket=server->nextPendingConnection();
            auto* timeout=new QTimer(socket);timeout->setSingleShot(true);timeout->setInterval(server->property("foldera.request_timeout").isValid()?server->property("foldera.request_timeout").toInt():5000);QObject::connect(timeout,&QTimer::timeout,socket,[socket]{socket->abort();socket->deleteLater();});timeout->start();
            auto buffer=std::make_shared<QByteArray>();
            auto receive=[socket,buffer,handler,user,server,timeout]() {
                if(socket->property("foldera.handled").toBool())return;
                buffer->append(socket->readAll());if(buffer->size()>(server->property("foldera.max_request").isValid()?server->property("foldera.max_request").toInt():524288)) {socket->abort();return;}
                const auto end=buffer->indexOf('\n');if(end<0) return;
                socket->setProperty("foldera.handled",true);timeout->stop();const auto request=buffer->left(end);auto* reply=static_cast<const char*>(handler(request.constData(),user));
                socket->write(reply?QByteArray(reply):QByteArray("{\"ok\":false,\"error\":\"Local request failed\"}"));
                socket->write("\n");socket->flush();socket->disconnectFromServer();
            };
            QObject::connect(socket,&QLocalSocket::readyRead,socket,receive);
            QObject::connect(socket,&QLocalSocket::disconnected,socket,&QObject::deleteLater);
            if(socket->bytesAvailable()) receive();
        }
    });
    server->listen(QString::fromUtf8(name));return server;
}


#include <QtCore/QLockFile>
#include <QtCore/QFile>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QThread>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
extern "C" {
int foldera_instance_notify(const char* channel,const char* data,const char* mapping,int background) {
    QLocalSocket socket;socket.connectToServer(QString::fromUtf8(channel));if(!socket.waitForConnected(200)) return 0;
#ifdef Q_OS_WIN
    if(!background) {QFile file(QDir(QString::fromUtf8(data)).filePath("application.lock"));if(file.open(QIODevice::ReadOnly)) AllowSetForegroundWindow(file.readLine().trimmed().toUInt());}
#else
    Q_UNUSED(data)
#endif
    const auto library=QString::fromUtf8(mapping);const QJsonObject message{{"action",background&&library.isEmpty()?"ping":"activate"},{"library",library.isEmpty()?QJsonValue(QJsonValue::Null):QJsonValue(library)}};
    socket.write(QJsonDocument(message).toJson(QJsonDocument::Compact)+"\n");socket.flush();const bool delivered=!socket.bytesToWrite()||socket.waitForBytesWritten(500);socket.disconnectFromServer();return delivered?1:0;
}
int foldera_instance_acquire(void* lock,const char* channel,const char* data,const char* mapping,int background,int timeoutMs) {
    auto* file=static_cast<QLockFile*>(lock);if(file->tryLock(100)) return 1;
    QElapsedTimer timer;timer.start();while(timer.elapsed()<timeoutMs) {if(foldera_instance_notify(channel,data,mapping,background)) return 0;if(file->tryLock(0)) return 1;QThread::msleep(50);}return -1;
}
}
