#include "bilibili.h"
#include "deployment.h"
#include <QtCore/QCryptographicHash>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QTimer>
#include <QtCore/QUrlQuery>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkCookie>
#include <QtNetwork/QNetworkReply>
#ifdef Q_OS_WIN
#include <windows.h>
#include <wincrypt.h>
#endif
namespace Foldera {
namespace {
bool domain(const QString &host, const QString &suffix) {
    return host == suffix || host.endsWith('.' + suffix);
}
const QStringList cookieNames{"SESSDATA", "bili_jct", "DedeUserID", "DedeUserID__ckMd5",
                              "sid",      "buvid3",   "buvid4"};
} // namespace
bool biliTrustedUrl(const QUrl &url, bool media) {
    if (url.scheme() != "https" || !url.userInfo().isEmpty() || (url.port() != -1 && url.port() != 443))
        return false;
    const auto host = url.host().toLower();
    return media ? (domain(host, "bilivideo.com") || domain(host, "bilivideo.cn") ||
                    domain(host, "hdslb.com") || domain(host, "bilibili.com"))
                 : QStringList{"api.bilibili.com",
                               "passport.bilibili.com",
                           "account.bilibili.com",
                               "www.bilibili.com",
                               "m.bilibili.com",
                               "space.bilibili.com",
                               "bilibili.com",
                               "b23.tv",
                               "bili2233.cn"}
                       .contains(host);
}
QString biliVideoLink(const QString &text) {
    auto value = text.trimmed();
    if (value.size() > 16384)
        return {};
    const auto raw = QRegularExpression("^(BV[0-9A-Za-z]{10}|av[1-9][0-9]{0,15})$",
                                        QRegularExpression::CaseInsensitiveOption)
                         .match(value);
    if (raw.hasMatch())
        return "https://www.bilibili.com/video/" + value;
    const auto matches =
        QRegularExpression("https?://[^\\s<>\"'，。；]+", QRegularExpression::CaseInsensitiveOption)
            .globalMatch(value);
    auto it = matches;
    while (it.hasNext()) {
        auto candidate = it.next().captured();
        while (candidate.endsWith(')') || candidate.endsWith(QChar(0xff09)))
            candidate.chop(1);
        QUrl url(candidate);
        if (url.scheme() == "http")
            url.setScheme("https");
        if (!biliTrustedUrl(url))
            continue;
        const auto host = url.host().toLower();
        if (host == "space.bilibili.com") {
            const auto m = QRegularExpression("^/([1-9][0-9]*)/lists/([1-9][0-9]*)/?$").match(url.path());
            if (m.hasMatch())
                return "https://www.bilibili.com/lists/" + m.captured(1) + "?sid=" + m.captured(2) +
                       "&type=" + (QUrlQuery(url).queryItemValue("type") == "series" ? "series" : "season");
            continue;
        }
        if (host == "b23.tv" || host == "bili2233.cn") {
            if (url.path().size() > 1)
                return url.toString();
            continue;
        }
        if ((host == "www.bilibili.com" || host == "bilibili.com") &&
            (QRegularExpression("^/lists/[1-9][0-9]*/?$").match(url.path()).hasMatch() ||
             QRegularExpression("^/medialist/play/[1-9][0-9]*/?$").match(url.path()).hasMatch())) {
            const QUrlQuery q(url);
            const auto sid = q.queryItemValue(url.path().startsWith("/lists/") ? "sid" : "business_id");
            if (sid.toLongLong() > 0 &&
                (!url.path().startsWith("/medialist/") ||
                 QStringList{"space_collection", "space_series"}.contains(q.queryItemValue("business"))))
                return url.toString();
            continue;
        }
        if (!QRegularExpression("^/video/(?:BV[0-9A-Za-z]{10}|av[1-9][0-9]{0,15})(?:/|$)",
                                QRegularExpression::CaseInsensitiveOption)
                 .match(url.path())
                 .hasMatch())
            continue;
        QUrl result("https://www.bilibili.com" + url.path());
        QUrlQuery input(url), query;
        const auto part = input.queryItemValue("p");
        if (!part.isEmpty()) {
            bool ok = false;
            const int page = part.toInt(&ok);
            if (!ok || page < 1 || page > 100000)
                return {};
            query.addQueryItem("p", QString::number(page));
        }
        result.setQuery(query);
        return result.toString();
    }
    return {};
}
BiliResponse biliRequest(const QUrl &url, const QByteArray &cookie, const QString &destination, qint64 limit,
                         const FileTask &task) {
    if (!biliTrustedUrl(url) && !biliTrustedUrl(url, true))
        throw Error(I18n::text("bili.invalid_url"));
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, "
                                       "like Gecko) Chrome/132.0.0.0 Safari/537.36");
    request.setRawHeader("Referer", "https://www.bilibili.com/");
    request.setRawHeader("Accept", "*/*");
    request.setTransferTimeout(30000);
    if (!cookie.isEmpty() && (url.host() == "api.bilibili.com" || url.host() == "passport.bilibili.com"))
        request.setRawHeader("Cookie", cookie);
    QFile output(destination);
    if (!destination.isEmpty() && !output.open(QIODevice::WriteOnly | QIODevice::Truncate))
        throw Error(I18n::text("bili.disk_error"));
    auto *reply = manager.get(request);
    QEventLoop loop;
    QTimer cancellation;
    BiliResponse result;
    QString failure;
    qint64 received = 0;
    auto drain = [&] {
        while (reply->bytesAvailable() > 0) {
            const auto bytes = reply->read(256 * 1024);
            received += bytes.size();
            if (received > limit) {
                failure = I18n::text("bili.response_limit");
                reply->abort();
                return;
            }
            if (destination.isEmpty())
                result.body += bytes;
            else if (output.write(bytes) != bytes.size()) {
                failure = I18n::text("bili.disk_error");
                reply->abort();
                return;
            }
        }
    };
    reply->setReadBufferSize(512 * 1024);
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, drain);
    QObject::connect(reply, &QNetworkReply::downloadProgress, &loop, [&](qint64 done, qint64 total) {
        if (!destination.isEmpty())
            task.transfer(done, total);
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    cancellation.setInterval(80);
    QObject::connect(&cancellation, &QTimer::timeout, &loop, [&] {
        if (task.cancelled())
            reply->abort();
    });
    cancellation.start();
    loop.exec();
    cancellation.stop();
    drain();
    task.check();
    if (!failure.isEmpty())
        throw Error(failure);
    result.headers = reply->rawHeaderPairs();
    const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status >= 300 && status < 400) {
        result.redirect = url.resolved(reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl());
        return result;
    }
    if (reply->error() != QNetworkReply::NoError || status != 200)
        throw Error(I18n::text("bili.http_error").arg(status));
    if (!destination.isEmpty() && (!output.flush() || output.size() == 0))
        throw Error(I18n::text("bili.disk_error"));
    return result;
}
QByteArray biliReadLogin(const QString &directory) {
    QFile file(QDir(directory).filePath("bilibili-login.dat"));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536)
        return {};
    auto bytes = file.readAll();
#ifdef Q_OS_WIN
    DATA_BLOB input{DWORD(bytes.size()), reinterpret_cast<BYTE *>(bytes.data())}, output{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        return {};
    QByteArray result(reinterpret_cast<char *>(output.pbData), output.cbData);
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    return result;
#else
    return {};
#endif
}
void biliSaveLogin(const QString &directory, const QByteArray &cookie) {
    const auto path = QDir(directory).filePath("bilibili-login.dat");
    if (cookie.isEmpty()) {
        if (QFileInfo::exists(path) && !QFile::remove(path))
            throw Error(I18n::text("bili.credential_error"));
        return;
    }
#ifdef Q_OS_WIN
    DATA_BLOB input{DWORD(cookie.size()), reinterpret_cast<BYTE *>(const_cast<char *>(cookie.data()))},
        output{};
    if (!CryptProtectData(&input, L"Ripo Bilibili account", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &output))
        throw Error(I18n::text("bili.credential_error"));
    QByteArray encrypted(reinterpret_cast<char *>(output.pbData), output.cbData);
    LocalFree(output.pbData);
    QSaveFile file(path);
    if (!QDir().mkpath(directory) || !file.open(QIODevice::WriteOnly) ||
        file.write(encrypted) != encrypted.size() || !file.commit())
        throw Error(I18n::text("bili.credential_error"));
#else
    throw Error(I18n::text("bili.credential_error"));
#endif
}
QByteArray biliLoginCookies(const QJsonObject &poll, const QList<QPair<QByteArray, QByteArray>> &headers) {
    QMap<QString, QByteArray> values;
    for (const auto &header : headers)
        if (header.first.compare("Set-Cookie", Qt::CaseInsensitive) == 0)
            for (const auto &cookie : QNetworkCookie::parseCookies(header.second))
                if (cookieNames.contains(QString::fromLatin1(cookie.name())))
                    values[QString::fromLatin1(cookie.name())] = cookie.value();
    const QUrlQuery query{QUrl(poll.value("url").toString())};
    for (const auto &name : cookieNames)
        if (query.hasQueryItem(name))
            values[name] = query.queryItemValue(name, QUrl::FullyEncoded).toUtf8();
    QByteArray result;
    for (auto i = values.cbegin(); i != values.cend(); ++i) {
        if (i.value().contains('\r') || i.value().contains('\n') || i.value().contains(';'))
            continue;
        if (!result.isEmpty())
            result += "; ";
        result += i.key().toLatin1() + '=' + i.value();
    }
    if (!values.contains("SESSDATA") || values.value("SESSDATA").isEmpty())
        throw Error(I18n::text("bili.login_failed"));
    return result;
}
QUrl biliSignedUrl(QUrl url, const QString &imageKey, const QString &subKey, qint64 timestamp) {
    static constexpr int order[] = {46, 47, 18, 2,  53, 8,  23, 32, 15, 50, 10, 31, 58, 3,  45, 35,
                                    27, 43, 5,  49, 33, 9,  42, 19, 29, 28, 14, 39, 12, 38, 41, 13,
                                    37, 48, 7,  16, 24, 55, 40, 61, 26, 17, 0,  1,  60, 51, 30, 4,
                                    22, 25, 54, 21, 56, 59, 6,  63, 57, 62, 11, 36, 20, 34, 44, 52};
    const auto keys = imageKey + subKey;
    if (keys.size() != 64)
        throw Error(I18n::text("bili.api_error"));
    QString mix;
    for (const auto n : order)
        mix += keys[n];
    mix = mix.left(32);
    QMap<QString, QString> values;
    for (const auto &item : QUrlQuery(url).queryItems(QUrl::FullyDecoded))
        if (item.first != "w_rid" && item.first != "wts")
            values[item.first] = item.second;
    values["wts"] = QString::number(timestamp);
    QByteArray encoded;
    for (auto i = values.cbegin(); i != values.cend(); ++i) {
        auto value = i.value();
        value.remove(QRegularExpression("[!'()*]"));
        if (!encoded.isEmpty())
            encoded += '&';
        encoded += QUrl::toPercentEncoding(i.key()) + '=' + QUrl::toPercentEncoding(value);
    }
    const auto digest = QCryptographicHash::hash(encoded + mix.toUtf8(), QCryptographicHash::Md5).toHex();
    url.setQuery(QString::fromLatin1(encoded + "&w_rid=" + digest));
    return url;
}
QString biliFfmpeg() {
    const QDir binaries(Deployment::root() + "/.venv/Lib/site-packages/imageio_ffmpeg/binaries");
    const auto files = binaries.entryList({"ffmpeg-*.exe"}, QDir::Files);
    if (files.size() != 1)
        throw Error(I18n::text("bili.ffmpeg_missing"));
    return binaries.filePath(files.first());
}
} // namespace Foldera
