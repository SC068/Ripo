#include "../third_party/qrcodegen/qrcodegen.hpp"
#include "bilibili.h"
#include "ui_theme.h"
#include <QtCore/QJsonDocument>
#include <QtCore/QUrlQuery>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtWidgets/QtWidgets>
namespace Foldera {
class BiliAccount final : public QWidget {
    QString directory, key;
    QByteArray cookie;
    QNetworkAccessManager network;
    QPointer<QNetworkReply> pending;
    QTimer poll;
    QLabel *status, *qr, *account;
    QPushButton *login, *logout;
    quint64 generation = 0;
    bool checking = false;
    void stop() {
        ++generation;
        poll.stop();
        if (pending)
            pending->abort();
        pending = nullptr;
        key.clear();
        qr->clear();
        qr->hide();
    }
    void state(const char *id, bool error = false) {
        status->setText(I18n::text(id));
        Theme::style(status, error ? Theme::Role::Error : Theme::Role::BodyMuted);
    }
    void request(
        const QString &path,
        const std::function<void(const QJsonObject &, const QList<QPair<QByteArray, QByteArray>> &)> &done) {
        if (pending)
            return;
        const auto token = generation;
        QNetworkRequest req{QUrl(path)};
        req.setTransferTimeout(15000);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/132.0.0.0 Safari/537.36");
        req.setRawHeader("Referer", "https://www.bilibili.com/");
        if (!cookie.isEmpty())
            req.setRawHeader("Cookie", cookie);
        auto *reply = network.get(req);
        pending = reply;
        connect(reply, &QNetworkReply::downloadProgress, this, [reply](qint64 bytes, qint64) {
            if (bytes > 1024 * 1024)
                reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, token, done] {
            reply->deleteLater();
            if (token != generation)
                return;
            pending = nullptr;
            if (reply->error() != QNetworkReply::NoError ||
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 ||
                reply->bytesAvailable() > 1024 * 1024) {
                state("bili.login_network", true);
                poll.stop();
                login->setEnabled(true);
                return;
            }
            const auto object = QJsonDocument::fromJson(reply->readAll()).object();
            try {
                if (!object.contains("code") || object.value("code").toInt() != 0)
                    throw Error(I18n::text("bili.login_failed"));
                done(object.value("data").toObject(), reply->rawHeaderPairs());
            } catch (const std::exception &) {
                state("bili.login_failed", true);
                poll.stop();
                login->setEnabled(true);
            }
        });
    }
    void verify(bool persist) {
        request("https://api.bilibili.com/x/web-interface/nav",
                [this, persist](const QJsonObject &data, const auto &) {
                    if (!data.value("isLogin").toBool())
                        throw Error(I18n::text("bili.login_failed"));
                    if (persist)
                        biliSaveLogin(directory, cookie);
                    stop();
                    account->setText(I18n::text("bili.account").arg(data.value("uname").toString()));
                    state("bili.logged_in");
                    login->setText(I18n::text("bili.relogin"));
                    login->setEnabled(true);
                    logout->show();
                });
    }
    void check() {
        if (key.isEmpty() || pending)
            return;
        QUrl url("https://passport.bilibili.com/x/passport-login/web/qrcode/poll");
        QUrlQuery query;
        query.addQueryItem("qrcode_key", key);
        url.setQuery(query);
        request(url.toString(), [this](const QJsonObject &data, const auto &headers) {
            switch (data.value("code").toInt(-1)) {
            case 86101:
                state("bili.scan");
                break;
            case 86090:
                state("bili.confirm");
                break;
            case 86038:
                stop();
                state("bili.expired");
                login->setEnabled(true);
                break;
            case 0:
                poll.stop();
                cookie = biliLoginCookies(data, headers);
                verify(true);
                break;
            default:
                stop();
                state("bili.login_failed", true);
                login->setEnabled(true);
            }
        });
    }
    void begin() {
        stop();
        cookie.clear();
        login->setEnabled(false);
        state("bili.generating");
        request("https://passport.bilibili.com/x/passport-login/web/qrcode/generate",
                [this](const QJsonObject &data, const auto &) {
                    key = data.value("qrcode_key").toString();
                    const auto url = data.value("url").toString();
                    if (key.isEmpty() || url.size() > 4096 || !biliTrustedUrl(QUrl(url)))
                        throw Error(I18n::text("bili.login_failed"));
                    const auto code = qrcodegen::QrCode::encodeText(url.toUtf8().constData(),
                                                                    qrcodegen::QrCode::Ecc::MEDIUM);
                    const int side = code.getSize() + 8;
                    QImage image(side, side, QImage::Format_RGB32);
                    image.fill(Qt::white);
                    for (int y = 0; y < code.getSize(); ++y)
                        for (int x = 0; x < code.getSize(); ++x)
                            if (code.getModule(x, y))
                                image.setPixelColor(x + 4, y + 4, Qt::black);
                    qr->setPixmap(QPixmap::fromImage(
                        image.scaled(240, 240, Qt::KeepAspectRatio, Qt::FastTransformation)));
                    qr->show();
                    state("bili.scan");
                    login->setText(I18n::text("bili.refresh_qr"));
                    login->setEnabled(true);
                    poll.start();
                });
    }

  protected:
    void hideEvent(QHideEvent *event) override {
        stop();
        checking=false;
        login->setEnabled(true);
        if (cookie.isEmpty())
            state("bili.login_intro");
        QWidget::hideEvent(event);
    }
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        if (!checking) {
            checking = true;
            cookie = biliReadLogin(directory);
            if (!cookie.isEmpty()) {
                logout->show();
                verify(false);
            }
        }
    }

  public:
    BiliAccount(const QString &dir, QWidget *parent) : QWidget(parent), directory(dir) {
        setObjectName("bilibiliAccountPage");
        auto *fields = new QVBoxLayout(this);
        fields->setContentsMargins(20, 20, 20, 20);
        fields->setSpacing(14);
        auto add = [&](const char *id, Theme::Role role) {
            auto *label = new QLabel(I18n::text(id));
            label->setTextFormat(Qt::PlainText);
            label->setWordWrap(true);
            Theme::style(label, role);
            fields->addWidget(label);
            return label;
        };
        add("bili.settings_title", Theme::Role::SectionTitle);
        add("bili.settings_description", Theme::Role::BodyMuted);
        account = add("bili.not_logged_in", Theme::Role::Strong);
        account->setObjectName("biliAccountName");
        qr = new QLabel;
        qr->setObjectName("biliQrCode");
        qr->setFixedSize(240, 240);
        qr->setAccessibleName(I18n::text("bili.scan"));
        fields->addWidget(qr, 0, Qt::AlignLeft);
        qr->hide();
        status = add("bili.login_intro", Theme::Role::BodyMuted);
        status->setObjectName("biliAccountStatus");
        auto *actions = new QHBoxLayout;
        login = Theme::button(I18n::text("bili.login"), nullptr, Theme::Role::Primary);
        login->setObjectName("biliLogin");
        logout = Theme::button(I18n::text("bili.logout"));
        logout->setObjectName("biliLogout");
        logout->hide();
        actions->addWidget(login);
        actions->addWidget(logout);
        actions->addStretch();
        fields->addLayout(actions);
        fields->addStretch();
        connect(login, &QPushButton::clicked, this, [this] { begin(); });
        connect(logout, &QPushButton::clicked, this, [this] {
            try {
                biliSaveLogin(directory, {});
                stop();
                cookie.clear();
                checking = true;
                account->setText(I18n::text("bili.not_logged_in"));
                state("bili.login_intro");
                logout->hide();
                login->setText(I18n::text("bili.login"));
                login->setEnabled(true);
            } catch (...) {
                state("bili.credential_error", true);
            }
        });
        poll.setInterval(1800);
        connect(&poll, &QTimer::timeout, this, [this] { check(); });
    }
};
QWidget *createBilibiliAccount(const QString &directory, QWidget *parent) {
    return new BiliAccount(directory, parent);
}
} // namespace Foldera
