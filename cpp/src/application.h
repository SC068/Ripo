#pragma once
#include "main_window.h"
namespace Foldera {
FOLDERA_API QString instanceChannel(const QString &directory);
class FOLDERA_API ApplicationBridge final : public QObject {
    Q_OBJECT
    MainWindow &window;
    QObject *activation = nullptr, *browser = nullptr;
    QByteArray activationReply, browserReply;
    QHash<QString,QJsonObject> receipts;
    static void *activateRequest(const char *request, void *user);
    static void *browserRequest(const char *request, void *user);

  public:
    ApplicationBridge(MainWindow &window, const QString &directory, QObject *parent = nullptr,const QString& browserChannel="FolderaBrowserBridge-v1");
    QJsonObject handleBrowser(const QJsonObject &request);
    bool activationListening() const;
    bool browserListening() const;
};
FOLDERA_API int runApplication(int argc, char **argv);
} // namespace Foldera
