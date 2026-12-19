#pragma once
#include "native.h"
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QUrl>
class QNetworkAccessManager;
class QNetworkReply;
namespace Foldera {
class FOLDERA_API AnnouncementClient final : public QObject {
    Q_OBJECT
    QString settingsFile, cached;
    QUrl endpoint;
    int timeoutMs;
    QNetworkAccessManager* manager;
    QPointer<QNetworkReply> pending;
public:
    explicit AnnouncementClient(const QString& settingsFile, QObject* parent=nullptr,
        const QUrl& endpoint=QUrl(QStringLiteral("https://43.103.46.215/api/announcement")), int timeoutMs=10000);
    QString content() const { return cached; }
    bool checking() const { return !pending.isNull(); }
    void check();
signals:
    void received(const QString& content, bool changed);
    void failed();
};
}
