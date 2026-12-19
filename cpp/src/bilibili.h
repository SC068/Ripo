#pragma once
#include "file_operations.h"
#include <QtCore/QMap>
#include <QtCore/QUrl>
class QWidget;
class QDialog;

namespace Foldera {
struct BiliResponse {
    QByteArray body;
    QUrl redirect;
    QList<QPair<QByteArray, QByteArray>> headers;
};
using BiliTransport =
    std::function<BiliResponse(const QUrl &, const QByteArray &, const QString &, qint64, const FileTask &)>;
FOLDERA_API bool biliTrustedUrl(const QUrl &url, bool media = false);
FOLDERA_API QString biliVideoLink(const QString &text);
FOLDERA_API BiliResponse biliRequest(const QUrl &url, const QByteArray &cookie = {},
                                     const QString &destination = {}, qint64 limit = 8 * 1024 * 1024,
                                     const FileTask &task = {});
FOLDERA_API QByteArray biliReadLogin(const QString &directory);
FOLDERA_API void biliSaveLogin(const QString &directory, const QByteArray &cookie);
FOLDERA_API QByteArray biliLoginCookies(const QJsonObject &poll,
                                        const QList<QPair<QByteArray, QByteArray>> &headers);
FOLDERA_API QString biliSrt(const QJsonArray &body);
FOLDERA_API QUrl biliSignedUrl(QUrl url, const QString &imageKey, const QString &subKey, qint64 timestamp);
FOLDERA_API QString biliFfmpeg();
FOLDERA_API QDialog *createBilibiliPartPicker(const QJsonObject &resolved, QWidget *parent = nullptr);
FOLDERA_API QWidget *createBilibiliAccount(const QString &directory, QWidget *parent = nullptr);
class FOLDERA_API BilibiliClient {
    QByteArray cookie;
    BiliTransport transport;
    QString imageKey, subKey;
    QJsonObject api(QUrl url, const FileTask &task, bool signedQuery = false);

  public:
    explicit BilibiliClient(QByteArray login = {}, BiliTransport network = biliRequest)
        : cookie(std::move(login)), transport(std::move(network)) {}
    QJsonObject resolve(const QString &link, const FileTask &task = {});
    QJsonObject streams(const QJsonObject &video, const FileTask &task = {});
    QJsonArray subtitles(const QJsonObject &video, const FileTask &task = {});
    static QJsonObject selectStreams(const QJsonObject &data);
    QJsonObject download(Catalog &catalog, const QString &link, qint64 root, const QString &folder,
                         const FileTask &task = {});
};
} // namespace Foldera
