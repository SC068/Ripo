#include "announcements.h"
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
namespace Foldera {
namespace { constexpr qint64 responseLimit=256*1024; }
AnnouncementClient::AnnouncementClient(const QString& file, QObject* parent, const QUrl& url, int timeout)
    : QObject(parent), settingsFile(file), endpoint(url), timeoutMs(qMax(1,timeout)), manager(new QNetworkAccessManager(this)) {
    QSettings settings(settingsFile,QSettings::IniFormat);
    cached=settings.value("announcement/content").toString();
}
void AnnouncementClient::check() {
    if(pending)return;
    const bool local=endpoint.host()==QLatin1String("127.0.0.1")||endpoint.host()==QLatin1String("::1");
    if(!endpoint.isValid()||endpoint.host().isEmpty()||!endpoint.userInfo().isEmpty()
        ||(endpoint.scheme()!=QLatin1String("https")&&!(local&&endpoint.scheme()==QLatin1String("http")))) {
        emit failed();return;
    }
    QNetworkRequest request(endpoint);request.setRawHeader("Accept","application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,QNetworkRequest::AlwaysNetwork);
    auto* reply=manager->get(request);pending=reply;reply->setReadBufferSize(responseLimit+1);
    auto* timer=new QTimer(reply);timer->setSingleShot(true);
    connect(timer,&QTimer::timeout,reply,&QNetworkReply::abort);timer->start(timeoutMs);
    connect(reply,&QNetworkReply::readyRead,reply,[reply]{if(reply->bytesAvailable()>responseLimit)reply->abort();});
    connect(reply,&QNetworkReply::finished,this,[this,reply,timer]{
        timer->stop();pending=nullptr;reply->deleteLater();
        const auto status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto bytes=reply->readAll();QJsonParseError error;
        const auto document=QJsonDocument::fromJson(bytes,&error);const auto object=document.object();
        if(reply->error()!=QNetworkReply::NoError||status!=200||bytes.size()>responseLimit
            ||error.error!=QJsonParseError::NoError||!document.isObject()
            ||object.value("ok")!=QJsonValue(true)||object.value("protocol")!=QJsonValue(1)
            ||!object.value("announcement").isString()) {emit failed();return;}
        const auto text=object.value("announcement").toString().trimmed();
        const bool changed=text!=cached;cached=text;
        QSettings settings(settingsFile,QSettings::IniFormat);settings.setValue("announcement/content",cached);settings.sync();
        emit received(cached,changed);
    });
}
}
