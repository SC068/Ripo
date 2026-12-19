#include "deployment.h"
#include "bilibili.h"
#include "xiaohongshu.h"
#include "ui_language.h"
#include "media_metadata.h"
#include "application.h"
#include "ui_theme.h"
#include "clipboard_images.h"
#include <QtCore/QCommandLineParser>
#include <QtCore/QCryptographicHash>
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonDocument>
#include <QtCore/QLockFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QThread>
#include <QtCore/QUuid>
#include <QtGui/QFontDatabase>
#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>
#ifdef Q_OS_WIN
#include <propsys.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windows.h>
#endif
namespace Foldera {
namespace {
class Application final : public QApplication {
  public:
    using QApplication::QApplication;
    QString logDirectory;
    std::function<void(const QString &)> error;
    bool notify(QObject *receiver, QEvent *event) override {
        try {
            return QApplication::notify(receiver, event);
        } catch (const std::exception &exception) {
            const auto message = QString::fromUtf8(exception.what());
            QFile log(logDirectory + "/foldera.log");
            if (log.open(QIODevice::WriteOnly | QIODevice::Append))
                log.write(message.toUtf8() + "\n");
            if (error)
                QTimer::singleShot(0, this, [this, message] {
                    if (error)
                        error(message);
                });
            return false;
        }
    }
};
void configureWindow(MainWindow &window) {
#ifdef Q_OS_WIN
    IPropertyStore *store = nullptr;
    if (FAILED(SHGetPropertyStoreForWindow(reinterpret_cast<HWND>(window.winId()), __uuidof(IPropertyStore),
                                           reinterpret_cast<void **>(&store))))
        return;
    const GUID format = {0x9f4c2855, 0x9f79, 0x4b39, {0xa8, 0xd0, 0xe1, 0xd4, 0x2d, 0xe1, 0xd5, 0xf3}};
    const auto executable =
        QDir::toNativeSeparators(Deployment::executable());
    for (const auto &pair : QList<QPair<ULONG, QString>>{{5, "Foldera.Yingji.Desktop"},
                                                         {2, "\"" + executable + "\""},
                                                         {3, executable + ",0"},
                                                         {4, QStringLiteral("Ripo")}}) {
        PROPERTYKEY key{format, pair.first};
        PROPVARIANT value{};
        value.vt = VT_LPWSTR;
        value.pwszVal = const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(pair.second.utf16()));
        store->SetValue(key, value);
    }
    store->Commit();
    store->Release();
#else
    Q_UNUSED(window);
#endif
}
} // namespace
QString instanceChannel(const QString &directory) {
    auto path = QFileInfo(directory).canonicalFilePath();
    if (path.isEmpty())
        path = QFileInfo(directory).absoluteFilePath();
    path = QDir::toNativeSeparators(path).toLower();
    return "Foldera-" +
           QString::fromLatin1(
               QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex().left(20));
}
void *ApplicationBridge::activateRequest(const char *request, void *user) {
    auto *self = static_cast<ApplicationBridge *>(user);
    const auto message = QJsonDocument::fromJson(request).object();
    if (message.value("action") == "restart") {
        QTimer::singleShot(0, &self->window, &MainWindow::exitFromTray);
    } else if (message.value("action") == "activate") {
        self->window.restore();
        if (!message.value("library").toString().isEmpty())
            self->window.openLibrary(message.value("library").toString());
    }
    self->activationReply = "{\"ok\":true}";
    return self->activationReply.data();
}
void *ApplicationBridge::browserRequest(const char *request, void *user) {
    auto *self = static_cast<ApplicationBridge *>(user);
    QJsonObject reply;
    try {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(request, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            throw Error(Foldera::I18n::text("ui.0c43fed40ebe"));
        reply = self->handleBrowser(document.object());
    } catch (const std::exception &error) {
        reply = {{"ok", false}, {"error", QString::fromUtf8(error.what())}};
    }
    self->browserReply = QJsonDocument(reply).toJson(QJsonDocument::Compact);
    return self->browserReply.data();
}
ApplicationBridge::ApplicationBridge(MainWindow &value, const QString &directory, QObject *parent,const QString& browserChannel)
    : QObject(parent), window(value) {
    const auto channel = instanceChannel(directory);
    QLocalServer::removeServer(channel);
    activation = static_cast<QObject *>(
        foldera_server_create(this, channel.toUtf8().constData(), activateRequest, this));
    activation->setProperty("foldera.max_request", 65536);
    browser =
        static_cast<QObject *>(foldera_server_create(this, browserChannel.toUtf8().constData(), browserRequest, this));
    connect(&window, &MainWindow::closedNormally, this, [this] {
        static_cast<QLocalServer *>(activation)->close();
        static_cast<QLocalServer *>(browser)->close();
    });
}
bool ApplicationBridge::activationListening() const {
    return static_cast<QLocalServer *>(activation)->isListening();
}
bool ApplicationBridge::browserListening() const {
    return static_cast<QLocalServer *>(browser)->isListening();
}
QJsonObject ApplicationBridge::handleBrowser(const QJsonObject &request) {
    const auto library = window.currentLibrary();
    auto &session = window.librarySession();
    const auto root = library.value("id").toInteger();
    if (request.value("action") == "status") {
        QJsonArray folders;
        QJsonObject colors;
        if (root) {
            for (const auto &row :
                 session.catalog.query("SELECT rel_path,color FROM folder_settings WHERE root_id=?", {root}))
                colors[row.value("rel_path").toString()] = row.value("color");
            if (!request.value("current_only").toBool())
                for (const auto &path : session.catalog.folderPaths(root))
                    folders.append(QJsonObject{
                        {"name", QFileInfo(path).fileName()},
                        {"relative", path},
                        {"path",
                         QDir::toNativeSeparators(QDir(library.value("path").toString()).filePath(path))},
                        {"color", colors.value(path).toString()}});
        }
        return {{"ok", true},{"language",I18n::locale()},
                {"library", library.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(library)},
                {"folders", folders},
                {"folder_colors", colors},
                {"current_folder", window.currentFilters().value("folder").toString()}};
    }
    if(request.value("action")=="files-status") {
        const auto token=request.value("ticket").toString();
        if(!receipts.contains(token)) return {{"ok",false},{"error",Foldera::I18n::text("ui.c05578b7846f")}};
        return receipts.value(token);
    }
    if(request.value("action")=="bili-download"||request.value("action")=="xhs-download") {
        const bool xhs=request.value("action")=="xhs-download";
        const auto note=request.value("note").toObject();if(xhs&&!xhsNote(note))throw Error(I18n::text("xhs.invalid"));
        if(!root||request.value("library_id").toInteger()!=root)throw Error(I18n::text("bili.target_missing"));
        const auto folder=request.value("folder").toString();if(!folder.isEmpty()&&!session.catalog.folderPaths(root).contains(folder))throw Error(I18n::text("bili.target_missing"));
        const auto link=biliVideoLink(request.value("url").toString());if(!xhs&&link.isEmpty())throw Error(I18n::text("bili.invalid_url"));
        if(receipts.size()>=1000){for(auto i=receipts.begin();i!=receipts.end();){if(!i->value("queued").toBool())i=receipts.erase(i);else ++i;}}
        if(receipts.size()>=1000)throw Error(I18n::text("bili.response_limit"));
        const auto ticket=QUuid::createUuid().toString(QUuid::Id128);receipts[ticket]={{"ok",true},{"queued",true},{"indexed",false},{"ticket",ticket},{"folder",folder}};
        const auto finish=[this,ticket](QJsonObject result){result["ok"]=true;result["queued"]=false;result["ticket"]=ticket;result["indexed"]=result.value("count").toInt()>0&&result.value("failed").toArray().isEmpty();receipts[ticket]=result;};if(xhs)window.downloadXiaohongshu(note,root,folder,finish);else window.downloadBilibili(link,root,folder,finish);return receipts.value(ticket);
    }
    if (request.value("action") != "files-added")
        throw Error(Foldera::I18n::text("ui.c53042da1749"));
    if (request.contains("library_id") && !request.value("library_id").isNull() &&
        (!root || request.value("library_id").toInteger() != root))
        return {{"ok", true}, {"indexed", false}};
    const auto value = request.value("files");
    if (!value.isArray() || value.toArray().size() > 100)
        throw Error(Foldera::I18n::text("ui.751c16a43a3d"));
    QJsonArray accepted;
    const auto base = library.value("path").toString();
    if (root)
        for (const auto &item : value.toArray()) {
            if (!item.isObject() || !item.toObject().value("path").isString())
                throw Error(Foldera::I18n::text("ui.751c16a43a3d"));
            const auto entry = item.toObject();
            const auto path = entry.value("path").toString();
            if (QFileInfo(path).isFile() && within(path, base) && !mediaKind(QFileInfo(path).suffix()).isEmpty())
                accepted.append(QJsonObject{{"path", path},
                                            {"url", entry.value("url").toString().left(16384)},
                                            {"title", entry.value("title").toString().left(2000)},
                                            {"logical",entry.value("logical").toString()}});
        }
    if(accepted.isEmpty())return {{"ok",true},{"indexed",false}};
    // The ticket acknowledges queueing only. Success is returned after every original is owned and indexed.
    if(receipts.size()>=1000) {for(auto i=receipts.begin();i!=receipts.end();) {if(!i->value("queued").toBool())i=receipts.erase(i);else ++i;}}
    if(receipts.size()>=1000)throw Error(Foldera::I18n::text("ui.2ce5d063bdf2"));
    const auto ticket=QUuid::createUuid().toString(QUuid::Id128);
    receipts[ticket]={{"ok",true},{"queued",true},{"indexed",false},{"ticket",ticket}};
    const auto finish=[this,ticket](QJsonObject result){result["ok"]=true;result["queued"]=false;result["ticket"]=ticket;result["indexed"]=result.value("failed").toArray().isEmpty()&&result.value("count").toInt()>0;receipts[ticket]=result;};
    session.enqueue([accepted,root,base](Catalog& catalog,const FileTask&){
        QJsonArray files,failed;
        for(const auto& item:accepted) {const auto entry=item.toObject();try {
            if(catalog.managed(root)) {
                catalog.verifyOwned(root);const auto logical=entry.value("logical").toString();validateLogicalPath(logical);auto parent=QFileInfo(logical).path();if(parent==".")parent.clear();
                if(!parent.isEmpty()&&!catalog.folderPaths(root).contains(parent))throw Error(Foldera::I18n::text("ui.7a9a6f7017bb"));
                if(!within(entry.value("path").toString(),base+"/.inbox"))throw Error(Foldera::I18n::text("ui.4727079d380d"));
            }
            const auto row=ClipboardImages::indexExisting(catalog,entry.value("path").toString(),base,root,entry.value("url").toString(),entry.value("title").toString(),entry.value("logical").toString());
            files.append(QJsonObject{{"id",row.value("id")},{"path",catalog.pathFor(row)}});
        }catch(const std::exception& e){failed.append(QJsonObject{{"path",entry.value("path")},{"error",QString::fromUtf8(e.what())}});}}
        return QJsonObject{{"count",files.size()},{"files",files},{"failed",failed}};
    },finish,Foldera::I18n::text("ui.d24a487b4542"),root,false,false,[finish](const QString& error){finish({{"count",0},{"failed",QJsonArray{QJsonObject{{"error",error}}}}});},true);
    return receipts.value(ticket);

}
int runApplication(int argc, char **argv) {
#ifdef Q_OS_WIN
    SetCurrentProcessExplicitAppUserModelID(L"Foldera.Yingji.Desktop");
#endif
    Application app(argc, argv);
    initializeUiLanguage();
    app.setApplicationName(QStringLiteral("Ripo"));
    app.setApplicationDisplayName(QStringLiteral("Ripo"));
    app.setOrganizationName("Foldera");
    app.setStyle("Fusion");
    if (QFontDatabase::families().isEmpty()) {
        const auto fonts = QDir(qEnvironmentVariable("WINDIR", "C:/Windows")).filePath("Fonts");
        for (const auto &name : QStringList{"msyh.ttc", "msyhbd.ttc", "segoeui.ttf", "segoeuib.ttf"})
            QFontDatabase::addApplicationFont(QDir(fonts).filePath(name));
    }
    app.setFont(Foldera::Theme::font(Foldera::Theme::Font::Body));
    app.setQuitOnLastWindowClosed(false);
    app.setWindowIcon(QIcon(":/foldera/app-icon.png"));
    QCommandLineParser parser;
    parser.setApplicationDescription("Ripo: design asset manager");
    parser.addHelpOption();
    parser.addOption({"data-dir", "Use a separate metadata catalog directory", "directory"});
    parser.addOption({"background", "Start in system tray"});
    parser.addOption({"demo", "Create and map original demo artwork"});
    parser.addOption({"map", "Map an existing folder", "directory"});
    parser.addOption({"restart", "Safely close the existing instance and reload source"});
    parser.addOption({"self-check", "Verify native startup then exit"});
    parser.process(app);
    auto directory = parser.value("data-dir");
    if (directory.isEmpty())
        directory = qEnvironmentVariable("FOLDERA_DATA_DIR");
    if (directory.isEmpty()) {
        auto appdata = qEnvironmentVariable("APPDATA");
        if (appdata.isEmpty())
            appdata = QDir::homePath() + "/AppData/Roaming";
        directory = appdata + "/Foldera";
    }
    directory = QFileInfo(directory).absoluteFilePath();
    if (!QDir().mkpath(directory))
        return 1;
    QSettings languageSettings(directory+"/settings.ini",QSettings::IniFormat);
    initializeUiLanguage(languageSettings.value("ui/language","zh-Hans").toString());
    app.logDirectory = directory;
    QLockFile lock(directory + "/application.lock");
    lock.setStaleLockTime(0);
    const auto channel = instanceChannel(directory).toUtf8(), data = directory.toUtf8(),
               mapping = parser.value("map").toUtf8();
    int acquired = 0;
    if (parser.isSet("restart")) {
        if (lock.tryLock(100))
            acquired = 1;
        else {
            QLocalSocket socket;
            socket.connectToServer(QString::fromUtf8(channel));
            if (!socket.waitForConnected(1500))
                return 1;
            socket.write("{\"action\":\"restart\"}\n");
            socket.flush();
            if (socket.bytesToWrite() && !socket.waitForBytesWritten(1000))
                return 1;
            QElapsedTimer timeout;
            timeout.start();
            while (timeout.elapsed() < 60000) {
                if (lock.tryLock(100)) {
                    acquired = 1;
                    break;
                }
                QThread::msleep(50);
            }
        }
    } else
        acquired = foldera_instance_acquire(&lock, channel.constData(), data.constData(), mapping.constData(),
                                            parser.isSet("background"), 10000);
    if (acquired <= 0)
        return acquired == 0 && !parser.isSet("restart") ? 0 : 1;
    Theme::apply(languageSettings.value("theme", "dark") == "light");
    try {
        MainWindow window(directory);
        // Work has drained and state is saved. QApplication::quit() asks every
        // window to close again; an animated dialog can veto that request and
        // leave a closed main window holding the single-instance lock forever.
        // Leave the close event first, then end the loop and destroy the owner
        // together with its auxiliary windows.
        QObject::connect(&window, &MainWindow::closedNormally, &app,
                         [] { QCoreApplication::exit(0); }, Qt::QueuedConnection);
        app.error = [&window](const QString &message) { window.reportError(message); };
        configureWindow(window);
        ApplicationBridge bridge(window, directory, &app);
        if (!bridge.activationListening())
            throw Error(Foldera::I18n::text("ui.bbb717596edb"));
        if (!parser.isSet("self-check"))
            window.enableTray();
        if (!parser.isSet("background"))
            window.show();
        if (parser.isSet("map"))
            QTimer::singleShot(200, &window, [&window, &parser] { window.openLibrary(parser.value("map")); });
        if (parser.isSet("demo"))
            QTimer::singleShot(150, &window, &MainWindow::showDemo);
        if (parser.isSet("self-check")) {
            auto *timer = new QTimer(&window);
            timer->setInterval(200);
            QObject::connect(timer, &QTimer::timeout, &window, [&window, directory, timer] {
                if (window.librarySession().busy())
                    return;
                timer->stop();
                window.grab().save(directory + "/startup.png");
                QFile report(directory + "/self-check.json");
                if (report.open(QIODevice::WriteOnly))
                    report.write(
                        QJsonDocument(QJsonObject{{"status", "ok"},
                                                  {"runtime", "cpp-qt"},
                                                  {"qt", qVersion()},
                                                  {"visible", window.isVisible()},
                                                  {"catalog", window.librarySession().catalog.counts()},
                                                  {"font_families", QFontDatabase::families().size()}})
                            .toJson());
                window.exitFromTray();
            });
            QTimer::singleShot(1200, timer, qOverload<>(&QTimer::start));
        }
        const auto result = app.exec();
        app.error = {};
        lock.unlock();
        return result;
    } catch (const std::exception &error) {
        QFile log(directory + "/foldera.log");
        if (log.open(QIODevice::WriteOnly | QIODevice::Append))
            log.write(QByteArray(error.what()) + '\n');
        return 1;
    }
}
} // namespace Foldera
