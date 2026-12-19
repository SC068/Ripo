#include "announcements.h"
#include "quick_notebook.h"
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QPlainTextEdit>
#include "ui_language.h"
#include "screenshots.h"
#include <QtGui/QScreen>
#include <QtCore/QStandardPaths>
#include <QtCore/QScopeGuard>
#include <limits>
#include <QtWidgets/QListWidget>
#include "native.h"
#include "image_preload.h"
#include <QtCore/QElapsedTimer>
#include <QtCore/QDataStream>
#include <QtWidgets/QGraphicsPixmapItem>
#include "library.h"
#include "file_operations.h"
#include "asset_view.h"
#include "ui_theme.h"
#include "hover_animation.h"
#include "thumbnail_transition.h"
#include "animated_menu.h"
#include <QtGui/QHelpEvent>
#include <QtWidgets/QToolTip>
#include "workspace_widgets.h"
#include "inspector.h"
#include "media_metadata.h"
#include "preview_pane.h"
#include "video_player.h"
#include "bilibili_test_support.h"
#include "xiaohongshu.h"
#include <QtMultimedia/QMediaPlayer>
#include <QtMultimedia/QAudioOutput>
#include <QtMultimedia/QVideoSink>
#include <QtMultimedia/QMediaMetaData>
#include <QtConcurrent/QtConcurrentRun>
#include "clipboard_images.h"
#include "library_session.h"
#include "main_window.h"
#include "drag_scroll.h"
#include "ai_detection.h"
#include "ai_tags.h"
#include "application.h"
#include "gallery_reader.h"
#include "image_algorithms.h"
#include "dds_image.h"
#include "avif_image.h"
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QGraphicsOpacityEffect>
#include <QtWidgets/QScrollBar>
#include <QtCore/QBuffer>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>
#include <QtNetwork/QTcpSocket>
#include <QtGui/QMovie>
#include <QtTest/QTest>
#include <QtTest/QSignalSpy>
#include <QtCore/QTemporaryDir>
#include <QtCore/QProcess>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonArray>
#include <QtGui/QImage>
#include <QtGui/QFontDatabase>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>
#include <QtCore/QAbstractItemModel>
#include <QtCore/QMimeData>
#include <QtCore/QFile>
#include <QtCore/QDir>
#include <memory>

namespace {
void hoverControl(QWidget* target,bool entered) {
    target->setAttribute(Qt::WA_UnderMouse,entered);const QPointF at=entered?QPointF(target->rect().center()):QPointF(-1,-1);
    if(entered) {QEnterEvent event(at,at,target->mapToGlobal(at.toPoint()));QApplication::sendEvent(target,&event);} else {QEvent event(QEvent::Leave);QApplication::sendEvent(target,&event);}
    QHoverEvent hover(entered?QEvent::HoverEnter:QEvent::HoverLeave,at,QPointF(-1,-1));QApplication::sendEvent(target,&hover);
    QMouseEvent move(QEvent::MouseMove,at,target->mapToGlobal(at.toPoint()),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(target,&move);target->update();
}
QImage renderControl(QWidget* target) {
    // Effects on child widgets need their window's paint pass before cropping the control.
    auto* owner=target->graphicsEffect()&&target->window()->isVisible()?target->window():target;
    QImage image(owner->size(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);owner->render(&image);
    return owner==target?image:image.copy(QRect(target->mapTo(owner,QPoint()),target->size()));
}
QByteArray tagResponse(const QJsonArray& tags) {return QJsonDocument(QJsonObject{{"choices",QJsonArray{QJsonObject{{"finish_reason","stop"},{"message",QJsonObject{{"content",QString::fromUtf8(QJsonDocument(QJsonObject{{"tags",tags}}).toJson(QJsonDocument::Compact))}}}}}}}).toJson(QJsonDocument::Compact);}
QByteArray mergeResponse(const QJsonArray& groups) {return QJsonDocument(QJsonObject{{"choices",QJsonArray{QJsonObject{{"finish_reason","stop"},{"message",QJsonObject{{"content",QString::fromUtf8(QJsonDocument(QJsonObject{{"groups",groups}}).toJson(QJsonDocument::Compact))}}}}}}}).toJson(QJsonDocument::Compact);}
void seedOwnedStartup(const QString& data,qint64 root,int count,bool oldIdentity) {
    const auto path=(data+"/catalog.sqlite3").toUtf8();
    std::unique_ptr<void,decltype(&foldera_database_close)> database(foldera_database_open(path.constData(),30000),foldera_database_close);
    Foldera::Catalog fixture(database.get(),data);
    if(oldIdentity) {
        fixture.execute("DROP TRIGGER asset_instance");fixture.execute("DROP TRIGGER owned_assets_UPDATE");
        fixture.execute("CREATE TRIGGER owned_assets_UPDATE AFTER UPDATE ON assets WHEN NEW.uid<>'' BEGIN INSERT INTO owned_dirty(asset_id,root_id,uid) VALUES(NEW.id,NEW.root_id,NEW.uid) ON CONFLICT(asset_id) DO UPDATE SET revision=owned_dirty.revision+1; END");
    }
    fixture.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,uid,storage_path,note,rating) WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM n WHERE x<?) SELECT ?,x||'.png',x||'.png','png','image',1,printf('%032x',x),'images/'||printf('%032x',x)||'.png','preserved',3 FROM n",{count,root});
    if(oldIdentity)fixture.execute("DELETE FROM owned_dirty");
    auto* raw=static_cast<char*>(foldera_database_call(database.get(),"{\"action\":\"commit\"}"));
    if(!raw)throw Foldera::Error("Cannot commit startup fixture");const auto result=QJsonDocument::fromJson(raw).object();foldera_free(raw);
    if(!result.value("ok").toBool())throw Foldera::Error(result.value("error").toString());
}
class LocalAiService:public QObject {
public:
    struct Request {QByteArray header,body;};
    QTcpServer server;QList<Request> requests;
    int replyDelay=0,activeRequests=0,peakRequests=0;
    std::function<QPair<int,QByteArray>(const Request&)> respond=[](const Request& request)->QPair<int,QByteArray> {return {200,request.header.startsWith("GET ")?QByteArray(R"({"data":[{"id":"vision-b"},{"id":"vision-a"},{"id":"vision-a"}]})"):tagResponse({QStringLiteral("山川"),QStringLiteral("蓝色"),QStringLiteral("风景"),QStringLiteral("自然"),QStringLiteral("远景")})};};
    LocalAiService() {
        connect(&server,&QTcpServer::newConnection,this,[this] {while(server.hasPendingConnections()) {
            auto* socket=server.nextPendingConnection();auto bytes=std::make_shared<QByteArray>();
            const auto consume=[this,socket,bytes] {
                if(socket->property("handled").toBool()) return;bytes->append(socket->readAll());const auto end=bytes->indexOf("\r\n\r\n");if(end<0) return;
                const auto header=bytes->left(end);int length=0;for(const auto& line:header.split('\n')) if(line.toLower().startsWith("content-length:")) length=line.mid(15).trimmed().toInt();
                if(bytes->size()<end+4+length) return;socket->setProperty("handled",true);socket->setProperty("counted",true);++activeRequests;peakRequests=qMax(peakRequests,activeRequests);const Request request{header,bytes->mid(end+4,length)};requests.append(request);const auto response=respond(request);if(!response.first) return;
                auto send=[this,socket,response] {if(socket->property("counted").toBool()) {socket->setProperty("counted",false);--activeRequests;}socket->write("HTTP/1.1 "+QByteArray::number(response.first)+" Result\r\nContent-Type: application/json\r\nContent-Length: "+QByteArray::number(response.second.size())+"\r\nConnection: close\r\n\r\n"+response.second);socket->disconnectFromHost();};
                if(replyDelay) QTimer::singleShot(replyDelay,socket,send);else send();
            };
            connect(socket,&QTcpSocket::readyRead,socket,consume);
            connect(socket,&QTcpSocket::disconnected,this,[this,socket] {if(socket->property("counted").toBool()) {socket->setProperty("counted",false);--activeRequests;}socket->deleteLater();});
            // A connection may already contain data before readyRead is connected.
            if(socket->bytesAvailable()) consume();
        }});
    }
    QString baseUrl() const {return QString("http://127.0.0.1:%1/v1").arg(server.serverPort());}
};
}

struct AnnouncementServer {
    QTcpServer server;
    QByteArray body=R"({"ok":true,"protocol":1,"announcement":"Ripo announcement A"})";
    QByteArray lastRequest;
    int status=200,requests=0;bool hold=false;
    AnnouncementServer() {
        if(!server.listen(QHostAddress::LocalHost,0))qFatal("Cannot open announcement test server");
        QObject::connect(&server,&QTcpServer::newConnection,&server,[this]{
            while(auto* socket=server.nextPendingConnection()) {
                QObject::connect(socket,&QTcpSocket::readyRead,socket,[this,socket]{
                    auto input=socket->property("input").toByteArray()+socket->readAll();socket->setProperty("input",input);
                    if(!input.contains("\r\n\r\n")||socket->property("answered").toBool())return;
                    socket->setProperty("answered",true);lastRequest=input;++requests;if(hold)return;
                    socket->write("HTTP/1.1 "+QByteArray::number(status)+" Response\r\nContent-Type: application/json\r\nContent-Length: "+QByteArray::number(body.size())+"\r\nConnection: close\r\n\r\n"+body);
                    socket->disconnectFromHost();
                });
                QObject::connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            }
        });
    }
    QUrl url() const {return QUrl(QString("http://127.0.0.1:%1/api/announcement").arg(server.serverPort()));}
};

class NativeTests:public QObject {
    Q_OBJECT
private slots:

    void ownedRestoreOrderUsesIndexedLookups() {try {
        QTemporaryDir temp;const auto library=temp.filePath("library");QDir().mkpath(library);
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(library).value("id").toInteger();
        const int count=8000;
        catalog.execute("WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM n WHERE x<?) INSERT INTO assets(root_id,rel_path,name,ext,kind,added,uid,storage_path) SELECT ?,x||'.png',x||'.png','png','image',1,printf('%032x',x),'images/'||printf('%032x',x)||'.png' FROM n",{count,root});
        catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'legacy.png','legacy.png','png','image',1)",{root});
        catalog.execute("DELETE FROM owned_dirty");catalog.execute("DELETE FROM owned_library_dirty");catalog.commit();
        QFile file(library+"/library.json");QVERIFY(file.open(QIODevice::ReadOnly));auto manifest=QJsonDocument::fromJson(file.readAll()).object();file.close();
        QJsonArray order;for(int i=1;i<=count;++i)order.append(QJsonObject{{"scope","all"},{"uid",QString::number(i,16).rightJustified(32,'0')},{"rel_path","stale-name.png"},{"position",count-i}});
        order.append(QJsonObject{{"scope","all"},{"uid",""},{"rel_path","legacy.png"},{"position",count}});
        order.append(QJsonObject{{"scope","all"},{"uid",QString(32,'f')},{"rel_path","1.png"},{"position",-100}});
        manifest["asset_order"]=order;QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));file.write(QJsonDocument(manifest).toJson());file.close();
        QElapsedTimer timer;timer.start();catalog.restoreOwned(root);const auto elapsed=timer.elapsed();
        QCOMPARE(catalog.query("SELECT count(*) n FROM asset_order WHERE root_id=?",{root}).first().value("n").toInt(),count+1);
        QCOMPARE(catalog.query("SELECT o.position FROM asset_order o JOIN assets a ON a.id=o.asset_id WHERE a.root_id=? AND a.rel_path='1.png'",{root}).first().value("position").toInt(),count-1);
        QCOMPARE(catalog.query("SELECT o.position FROM asset_order o JOIN assets a ON a.id=o.asset_id WHERE a.root_id=? AND a.rel_path='legacy.png'",{root}).first().value("position").toInt(),count);
        qInfo()<<"Restored"<<count+1<<"order entries in"<<elapsed<<"ms";QVERIFY2(elapsed<5000,"Library order restoration regressed to scanning every manifest entry for every asset");
    }catch(const std::exception& error){QFAIL(error.what());}}
    void asynchronousLibraryOpenPreservesCurrentOnFailure() {try {
        QTemporaryDir temp;const auto library=temp.filePath("library");QDir().mkpath(library);Foldera::MainWindow main(temp.filePath("data"));main.show();
        const auto root=main.librarySession().catalog.openLibrary(library).value("id").toInteger();main.activateLibrary(root,false);
        auto* progress=main.findChild<QProgressBar*>();QVERIFY(progress);
        main.openLibrary(temp.filePath("missing"));QVERIFY(progress->isVisible());
        QTRY_VERIFY(main.findChild<QDialog*>());QCOMPARE(main.librarySession().activeLibrary(),root);QTRY_VERIFY(!progress->isVisible());
        auto* dialog=main.findChild<QDialog*>();QVERIFY(dialog->isWindow());QVERIFY(dialog->findChild<QPlainTextEdit*>()->toPlainText().size()>0);dialog->reject();QTest::qWait(200);
        // Hold a real database write lock to verify feedback survives the old toast timeout.
        main.librarySession().catalog.execute("UPDATE roots SET name=name WHERE id=?",{root});
        main.openLibrary(library);QTest::qWait(4100);QVERIFY(progress->isVisible());QVERIFY(main.findChild<QWidget*>("notice")->isVisible());
        main.librarySession().catalog.commit();QTRY_VERIFY(!progress->isVisible());QCOMPARE(main.librarySession().activeLibrary(),root);main.exitFromTray();
    }catch(const std::exception& error){QFAIL(error.what());}}

    void quickNotebookPersistenceAndFormatting() {
        QTemporaryDir temp;Foldera::initializeUiLanguage("zh-Hans");Foldera::Theme::apply(false);
        {
            Foldera::PanelWindow window(Foldera::I18n::text("notes.title"));
            auto* notes=new Foldera::QuickNotebook(temp.path(),&window);window.setCentralWidget(notes);QVERIFY(notes->isReady());
            auto* entries=notes->findChild<QListWidget*>("quickNoteEntries");auto* editor=notes->findChild<QTextEdit*>("quickNoteEditor");
            QCOMPARE(entries->count(),1);entries->item(0)->setText(QString::fromUtf8("明天的安排"));
            editor->setPlainText(QString::fromUtf8("第一行\n保留内容"));editor->selectAll();
            notes->findChild<QSpinBox*>("quickNoteFontSize")->setValue(24);notes->findChild<QPushButton*>("quickNoteBold")->click();
            QTest::keyClick(editor,Qt::Key_I,Qt::ControlModifier);QTest::keyClick(editor,Qt::Key_U,Qt::ControlModifier);QVERIFY(!editor->currentCharFormat().fontItalic());QVERIFY(!editor->currentCharFormat().fontUnderline());
            QTextCharFormat color;color.setForeground(QColor("#ca761e"));editor->mergeCurrentCharFormat(color);
            notes->findChild<QPushButton*>("newQuickNote")->click();QCOMPARE(entries->count(),2);QVERIFY(editor->toPlainText().isEmpty());
            editor->setPlainText("Second note");entries->setCurrentRow(0);QCOMPARE(editor->toPlainText(),QString::fromUtf8("第一行\n保留内容"));
            QVERIFY(notes->flush());
        }
        {
            Foldera::PanelWindow window(Foldera::I18n::text("notes.title"));auto* notes=new Foldera::QuickNotebook(temp.path(),&window);window.setCentralWidget(notes);
            QVERIFY(notes->isReady());auto* entries=notes->findChild<QListWidget*>("quickNoteEntries");auto* editor=notes->findChild<QTextEdit*>("quickNoteEditor");
            QCOMPARE(entries->count(),2);QCOMPARE(entries->item(0)->text(),QString::fromUtf8("明天的安排"));
            auto cursor=editor->textCursor();cursor.setPosition(1);const auto format=cursor.charFormat();QCOMPARE(format.fontPointSize(),24.);QVERIFY(format.fontWeight()>=QFont::Bold);QCOMPARE(format.foreground().color(),QColor("#ca761e"));
            entries->setCurrentRow(1);QCOMPARE(editor->toPlainText(),QString("Second note"));
            notes->findChild<QPushButton*>("deleteQuickNote")->click();QCOMPARE(entries->count(),1);QCOMPARE(editor->toPlainText(),QString::fromUtf8("第一行\n保留内容"));QVERIFY(notes->flush());
            QTemporaryDir other;Foldera::PanelWindow otherWindow(Foldera::I18n::text("notes.title"));Foldera::QuickNotebook isolated(other.path(),&otherWindow);QVERIFY(isolated.isReady());QVERIFY(isolated.findChild<QTextEdit*>("quickNoteEditor")->toPlainText().isEmpty());
        }
    }
    void quickNotebookProtectsFilesAndRenders() {
        QTemporaryDir temp;const auto path=temp.filePath(".ripo-notes.json");
        const auto read=[&]{QFile file(path);if(!file.open(QIODevice::ReadOnly))return QByteArray();return file.readAll();};
        {
            Foldera::PanelWindow window(Foldera::I18n::text("notes.title"));auto* notes=new Foldera::QuickNotebook(temp.path(),&window);window.setCentralWidget(notes);window.resize(740,460);window.show();
            QVERIFY(notes->isReady());
            {Foldera::PanelWindow duplicate(Foldera::I18n::text("notes.title"));Foldera::QuickNotebook locked(temp.path(),&duplicate);QVERIFY(!locked.isReady());}
            auto* editor=notes->findChild<QTextEdit*>("quickNoteEditor");editor->setPlainText("Saved before a fast close");
            const auto directory=qEnvironmentVariable("RIPO_NOTE_RENDER_DIR");if(!directory.isEmpty())QDir().mkpath(directory);
            for(const auto& language:{QString("zh-Hans"),QString("de"),QString("ru")})for(bool light:{false,true}) {
                Foldera::initializeUiLanguage(language);Foldera::Theme::apply(light);
                // A fresh window gives translated controls the same construction path as the app.
                QTemporaryDir sample;Foldera::PanelWindow preview(Foldera::I18n::text("notes.title"));auto* content=new Foldera::QuickNotebook(sample.path(),&preview);preview.setCentralWidget(content);preview.resize(740,460);preview.show();
                content->findChild<QTextEdit*>("quickNoteEditor")->setPlainText(QString::fromUtf8("快速记录 / Quick notes\nA short thought to keep."));
                content->findChild<QListWidget*>("quickNoteEntries")->item(0)->setText("A long note title that wraps across several lines");
                for(int width:{740,540}) {
                    preview.resize(width,460);QTest::qWait(20);const auto image=renderControl(&preview);QVERIFY(!image.isNull());
                    if(!directory.isEmpty())QVERIFY(image.save(QDir(directory).filePath(language+QString("-%1-%2.png").arg(width).arg(light?"light":"dark"))));
                }
                auto* bold=content->findChild<QPushButton*>("quickNoteBold");bold->click();QVERIFY(bold->isChecked());QTest::mouseMove(bold,bold->rect().center());QVERIFY(!renderControl(&preview).isNull());QTest::mouseMove(content,QPoint(5,5));bold->setFocus();QVERIFY(!renderControl(&preview).isNull());
                content->findChild<QPushButton*>("quickNoteBold")->setDown(true);QVERIFY(!renderControl(&preview).isNull());
                content->findChild<QPushButton*>("quickNoteBold")->setDown(false);content->findChild<QPushButton*>("deleteQuickNote")->click();QVERIFY(!content->findChild<QTextEdit*>("quickNoteEditor")->isEnabled());
                QVERIFY(content->flush());
            }
            Foldera::initializeUiLanguage("zh-Hans");Foldera::Theme::apply(false);
            // Simulate an unwritable save target without depending on administrator ACLs.
            editor->setPlainText("Saved before a fast close");
            QVERIFY(QFile::remove(path));QVERIFY(QDir().mkdir(path));QVERIFY(!notes->flush());QCOMPARE(editor->toPlainText(),QString("Saved before a fast close"));
            QVERIFY(QDir().rmdir(path));QVERIFY(notes->flush());QVERIFY(read().contains("Saved before a fast close"));
        }
        {QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));file.write("damaged JSON");}
        {Foldera::PanelWindow window(Foldera::I18n::text("notes.title"));Foldera::QuickNotebook notes(temp.path(),&window);QVERIFY(!notes.isReady());QVERIFY(notes.flush());}
        QCOMPARE(read(),QByteArray("damaged JSON"));
    }
    void quickNotebookLibrarySwitchAndShortcut() {
        QTemporaryDir temp;Foldera::initializeUiLanguage("zh-Hans");Foldera::Theme::apply(false);
        const auto data=temp.filePath("data");QDir().mkpath(temp.filePath("first"));QDir().mkpath(temp.filePath("second"));
        Foldera::MainWindow main(data);main.show();auto& catalog=main.librarySession().catalog;
        const auto first=catalog.openLibrary(temp.filePath("first")).value("id").toInteger();const auto second=catalog.openLibrary(temp.filePath("second")).value("id").toInteger();
        main.activateLibrary(first,false);auto* action=main.findChild<QAction*>("showQuickNotebook");QVERIFY(action);action->trigger();
        auto* window=main.findChild<QWidget*>("quickNotebookWindow");QVERIFY(window);QVERIFY(window->isWindow());
        window->findChild<QTextEdit*>("quickNoteEditor")->setPlainText("First library only");
        main.activateLibrary(second,false);QTest::qWait(200);action->trigger();window=main.findChild<QWidget*>("quickNotebookWindow");QVERIFY(window);QVERIFY(window->findChild<QTextEdit*>("quickNoteEditor")->toPlainText().isEmpty());
        window->findChild<QTextEdit*>("quickNoteEditor")->setPlainText("Second library only");
        main.activateLibrary(first,false);QTest::qWait(200);action->trigger();window=main.findChild<QWidget*>("quickNotebookWindow");QVERIFY(window);QCOMPARE(window->findChild<QTextEdit*>("quickNoteEditor")->toPlainText(),QString("First library only"));
        window->close();QTest::qWait(200);
        QAction* preferences=nullptr;for(auto* item:main.findChildren<QAction*>())if(item->shortcut()==QKeySequence("Ctrl+,"))preferences=item;QVERIFY(preferences);preferences->trigger();
        auto* settings=main.findChild<QWidget*>("ripoSettings");QVERIFY(settings);auto* capture=settings->findChild<Foldera::ShortcutCaptureButton*>("notebookShortcutCapture");QVERIFY(capture);
        const auto modifiers=Qt::ControlModifier|Qt::AltModifier|Qt::ShiftModifier;
        QTest::mouseClick(capture,Qt::LeftButton);QTest::keyClick(capture,Qt::Key_F22,modifiers);
        QSettings stored(data+"/settings.ini",QSettings::IniFormat);stored.sync();QCOMPARE(stored.value("notebook_shortcut").toString(),QString("Ctrl+Alt+Shift+F22"));
        auto* summon=settings->findChild<Foldera::ShortcutCaptureButton*>("summonShortcutCapture");QTest::mouseClick(summon,Qt::LeftButton);QTest::keyClick(summon,Qt::Key_F22,modifiers);QVERIFY(settings->findChild<QLabel*>("shortcutConfigurationError")->isVisible());
        Foldera::GlobalShortcut probe(&main,[]{});QVERIFY(!probe.setShortcut(QKeySequence("Ctrl+Alt+Shift+F22")));
        settings->findChild<QPushButton*>("clearNotebookShortcut")->click();stored.sync();QVERIFY(stored.value("notebook_shortcut").toString().isEmpty());QVERIFY(probe.setShortcut(QKeySequence("Ctrl+Alt+Shift+F22")));probe.setShortcut({});
        main.exitFromTray();
    }

    void announcementUi_data() {
        QTest::addColumn<QString>("locale");QTest::addColumn<bool>("light");
        for(const auto& locale:Foldera::I18n::supportedLocales())for(bool light:{false,true})
            QTest::newRow(qPrintable(locale+(light?"-light":"-dark")))<<locale<<light;
    }
    void announcementUi() {
        QFETCH(QString,locale);QFETCH(bool,light);
        const auto restore=qScopeGuard([]{Foldera::initializeUiLanguage("zh-Hans");Foldera::Theme::apply(false);});
        QTemporaryDir temp;{QSettings settings(temp.filePath("settings.ini"),QSettings::IniFormat);settings.setValue("ui/language",locale);settings.setValue("theme",light?"light":"dark");}
        AnnouncementServer server;server.body=QJsonDocument(QJsonObject{{"ok",true},{"protocol",1},{"announcement",QString::fromUtf8("感谢使用 Ripo，意见、反馈、交流群：1087261025")}}).toJson();
        Foldera::MainWindow main(temp.path());main.show();main.startAnnouncementCheck(server.url(),1000);
        QTRY_VERIFY(main.findChild<QWidget*>("ripoAboutWindow"));auto* window=main.findChild<QWidget*>("ripoAboutWindow");QTest::qWait(180);
        auto* refresh=window->findChild<QPushButton*>("refreshAnnouncement");
        QVERIFY(refresh->isEnabled());QVERIFY(refresh->width()>refresh->fontMetrics().horizontalAdvance(refresh->text()));
        QDir().mkpath("build/announcement-ui");QVERIFY(window->grab().save("build/announcement-ui/"+locale+(light?"-light.png":"-dark.png")));
        auto* text=window->findChild<QPlainTextEdit*>("announcementContent");text->setPlainText(QString("Long announcement paragraph.\n").repeated(100));QTRY_VERIFY(text->verticalScrollBar()->maximum()>0);
        window->close();main.exitFromTray();
    }
    void announcementCacheAndChanges() {
        QTemporaryDir temp;AnnouncementServer server;const auto file=temp.filePath("settings.ini");
        Foldera::AnnouncementClient client(file,nullptr,server.url(),1000);QSignalSpy received(&client,&Foldera::AnnouncementClient::received);
        client.check();client.check();QTRY_COMPARE(received.size(),1);QCOMPARE(server.requests,1);
        QCOMPARE(client.content(),QString("Ripo announcement A"));QVERIFY(received.last()[1].toBool());
        QVERIFY(server.lastRequest.startsWith("GET /api/announcement "));QVERIFY(!server.lastRequest.toLower().contains("authorization:"));
        client.check();QTRY_COMPARE(received.size(),2);QVERIFY(!received.last()[1].toBool());
        Foldera::AnnouncementClient restarted(file,nullptr,server.url(),1000);QCOMPARE(restarted.content(),client.content());
        QSignalSpy again(&restarted,&Foldera::AnnouncementClient::received);restarted.check();QTRY_COMPARE(again.size(),1);QVERIFY(!again.last()[1].toBool());
        server.body=R"({"ok":true,"protocol":1,"announcement":"Ripo announcement B"})";
        client.check();QTRY_COMPARE(received.size(),3);QVERIFY(received.last()[1].toBool());QCOMPARE(client.content(),QString("Ripo announcement B"));
    }
    void announcementFailures_data() {
        QTest::addColumn<QByteArray>("body");QTest::addColumn<int>("status");QTest::addColumn<bool>("hold");
        QTest::newRow("bad-json")<<QByteArray("not json")<<200<<false;
        QTest::newRow("rejected")<<QByteArray(R"({"ok":false,"protocol":1,"announcement":"wrong"})")<<200<<false;
        QTest::newRow("wrong-protocol")<<QByteArray(R"({"ok":true,"protocol":2,"announcement":"wrong"})")<<200<<false;
        QTest::newRow("missing-text")<<QByteArray(R"({"ok":true,"protocol":1})")<<200<<false;
        QTest::newRow("object-text")<<QByteArray(R"({"ok":true,"protocol":1,"announcement":{"text":"wrong"}})")<<200<<false;
        QTest::newRow("http-error")<<QByteArray(R"({"ok":true,"protocol":1,"announcement":"wrong"})")<<503<<false;
        QTest::newRow("oversized")<<QByteArray(300000,'x')<<200<<false;
        QTest::newRow("timeout")<<QByteArray()<<200<<true;
    }
    void announcementFailures() {
        QFETCH(QByteArray,body);QFETCH(int,status);QFETCH(bool,hold);
        QTemporaryDir temp;AnnouncementServer server;server.body=body;server.status=status;server.hold=hold;
        const auto file=temp.filePath("settings.ini");{QSettings settings(file,QSettings::IniFormat);settings.setValue("announcement/content","cached announcement");}
        Foldera::AnnouncementClient client(file,nullptr,server.url(),100);QSignalSpy failed(&client,&Foldera::AnnouncementClient::failed);QSignalSpy received(&client,&Foldera::AnnouncementClient::received);
        client.check();QTRY_COMPARE(failed.size(),1);QVERIFY(received.isEmpty());QVERIFY(!client.checking());QCOMPARE(client.content(),QString("cached announcement"));
        QSettings settings(file,QSettings::IniFormat);QCOMPARE(settings.value("announcement/content").toString(),client.content());
    }
    void announcementWindowAndStartup() {
        QTemporaryDir temp;AnnouncementServer server;Foldera::MainWindow main(temp.path());main.show();
        main.startAnnouncementCheck(server.url(),1000);
        QTRY_VERIFY(main.findChild<QWidget*>("ripoAboutWindow"));
        auto* window=main.findChild<QWidget*>("ripoAboutWindow");QVERIFY(window->isWindow());QVERIFY(window->isVisible());
        auto* content=window->findChild<QPlainTextEdit*>("announcementContent");QVERIFY(content->isReadOnly());QCOMPARE(content->toPlainText(),QString("Ripo announcement A"));
        window->close();QTRY_VERIFY(!main.findChild<QWidget*>("ripoAboutWindow"));
        auto* client=main.findChild<Foldera::AnnouncementClient*>();QSignalSpy received(client,&Foldera::AnnouncementClient::received);
        client->check();QTRY_COMPARE(received.size(),1);QVERIFY(!main.findChild<QWidget*>("ripoAboutWindow"));
        server.body=R"({"ok":true,"protocol":1,"announcement":"<b>Updated</b>\nSecond line"})";
        client->check();QTRY_COMPARE(received.size(),2);QTRY_VERIFY(main.findChild<QWidget*>("ripoAboutWindow"));
        window=main.findChild<QWidget*>("ripoAboutWindow");QCOMPARE(window->findChild<QPlainTextEdit*>("announcementContent")->toPlainText(),QString("<b>Updated</b>\nSecond line"));
        window->close();QTRY_VERIFY(!main.findChild<QWidget*>("ripoAboutWindow"));
        server.body=R"({"ok":true,"protocol":1,"announcement":""})";client->check();QTRY_COMPARE(received.size(),3);QVERIFY(!main.findChild<QWidget*>("ripoAboutWindow"));
        main.showAbout(false);QVERIFY(main.findChild<QWidget*>("ripoAboutWindow"));
        main.findChild<QWidget*>("ripoAboutWindow")->close();
        main.exitFromTray();
    }

    void supportedLanguagesAndPluralRules() {
        const auto restore=qScopeGuard([]{Foldera::initializeUiLanguage("zh-Hans");});
        QCOMPARE(Foldera::I18n::supportedLocales().size(),9);
        QCOMPARE(Foldera::I18n::resolveLocale("zh_TW"),QString("zh-Hant"));
        QCOMPARE(Foldera::I18n::resolveLocale("zh-CN"),QString("zh-Hans"));
        QCOMPARE(Foldera::I18n::resolveLocale("ja-JP"),QString("ja"));
        QCOMPARE(Foldera::I18n::resolveLocale("ru_RU"),QString("ru"));
        QCOMPARE(Foldera::I18n::resolveLocale("unknown"),QString("en"));
        for(const auto& code:Foldera::I18n::supportedLocales()) {
            Foldera::initializeUiLanguage(code);QCOMPARE(Foldera::I18n::locale(),code);
            const auto cancel=Foldera::I18n::text("ui.2cd0f3be8738");QVERIFY(!cancel.isEmpty());QVERIFY(!cancel.startsWith('['));
            const auto selected=Foldera::I18n::plural("selection.assets",2);QVERIFY(!selected.contains("%n"));
            QDialogButtonBox buttons(QDialogButtonBox::Cancel);QVERIFY(!buttons.button(QDialogButtonBox::Cancel)->text().isEmpty());
            QVERIFY(!Foldera::I18n::plural("selection.assets",std::numeric_limits<qint64>::min()).isEmpty());
        }
        Foldera::initializeUiLanguage("ru");
        QVERIFY(Foldera::I18n::plural("selection.assets",1)!=Foldera::I18n::plural("selection.assets",2));
        QVERIFY(Foldera::I18n::plural("selection.assets",5).contains(QString::fromUtf8("материалов")));
        Foldera::initializeUiLanguage("en");QCOMPARE(Foldera::I18n::plural("selection.assets",1),QString("1 asset selected"));
        QCOMPARE(Foldera::I18n::plural("selection.assets",2),QString("2 assets selected"));
    }
    void languageSettingsPersistAndDialogsRender_data() {
        QTest::addColumn<QString>("code");for(const auto& code:Foldera::I18n::supportedLocales())QTest::newRow(qPrintable(code))<<code;
    }
    void languageSettingsPersistAndDialogsRender() {
        QFETCH(QString,code);const auto restore=qScopeGuard([]{Foldera::initializeUiLanguage("zh-Hans");Foldera::Theme::apply(false);});
        QTemporaryDir temp;QDir().mkpath(temp.filePath("data"));QSettings config(temp.filePath("data/settings.ini"),QSettings::IniFormat);config.setValue("ui/language",code);config.sync();
        Foldera::MainWindow main(temp.filePath("data"));main.resize(1050,750);main.show();QCOMPARE(Foldera::I18n::locale(),code);
        QAction* preferences=nullptr;for(auto* action:main.findChildren<QAction*>())if(action->text()==Foldera::I18n::text("ui.df3d58c7d84b"))preferences=action;
        QVERIFY(preferences);preferences->trigger();auto* window=main.findChild<QWidget*>("ripoSettingsWindow");QVERIFY(window&&window->isWindow());
        auto* language=window->findChild<QComboBox*>("settingsLanguage");QVERIFY(language);QCOMPARE(language->count(),9);QCOMPARE(language->currentData().toString(),code);
        auto* categories=window->findChild<QListWidget*>("settingsCategories");auto* pages=window->findChild<QStackedWidget*>("settingsPages");QVERIFY(categories&&pages);
        const auto directory=qEnvironmentVariable("FOLDERA_I18N_RENDER_DIR");if(!directory.isEmpty())QDir().mkpath(directory);
        for(const bool light:{false,true}) {
            window->findChild<QComboBox*>("settingsTheme")->setCurrentIndex(light?1:0);window->resize(900,660);
            for(int page=0;page<5;++page) {
                categories->setCurrentRow(page);QTest::qWait(20);QVERIFY(pages->currentWidget()->isVisible());
                const auto picture=renderControl(window);QVERIFY(!picture.isNull());
                if(!directory.isEmpty())QVERIFY(picture.save(QDir(directory).filePath(code+QString("-%1-%2.png").arg(page).arg(light?"light":"dark"))));
            }
        }
        categories->setCurrentRow(0);const auto next=code=="ru"?"en":"ru";language->setCurrentIndex(language->findData(next));config.sync();
        QCOMPARE(config.value("ui/language").toString(),QString(next));QCOMPARE(Foldera::I18n::locale(),code);
        QVERIFY(window->findChild<QPushButton*>("restartForLanguage")->isVisible());
        QTest::keyClick(window,Qt::Key_Escape);QTest::qWait(180);
        Foldera::DialogWindows dialogs(&main);auto* picker=new Foldera::FilePickerDialog(&main,Foldera::I18n::text("ui.2cd0f3be8738"),temp.path());picker->setFileMode(QFileDialog::Directory);dialogs.present(picker);QTest::qWait(180);
        QVERIFY(!picker->labelText(QFileDialog::Accept).isEmpty());QVERIFY(!renderControl(picker).isNull());
        if(!directory.isEmpty())QVERIFY(renderControl(picker).save(QDir(directory).filePath(code+"-picker.png")));
        QSignalSpy accepted(picker,&QDialog::accepted);QTest::keyClick(picker,Qt::Key_Escape);QCOMPARE(accepted.size(),0);dialogs.dismiss();
    }

    void folderIconsPersistThroughMoveTrashAndLibraryRecovery() {auto restoreLanguage=qScopeGuard([]{Foldera::initializeUiLanguage("zh-Hans");});try {
        QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("library")));Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();c.createFolder(root,"","A");c.createFolder(root,"","Target");
        c.execute("INSERT INTO folder_settings(root_id,rel_path,color,icon) VALUES(?,'A','#d97732','star')",{root});c.commit();Foldera::FileOperations files(c);
        files.renameDirectory(root,"A","Renamed");files.moveFolders(root,{"Renamed"},t.filePath("library/Target"));
        auto appearance=c.query("SELECT color,icon FROM folder_settings WHERE root_id=? AND rel_path='Target/Renamed'",{root}).first();QCOMPARE(appearance.value("icon").toString(),QString("star"));QCOMPARE(appearance.value("color").toString(),QString("#d97732"));
        const auto rows=c.displayRows({{"root_id",root},{"folder","Target"},{"direct_children",true}},QString());QCOMPARE(rows.first().value("icon").toString(),QString("star"));
        files.deleteFolders(root,{"Target/Renamed"});const auto trashed=c.displayRows({{"root_id",root},{"view","removed"}},QString());QCOMPARE(trashed.first().value("icon").toString(),QString("star"));QCOMPARE(trashed.first().value("color").toString(),QString("#d97732"));
        const auto group=c.query("SELECT id FROM folder_trash WHERE root_id=?",{root}).first().value("id").toString();files.restoreFolders(root,{group});
        QCOMPARE(c.query("SELECT icon FROM folder_settings WHERE root_id=? AND rel_path='Target/Renamed'",{root}).first().value("icon").toString(),QString("star"));
        Foldera::Catalog recovered(t.filePath("fresh-data"));const auto restored=recovered.openLibrary(t.filePath("library")).value("id").toInteger();QCOMPARE(recovered.query("SELECT icon FROM folder_settings WHERE root_id=? AND rel_path='Target/Renamed'",{restored}).first().value("icon").toString(),QString("star"));
        const auto ids=Foldera::Theme::folderIconIds();QCOMPARE(ids.size(),100);QSet<QByteArray> pictures;
        for(const auto& locale:Foldera::I18n::supportedLocales()){Foldera::initializeUiLanguage(locale);for(const auto& id:ids){const auto key=QStringLiteral("folder.icon.")+id;QVERIFY(!Foldera::I18n::text(key.toUtf8().constData()).startsWith('['));}}
        for(const auto& id:ids){const auto glyph=Foldera::Theme::folderIcon(id,"#d97732",32);QCOMPARE(glyph.pixmap(32,32,QIcon::Selected).toImage(),glyph.pixmap(32,32).toImage());const auto image=Foldera::Theme::folderIcon(id,"#d97732",32).pixmap(32,32).toImage();QVERIFY(!image.isNull());QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);image.save(&buffer,"PNG");pictures.insert(png);}
        QCOMPARE(pictures.size(),100);Foldera::initializeUiLanguage("zh-Hans");QCOMPARE(Foldera::Theme::folderIcon("unknown",{},20).pixmap(20,20).toImage(),Foldera::Theme::folderIcon().pixmap(20,20).toImage());
    }catch(const std::exception& e){Foldera::initializeUiLanguage("zh-Hans");QFAIL(e.what());}}
    void folderIconPickerUsesGridAndKeepsColorIndependent() {try {
        QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("library")));QSettings settings(t.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("folder_hierarchy",true);settings.sync();
        Foldera::MainWindow window(t.filePath("data"));auto& c=window.librarySession().catalog;const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();c.createFolder(root,"","A");c.createFolder(root,"","B");c.execute("INSERT INTO folder_settings(root_id,rel_path,color) VALUES(?,'A','#d97732')",{root});c.commit();window.activateLibrary(root,false);window.resize(1100,800);window.show();auto* nav=window.findChild<Foldera::NavigationTree*>();auto* gallery=window.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!gallery->isLoading());
        auto itemFor=[&](const QString& path){QTreeWidgetItemIterator it(nav);while(*it){if((*it)->data(0,Qt::UserRole).toJsonObject().value("folder")==path)return *it;++it;}return static_cast<QTreeWidgetItem*>(nullptr);};
        auto context=[&](bool resetColor=false){bool found=false;QTimer::singleShot(0,&window,[&]{auto* menu=window.findChild<QMenu*>("navigationContextMenu");if(!menu)return;if(resetColor){auto* colors=menu->findChild<QMenu*>("folderColorMenu");if(colors)for(auto* action:colors->actions())if(action->property("folderColor").isValid()&&action->property("folderColor").toString().isEmpty()){found=true;action->trigger();break;}}else if(auto* action=menu->findChild<QAction*>("chooseFolderIcon")){found=true;action->trigger();}menu->close();});nav->customContextMenuRequested(nav->visualItemRect(itemFor("A")).center());return found;};
        nav->clearSelection();itemFor("A")->setSelected(true);itemFor("B")->setSelected(true);
        for(bool light:{false,true}){
            Foldera::Theme::apply(light);QVERIFY(context());auto* dialog=window.findChild<QDialog*>("folderIconDialog");QVERIFY(dialog&&dialog->isWindow());auto* grid=dialog->findChild<QListWidget*>("folderIconGrid");QVERIFY(grid);QCOMPARE(grid->count(),100);QCOMPARE(grid->viewMode(),QListView::IconMode);QCOMPARE(grid->dragDropMode(),QAbstractItemView::NoDragDrop);QTest::qWait(180);QCOMPARE(grid->visualItemRect(grid->item(0)).top(),grid->visualItemRect(grid->item(1)).top());QVERIFY(grid->visualItemRect(grid->item(0)).left()!=grid->visualItemRect(grid->item(1)).left());QVERIFY(!grid->item(0)->toolTip().isEmpty());
            const auto resting=renderControl(grid);grid->setCurrentRow(1);grid->setFocus(Qt::TabFocusReason);QVERIFY(resting!=renderControl(grid));grid->setEnabled(false);QVERIFY(!renderControl(grid).isNull());grid->setEnabled(true);const auto at=grid->visualItemRect(grid->item(2)).center();QMouseEvent hover(QEvent::MouseMove,QPointF(at),QPointF(grid->viewport()->mapToGlobal(at)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(grid->viewport(),&hover);QVERIFY(!renderControl(grid).isNull());
            const auto output=qEnvironmentVariable("FOLDERA_FOLDER_ICON_RENDER");if(!output.isEmpty())QVERIFY(renderControl(dialog).save(output+(light?"-light.png":"-dark.png")));dialog->resize(390,410);QVERIFY(grid->visualItemRect(grid->item(1)).top()==grid->visualItemRect(grid->item(0)).top());QTest::keyClick(dialog,Qt::Key_Escape);QTRY_VERIFY(!window.findChild<QDialog*>("folderIconDialog"));QCOMPARE(c.query("SELECT icon FROM folder_settings WHERE root_id=? AND rel_path='A'",{root}).first().value("icon").toString(),QString());
        }
        Foldera::Theme::apply(false);QVERIFY(context());auto* dialog=window.findChild<QDialog*>("folderIconDialog");auto* grid=dialog->findChild<QListWidget*>("folderIconGrid");QTest::qWait(180);QTest::mouseClick(grid->viewport(),Qt::LeftButton,Qt::NoModifier,grid->visualItemRect(grid->item(0)).center());QTRY_COMPARE(c.query("SELECT count(*) n FROM folder_settings WHERE root_id=? AND icon='star'",{root}).first().value("n").toInt(),2);QTRY_VERIFY(!window.findChild<QDialog*>("folderIconDialog"));
        QCOMPARE(c.query("SELECT color FROM folder_settings WHERE root_id=? AND rel_path='A'",{root}).first().value("color").toString(),QString("#d97732"));
        QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(itemFor("A")->icon(0).pixmap(20,20).toImage(),Foldera::Theme::folderIcon("star","#d97732").pixmap(20,20).toImage());
        nav->clearSelection();itemFor("A")->setSelected(true);QVERIFY(context());dialog=window.findChild<QDialog*>("folderIconDialog");grid=dialog->findChild<QListWidget*>("folderIconGrid");grid->setCurrentRow(1);grid->setFocus();QTest::keyClick(grid,Qt::Key_Return);QTRY_COMPARE(c.query("SELECT icon FROM folder_settings WHERE root_id=? AND rel_path='A'",{root}).first().value("icon").toString(),QString("heart"));QTRY_VERIFY(!window.findChild<QDialog*>("folderIconDialog"));
        itemFor("A")->setSelected(true);QVERIFY(context(true));QCOMPARE(c.query("SELECT icon FROM folder_settings WHERE root_id=? AND rel_path='A'",{root}).first().value("icon").toString(),QString("heart"));
        QVERIFY(context());dialog=window.findChild<QDialog*>("folderIconDialog");dialog->findChild<QPushButton*>("resetFolderIcon")->click();QTRY_VERIFY(c.query("SELECT * FROM folder_settings WHERE root_id=? AND rel_path='A'",{root}).isEmpty());QCOMPARE(c.query("SELECT icon FROM folder_settings WHERE root_id=? AND rel_path='B'",{root}).first().value("icon").toString(),QString("star"));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void ownedFolderTrashPreservesStructureAndPriorTrash() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath("source.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("original");source.close();
        Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();c.createFolder(root,"","A");c.createFolder(root,"A","Sub");c.createFolder(root,"A/Sub","Empty");
        c.execute("INSERT INTO folder_settings(root_id,rel_path,color) VALUES(?,'A/Sub','#123456')",{root});c.commit();
        const auto a=c.ownFile(root,source.fileName(),"A/a.png"),b=c.ownFile(root,source.fileName(),"A/Sub/b.png"),prior=c.ownFile(root,source.fileName(),"A/old.png");c.update({prior.value("id")},{{"hidden",1}});
        Foldera::FileOperations files(c);const auto result=files.deleteFolders(root,{"A","A/Sub"});QCOMPARE(result.value("count").toInt(),1);QCOMPARE(result.value("assets").toInt(),2);QVERIFY(c.folderPaths(root).isEmpty());
        const auto groups=c.query("SELECT * FROM folder_trash");QCOMPARE(groups.size(),1);const auto group=groups.first().value("id").toString();
        QCOMPARE(c.assets({{"root_id",root},{"view","removed"},{"trash_group",group}}).size(),2);QCOMPARE(c.displayRows({{"root_id",root},{"view","removed"}},QString()).size(),2);QCOMPARE(c.counts(root).value("removed").toInt(),2);
        for(const auto& row:{a,b,prior})QVERIFY(QFileInfo::exists(c.pathFor(row)));QVERIFY(QFileInfo::exists(source.fileName()));
        QCOMPARE(files.restoreFolders(root,{group}).value("count").toInt(),1);QVERIFY(c.folderPaths(root).contains("A/Sub/Empty"));QCOMPARE(c.query("SELECT color FROM folder_settings WHERE root_id=? AND rel_path='A/Sub'",{root}).first().value("color").toString(),QString("#123456"));
        QCOMPARE(c.asset(a.value("id").toInteger()).value("hidden").toInt(),0);QCOMPARE(c.asset(prior.value("id").toInteger()).value("hidden").toInt(),1);QVERIFY(c.query("SELECT * FROM folder_trash").isEmpty());
        c.execute("CREATE TRIGGER reject_folder_trash BEFORE UPDATE OF hidden ON assets WHEN NEW.hidden=1 BEGIN SELECT RAISE(ABORT,'fixture failure'); END");
        QVERIFY_EXCEPTION_THROWN(files.deleteFolders(root,{"A"}),Foldera::Error);QVERIFY(c.folderPaths(root).contains("A/Sub/Empty"));QVERIFY(c.query("SELECT * FROM folder_trash").isEmpty());QVERIFY(QFileInfo::exists(c.pathFor(a)));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void ownedFolderTrashSurvivesRecoveryAndNameReuse() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath("source.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("original");source.close();QString uid,group;
        {Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();c.createFolder(root,"","A");c.createFolder(root,"A","Empty");const auto row=c.ownFile(root,source.fileName(),"A/a.png");uid=row.value("uid").toString();Foldera::FileOperations(c).deleteFolders(root,{"A"});group=c.query("SELECT id FROM folder_trash").first().value("id").toString();}
        Foldera::Catalog c(t.filePath("recovered"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();QCOMPARE(c.query("SELECT id FROM folder_trash").first().value("id").toString(),group);
        c.createFolder(root,"","A");Foldera::FileOperations files(c);files.renameDirectory(root,"A","Other");QCOMPARE(c.query("SELECT rel_path FROM assets WHERE uid=?",{uid}).first().value("rel_path").toString(),QString("A/a.png"));c.createFolder(root,"","A");
        files.restoreFolders(root,{group});QVERIFY(c.folderPaths(root).contains("A (2)/Empty"));const auto row=c.query("SELECT * FROM assets WHERE uid=?",{uid}).first();QCOMPARE(row.value("rel_path").toString(),QString("A (2)/a.png"));QCOMPARE(row.value("hidden").toInt(),0);QVERIFY(QFileInfo::exists(c.pathFor(row)));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void ownedFolderPermanentDeleteKeepsPartialFailures() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath("source.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("original");source.close();Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();c.createFolder(root,"","A");
        const auto a=c.ownFile(root,source.fileName(),"A/a.png"),b=c.ownFile(root,source.fileName(),"A/b.png");Foldera::FileOperations files(c);files.deleteFolders(root,{"A"});const auto group=c.query("SELECT id FROM folder_trash").first().value("id").toString();
        c.execute("CREATE TRIGGER reject_one_folder_delete BEFORE DELETE ON assets WHEN OLD.id="+QString::number(b.value("id").toInteger())+" BEGIN SELECT RAISE(ABORT,'fixture failure'); END");
        const auto partial=files.deleteRemovedItems(root,{}, {group});QCOMPARE(partial.value("count").toInt(),1);QCOMPARE(partial.value("folders").toInt(),0);QCOMPARE(partial.value("failed").toArray().size(),1);QVERIFY(!QFileInfo::exists(c.pathFor(a)));QVERIFY(QFileInfo::exists(c.pathFor(b)));QCOMPARE(c.query("SELECT * FROM folder_trash").size(),1);
        c.execute("DROP TRIGGER reject_one_folder_delete");const auto completed=files.deleteRemovedItems(root,{}, {group});QCOMPARE(completed.value("folders").toInt(),1);QVERIFY(c.query("SELECT * FROM folder_trash").isEmpty());QVERIFY(QFileInfo::exists(source.fileName()));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void ownedFolderDeleteUiUsesInternalTrash() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QSettings settings(t.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("folder_hierarchy",true);settings.setValue("auto_scan",false);settings.sync();Foldera::MainWindow main(t.filePath("data"));auto& session=main.librarySession();auto& c=session.catalog;const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();c.createFolder(root,"","Empty");main.activateLibrary(root,false);main.show();
        QVERIFY(!main.findChild<QFrame*>("inspectorFooter"));auto* view=main.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!view->isLoading()&&view->allRows().size()==1);view->setCurrentIndex(view->model()->index(0,0));view->setFocus();QTest::keyClick(view,Qt::Key_Delete);QTRY_VERIFY(!session.busy()&&c.folderPaths(root).isEmpty());QVERIFY(!main.findChild<QDialog*>("deleteFoldersConfirmation"));
        auto* navigation=main.findChild<Foldera::NavigationTree*>("navigation");navigation->itemClicked(navigation->topLevelItem(2),0);QTRY_VERIFY(!view->isLoading()&&view->allRows().size()==1);QVERIFY(view->allRows().first().value("is_folder").toBool());
        bool restored=false;QTimer::singleShot(0,&main,[&]{auto* menu=main.findChild<QMenu*>("assetContextMenu");if(!menu)return;for(auto* action:menu->actions())if(action->text()==QStringLiteral("恢复")){restored=true;action->trigger();break;}menu->close();});view->customContextMenuRequested(view->visualRect(view->model()->index(0,0)).center());QVERIFY(restored);QTRY_VERIFY(!session.busy()&&c.folderPaths(root).contains("Empty"));
        Foldera::FileOperations(c).deleteFolders(root,{"Empty"});main.refresh();QTRY_VERIFY(!view->isLoading()&&view->allRows().size()==1);view->selectAll();main.activateWindow();view->setFocus();QTRY_VERIFY(view->hasFocus());QCOMPARE(view->selectedRows(true).size(),1);QTest::keyClick(view,Qt::Key_Delete);auto* dialog=static_cast<Foldera::ConfirmationDialog*>(main.findChild<QDialog*>("permanentDeleteConfirmation"));QVERIFY(dialog);QTest::keyClick(dialog,Qt::Key_Escape);QTRY_VERIFY(!main.findChild<QDialog*>("permanentDeleteConfirmation"));QCOMPARE(c.query("SELECT * FROM folder_trash").size(),1);
        view->selectAll();main.activateWindow();view->setFocus();QTRY_VERIFY(view->hasFocus());QTest::keyClick(view,Qt::Key_Delete);dialog=static_cast<Foldera::ConfirmationDialog*>(main.findChild<QDialog*>("permanentDeleteConfirmation"));QVERIFY(dialog);dialog->confirmButton()->click();QTRY_VERIFY(!session.busy()&&c.query("SELECT * FROM folder_trash").isEmpty());main.exitFromTray();
    }catch(const std::exception& e){QFAIL(e.what());}}
    void startupIdentityBackfillDoesNotRewriteOwnedLibrary() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));qint64 root;
        {Foldera::Catalog c(t.filePath("data"));root=c.openLibrary(t.filePath("library")).value("id").toInteger();}
        seedOwnedStartup(t.filePath("data"),root,24000,true);
        QElapsedTimer elapsed;elapsed.start();Foldera::Catalog c(t.filePath("data"));const auto milliseconds=elapsed.elapsed();
        QCOMPARE(c.query("SELECT COUNT(*) n FROM assets WHERE instance_id<>''").first().value("n").toInt(),24000);
        QVERIFY(c.query("SELECT * FROM owned_dirty").isEmpty());QVERIFY(!QFileInfo::exists(t.filePath("library/metadata")));
        qInfo()<<"STARTUP_IDENTITY_24000 initialization_ms"<<milliseconds;QVERIFY(milliseconds<2000);
        c.execute("UPDATE assets SET note='edited' WHERE id=1");QCOMPARE(c.query("SELECT COUNT(*) n FROM owned_dirty").first().value("n").toInt(),1);c.rollback();
    }catch(const std::exception& e){QFAIL(e.what());}}
    void startupPendingWritesRecoverAfterWindowIsVisible_data() {QTest::addColumn<bool>("blocked");QTest::newRow("pending")<<false;QTest::newRow("write-failure-and-retry")<<true;}
    void startupPendingWritesRecoverAfterWindowIsVisible() {try {
        QFETCH(bool,blocked);QTemporaryDir t;QDir().mkpath(t.filePath("library"));qint64 root;
        {Foldera::Catalog c(t.filePath("data"));root=c.openLibrary(t.filePath("library")).value("id").toInteger();}
        seedOwnedStartup(t.filePath("data"),root,256,false);
        QFile manifest(t.filePath("library/library.json"));QVERIFY(manifest.open(QIODevice::ReadOnly));auto object=QJsonDocument::fromJson(manifest.readAll()).object();manifest.close();object["fixture"]=QString(4*1024*1024,'x');QVERIFY(manifest.open(QIODevice::WriteOnly));manifest.write(QJsonDocument(object).toJson());manifest.close();
        const auto metadata=t.filePath("library/metadata");if(blocked){QFile obstruction(metadata);QVERIFY(obstruction.open(QIODevice::WriteOnly));obstruction.write("blocked");}
        QElapsedTimer elapsed;elapsed.start();Foldera::MainWindow window(t.filePath("data"));auto& session=window.librarySession();window.show();
        QVERIFY(window.isVisible());QVERIFY(elapsed.elapsed()<2000);QCOMPARE(session.catalog.query("SELECT COUNT(*) n FROM owned_dirty").first().value("n").toInt(),256);
        int beats=0;QTimer heartbeat;heartbeat.setInterval(1);connect(&heartbeat,&QTimer::timeout,&window,[&]{++beats;});heartbeat.start();
        QSignalSpy completed(&session,&Foldera::LibrarySession::taskCompleted),errors(&session,&Foldera::LibrarySession::error);
        QTRY_VERIFY_WITH_TIMEOUT(!completed.isEmpty()||!errors.isEmpty(),15000);QTRY_VERIFY(!session.hasPendingOperations());QVERIFY(beats>1);
        if(blocked){QVERIFY(!errors.isEmpty());QCOMPARE(session.catalog.query("SELECT COUNT(*) n FROM owned_dirty").first().value("n").toInt(),256);QVERIFY(QFile::remove(metadata));session.enqueue([](Foldera::Catalog& c,const Foldera::FileTask&){c.syncOwned();return QJsonObject{{"silent_completion",true}};},{},"retry",root,false);QTRY_VERIFY_WITH_TIMEOUT(!session.hasPendingOperations(),15000);}else QVERIFY(errors.isEmpty());
        QVERIFY(session.catalog.query("SELECT * FROM owned_dirty").isEmpty());QCOMPARE(QDir(metadata).entryList({"*.json"},QDir::Files).size(),256);
        QFile saved(metadata+'/'+QString("%1").arg(256,32,16,QChar('0'))+".json");QVERIFY(saved.open(QIODevice::ReadOnly));const auto row=QJsonDocument::fromJson(saved.readAll()).object();QCOMPARE(row.value("note").toString(),QString("preserved"));QCOMPARE(row.value("rating").toInt(),3);
        qInfo()<<"STARTUP_PENDING_256 elapsed_ms"<<elapsed.elapsed()<<"heartbeat"<<beats;window.exitFromTray();
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditLocalPipeHandlesOnceAndDropsIncompleteRequests() {
        QTemporaryDir t;int handled=0;const auto name=Foldera::instanceChannel(t.path()+"-pipe");auto handler=[](const char*,void* user)->void*{++*static_cast<int*>(user);QEventLoop nested;QTimer::singleShot(20,&nested,&QEventLoop::quit);nested.exec();return const_cast<char*>("{\"ok\":true}");};
        auto* server=static_cast<QLocalServer*>(foldera_server_create(this,name.toUtf8().constData(),handler,&handled));server->setProperty("foldera.request_timeout",100);QVERIFY(server->isListening());QLocalSocket client;client.connectToServer(name);QTRY_COMPARE(client.state(),QLocalSocket::ConnectedState);client.write("{}\n");client.flush();QTimer::singleShot(5,&client,[&client]{client.write("{}\n");client.flush();});QTRY_COMPARE(client.state(),QLocalSocket::UnconnectedState);QCOMPARE(handled,1);
        QLocalSocket incomplete;incomplete.connectToServer(name);QTRY_COMPARE(incomplete.state(),QLocalSocket::ConnectedState);incomplete.write("{");incomplete.flush();QTRY_COMPARE(incomplete.state(),QLocalSocket::UnconnectedState);QCOMPARE(handled,1);server->close();delete server;
    }
    void auditCommittedImportKeepsResultAndUndo() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath("source.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("source");source.close();
        Foldera::LibrarySession s(t.filePath("data"));const auto root=s.catalog.openLibrary(t.filePath("library")).value("id").toInteger();s.activateLibrary(root,false);QDir().mkpath(t.filePath("library/.cache/layout.bin"));QSignalSpy errors(&s,&Foldera::LibrarySession::error);
        s.importFiles({source.fileName()},t.filePath("library"),root);QTRY_VERIFY(!s.busy());QCOMPARE(s.catalog.assets().size(),1);QCOMPARE(s.stackFor(root)->count(),1);QVERIFY(!errors.isEmpty());QCOMPARE(s.catalog.query("SELECT * FROM owned_dirty").size(),1);
        QVERIFY(QDir().rmdir(t.filePath("library/.cache/layout.bin")));s.catalog.syncOwned();QVERIFY(s.catalog.query("SELECT * FROM owned_dirty").isEmpty());s.stackFor(root)->undo();QTRY_VERIFY(!s.busy());QVERIFY(s.catalog.assets().isEmpty());QVERIFY(source.exists());
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditCommittedImageEditHasUndoAndSqlFailureRestoresBytes() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QImage image(20,10,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(t.filePath("source.png")));Foldera::LibrarySession s(t.filePath("data"));const auto root=s.catalog.openLibrary(t.filePath("library")).value("id").toInteger();s.activateLibrary(root,false);const auto row=s.catalog.ownFile(root,t.filePath("source.png"),"a.png");const auto id=row.value("id").toInteger();const auto path=s.catalog.pathFor(row);QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        QVERIFY(QFile::remove(t.filePath("library/.cache/layout.bin")));QDir().mkpath(t.filePath("library/.cache/layout.bin"));s.transformImage(id,0);QTRY_VERIFY(!s.busy());QCOMPARE(QImage(path).size(),QSize(10,20));QCOMPARE(s.undoStack()->count(),1);s.undoStack()->undo();QTRY_VERIFY(!s.busy());QCOMPARE(QImage(path).size(),QSize(20,10));
        s.catalog.execute("CREATE TRIGGER reject_edit BEFORE UPDATE OF width ON assets BEGIN SELECT RAISE(ABORT,'fixture SQL failure'); END");s.catalog.commit();bool failed=false;try{Foldera::FileOperations(s.catalog).transformImage(id,0);}catch(const std::exception&){failed=true;}QVERIFY(failed);QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);original.close();QCOMPARE(s.catalog.asset(id).value("width").toInt(),20);
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditUndoAndQueuedRenameRejectReusedIds_data() {QTest::addColumn<bool>("owned");QTest::newRow("owned")<<true;QTest::newRow("legacy")<<false;}
    void auditUndoAndQueuedRenameRejectReusedIds() {try {
        QFETCH(bool,owned);QTemporaryDir t;QDir().mkpath(t.filePath("library"));QImage image(20,10,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(t.filePath("source.png")));if(!owned)QVERIFY(image.save(t.filePath("library/seed.png")));
        Foldera::LibrarySession s(t.filePath("data"));const auto root=s.catalog.openLibrary(t.filePath("library")).value("id").toInteger();s.activateLibrary(root,false);QJsonObject old;
        if(owned)old=s.catalog.ownFile(root,t.filePath("source.png"),"old.png");else {const auto id=s.catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'seed.png','seed.png','png','image',1)",{root}).value("lastrowid");s.catalog.commit();old=s.catalog.asset(id.toInteger());}
        const auto id=old.value("id").toInteger();s.editMetadata({id},"rating",5);auto release=std::make_shared<std::atomic_bool>(false);s.enqueue([release](Foldera::Catalog&,const Foldera::FileTask&){QElapsedTimer timer;timer.start();while(!release->load()&&timer.elapsed()<1000)QThread::msleep(1);return QJsonObject();},{},"hold",root,false);s.renameAssets({QJsonArray{id,"wrong.png"}});
        s.catalog.execute("DELETE FROM assets WHERE id=?",{id});s.catalog.commit();QJsonObject fresh;if(owned)fresh=s.catalog.ownFile(root,t.filePath("source.png"),"new.png");else {s.catalog.execute("INSERT INTO assets(id,root_id,rel_path,name,ext,kind,added) VALUES(?,?,'seed.png','seed.png','png','image',1)",{id,root});s.catalog.commit();fresh=s.catalog.asset(id);}
        QCOMPARE(fresh.value("id"),old.value("id"));QVERIFY(fresh.value("instance_id")!=old.value("instance_id"));release->store(true);QTRY_VERIFY(!s.busy());QCOMPARE(s.catalog.asset(id).value("name"),fresh.value("name"));s.stackFor(root)->undo();QCOMPARE(s.catalog.asset(id).value("rating").toInt(),0);
    }catch(const std::exception& e){QFAIL(e.what());}}
    void ownedLibrarySelectionResolvesStorageAndWrapper() {try {
        QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("wrapper/library")));
        QFile source(t.filePath("user.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("{}");source.close();
        Foldera::Catalog seed(t.filePath("seed"));const auto root=seed.openLibrary(t.filePath("wrapper/library")).value("id").toInteger();
        seed.createFolder(root,"","metadata");const auto original=seed.ownFile(root,source.fileName(),"metadata/user.png");
        QDir().mkpath(t.filePath("wrapper/library/.cache/deep"));
        for(const auto& selected:QStringList{"wrapper","wrapper/library","wrapper/library/images","wrapper/library/metadata","wrapper/library/.cache/deep","wrapper/library/library.json",QString("wrapper/library/")+original.value("storage_path").toString()}) {
            Foldera::Catalog c(t.filePath("recovered-"+QString::number(qHash(selected))));
            const auto id=c.openLibrary(t.filePath(selected)).value("id").toInteger();QVERIFY(c.managed(id));
            QCOMPARE(QFileInfo(c.roots().first().value("path").toString()).canonicalFilePath(),QFileInfo(t.filePath("wrapper/library")).canonicalFilePath());
            QCOMPARE(c.assets().size(),1);QCOMPARE(c.assets().first().value("name").toString(),QString("user.png"));QCOMPARE(c.folderPaths(id),QStringList{"metadata"});
        }
        QVERIFY(QDir().mkpath(t.filePath("wrapper/other")));Foldera::Catalog other(t.filePath("other-data"));other.openLibrary(t.filePath("wrapper/other"));
        Foldera::Catalog ambiguous(t.filePath("ambiguous"));QVERIFY_EXCEPTION_THROWN(ambiguous.openLibrary(t.filePath("wrapper")),Foldera::Error);QVERIFY(ambiguous.roots().isEmpty());
    }catch(const std::exception& e){QFAIL(e.what());}}
    void ownedLibraryPromotionDiscardsOnlyPhysicalIndex() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath("user.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("{}");source.close();
        Foldera::Catalog seed(t.filePath("seed"));const auto root=seed.openLibrary(t.filePath("library")).value("id").toInteger();seed.createFolder(root,"","Real");const auto original=seed.ownFile(root,source.fileName(),"Real/user.png");
        Foldera::Catalog c(t.filePath("data"));const auto id=c.execute("INSERT INTO roots(path,name) VALUES(?,'old')",{t.filePath("library")}).value("lastrowid").toInteger();
        c.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'metadata/junk.png','junk.png','png','image',1)",{id});c.execute("INSERT INTO folders VALUES(?,'metadata')",{id});c.commit();
        QFile metadata(t.filePath("library/metadata/"+original.value("uid").toString()+".json"));QVERIFY(metadata.open(QIODevice::ReadOnly));const auto saved=metadata.readAll();metadata.close();QVERIFY(metadata.open(QIODevice::WriteOnly));metadata.write("{}");metadata.close();
        QVERIFY_THROWS_EXCEPTION(Foldera::Error,c.openLibrary(t.filePath("library/metadata")));QVERIFY(!c.managed(id));QCOMPARE(c.assets().size(),1);QCOMPARE(c.assets().first().value("name").toString(),QString("junk.png"));QCOMPARE(c.folderPaths(id),QStringList{"metadata"});
        QVERIFY(metadata.open(QIODevice::WriteOnly));metadata.write(saved);metadata.close();
        QCOMPARE(c.openLibrary(t.filePath("library/metadata")).value("id").toInteger(),id);QVERIFY(c.managed(id));QCOMPARE(c.assets().size(),1);QCOMPARE(c.assets().first().value("uid"),original.value("uid"));QCOMPARE(c.folderPaths(id),QStringList{"Real"});
        QVERIFY(QFileInfo::exists(c.pathFor(c.assets().first())));QVERIFY(QFileInfo::exists(t.filePath("library/metadata/"+original.value("uid").toString()+".json")));
        Foldera::Catalog restored(t.filePath("fresh"));restored.openLibrary(t.filePath("library"));QCOMPARE(restored.folderPaths(restored.roots().first().value("id").toInteger()),QStringList{"Real"});
        QVERIFY(QFile::remove(t.filePath("library/library.json")));Foldera::Catalog damaged(t.filePath("damaged"));QVERIFY_EXCEPTION_THROWN(damaged.openLibrary(t.filePath("library/images")),Foldera::Error);QVERIFY(damaged.roots().isEmpty());
    }catch(const std::exception& e){QFAIL(e.what());}}
    void legacyScanSkipsNestedOwnedLibraryAndRepairsOldEntries() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("parent/nested"));QFile source(t.filePath("parent/user.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("{}");source.close();
        Foldera::Catalog seed(t.filePath("seed"));seed.openLibrary(t.filePath("parent/nested"));
        Foldera::Catalog c(t.filePath("data"));const auto id=c.execute("INSERT INTO roots(path,name) VALUES(?,'legacy')",{t.filePath("parent")}).value("lastrowid");
        c.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'nested/library.json','library.json','json','other',1)",{id});c.execute("INSERT INTO folders VALUES(?,'nested/metadata')",{id});c.commit();
        const auto bytes=QJsonDocument(QJsonObject{{"data",t.filePath("data")},{"roots",QJsonArray{id}},{"lazy",true}}).toJson(QJsonDocument::Compact);auto* scan=foldera_scan_create();auto* raw=foldera_scan_run(scan,bytes.constData(),nullptr,nullptr,nullptr);const auto result=QJsonDocument::fromJson(static_cast<char*>(raw)).object();foldera_free(raw);foldera_scan_destroy(scan);
        QVERIFY2(result.value("errors").toArray().isEmpty(),QJsonDocument(result).toJson().constData());QCOMPARE(c.assets().size(),1);QCOMPARE(c.assets().first().value("name").toString(),QString("user.png"));QVERIFY(c.folderPaths(id.toInteger()).isEmpty());QVERIFY(QFileInfo::exists(t.filePath("parent/nested/library.json")));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditRestoreRetryAndDuplicateLibraryLeaveNoPartialRoot() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath("source.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("original");source.close();Foldera::Catalog seed(t.filePath("seed"));const auto id=seed.openLibrary(t.filePath("library")).value("id").toInteger();const auto row=seed.ownFile(id,source.fileName(),"source.png");const auto metadata=t.filePath("library/metadata/"+row.value("uid").toString()+".json");QFile file(metadata);QVERIFY(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();file.close();QVERIFY(file.open(QIODevice::WriteOnly));file.write("{}");file.close();Foldera::Catalog c(t.filePath("recovery"));QVERIFY_EXCEPTION_THROWN(c.openLibrary(t.filePath("library")),Foldera::Error);QVERIFY(c.roots(true).isEmpty());QVERIFY(file.open(QIODevice::WriteOnly));file.write(bytes);file.close();const auto restored=c.openLibrary(t.filePath("library")).value("id").toInteger();QVERIFY(c.managed(restored));QCOMPARE(c.assets().size(),1);
        QDir().mkpath(t.filePath("copy"));QVERIFY(QFile::copy(t.filePath("library/library.json"),t.filePath("copy/library.json")));QVERIFY_EXCEPTION_THROWN(c.openLibrary(t.filePath("copy")),Foldera::Error);QCOMPARE(c.roots(true).size(),1);
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditRelinkIdentityAndOfflineWrites() {try {
        QTemporaryDir t;for(const auto& name:{"a","b"})QDir().mkpath(t.filePath(name));Foldera::Catalog c(t.filePath("data"));const auto a=c.openLibrary(t.filePath("a")).value("id").toInteger();{Foldera::Catalog other(t.filePath("other"));other.openLibrary(t.filePath("b"));}
        QFile b(t.filePath("b/library.json"));QVERIFY(b.open(QIODevice::ReadOnly));const auto original=b.readAll();b.close();QVERIFY_EXCEPTION_THROWN(c.relinkRoot(a,t.filePath("b")),Foldera::Error);QVERIFY(b.open(QIODevice::ReadOnly));QCOMPARE(b.readAll(),original);b.close();QVERIFY(QDir().rename(t.filePath("a"),t.filePath("moved")));c.createFolder(a,"","offline-change");QVERIFY(!QFileInfo::exists(t.filePath("a")));{Foldera::LibrarySession restarted(t.filePath("data"));QSignalSpy errors(&restarted,&Foldera::LibrarySession::error);QVERIFY(!QFileInfo::exists(t.filePath("a")));QTRY_VERIFY(!errors.isEmpty());QTRY_VERIFY(!restarted.hasPendingOperations());QVERIFY(!QFileInfo::exists(t.filePath("a")));QCOMPARE(restarted.catalog.query("SELECT * FROM owned_library_dirty WHERE root_id=?",{a}).size(),1);}
        c.relinkRoot(a,t.filePath("moved"));QVERIFY(c.query("SELECT * FROM owned_library_dirty WHERE root_id=?",{a}).isEmpty());QVERIFY(QFileInfo::exists(t.filePath("moved/library.json")));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditPreIdentityLibraryCanRelinkWithoutRegisteringACopy() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath("source.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("data");source.close();qint64 id=0;
        {Foldera::Catalog c(t.filePath("data"));id=c.openLibrary(t.filePath("library")).value("id").toInteger();c.ownFile(id,source.fileName(),"a.png");c.execute("UPDATE roots SET library_uid='' WHERE id=?",{id});c.commit();}
        QVERIFY(QDir().rename(t.filePath("library"),t.filePath("moved")));Foldera::Catalog c(t.filePath("data"));const auto relocated=c.openLibrary(t.filePath("moved"));QCOMPARE(relocated.value("id").toInteger(),id);QVERIFY(relocated.value("relocated").toBool());QCOMPARE(c.roots().size(),1);QCOMPARE(c.assets().size(),1);
        QDir().mkpath(t.filePath("empty"));const auto empty=c.openLibrary(t.filePath("empty")).value("id").toInteger();c.execute("UPDATE roots SET library_uid='' WHERE id=?",{empty});c.commit();Foldera::Catalog restarted(t.filePath("data"));QCOMPARE(restarted.openLibrary(t.filePath("empty")).value("id").toInteger(),empty);
    }catch(const std::exception& e){QFAIL(e.what());}}
    void renamedOwnedLibraryKeepsIndexAndPendingEdits() {try {
        QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("library")));
        QFile source(t.filePath("source.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("original");source.close();
        Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();
        c.createFolder(root,"","Category");const auto row=c.ownFile(root,source.fileName(),"Category/source.png");const auto id=row.value("id").toInteger();
        c.update({id},{{"missing",1},{"favorite",1}});
        const auto relative="metadata/"+row.value("uid").toString()+".json";
        QFile original(t.filePath("library/"+relative));QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        QVERIFY(QDir().rename(t.filePath("library"),t.filePath(QStringLiteral("改名后的库"))));
        c.update({id},{{"note","pending edit"}});QCOMPARE(c.query("SELECT * FROM owned_dirty").size(),1);
        for(int retry=0;retry<2;++retry) {
            const auto opened=c.openLibrary(t.filePath(QStringLiteral("改名后的库")));QCOMPARE(opened.value("id").toInteger(),root);
            QCOMPARE(c.query("SELECT * FROM owned_dirty").size(),1);QCOMPARE(c.assets().size(),1);
            QCOMPARE(c.asset(id).value("missing").toInt(),1);QCOMPARE(c.asset(id).value("favorite").toInt(),1);
            QFile unchanged(t.filePath(QStringLiteral("改名后的库/")+relative));QVERIFY(unchanged.open(QIODevice::ReadOnly));QCOMPARE(unchanged.readAll(),bytes);
            QVERIFY(!QFileInfo::exists(t.filePath("library")));
        }
        c.syncOwned();QVERIFY(c.query("SELECT * FROM owned_dirty").isEmpty());
        QFile saved(t.filePath(QStringLiteral("改名后的库/")+relative));QVERIFY(saved.open(QIODevice::ReadOnly));QCOMPARE(QJsonDocument::fromJson(saved.readAll()).object().value("note").toString(),QString("pending edit"));saved.close();
        QVERIFY(QDir().rename(t.filePath(QStringLiteral("改名后的库")),t.filePath("renamed-again")));
        QCOMPARE(c.openLibrary(t.filePath("renamed-again")).value("id").toInteger(),root);
        QVERIFY(c.query("SELECT * FROM owned_dirty").isEmpty());QCOMPARE(c.folderPaths(root),QStringList{"Category"});
    }catch(const std::exception& e){QFAIL(e.what());}}
    void unavailableLibraryReturnsToWelcomeOnStartupAndOpen() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));qint64 root;
        {Foldera::Catalog c(t.filePath("data"));root=c.openLibrary(t.filePath("library")).value("id").toInteger();}
        QSettings settings(t.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("active_library",root);settings.setValue("auto_scan",false);settings.sync();
        QVERIFY(QDir().rename(t.filePath("library"),t.filePath("renamed")));
        Foldera::MainWindow window(t.filePath("data"));window.show();auto* welcome=window.findChild<QWidget*>("libraryWelcome");QVERIFY(welcome);
        QCOMPARE(window.librarySession().activeLibrary(),qint64(0));QVERIFY(welcome->isVisible());
        window.openLibrary(t.filePath("renamed"));QTRY_COMPARE(window.librarySession().activeLibrary(),root);QVERIFY(!welcome->isVisible());
        QVERIFY(QDir().rename(t.filePath("renamed"),t.filePath("renamed-again")));window.refresh();
        QCOMPARE(window.librarySession().activeLibrary(),qint64(0));QVERIFY(welcome->isVisible());QVERIFY(!QFileInfo::exists(t.filePath("renamed")));
        window.openLibrary(t.filePath("renamed-again"));QTRY_COMPARE(window.librarySession().activeLibrary(),root);
        window.openLibrary(t.filePath("does-not-exist"));QTRY_VERIFY(window.findChild<QDialog*>());QCOMPARE(window.librarySession().activeLibrary(),root);QVERIFY(!welcome->isVisible());
        settings.sync();QCOMPARE(settings.value("active_library").toLongLong(),root);
        window.findChild<QDialog*>()->reject();QTest::qWait(200);
        QFile manifest(t.filePath("renamed-again/library.json"));QVERIFY(manifest.open(QIODevice::WriteOnly));manifest.write("{}");manifest.close();
        window.activateLibrary(root,false);QCOMPARE(window.librarySession().activeLibrary(),qint64(0));QVERIFY(welcome->isVisible());
    }catch(const std::exception& e){QFAIL(e.what());}}
    void openingLibraryDoesNotBlockOnDatabaseWriter() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));Foldera::MainWindow window(t.filePath("data"));
        const auto root=window.librarySession().catalog.openLibrary(t.filePath("library")).value("id").toInteger();
        Foldera::Catalog blocker(t.filePath("data"));blocker.execute("UPDATE roots SET archived=0 WHERE id=?",{root});
        QTimer heartbeat;heartbeat.setInterval(10);QSignalSpy ticks(&heartbeat,&QTimer::timeout);heartbeat.start();
        QElapsedTimer elapsed;elapsed.start();window.openLibrary(t.filePath("library"));QVERIFY(elapsed.elapsed()<1000);
        QTRY_VERIFY_WITH_TIMEOUT(ticks.size()>=2,1000);QCOMPARE(window.librarySession().activeLibrary(),qint64(0));
        blocker.rollback();QTRY_COMPARE(window.librarySession().activeLibrary(),root);heartbeat.stop();
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditLogicalPathsCannotEscapeExportOrRestore() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath("source.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("original");source.close();Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();auto row=c.ownFile(root,source.fileName(),"source.png");
        for(const auto& path:QStringList{"../escape.png","C:/escape.png","//host/share/escape.png","a/../../escape.png","a\\escape.png"}){auto malicious=row;malicious["rel_path"]=path;QVERIFY_EXCEPTION_THROWN(Foldera::FileOperations(c).exportCopies({malicious},t.filePath("export")),Foldera::Error);}
        QVERIFY(!QFileInfo::exists(t.filePath("escape.png")));const auto metadata=t.filePath("library/metadata/"+row.value("uid").toString()+".json");QFile file(metadata);QVERIFY(file.open(QIODevice::WriteOnly));row["rel_path"]="../escape.png";file.write(QJsonDocument(row).toJson());file.close();Foldera::Catalog recovery(t.filePath("recovery"));QVERIFY_EXCEPTION_THROWN(recovery.openLibrary(t.filePath("library")),Foldera::Error);QVERIFY(recovery.roots().isEmpty());
    }catch(const std::exception& e){QFAIL(e.what());}}
    void unsupportedDirectImportKeepsOriginal() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath(QStringLiteral("source.自定义")));QVERIFY(source.open(QIODevice::WriteOnly));source.write("data");source.close();Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();QVERIFY_EXCEPTION_THROWN(c.ownFile(root,source.fileName(),QStringLiteral("分类/source.自定义")),Foldera::Error);QVERIFY(c.assets().isEmpty());QVERIFY(QFileInfo::exists(source.fileName()));QCOMPARE(QDir(t.filePath("library/images")).entryList(QDir::Files).size(),0);
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditVirtualReservedNamesAndTypeMapping() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QFile source(t.filePath("settings.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("key: value");source.close();Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();Foldera::FileOperations files(c);
        for(const auto& name:QStringList{"images","metadata",".hidden"}){c.createFolder(root,"",name);QCOMPARE(files.importFiles({source.fileName()},t.filePath("library/"+name),root).value("count").toInt(),1);}
        QCOMPARE(c.assets({{"kind","image"}}).size(),3);auto row=c.assets().first();files.moveMany({QJsonArray{row.value("id"),t.filePath("library/images/moved.png")}});QCOMPARE(c.asset(row.value("id").toInteger()).value("rel_path").toString(),QString("images/moved.png"));
        for(const auto& ext:QStringList{"heif","svgz","gif","psd","mp4","wav"})QVERIFY(!Foldera::mediaKind(ext).isEmpty());
        for(const auto& ext:QStringList{"pdf","ttc","zip","yaml","glb","fig","ai"})QVERIFY(Foldera::mediaKind(ext).isEmpty());
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditPermanentDeleteRemovesImageMasters_data(){QTest::addColumn<bool>("owned");QTest::newRow("owned")<<true;QTest::newRow("legacy")<<false;}
    void auditPermanentDeleteRemovesImageMasters() {try {
        QFETCH(bool,owned);QTemporaryDir t;QDir().mkpath(t.filePath("library"));QImage image(20,10,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(t.filePath("source.png")));if(!owned)QVERIFY(image.save(t.filePath("library/a.png")));Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();QJsonObject row;if(owned)row=c.ownFile(root,t.filePath("source.png"),"a.png");else{const auto id=c.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'a.png','a.png','png','image',1)",{root}).value("lastrowid");c.commit();row=c.asset(id.toInteger());}const auto id=row.value("id").toInteger();Foldera::FileOperations files(c);const auto edited=files.transformImage(id,0);QVERIFY(QFileInfo::exists(edited.value("backup").toString()));c.update({id},{{"hidden",1}});QCOMPARE(files.deleteRemovedAssets(root,{id}).value("count").toInt(),1);QVERIFY(c.asset(id).isEmpty());QVERIFY(!QFileInfo::exists(edited.value("backup").toString()));QVERIFY(!QFileInfo::exists(QFileInfo(edited.value("backup").toString()).absolutePath()));QVERIFY(QFileInfo::exists(t.filePath("source.png")));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditBrowserReceiptReportsDeletedTargetAndKeepsInbox() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));Foldera::MainWindow window(t.filePath("data"));auto& s=window.librarySession();const auto root=s.catalog.openLibrary(t.filePath("library")).value("id").toInteger();s.catalog.createFolder(root,"","Web");window.activateLibrary(root,false);Foldera::ApplicationBridge bridge(window,t.filePath("data"),nullptr,Foldera::instanceChannel(t.path()+"-browser"));auto release=std::make_shared<std::atomic_bool>(false);s.enqueue([release](Foldera::Catalog&,const Foldera::FileTask&){QElapsedTimer timer;timer.start();while(!release->load()&&timer.elapsed()<1000)QThread::msleep(1);return QJsonObject();},{},"hold",root,false);
        QDir().mkpath(t.filePath("library/.inbox"));const auto path=t.filePath("library/.inbox/a.png");QImage image(20,10,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(path));const auto queued=bridge.handleBrowser({{"action","files-added"},{"library_id",root},{"files",QJsonArray{QJsonObject{{"path",path},{"logical","Web/a.png"}}}}});QVERIFY(queued.value("queued").toBool());QVERIFY(!queued.value("indexed").toBool());s.catalog.execute("DELETE FROM folders WHERE root_id=? AND rel_path='Web'",{root});s.catalog.commit();release->store(true);QTRY_VERIFY(!s.busy());const auto result=bridge.handleBrowser({{"action","files-status"},{"ticket",queued.value("ticket")}});QVERIFY(!result.value("queued").toBool());QVERIFY(!result.value("indexed").toBool());QCOMPARE(result.value("failed").toArray().size(),1);QVERIFY(QFileInfo::exists(path));QVERIFY(s.catalog.assets().isEmpty());window.exitFromTray();
    }catch(const std::exception& e){QFAIL(e.what());}}
    void auditMissingAiInputKeepsOtherResultsAndUndo() {try {
        QTemporaryDir t;QDir().mkpath(t.filePath("library"));QImage image(20,10,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(t.filePath("source.png")));Foldera::LibrarySession s(t.filePath("data"));const auto root=s.catalog.openLibrary(t.filePath("library")).value("id").toInteger();s.activateLibrary(root,false);const auto a=s.catalog.ownFile(root,t.filePath("source.png"),"a.png"),b=s.catalog.ownFile(root,t.filePath("source.png"),"b.png");QJsonArray results;for(const auto& row:{a,b})results.append(QJsonObject{{"id",row.value("id")},{"uid",row.value("uid")},{"instance_id",row.value("instance_id")},{"path",s.catalog.pathFor(row)},{"mtime",row.value("mtime_ns")},{"size",row.value("size")},{"tags",QJsonArray{"mock-tag"}}});QVERIFY(QFile::remove(s.catalog.pathFor(b)));QCOMPARE(s.applyGeneratedTags(root,results),1);QVERIFY(s.catalog.asset(a.value("id").toInteger()).value("tags").toArray().contains("mock-tag"));QCOMPARE(s.undoStack()->count(),1);s.undoStack()->undo();QVERIFY(s.catalog.asset(a.value("id").toInteger()).value("tags").toArray().isEmpty());
    }catch(const std::exception& e){QFAIL(e.what());}}
    void interactionRatingAndMixedInspectorValues() {try {
        QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));QJsonObject first{{"id",1},{"name","a.png"},{"kind","image"},{"ext","png"},{"width",400},{"height",200},{"rating",4},{"note","first"},{"source","https://example.test/a"},{"tags",QJsonArray{"common","a"}},{"added",123},{"mtime_ns",456}};auto second=first;second["id"]=2;second["rating"]=2;second["note"]="second";second["source"]="";second["tags"]=QJsonArray{"common","b"};
        Foldera::Inspector inspector(catalog);inspector.resize(290,760);inspector.setRows({first,second});inspector.show();QSignalSpy edits(&inspector,&Foldera::Inspector::editRequested);auto* rating=inspector.findChild<Foldera::RatingControl*>();QVERIFY(rating);QCOMPARE(rating->rating(),-1);QVERIFY(inspector.findChild<QPlainTextEdit*>("inspectorNote")->placeholderText().contains(QStringLiteral("备注不同")));QCOMPARE(inspector.findChild<QLabel*>("inspectorValue_type")->text(),QString("PNG"));QCOMPARE(inspector.findChild<QLabel*>("inspectorValue_dimensions")->text(),QString::fromUtf8("400 × 200"));QVERIFY(!inspector.findChild<QPushButton*>("openSourceLink")->isEnabled());inspector.flush();QCOMPARE(edits.size(),0);
        for(bool light:{false,true}) {Foldera::Theme::apply(light);auto* star=rating->findChild<QToolButton*>("ratingStar5");hoverControl(star,false);QTest::qWait(160);const auto base=renderControl(star);hoverControl(star,true);QTest::qWait(160);QVERIFY(base!=renderControl(star));hoverControl(star,false);star->setDown(true);QVERIFY(!renderControl(star).isNull());star->setDown(false);star->setEnabled(false);QVERIFY(!renderControl(star).isNull());star->setEnabled(true);star->setFocus(Qt::TabFocusReason);QTest::keyClick(star,Qt::Key_Return);QCOMPARE(edits.last()[2].value<QJsonValue>().toInt(),5);rating->setRating(-1);const auto output=qEnvironmentVariable("FOLDERA_INTERACTION_RENDER");if(!output.isEmpty())QVERIFY(renderControl(&inspector).save(output+(light?"-inspector-light.png":"-inspector-dark.png")));}
        auto* clear=rating->findChild<QToolButton*>("clearRating");clear->click();QCOMPARE(edits.last()[2].value<QJsonValue>().toInt(),0);Foldera::Theme::apply(false);
    }catch(const std::exception& error){QFAIL(error.what());}}
    void interactionMenusSelectionAndPreviewKeys() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QImage image(60,40,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(temp.filePath("source.png")));QSettings settings(temp.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("folder_hierarchy",true);settings.sync();Foldera::MainWindow main(temp.filePath("data"));auto& catalog=main.librarySession().catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.createFolder(root,"","Target");catalog.createFolder(root,"Target","Plain");catalog.execute("INSERT INTO folder_settings(root_id,rel_path,color) VALUES(?,'Target','#d97732')",{root});catalog.commit();Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);main.activateLibrary(root,false);main.resize(1050,760);main.show();auto* gallery=main.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!gallery->isLoading());QList<QModelIndex> assets;QModelIndex folder;for(int i=0;i<gallery->allRows().size();++i){const auto index=gallery->model()->index(i,0);if(gallery->allRows()[i].value("is_folder").toBool())folder=index;else assets.append(index);}QCOMPARE(assets.size(),2);QVERIFY(folder.isValid());gallery->setCurrentIndex(assets.first());gallery->selectionModel()->select(assets.last(),QItemSelectionModel::Select);bool inspected=false;
        auto context=[&]{const auto point=gallery->visualRect(assets.first()).center();QContextMenuEvent event(QContextMenuEvent::Mouse,point,gallery->viewport()->mapToGlobal(point));QApplication::sendEvent(gallery->viewport(),&event);};
        for(bool light:{false,true}) {Foldera::Theme::apply(light);bool rendered=true;inspected=false;
            QTimer::singleShot(0,&main,[&]{auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(!menu)return;bool renameDisabled=false,removed=true;int exports=0;for(auto* action:menu->actions()){const auto text=action->text();if(text==QStringLiteral("重命名"))renameDisabled=!action->isEnabled();if(text==QStringLiteral("导出…"))++exports;if(text.contains(QStringLiteral("评分"))||text==QStringLiteral("移动到文件夹…")||text.contains(QStringLiteral("整理信息"))||text.contains(QStringLiteral("素材副本")))removed=false;}inspected=renameDisabled&&removed&&exports==1&&!menu->findChild<Foldera::RatingControl*>();const auto output=qEnvironmentVariable("FOLDERA_INTERACTION_RENDER");if(!output.isEmpty())rendered=renderControl(menu).save(output+(light?"-menu-light.png":"-menu-dark.png"));menu->close();});context();QVERIFY(inspected);QVERIFY(rendered);
        }Foldera::Theme::apply(false);for(const auto& row:catalog.assets({{"root_id",root}}))QCOMPARE(row.value("rating").toInt(),0);
        gallery->selectionModel()->select(folder,QItemSelectionModel::Select);inspected=false;QTimer::singleShot(0,&main,[&]{auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(!menu)return;inspected=menu->findChild<Foldera::RatingControl*>()==nullptr&&menu->findChild<QAction*>("moveSelection")&&menu->actions().size()==2;menu->close();});context();QVERIFY(inspected);QTest::keyClick(gallery,Qt::Key_5);for(const auto& row:catalog.assets({{"root_id",root}}))QCOMPARE(row.value("rating").toInt(),0);
        gallery->clearSelection();gallery->setCurrentIndex(assets.first());main.openPreview();auto* pane=main.findChild<Foldera::PreviewPane*>();QVERIFY(pane);QCOMPARE(pane->findChild<QLabel*>("previewPosition")->text(),QString("1 / 2"));main.activateWindow();pane->setFocus();QTRY_VERIFY(pane->hasFocus());QTest::keyClick(pane,Qt::Key_1);QCOMPARE(catalog.asset(pane->currentId()).value("rating").toInt(),1);pane->findChild<QToolButton*>("previewNext")->click();QCOMPARE(pane->findChild<QLabel*>("previewPosition")->text(),QString("2 / 2"));QVERIFY(!pane->findChild<QToolButton*>("previewNext")->isEnabled());main.closePreview();
        gallery->clearSelection();gallery->setCurrentIndex(assets.first());for(auto* action:main.actions())if(action->text()==QStringLiteral("移动到文件夹…")){action->trigger();break;}auto* move=main.findChild<QDialog*>("moveTargetDialog");QVERIFY(move);auto* targets=move->findChild<QTreeWidget*>();QVERIFY(!(targets->topLevelItem(0)->flags()&Qt::ItemIsSelectable));auto* target=targets->topLevelItem(0)->child(0);QVERIFY(target->flags()&Qt::ItemIsEnabled);QVERIFY(targets->inherits("Foldera::FolderTree"));QVERIFY(!targets->dragEnabled());QCOMPARE(targets->selectionMode(),QAbstractItemView::SingleSelection);QVERIFY(!targets->topLevelItem(0)->icon(0).isNull());QVERIFY(!target->child(0)->icon(0).isNull());
        auto* side=main.findChild<Foldera::NavigationTree*>();QVERIFY(side);QCOMPARE(targets->indentation(),side->indentation());QTreeWidgetItem* sideTarget=nullptr;QTreeWidgetItemIterator sideItems(side);while(*sideItems){if((*sideItems)->text(0)=="Target")sideTarget=*sideItems;++sideItems;}QVERIFY(sideTarget);QCOMPARE(target->icon(0).pixmap(16,16).toImage(),sideTarget->icon(0).pixmap(16,16).toImage());QCOMPARE(target->icon(0).pixmap(16,16).toImage(),Foldera::Theme::icon("folder","#d97732").pixmap(16,16).toImage());QVERIFY(target->icon(0).pixmap(16,16).toImage()!=target->child(0)->icon(0).pixmap(16,16).toImage());QCOMPARE(target->icon(0).pixmap(16,16,QIcon::Selected).toImage(),target->icon(0).pixmap(16,16).toImage());
        target->setExpanded(true);targets->setCurrentItem(target);move->resize(480,360);for(bool light:{false,true}){Foldera::Theme::apply(light);targets->setFocus(Qt::TabFocusReason);QTest::qWait(180);auto* plain=target->child(0);QEvent leave(QEvent::Leave);QApplication::sendEvent(targets->viewport(),&leave);QTest::qWait(180);const auto resting=renderControl(targets);const auto at=targets->visualItemRect(plain).center();QMouseEvent hover(QEvent::MouseMove,QPointF(at),QPointF(targets->viewport()->mapToGlobal(at)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(targets->viewport(),&hover);QTest::qWait(180);QVERIFY(resting!=renderControl(targets));QApplication::sendEvent(targets->viewport(),&leave);QTest::qWait(180);const auto output=qEnvironmentVariable("FOLDERA_INTERACTION_RENDER");if(!output.isEmpty())QVERIFY(renderControl(move).save(output+(light?"-move-light.png":"-move-dark.png")));}QTest::keyClick(move,Qt::Key_Escape);QCOMPARE(catalog.assets({{"root_id",root},{"folder","Target"}}).size(),0);Foldera::Theme::apply(false);
        const auto regular=main.currentFilters().value("sort");auto* temporary=main.findChild<QToolButton*>("temporaryTimeSort");temporary->click();QCOMPARE(main.currentFilters().value("sort"),regular);temporary->click();QCOMPARE(main.currentFilters().value("sort"),regular);
        for(bool light:{false,true}){Foldera::Theme::apply(light);main.resize(1050,720);QTest::qWait(180);const auto output=qEnvironmentVariable("FOLDERA_INTERACTION_RENDER");if(!output.isEmpty())QVERIFY(renderControl(&main).save(output+(light?"-main-light.png":"-main-dark.png")));}Foldera::Theme::apply(false);
    }catch(const std::exception& error){QFAIL(error.what());}}
    void movingKeepsNavigationAndGalleryScopesSeparate() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
        QSettings settings(temp.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("folder_hierarchy",true);settings.sync();
        Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();auto& catalog=session.catalog;
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        catalog.createFolder(root,"","A");catalog.createFolder(root,"A","Child");catalog.createFolder(root,"","Dest");
        QImage image(60,40,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(temp.filePath("source.png")));
        Foldera::FileOperations files(catalog);files.importFiles({temp.filePath("source.png")},temp.filePath("library"),root);files.importFiles({temp.filePath("source.png")},temp.filePath("library/A/Child"),root);
        qint64 asset=0,child=0;for(const auto& row:catalog.assets({{"root_id",root}})){if(row.value("rel_path")=="source.png")asset=row.value("id").toInteger();else child=row.value("id").toInteger();}
        const auto original=catalog.pathFor(catalog.asset(asset)),childOriginal=catalog.pathFor(catalog.asset(child));
        window.activateLibrary(root,false);window.resize(1100,800);window.show();
        auto* gallery=window.findChild<Foldera::GalleryView*>();auto* navigation=window.findChild<Foldera::NavigationTree*>();
        auto indexFor=[&](bool folder){for(int i=0;i<gallery->allRows().size();++i){const auto row=gallery->allRows()[i];if(folder?row.value("folder")=="A":row.value("id").toInteger()==asset)return gallery->model()->index(i,0);}return QModelIndex();};
        auto leftFolder=[&]{QTreeWidgetItemIterator it(navigation);while(*it){if((*it)->data(0,Qt::UserRole).toJsonObject().value("folder")=="A")return *it;++it;}return static_cast<QTreeWidgetItem*>(nullptr);};
        auto targetFor=[](QTreeWidget* tree,const QString& path){QTreeWidgetItemIterator it(tree);while(*it){if((*it)->data(0,Qt::UserRole).toString()==path)return *it;++it;}return static_cast<QTreeWidgetItem*>(nullptr);};
        auto openMove=[&](bool left){
            bool found=false;QTimer::singleShot(0,&window,[&]{auto* menu=window.findChild<QMenu*>(left?"navigationContextMenu":"assetContextMenu");if(!menu)return;auto* move=menu->findChild<QAction*>("moveSelection");if(move){found=true;move->trigger();}menu->close();});
            if(left)navigation->customContextMenuRequested(navigation->visualItemRect(leftFolder()).center());else gallery->customContextMenuRequested(gallery->visualRect(indexFor(false)).center());
            return found;
        };
        auto acceptMove=[&]{auto* dialog=window.findChild<QDialog*>("moveTargetDialog");if(!dialog)return false;auto* tree=dialog->findChild<QTreeWidget*>();auto* target=targetFor(tree,"Dest");if(!target||!(target->flags()&Qt::ItemIsSelectable))return false;tree->setCurrentItem(target);dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();return true;};
        QTRY_VERIFY(!gallery->isLoading()&&indexFor(false).isValid()&&indexFor(true).isValid());
        gallery->setCurrentIndex(indexFor(false));QVERIFY(leftFolder());navigation->clearSelection();leftFolder()->setSelected(true);
        QVERIFY(openMove(true));auto* dialog=window.findChild<QDialog*>("moveTargetDialog");QVERIFY(dialog);QVERIFY(dialog->windowTitle().contains("1"));auto* tree=dialog->findChild<QTreeWidget*>();
        // The right-hand image is at root; it must not disable the root for a left-hand folder move.
        QVERIFY(tree->topLevelItem(0)->data(0,Qt::UserRole+1).toString()!=Foldera::I18n::text("ui.5273573f76b1"));
        QVERIFY(!(targetFor(tree,"A/Child")->flags()&Qt::ItemIsSelectable));dialog->reject();QTRY_VERIFY(!window.findChild<QDialog*>("moveTargetDialog"));QVERIFY(catalog.folderPaths(root).contains("A"));QCOMPARE(catalog.asset(asset).value("rel_path").toString(),QString("source.png"));
        QVERIFY(openMove(true));QVERIFY(acceptMove());QTRY_VERIFY(catalog.folderPaths(root).contains("Dest/A/Child"));QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.asset(asset).value("rel_path").toString(),QString("source.png"));
        session.undoStack()->undo();QTRY_VERIFY(!session.hasPendingOperations());QTRY_VERIFY(!gallery->isLoading()&&indexFor(true).isValid());
        navigation->clearSelection();leftFolder()->setSelected(true);gallery->clearSelection();gallery->setCurrentIndex(indexFor(false));
        QVERIFY(openMove(false));QVERIFY(acceptMove());QTRY_COMPARE(catalog.asset(asset).value("rel_path").toString(),QString("Dest/source.png"));QTRY_VERIFY(!session.hasPendingOperations());QVERIFY(catalog.folderPaths(root).contains("A"));
        session.undoStack()->undo();QTRY_VERIFY(!session.hasPendingOperations());QTRY_VERIFY(!gallery->isLoading()&&indexFor(false).isValid()&&indexFor(true).isValid());
        gallery->clearSelection();gallery->setCurrentIndex(indexFor(false));gallery->selectionModel()->select(indexFor(true),QItemSelectionModel::Select);
        QVERIFY(openMove(false));dialog=window.findChild<QDialog*>("moveTargetDialog");QVERIFY(dialog);QVERIFY(dialog->windowTitle().contains("2"));QVERIFY(acceptMove());
        QTRY_VERIFY(catalog.folderPaths(root).contains("Dest/A/Child"));QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.asset(asset).value("rel_path").toString(),QString("Dest/source.png"));QCOMPARE(catalog.asset(child).value("rel_path").toString(),QString("Dest/A/Child/source.png"));
        session.undoStack()->undo();QTRY_VERIFY(!session.hasPendingOperations());QVERIFY(catalog.folderPaths(root).contains("A/Child"));QCOMPARE(catalog.asset(asset).value("rel_path").toString(),QString("source.png"));QCOMPARE(catalog.asset(child).value("rel_path").toString(),QString("A/Child/source.png"));
        session.undoStack()->redo();QTRY_VERIFY(!session.hasPendingOperations());QVERIFY(catalog.folderPaths(root).contains("Dest/A/Child"));QCOMPARE(catalog.asset(asset).value("rel_path").toString(),QString("Dest/source.png"));
        QCOMPARE(catalog.pathFor(catalog.asset(asset)),original);QCOMPARE(catalog.pathFor(catalog.asset(child)),childOriginal);QVERIFY(QFileInfo::exists(original));QVERIFY(QFileInfo::exists(childOriginal));
    }catch(const std::exception& error){QFAIL(error.what());}}
    void mixedMoveRollsBackFoldersWhenAssetMoveFails() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.createFolder(root,"","A");catalog.createFolder(root,"","Dest");
        QImage image(10,10,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(temp.filePath("source.png")));Foldera::FileOperations files(catalog);files.importFiles({temp.filePath("source.png")},temp.filePath("library"),root);files.importFiles({temp.filePath("source.png")},temp.filePath("library/Dest"),root);
        const auto id=catalog.query("SELECT id FROM assets WHERE root_id=? AND rel_path='source.png'",{root}).first().value("id");
        QVERIFY_EXCEPTION_THROWN(files.moveItems(root,{"A"},temp.filePath("library/Dest"),{QJsonArray{id,temp.filePath("library/Dest/source.png")}}, {},false),Foldera::Error);
        QVERIFY(catalog.folderPaths(root).contains("A"));QVERIFY(!catalog.folderPaths(root).contains("Dest/A"));QCOMPARE(catalog.asset(id.toInteger()).value("rel_path").toString(),QString("source.png"));
    }catch(const std::exception& error){QFAIL(error.what());}}
    void interactionRecentOrderAndImageUndo() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QImage image(80,40,QImage::Format_RGB32);image.fill(Qt::cyan);QVERIFY(image.save(temp.filePath("source.png")));Foldera::LibrarySession session(temp.filePath("data"));const auto root=session.catalog.openLibrary(temp.filePath("library")).value("id").toInteger();Foldera::FileOperations(session.catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);Foldera::FileOperations(session.catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);const auto rows=session.catalog.assets({{"root_id",root}});QCOMPARE(rows.size(),2);const QJsonArray recent{rows.last().value("id"),rows.first().value("id")};for(bool basic:{false,true}){const auto ordered=session.catalog.displayRows({{"root_id",root},{"sort","used"},{"ascending",true},{"ids",recent},{"_basic",basic}},QString());QCOMPARE(ordered.first().value("id"),recent.first());QVERIFY(session.catalog.assets({{"root_id",root},{"sort","used"},{"ids",QJsonArray()}}).isEmpty());}
        session.activateLibrary(root,false);const auto id=recent.first().toInteger();QFile original(session.catalog.pathFor(session.catalog.asset(id)));QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();session.transformImage(id,0);QTRY_VERIFY(!session.busy());QCOMPARE(session.catalog.asset(id).value("width").toInt(),40);QCOMPARE(session.undoStack()->count(),1);session.undoStack()->undo();QTRY_VERIFY(!session.busy());QCOMPARE(session.catalog.asset(id).value("width").toInt(),80);QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);original.close();session.undoStack()->redo();QTRY_VERIFY(!session.busy());QCOMPARE(session.catalog.asset(id).value("width").toInt(),40);
    }catch(const std::exception& error){QFAIL(error.what());}}
    void interactionInlineFailureKeepsInputAndTaskResults() {
        QWidget owner;owner.resize(500,240);owner.show();auto* editor=new Foldera::InlineNameEditor(&owner,"draft",[]{return QRect(8,8,220,30);},[](const QString& name){if(name=="invalid")throw Foldera::Error("Choose another name");});editor->setText("invalid");owner.activateWindow();editor->setFocus();QTRY_VERIFY(editor->hasFocus());QLineEdit other(&owner);other.move(20,100);other.show();other.setFocus();QTest::qWait(10);QVERIFY(editor->isVisible());QCOMPARE(editor->text(),QString("invalid"));QVERIFY(owner.findChild<QLabel*>("inlineNameError")->isVisible());QSignalSpy accepted(editor,&Foldera::InlineNameEditor::accepted);QTest::keyClick(editor,Qt::Key_Escape);QCOMPARE(accepted.count(),0);
        QTemporaryDir temp;Foldera::MainWindow main(temp.filePath("data"));main.show();auto* notice=static_cast<Foldera::Notice*>(main.findChild<QFrame*>("notice"));auto& session=main.librarySession();session.enqueue([](Foldera::Catalog&,const Foldera::FileTask&){return QJsonObject{{"count",0},{"skipped",2}};},[notice](const QJsonObject&){notice->display(QStringLiteral("未导出：2 个素材离线"),true);},"export",0,false);QTRY_VERIFY(!session.busy());bool found=false;for(auto* label:notice->findChildren<QLabel*>())found|=label->text()==QStringLiteral("未导出：2 个素材离线");QVERIFY(found);QVERIFY(notice->isVisible());
        auto stop=std::make_shared<std::atomic_bool>(false);session.enqueue([stop](Foldera::Catalog&,const Foldera::FileTask& task){while(!task.cancelled())QThread::msleep(5);stop->store(true);return QJsonObject{{"count",1},{"cancelled",true}};},{},"test",0,false,true);QVERIFY(session.cancellable());session.cancel();QVERIFY(session.cancelling());QVERIFY(!session.cancellable());QTRY_VERIFY(!session.busy());QVERIFY(stop->load());
    }
    void interactionExportKeepsPartialResults() {try {
        QTemporaryDir temp;QDir().mkpath(temp.filePath("library"));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QFile source(temp.filePath("a.png"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("content");source.close();Foldera::FileOperations operations(catalog);operations.importFiles({source.fileName()},temp.filePath("library"),root);operations.importFiles({source.fileName()},temp.filePath("library"),root);auto rows=catalog.assets({{"root_id",root}});QCOMPARE(rows.size(),2);
        bool cancel=false;int started=0;Foldera::FileTask task;task.cancelled=[&]{return cancel;};task.progress=[&](const QString&){if(++started==2)cancel=true;};const auto stopped=operations.exportCopies(rows,temp.filePath("export"),task);QCOMPARE(stopped.value("count").toInt(),1);QVERIFY(stopped.value("cancelled").toBool());QCOMPARE(stopped.value("unprocessed").toInt(),1);QCOMPARE(QDir(temp.filePath("export")).entryList(QDir::Files).size(),1);
        QDir().mkpath(temp.filePath("partial"));QFile obstruction(temp.filePath("partial/blocked"));QVERIFY(obstruction.open(QIODevice::WriteOnly));obstruction.write("block");obstruction.close();rows[1]["rel_path"]="blocked/b.png";const auto partial=operations.exportCopies(rows,temp.filePath("partial"));QCOMPARE(partial.value("count").toInt(),1);QCOMPARE(partial.value("failed").toArray().size(),1);QVERIFY(QFileInfo::exists(source.fileName()));
    }catch(const std::exception& error){QFAIL(error.what());}}
    void resultViewsRejectPositionDropsButAllowMovingIntoFolders() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));{QFile marker(temp.filePath("library/legacy.png"));QVERIFY(marker.open(QIODevice::WriteOnly));}Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.createFolder(root,"","target");const auto now=QDateTime::currentSecsSinceEpoch();
        QJsonArray assetIds;for(int i=0;i<10;++i) {const auto inserted=catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,width,height,size,rating,favorite,hidden,missing,fingerprint,red,green,blue) VALUES(?,?,?,'png','image',?,200,100,2048,3,1,?,?,'same',128,128,128)",{root,QString("item-%1.png").arg(i),QString("item-%1.png").arg(i),now,i>=8?1:0,i<2?1:0});assetIds.append(inserted.value("lastrowid"));}catalog.commit();catalog.changeAssetTags(root,{assetIds[2],assetIds[3]},{"shared"},"add");
        const QJsonObject base{{"root_id",root},{"folder",""},{"view","all"},{"sort","manual"}};
        QList<QJsonObject> cases;
        for(const auto* view:{"favorites","untagged","missing","recent","duplicates","removed"}) {auto f=base;f["view"]=view;cases.append(f);}
        for(const auto& pair:QList<QPair<QString,QJsonValue>>{{"query","item"},{"kind","image"},{"rating",1},{"extension","png"},{"color","#808080"},{"tags",QJsonArray{"shared"}},{"min_width",100},{"min_size",1024},{"added_after",now-100},{"ids",QJsonArray{assetIds[0],assetIds[1]}},{"_limit",3},{"future_filter",true},{"sort","random"},{"_temporary_time_sort",true},{"sort","unknown-sort"},{"_order_context","results"}}) {auto f=base;f[pair.first]=pair.second;cases.append(f);}
        auto all=base;all.remove("folder");cases.append(all);auto paged=base;paged["_limit"]=3;paged["_offset"]=1;cases.append(paged);
        Foldera::GalleryView view(catalog);view.resize(1000,800);view.setPureMode(false);view.show();
        auto ids=[](const Foldera::Rows& rows) {QJsonArray out;for(const auto& row:rows) if(!row.value("is_folder").toBool()&&!row.value("_reorder_gap").toBool()) out.append(row.value("id"));return out;};
        for(const auto& filter:cases) {
            const auto reason=Foldera::Catalog::assetOrderBlockReason(filter);QVERIFY2(!reason.isEmpty(),QJsonDocument(filter).toJson().constData());view.load(filter);QTRY_VERIFY(!view.isLoading());const auto before=ids(view.allRows());QVERIFY2(before.size()>=2,QJsonDocument(filter).toJson().constData());view.selectionModel()->select(view.model()->index(0,0),QItemSelectionModel::Select);view.selectionModel()->select(view.model()->index(1,0),QItemSelectionModel::Select);
            auto mime=std::make_unique<QMimeData>();mime->setData("application/x-foldera-assets",QJsonDocument(QJsonArray{before[0],before[1]}).toJson());mime->setData("application/x-foldera-order",QByteArray::number(reinterpret_cast<quintptr>(&view)));const auto point=view.visualRect(view.model()->index(view.model()->rowCount()-1,0)).center();QSignalSpy blocked(&view,&Foldera::GalleryView::dragOrderBlocked),saved(&view,&Foldera::GalleryView::assetOrderSaved);
            QDragEnterEvent enter(point,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&enter);QVERIFY(enter.isAccepted());QModelIndex gap;for(int i=0;i<view.allRows().size();++i) if(view.allRows()[i].value("_reorder_gap").toBool()) gap=view.model()->index(i,0);QVERIFY(gap.isValid());QDropEvent drop(view.visualRect(gap).center(),Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&drop);
            QVERIFY(!drop.isAccepted());QCOMPARE(blocked.size(),1);QCOMPARE(blocked.first().first().toString(),reason);QCOMPARE(saved.size(),0);QCOMPARE(ids(view.allRows()),before);QVERIFY(view.isAnimatingRows());QVERIFY(!view.isSavingOrder());QCOMPARE(catalog.query("SELECT COUNT(*) n FROM asset_order").first().value("n").toInt(),0);
        }
        for(const auto* sort:{"manual","added"}) {auto filtered=base;filtered["sort"]=sort;filtered["kind"]="image";filtered["direct_children"]=true;view.load(filtered);QTRY_VERIFY(!view.isLoading());QVERIFY(view.allRows().first().value("is_folder").toBool());const auto before=ids(view.allRows());auto mime=std::make_unique<QMimeData>();mime->setData("application/x-foldera-assets",QJsonDocument(QJsonArray{before.first()}).toJson());mime->setData("application/x-foldera-order",QByteArray::number(reinterpret_cast<quintptr>(&view)));QSignalSpy moved(&view,&Foldera::GalleryView::assetsDropped),blocked(&view,&Foldera::GalleryView::dragOrderBlocked);const auto point=view.visualRect(view.model()->index(0,0)).center();QDragEnterEvent enter(point,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&enter);QVERIFY(enter.isAccepted());QDropEvent drop(point,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&drop);QVERIFY(drop.isAccepted());QCOMPARE(moved.size(),1);QCOMPARE(moved.first()[1].toJsonObject().value("folder").toString(),QString("target"));QCOMPARE(blocked.size(),0);QCOMPARE(ids(view.allRows()),before);}
        auto neutral=base;neutral["query"]="  ";neutral["tags"]=QJsonArray();neutral["rating"]=0;neutral["direct_children"]=true;neutral["hide_subfolders"]=true;QVERIFY(Foldera::Catalog::assetOrderBlockReason(neutral).isEmpty());auto emptyIds=base;emptyIds["ids"]=QJsonArray();QVERIFY(!Foldera::Catalog::assetOrderBlockReason(emptyIds).isEmpty());
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void smartCollectionCannotReorderACompleteFolderResult() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("data")));QVERIFY(QDir().mkpath(temp.filePath("library")));{QSettings settings(temp.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("sort","manual");}Foldera::MainWindow main(temp.filePath("data"));auto& catalog=main.librarySession().catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();for(int i=0;i<4;++i) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',1)",{root,QString::number(i)+".png",QString::number(i)});catalog.commit();catalog.saveCollection("whole folder",{{"root_id",root},{"folder",""},{"view","all"},{"sort","manual"}},root);main.activateLibrary(root,false);main.resize(1200,800);main.show();auto* tree=main.findChild<Foldera::NavigationTree*>();auto* gallery=main.findChild<Foldera::GalleryView*>();QTreeWidgetItem* collection=nullptr;QTreeWidgetItemIterator it(tree);while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value("type")=="collection") {collection=*it;break;}++it;}QVERIFY(collection);tree->scrollToItem(collection);QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,tree->visualItemRect(collection).center());QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),4);QCOMPARE(main.currentFilters().value("folder").toString(),QString());gallery->selectionModel()->select(gallery->model()->index(0,0),QItemSelectionModel::Select);gallery->selectionModel()->select(gallery->model()->index(1,0),QItemSelectionModel::Select);
        const auto original=gallery->allRows();auto mime=std::make_unique<QMimeData>();mime->setData("application/x-foldera-assets",QJsonDocument(QJsonArray{original[0].value("id")}).toJson());mime->setData("application/x-foldera-order",QByteArray::number(reinterpret_cast<quintptr>(gallery)));const auto point=gallery->visualRect(gallery->model()->index(3,0)).center();QDragEnterEvent enter(point,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(gallery->viewport(),&enter);QVERIFY(enter.isAccepted());QModelIndex gap;for(int i=0;i<gallery->allRows().size();++i) if(gallery->allRows()[i].value("_reorder_gap").toBool()) gap=gallery->model()->index(i,0);QVERIFY(gap.isValid());QDropEvent drop(gallery->visualRect(gap).center(),Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(gallery->viewport(),&drop);QVERIFY(!drop.isAccepted());QCOMPARE(main.librarySession().undoStack()->count(),0);QVERIFY(!main.findChild<QDialog*>());auto* notice=main.findChild<QFrame*>("notice");QVERIFY(notice&&notice->isVisible());bool explained=false;for(auto* label:notice->findChildren<QLabel*>()) explained|=label->text().contains(QStringLiteral("完整的文件夹"));QVERIFY(explained);
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void inspectorTagSuggestionsFilterAndCommitWithoutLosingOtherTokens() {try {
        Foldera::Theme::apply(false);QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));QVERIFY(QDir().mkpath(temp.filePath("A")));QVERIFY(QDir().mkpath(temp.filePath("B")));const auto root=catalog.openLibrary(temp.filePath("A")).value("id").toInteger(),other=catalog.openLibrary(temp.filePath("B")).value("id").toInteger();
        QJsonArray ids;for(const auto library:{root,root,other,other}) {catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',1)",{library,QString::number(ids.size())+".png",QString::number(ids.size())});ids.append(catalog.query("SELECT last_insert_rowid() id").first().value("id"));}catalog.commit();
        catalog.changeAssetTags(root,{ids[0]},{"already"},"add");catalog.changeAssetTags(root,{ids[1]},{QStringLiteral("男性半身"),QStringLiteral("女性半身"),QStringLiteral("半身像"),"Sea","portrait","landscape"},"add");catalog.changeAssetTags(other,{ids[2]},{"foreign"},"add");
        Foldera::Inspector inspector(catalog);inspector.resize(360,900);inspector.setRows({catalog.asset(ids[0].toInteger())});inspector.show();QTest::qWait(20);QSignalSpy edits(&inspector,&Foldera::Inspector::tagEditRequested);auto* add=inspector.findChild<QToolButton*>("inspectorAddTag");auto* input=inspector.findChild<QLineEdit*>("inspectorTagInput");QVERIFY(add&&input);auto* completer=input->completer();QVERIFY(completer);auto* popup=completer->popup();QVERIFY(popup->isWindow());
        QTest::mouseClick(add,Qt::LeftButton);QTRY_VERIFY(popup->isVisible());QCOMPARE(completer->completionCount(),6);QVERIFY(!completer->model()->match(completer->model()->index(0,0),Qt::DisplayRole,"foreign",1,Qt::MatchExactly).size());
        auto type=[input](const QString& value) {input->clear();QInputMethodEvent event;event.setCommitString(value);QApplication::sendEvent(input,&event);};
        type("SEA");QTRY_COMPARE(completer->completionCount(),1);QCOMPARE(completer->completionModel()->index(0,0).data().toString(),QString("Sea"));
        type(QStringLiteral("半身"));QTRY_COMPARE(completer->completionCount(),3);QVERIFY(popup->isVisible());const auto metadata=inspector.findChild<QLabel*>("inspectorValue_size")->geometry();
        for(bool light:{false,true}) {Foldera::Theme::apply(light);QTest::qWait(170);popup->setCurrentIndex(completer->completionModel()->index(0,0));QVERIFY(!renderControl(popup).isNull());const auto output=qEnvironmentVariable("FOLDERA_TAGSUGGEST_RENDER");if(!output.isEmpty()) {auto shot=renderControl(&inspector);QPainter painter(&shot);painter.drawImage(inspector.mapFromGlobal(popup->mapToGlobal(QPoint())),renderControl(popup));painter.end();QVERIFY(shot.save(output+(light?"-light.png":"-dark.png")));}QCOMPARE(inspector.findChild<QLabel*>("inspectorValue_size")->geometry(),metadata);}
        auto choose=[popup,completer](const QString& name) {const auto matches=completer->completionModel()->match(completer->completionModel()->index(0,0),Qt::DisplayRole,name,1,Qt::MatchExactly);if(matches.isEmpty()) return false;popup->scrollTo(matches.first());QTest::mouseClick(popup->viewport(),Qt::LeftButton,Qt::NoModifier,popup->visualRect(matches.first()).center());return true;};
        QVERIFY(choose(QStringLiteral("女性半身")));QCOMPARE(edits.size(),1);QCOMPARE(edits.last()[2].toString(),QString("add"));QCOMPARE(edits.last()[3].toJsonArray(),QJsonArray{QStringLiteral("女性半身")});QVERIFY(!input->isVisible());QVERIFY(!popup->isVisible());
        QTest::mouseClick(add,Qt::LeftButton);QTRY_VERIFY(popup->isVisible());type(QStringLiteral("新建标签，半"));QTRY_COMPARE(completer->completionCount(),2);QTest::keyClick(popup,Qt::Key_Down);QVERIFY(popup->currentIndex().isValid());const auto chosen=popup->currentIndex().data().toString();QTest::keyClick(popup,Qt::Key_Return);QCOMPARE(edits.size(),2);QCOMPARE(edits.last()[3].toJsonArray(),(QJsonArray{QStringLiteral("新建标签"),chosen}));QVERIFY(!input->isVisible());
        QTest::mouseClick(add,Qt::LeftButton);QTRY_VERIFY(popup->isVisible());type(QStringLiteral("first,半,end"));for(int i=0;i<4;++i) QTest::keyClick(input,Qt::Key_Left);QTRY_VERIFY(popup->isVisible());QVERIFY(completer->completionCount()>0);const auto middle=completer->completionModel()->index(0,0).data().toString();QVERIFY(choose(middle));QCOMPARE(edits.size(),3);QCOMPARE(edits.last()[3].toJsonArray(),(QJsonArray{"first",middle,"end"}));
        QTest::mouseClick(add,Qt::LeftButton);QTRY_VERIFY(popup->isVisible());type("unique-new");QTRY_VERIFY(!popup->isVisible());QTest::keyClick(input,Qt::Key_Return);QCOMPARE(edits.size(),4);QCOMPARE(edits.last()[3].toJsonArray(),QJsonArray{"unique-new"});
        QTest::mouseClick(add,Qt::LeftButton);QTRY_VERIFY(popup->isVisible());QTest::keyClick(popup,Qt::Key_Escape);QVERIFY(!popup->isVisible());QCOMPARE(edits.size(),4);QVERIFY(input->isVisible());QTest::keyClick(input,Qt::Key_Escape);QVERIFY(!input->isVisible());
        catalog.changeAssetTags(root,{ids[1]},{"new-from-ai"},"add");QTest::mouseClick(add,Qt::LeftButton);QTRY_VERIFY(popup->isVisible());type("new-from");QTRY_COMPARE(completer->completionCount(),1);QCOMPARE(completer->completionModel()->index(0,0).data().toString(),QString("new-from-ai"));inspector.setRows({catalog.asset(ids[3].toInteger())});QVERIFY(!popup->isVisible());QCOMPARE(edits.size(),4);
        QTest::mouseClick(add,Qt::LeftButton);QTRY_VERIFY(popup->isVisible());QCOMPARE(completer->completionCount(),1);QCOMPARE(completer->completionModel()->index(0,0).data().toString(),QString("foreign"));QVERIFY(choose("foreign"));QCOMPARE(edits.size(),5);QCOMPARE(edits.last()[1].toJsonArray(),QJsonArray{ids[3]});Foldera::Theme::apply(false);
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void aiTagMergeAllowsNewNamesAndKeepsCountSoft() {
        const QJsonArray tags{QJsonObject{{"id",11},{"name",QStringLiteral("男性半身")}},QJsonObject{{"id",12},{"name",QStringLiteral("女性半身")}},QJsonObject{{"id",13},{"name",QStringLiteral("海浪")}}};
        const QJsonArray groups{QJsonObject{{"source_ids",QJsonArray{11,12}},{"name",QStringLiteral("半身")},{"reason",QStringLiteral("共同描述半身构图")}},QJsonObject{{"source_ids",QJsonArray{13}},{"name",QStringLiteral("海浪")},{"reason",QStringLiteral("与人物构图无关，保留")}}};
        LocalAiService service;QVERIFY(service.server.listen(QHostAddress::LocalHost,0));service.respond=[groups](const LocalAiService::Request&)->QPair<int,QByteArray> {return {200,mergeResponse(groups)};};
        Foldera::AiTagSettings config{service.baseUrl(),"test-key","text-model",5,20};const auto result=Foldera::generateAiTagMerge(config,tags,1);QCOMPARE(result,groups);QCOMPARE(result.size(),2);
        const auto request=QJsonDocument::fromJson(service.requests.first().body).object();QCOMPARE(request.value("model").toString(),QString("text-model"));const auto messages=request.value("messages").toArray();const auto prompt=messages.first().toObject().value("content").toString();QVERIFY(prompt.contains(QStringLiteral("软指标")));QVERIFY(prompt.contains(QStringLiteral("不要强行")));QVERIFY(prompt.contains(QStringLiteral("不得遗漏")));QVERIFY(!service.requests.first().body.contains("image_url"));
        auto invalid=groups;invalid[1]=QJsonObject{{"source_ids",QJsonArray{11}},{"name",QStringLiteral("男性半身")}};QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTagMerge(mergeResponse(invalid),tags),Foldera::Error);
        invalid=groups;invalid.removeLast();QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTagMerge(mergeResponse(invalid),tags),Foldera::Error);
        invalid=groups;invalid[1]=QJsonObject{{"source_ids",QJsonArray{999}},{"name","unknown"}};QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTagMerge(mergeResponse(invalid),tags),Foldera::Error);
        invalid=groups;auto group=invalid[0].toObject();group["name"]=QStringLiteral("海浪");invalid[0]=group;QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTagMerge(mergeResponse(invalid),tags),Foldera::Error);
        invalid=groups;group["name"]=" ";invalid[0]=group;QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTagMerge(mergeResponse(invalid),tags),Foldera::Error);
        invalid=groups;invalid[1]=QJsonObject{{"source_ids",QJsonArray{13}},{"name",QStringLiteral("海洋")}};QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTagMerge(mergeResponse(invalid),tags),Foldera::Error);
        QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTagMerge("{}",tags),Foldera::Error);QVERIFY_EXCEPTION_THROWN(Foldera::generateAiTagMerge(config,tags,0),Foldera::Error);
        service.respond=[](const LocalAiService::Request&)->QPair<int,QByteArray> {return {401,"test-key private body"};};try {Foldera::generateAiTagMerge(config,tags,1);QFAIL("Expected API rejection");}catch(const Foldera::Error& error) {QVERIFY(!QString::fromUtf8(error.what()).contains("test-key"));}
        service.respond=[](const LocalAiService::Request&)->QPair<int,QByteArray> {return {0,{}};};bool stop=false;Foldera::FileTask task;task.cancelled=[&]{return stop;};QTimer::singleShot(80,&service,[&]{stop=true;});QVERIFY_EXCEPTION_THROWN(Foldera::generateAiTagMerge(config,tags,1,task),Foldera::Error);QTRY_COMPARE(service.activeRequests,0);
    }
    void tagMergeUsesNewOrExistingNameWithoutLosingLinks() {try {
        QTemporaryDir temp;Foldera::LibrarySession session(temp.filePath("data"));auto& catalog=session.catalog;QVERIFY(QDir().mkpath(temp.filePath("A")));QVERIFY(QDir().mkpath(temp.filePath("B")));const auto root=catalog.openLibrary(temp.filePath("A")).value("id").toInteger(),other=catalog.openLibrary(temp.filePath("B")).value("id").toInteger();
        QImage image(30,20,QImage::Format_RGB32);image.fill(Qt::green);QStringList sources;for(int i=0;i<3;++i) {const auto path=temp.filePath(QString::number(i)+".png");QVERIFY(image.save(path));sources.append(path);}Foldera::FileOperations(catalog).importFiles(sources,temp.filePath("A"),root);Foldera::FileOperations(catalog).importFiles({sources.first()},temp.filePath("B"),other);const auto rows=catalog.assets({{"root_id",root}});const auto a=rows[0].value("id"),b=rows[1].value("id"),c=rows[2].value("id"),foreign=catalog.assets({{"root_id",other}}).first().value("id");
        catalog.changeAssetTags(root,{a},{"male-half","female-half","keep"},"add");catalog.changeAssetTags(root,{b},{"female-half"},"add");catalog.changeAssetTags(root,{c},{"half"},"add");catalog.changeAssetTags(other,{foreign},{"male-half"},"add");catalog.update({b},{{"hidden",1}});
        auto tagId=[&](const QString& name) {return catalog.query("SELECT id FROM tags WHERE name=?",{name}).first().value("id");};const QJsonArray ids{tagId("male-half"),tagId("female-half")};const QJsonArray fresh{QJsonObject{{"source_ids",ids},{"name","new-half"},{"reason","shared framing"}}};auto references=catalog.tagReferences(root,ids);
        const auto created=catalog.mergeLibraryTags(root,fresh,references.value("fingerprint").toString());QCOMPARE(created.value("removed").toArray().size(),3);QCOMPARE(created.value("added").toArray().size(),2);QVERIFY(catalog.asset(a.toInteger()).value("tags").toArray().contains("new-half"));catalog.applyTagDelta(root,created,true);QVERIFY(!catalog.asset(a.toInteger()).value("tags").toArray().contains("new-half"));
        catalog.changeAssetTags(root,{a},{"half"},"add");references=catalog.tagReferences(root,ids);QJsonArray existing{QJsonObject{{"source_ids",ids},{"name","half"},{"reason","shared framing"}}};session.activateLibrary(root,false);session.tagOperation(root,[root,existing,references](Foldera::Catalog& worker,const Foldera::FileTask&) {return worker.mergeLibraryTags(root,existing,references.value("fingerprint").toString());},"merge");QTRY_VERIFY(!session.isEditingTags());QCOMPARE(session.undoStack()->count(),1);
        QCOMPARE(catalog.asset(a.toInteger()).value("tags").toArray(),(QJsonArray{"half","keep"}));QCOMPARE(catalog.asset(b.toInteger()).value("tags").toArray(),QJsonArray{"half"});QCOMPARE(catalog.asset(foreign.toInteger()).value("tags").toArray(),QJsonArray{"male-half"});
        catalog.update({a},{{"note","preserve"},{"rating",4}});session.undoStack()->undo();QTRY_VERIFY(!session.isEditingTags());const auto restored=catalog.asset(a.toInteger());QVERIFY(restored.value("tags").toArray().contains("half"));QVERIFY(restored.value("tags").toArray().contains("male-half"));QCOMPARE(restored.value("note").toString(),QString("preserve"));QCOMPARE(restored.value("rating").toInt(),4);QCOMPARE(catalog.asset(b.toInteger()).value("tags").toArray(),QJsonArray{"female-half"});QCOMPARE(catalog.asset(b.toInteger()).value("hidden").toInt(),1);QCOMPARE(catalog.asset(c.toInteger()).value("tags").toArray(),QJsonArray{"half"});
        references=catalog.tagReferences(root,ids);catalog.changeAssetTags(root,{c},{"male-half"},"add");QVERIFY(catalog.mergeLibraryTags(root,existing,references.value("fingerprint").toString()).contains("referencesChanged"));QVERIFY(catalog.asset(c.toInteger()).value("tags").toArray().contains("male-half"));
        session.undoStack()->redo();QTRY_VERIFY(!session.isEditingTags());QCOMPARE(catalog.asset(a.toInteger()).value("tags").toArray(),(QJsonArray{"half","keep"}));QVERIFY(catalog.asset(c.toInteger()).value("tags").toArray().contains("male-half"));QVERIFY(QFileInfo::exists(catalog.pathFor(catalog.asset(a.toInteger()))));QVERIFY(QFileInfo::exists(sources.first()));
        Foldera::Catalog recovered(temp.filePath("recovered"));const auto reopened=recovered.openLibrary(temp.filePath("A")).value("id").toInteger();QCOMPARE(recovered.assets({{"root_id",reopened},{"view","removed"}}).first().value("tags").toArray(),QJsonArray{"half"});
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void aiTagMergePreviewIsVisualEditableAndRequiresConfirmation() {try {
        LocalAiService service;QVERIFY(service.server.listen(QHostAddress::LocalHost,0));QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("data")));{QSettings settings(temp.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);Foldera::saveAiTagSettings(settings,{service.baseUrl(),"test-key","text-model",5,20});}
        Foldera::MainWindow main(temp.filePath("data"));auto& session=main.librarySession();auto& catalog=session.catalog;QVERIFY(QDir().mkpath(temp.filePath("library")));QVERIFY(QDir().mkpath(temp.filePath("other")));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger(),other=catalog.openLibrary(temp.filePath("other")).value("id").toInteger();catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,uid) VALUES(?,'a.png','a','png','image',1,'00112233445566778899aabbccddeeff')",{root});catalog.commit();const auto id=catalog.query("SELECT id FROM assets").first().value("id");catalog.changeAssetTags(root,{id},{QStringLiteral("男性半身"),QStringLiteral("女性半身"),QStringLiteral("海浪")},"add");main.activateLibrary(root,false);main.resize(1200,800);main.show();QTRY_VERIFY(!main.findChild<Foldera::GalleryView*>()->isLoading());
        service.respond=[](const LocalAiService::Request& request)->QPair<int,QByteArray> {const auto messages=QJsonDocument::fromJson(request.body).object().value("messages").toArray();const auto tags=QJsonDocument::fromJson(messages.last().toObject().value("content").toString().toUtf8()).object().value("tags").toArray();QJsonArray merge,groups;for(const auto& value:tags) {const auto tag=value.toObject();if(tag.value("name")==QStringLiteral("海浪")) groups.append(QJsonObject{{"source_ids",QJsonArray{tag.value("id")}},{"name",tag.value("name")},{"reason",QStringLiteral("与构图无关")}});else merge.append(tag.value("id"));}groups.prepend(QJsonObject{{"source_ids",merge},{"name",QStringLiteral("半身")},{"reason",QStringLiteral("两者都描述半身构图，概括后方便一起查找。")}});return {200,mergeResponse(groups)};};
        auto* tree=main.findChild<Foldera::NavigationTree*>();auto open=[&] {QTreeWidgetItem* first=nullptr;tree->clearSelection();QTreeWidgetItemIterator it(tree);while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value("type")=="tag") {(*it)->setSelected(true);if(!first) first=*it;}++it;}if(!first) return false;tree->scrollToItem(first);bool enabled=false;QTimer::singleShot(0,&main,[&] {auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(!menu) return;auto* action=menu->findChild<QAction*>("aiMergeSelectedTags");enabled=action&&action->isEnabled();if(enabled) action->trigger();menu->close();});const auto point=tree->visualItemRect(first).center();QContextMenuEvent context(QContextMenuEvent::Mouse,point,tree->viewport()->mapToGlobal(point));QApplication::sendEvent(tree->viewport(),&context);return enabled;};
        QVERIFY(open());auto* config=static_cast<Foldera::FramelessWindow*>(main.findChild<QMainWindow*>("aiTagMergeWindow"));QVERIFY(config&&config->isWindow());auto* desired=config->findChild<QSpinBox*>("aiTagMergeDesired");QVERIFY(desired);QCOMPARE(desired->maximum(),3);desired->setValue(1);config->findChild<QPushButton*>("generateAiTagMerge")->click();QTRY_VERIFY(config->findChild<QDialog*>("aiTagMergePreview"));auto* preview=static_cast<Foldera::ConfirmationDialog*>(config->findChild<QDialog*>("aiTagMergePreview"));QVERIFY(preview->isWindow());QVERIFY(preview->messageLabel()->text().contains(QStringLiteral("3 个 → 合并后 2 个")));QVERIFY(preview->cancelButton()->isDefault());QCOMPARE(catalog.tags(root).size(),3);auto* target=preview->findChild<QLineEdit*>("aiTagMergeTarget");QVERIFY(target);QCOMPARE(target->text(),QStringLiteral("半身"));target->setText(QStringLiteral("海浪"));QVERIFY(!preview->confirmButton()->isEnabled());target->setText(QStringLiteral("半身构图"));QVERIFY(preview->confirmButton()->isEnabled());auto* include=preview->findChild<QCheckBox*>("includeAiTagMergeGroup");QVERIFY(include);include->setChecked(false);QVERIFY(!preview->confirmButton()->isEnabled());QVERIFY(!target->isEnabled());include->setChecked(true);QVERIFY(preview->confirmButton()->isEnabled());
        for(bool light:{false,true}) {Foldera::Theme::apply(light);QTest::qWait(170);hoverControl(preview->confirmButton(),true);QVERIFY(!renderControl(preview).isNull());hoverControl(preview->confirmButton(),false);preview->confirmButton()->setDown(true);QVERIFY(!renderControl(preview->confirmButton()).isNull());preview->confirmButton()->setDown(false);preview->confirmButton()->setFocus(Qt::TabFocusReason);preview->confirmButton()->setEnabled(false);QVERIFY(!renderControl(preview->confirmButton()).isNull());preview->confirmButton()->setEnabled(true);const auto output=qEnvironmentVariable("FOLDERA_AIMERGE_RENDER");if(!output.isEmpty()) QVERIFY(renderControl(preview).save(output+(light?"-light.png":"-dark.png")));}
        QPointer<QDialog> cancelled=preview;QTest::keyClick(preview,Qt::Key_Escape);QTRY_VERIFY(cancelled.isNull());QCOMPARE(catalog.tags(root).size(),3);QCOMPARE(session.undoStack()->count(),0);
        config->findChild<QPushButton*>("generateAiTagMerge")->click();QTRY_VERIFY(config->findChild<QDialog*>("aiTagMergePreview"));preview=static_cast<Foldera::ConfirmationDialog*>(config->findChild<QDialog*>("aiTagMergePreview"));catalog.changeAssetTags(root,{id},{QStringLiteral("男性半身")},"remove");preview->confirmButton()->click();QTRY_VERIFY(!session.isEditingTags());QVERIFY(config->findChild<QLabel*>("aiTagMergeStatus")->text().contains(QStringLiteral("已有变化")));QCOMPARE(session.undoStack()->count(),0);catalog.changeAssetTags(root,{id},{QStringLiteral("男性半身")},"add");
        config->findChild<QPushButton*>("generateAiTagMerge")->click();QTRY_VERIFY(config->findChild<QDialog*>("aiTagMergePreview"));preview=static_cast<Foldera::ConfirmationDialog*>(config->findChild<QDialog*>("aiTagMergePreview"));preview->findChild<QLineEdit*>("aiTagMergeTarget")->setText(QStringLiteral("半身构图"));preview->confirmButton()->click();QTRY_VERIFY(!session.isEditingTags());QCOMPARE(catalog.asset(id.toInteger()).value("tags").toArray().size(),2);QVERIFY(catalog.asset(id.toInteger()).value("tags").toArray().contains(QStringLiteral("半身构图")));QCOMPARE(session.undoStack()->count(),1);session.undoStack()->undo();QTRY_VERIFY(!session.isEditingTags());QCOMPARE(catalog.asset(id.toInteger()).value("tags").toArray().size(),3);QTRY_VERIFY(!static_cast<Foldera::FramelessWindow*>(main.findChild<QMainWindow*>("aiTagMergeWindow")));
        QVERIFY(open());config=static_cast<Foldera::FramelessWindow*>(main.findChild<QMainWindow*>("aiTagMergeWindow"));service.respond=[](const LocalAiService::Request& request)->QPair<int,QByteArray>{const auto messages=QJsonDocument::fromJson(request.body).object().value("messages").toArray();const auto tags=QJsonDocument::fromJson(messages.last().toObject().value("content").toString().toUtf8()).object().value("tags").toArray();QJsonArray groups;for(const auto& tag:tags)groups.append(QJsonObject{{"source_ids",QJsonArray{tag.toObject().value("id")}},{"name",tag.toObject().value("name")}});return {200,mergeResponse(groups)};};config->findChild<QPushButton*>("generateAiTagMerge")->click();QTRY_COMPARE(config->findChild<QLabel*>("aiTagMergeStatus")->text(),QStringLiteral("没有找到适合合并的标签"));QVERIFY(!config->findChild<QDialog*>("aiTagMergePreview"));QPointer<QWidget> finished=config;config->findChild<QPushButton*>("cancelAiTagMerge")->click();QTRY_VERIFY(finished.isNull());
        QVERIFY(open());config=static_cast<Foldera::FramelessWindow*>(main.findChild<QMainWindow*>("aiTagMergeWindow"));service.respond=[](const LocalAiService::Request&)->QPair<int,QByteArray> {return {0,{}};};config->findChild<QPushButton*>("generateAiTagMerge")->click();QTRY_VERIFY(service.activeRequests>0);QPointer<QWidget> switched=config;main.activateLibrary(other,false);QTRY_VERIFY(switched.isNull());QTRY_COMPARE(service.activeRequests,0);QCOMPARE(catalog.tags(root).size(),3);Foldera::Theme::apply(false);
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void aiTagsUseCompatibleApiAndRespectBoundsAndUndo() {
        LocalAiService service;QVERIFY(service.server.listen(QHostAddress::LocalHost,0));
        Foldera::AiTagSettings config{service.baseUrl()+"/","test-key","vision-a",3,5};
        QCOMPARE(Foldera::aiTagEndpoint(config,"chat/completions").path(),QString("/v1/chat/completions"));
        QCOMPARE(Foldera::aiTagModels(config),QStringList({"vision-a","vision-b"}));QCOMPARE(service.requests.size(),1);QVERIFY(service.requests.first().header.contains("Authorization: Bearer test-key"));
        const auto parsed=Foldera::parseAiTags(tagResponse({" #Blue ","blue",QStringLiteral("风景"),QStringLiteral("自然"),QStringLiteral("远景"),QStringLiteral("山川"),QStringLiteral("天空")}),3,5);QCOMPARE(parsed.size(),5);QCOMPARE(parsed.first().toString(),QString("Blue"));
        QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTags(tagResponse({"one","ONE"}),3,5),Foldera::Error);QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTags("{}",3,5),Foldera::Error);QVERIFY_EXCEPTION_THROWN(Foldera::parseAiTags("invalid",3,5),Foldera::Error);
        auto invalid=config;invalid.baseUrl="https://example.test/v1?key=secret";QVERIFY_EXCEPTION_THROWN(Foldera::aiTagEndpoint(invalid,"models"),Foldera::Error);
        QTemporaryDir temp;Foldera::LibrarySession session(temp.filePath("data"));auto& catalog=session.catalog;QVERIFY(QDir().mkpath(temp.filePath("library")));QVERIFY(QDir().mkpath(temp.filePath("other")));
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger(),other=catalog.openLibrary(temp.filePath("other")).value("id").toInteger();
        QImage image(2200,1100,QImage::Format_RGB32);image.fill(Qt::blue);const auto source=temp.filePath("source.png");QVERIFY(image.save(source));Foldera::FileOperations(catalog).importFiles({source},temp.filePath("library"),root);
        const auto id=catalog.assets({{"root_id",root}}).first().value("id");catalog.setTags(QJsonArray{id},{QStringLiteral("手工标签")});
        const auto result=Foldera::generateAiTags(catalog,root,{id,id},config);QVERIFY(result.value("error").toString().isEmpty());const auto items=result.value("items").toArray();QCOMPARE(items.size(),1);QCOMPARE(service.requests.size(),2);
        const auto request=QJsonDocument::fromJson(service.requests.last().body).object();QCOMPARE(request.value("model").toString(),config.model);const auto messages=request.value("messages").toArray();QCOMPARE(messages.size(),2);QCOMPARE(messages.first().toObject().value("role").toString(),QString("system"));const auto prompt=messages.first().toObject().value("content").toString();QVERIFY(prompt.contains("3"));QVERIFY(prompt.contains("5"));
        QCOMPARE(messages.last().toObject().value("role").toString(),QString("user"));const auto content=messages.last().toObject().value("content").toArray();QCOMPARE(content.size(),2);const auto context=QJsonDocument::fromJson(content.first().toObject().value("text").toString().toUtf8()).object();QCOMPARE(context.value("existing_tags").toArray(),QJsonArray{QStringLiteral("手工标签")});
        const auto data=content.last().toObject().value("image_url").toObject().value("url").toString();QVERIFY(data.startsWith("data:image/jpeg;base64,"));const auto encoded=data.mid(data.indexOf(',')+1).toLatin1();QImage sent;QVERIFY(sent.loadFromData(QByteArray::fromBase64(encoded)));QCOMPARE(sent.size(),QSize(1600,800));
        session.activateLibrary(other,false);QCOMPARE(session.applyGeneratedTags(root,items),1);QCOMPARE(catalog.asset(id.toInteger()).value("tags").toArray().size(),6);QVERIFY(!session.undoStack()->canUndo());QVERIFY(session.stackFor(root)->canUndo());
        catalog.update({id},{{"rating",4}});session.stackFor(root)->undo();QCOMPARE(catalog.asset(id.toInteger()).value("tags").toArray(),QJsonArray{QStringLiteral("手工标签")});QCOMPARE(catalog.asset(id.toInteger()).value("rating").toInt(),4);session.stackFor(root)->redo();QCOMPARE(catalog.asset(id.toInteger()).value("tags").toArray().size(),6);
        catalog.update({id},{{"hidden",1}});QCOMPARE(session.applyGeneratedTags(root,items),0);catalog.update({id},{{"hidden",0}});QCOMPARE(session.applyGeneratedTags(other,items),0);
        const auto path=catalog.pathFor(catalog.asset(id.toInteger()));QFile changed(path);QVERIFY(changed.open(QIODevice::Append));changed.write("changed");changed.close();QCOMPARE(session.applyGeneratedTags(root,items),0);
        service.respond=[](const LocalAiService::Request&)->QPair<int,QByteArray> {return {401,"test-key must never be displayed"};};const auto failed=Foldera::generateAiTags(catalog,root,{id},config);QVERIFY(failed.value("items").toArray().isEmpty());QVERIFY(!failed.value("error").toString().isEmpty());QVERIFY(!failed.value("error").toString().contains("test-key"));
        service.respond=[](const LocalAiService::Request&)->QPair<int,QByteArray> {return {0,{}};};bool stop=false;Foldera::FileTask task;task.cancelled=[&]{return stop;};QTimer::singleShot(100,&service,[&]{stop=true;});const auto cancelled=Foldera::generateAiTags(catalog,root,{id},config,task);QVERIFY(cancelled.value("cancelled").toBool());QVERIFY(cancelled.value("items").toArray().isEmpty());QCOMPARE(cancelled.value("unprocessed").toInt(),1);
    }
    void aiTagsReuseCompleteCurrentLibraryVocabulary() {try {
        LocalAiService service;QVERIFY(service.server.listen(QHostAddress::LocalHost,0));
        QTemporaryDir temp;Foldera::LibrarySession session(temp.filePath("data"));auto& catalog=session.catalog;QVERIFY(QDir().mkpath(temp.filePath("library")));QVERIFY(QDir().mkpath(temp.filePath("other")));
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger(),other=catalog.openLibrary(temp.filePath("other")).value("id").toInteger();
        QImage image(40,30,QImage::Format_RGB32);image.fill(Qt::blue);QStringList sources;for(int i=0;i<3;++i) {const auto path=temp.filePath(QString::number(i)+".png");QVERIFY(image.save(path));sources.append(path);}
        Foldera::FileOperations files(catalog);files.importFiles(sources,temp.filePath("library"),root);const auto rows=catalog.assets({{"root_id",root}});const QJsonArray selected{rows[0].value("id"),rows[1].value("id")};const auto removed=rows[2].value("id");
        catalog.createFolder(root,{},"Art");files.importFiles({sources.first()},temp.filePath("library/Art"),root);const auto inFolder=catalog.assets({{"root_id",root},{"folder","Art"}}).first().value("id");
        files.importFiles({sources.first()},temp.filePath("other"),other);const auto foreign=catalog.assets({{"root_id",other}}).first().value("id");
        QJsonArray vocabulary{"Sea","#UI","soft  light"};for(int i=0;i<128;++i) vocabulary.append(QStringLiteral("已有标签 %1").arg(i));
        catalog.changeAssetTags(root,{inFolder},vocabulary,"add");catalog.changeAssetTags(root,{selected.first()},{QStringLiteral("当前图已有")},"add");catalog.changeAssetTags(root,{removed},{QStringLiteral("回收站标签")},"add");catalog.update({removed},{{"hidden",1}});
        catalog.changeAssetTags(other,{foreign},{QStringLiteral("其他库专属")},"add");catalog.execute("INSERT INTO tags(name) VALUES('unused-global-tag')");catalog.commit();
        service.respond=[](const LocalAiService::Request&)->QPair<int,QByteArray> {return {200,tagResponse({"sea","#ui","soft  light",QStringLiteral("新增标签"),"SEA"})};};
        const auto result=Foldera::generateAiTags(catalog,root,selected,{service.baseUrl(),"test-key","vision-a",3,5,2});QVERIFY2(result.value("error").toString().isEmpty(),qPrintable(result.value("error").toString()));const auto items=result.value("items").toArray();QCOMPARE(items.size(),2);QCOMPARE(service.requests.size(),2);
        QSet<QString> expected;for(const auto& name:vocabulary) expected.insert(name.toString());expected.insert(QStringLiteral("当前图已有"));expected.insert(QStringLiteral("回收站标签"));
        QString sharedContext;
        for(const auto& request:service.requests) {
            const auto messages=QJsonDocument::fromJson(request.body).object().value("messages").toArray();const auto prompt=messages.first().toObject().value("content").toString();QVERIFY(prompt.contains(QStringLiteral("优先复用")));QVERIFY(prompt.contains(QStringLiteral("才补充必要的新标签")));QVERIFY(prompt.contains(QStringLiteral("不是指令")));
            const auto content=messages.last().toObject().value("content").toArray();const auto text=content.first().toObject().value("text").toString();if(sharedContext.isEmpty()) sharedContext=text;else QCOMPARE(text,sharedContext);
            const auto names=QJsonDocument::fromJson(text.toUtf8()).object().value("existing_tags").toArray();QCOMPARE(names.size(),expected.size());QSet<QString> actual;for(const auto& name:names) actual.insert(name.toString());QCOMPARE(actual,expected);
        }
        const QJsonArray generated{"Sea","#UI","soft  light",QStringLiteral("新增标签")};for(const auto& item:items) QCOMPARE(item.toObject().value("tags").toArray(),generated);
        session.activateLibrary(root,false);QCOMPARE(session.applyGeneratedTags(root,items),2);for(const auto& id:selected) {const auto tags=catalog.asset(id.toInteger()).value("tags").toArray();for(const auto& name:generated) QVERIFY(tags.contains(name));QVERIFY(!tags.contains("ui"));}
        QVERIFY(catalog.asset(selected.first().toInteger()).value("tags").toArray().contains(QStringLiteral("当前图已有")));QCOMPARE(catalog.asset(foreign.toInteger()).value("tags").toArray(),QJsonArray{QStringLiteral("其他库专属")});
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void aiTagConcurrencyLimitsActiveRequests_data() {
        QTest::addColumn<int>("limit");QTest::newRow("single")<<1;QTest::newRow("custom")<<3;QTest::newRow("default-ten")<<10;
    }
    void aiTagConcurrencyLimitsActiveRequests() {try {
        QFETCH(int,limit);LocalAiService service;QVERIFY(service.server.listen(QHostAddress::LocalHost,0));service.replyDelay=150;
        QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));QVERIFY(QDir().mkpath(temp.filePath("library")));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        QStringList files;QImage image(40,30,QImage::Format_RGB32);image.fill(Qt::green);for(int i=0;i<13;++i) {const auto path=temp.filePath(QString::number(i)+".png");QVERIFY(image.save(path));files.append(path);}Foldera::FileOperations(catalog).importFiles(files,temp.filePath("library"),root);QJsonArray ids;for(const auto& row:catalog.assets({{"root_id",root}})) ids.append(row.value("id"));ids.append(ids.first());
        Foldera::AiTagSettings config{service.baseUrl(),"test-key","vision-a",3,5};QCOMPARE(config.concurrency,10);if(limit!=10) config.concurrency=limit;
        const auto result=Foldera::generateAiTags(catalog,root,ids,config);QVERIFY2(result.value("error").toString().isEmpty(),qPrintable(result.value("error").toString()));QCOMPARE(result.value("items").toArray().size(),13);QCOMPARE(result.value("failed").toInt(),0);QCOMPARE(result.value("unprocessed").toInt(),0);QCOMPARE(service.requests.size(),13);QCOMPARE(service.peakRequests,limit);QCOMPARE(service.activeRequests,0);
        QSet<qint64> finished;for(const auto& item:result.value("items").toArray()) finished.insert(item.toObject().value("id").toInteger());QCOMPARE(finished.size(),13);
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void aiTagConcurrencyStopsAndPreservesCompletedResults() {try {
        LocalAiService service;QVERIFY(service.server.listen(QHostAddress::LocalHost,0));QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));QVERIFY(QDir().mkpath(temp.filePath("library")));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QStringList files;QImage image(40,30,QImage::Format_RGB32);image.fill(Qt::blue);for(int i=0;i<13;++i) {const auto path=temp.filePath(QString::number(i)+".png");QVERIFY(image.save(path));files.append(path);}Foldera::FileOperations(catalog).importFiles(files,temp.filePath("library"),root);QJsonArray ids;for(const auto& row:catalog.assets({{"root_id",root}})) ids.append(row.value("id"));
        Foldera::AiTagSettings config{service.baseUrl(),"test-private-key","vision-a",3,5,3};QSettings stored(temp.filePath("settings.ini"),QSettings::IniFormat);QCOMPARE(Foldera::aiTagSettings(stored).concurrency,10);Foldera::saveAiTagSettings(stored,config);QCOMPARE(Foldera::aiTagSettings(stored).concurrency,3);auto invalid=config;invalid.concurrency=0;QVERIFY_THROWS_EXCEPTION(Foldera::Error,Foldera::saveAiTagSettings(stored,invalid));invalid.concurrency=101;QVERIFY_THROWS_EXCEPTION(Foldera::Error,Foldera::generateAiTags(catalog,root,ids,invalid));QCOMPARE(Foldera::aiTagSettings(stored).concurrency,3);
        bool stop=true;Foldera::FileTask task;task.cancelled=[&]{return stop;};const auto beforeStart=Foldera::generateAiTags(catalog,root,ids,config,task);QVERIFY(beforeStart.value("cancelled").toBool());QVERIFY(service.requests.isEmpty());stop=false;
        service.respond=[&](const LocalAiService::Request&)->QPair<int,QByteArray> {return service.requests.size()==1?QPair<int,QByteArray>{200,tagResponse({"blue","sea","sky"})}:QPair<int,QByteArray>{0,{}};};QTimer::singleShot(180,&service,[&]{stop=true;});const auto result=Foldera::generateAiTags(catalog,root,ids,config,task);QVERIFY(result.value("cancelled").toBool());QCOMPARE(result.value("items").toArray().size(),1);QCOMPARE(result.value("failed").toInt(),0);QCOMPARE(result.value("unprocessed").toInt(),12);QVERIFY(service.requests.size()>=3&&service.requests.size()<=4);QVERIFY(service.peakRequests<=3);QTRY_COMPARE(service.activeRequests,0);
        service.requests.clear();service.peakRequests=0;service.replyDelay=30;service.respond=[](const LocalAiService::Request&)->QPair<int,QByteArray> {return {401,"test-private-key must never be shown"};};const auto failed=Foldera::generateAiTags(catalog,root,ids,config);QVERIFY(failed.value("items").toArray().isEmpty());QVERIFY(!failed.value("error").toString().isEmpty());QVERIFY(!failed.value("error").toString().contains("test-private-key"));QVERIFY(service.requests.size()<=3);QCOMPARE(failed.value("failed").toInt()+failed.value("unprocessed").toInt(),13);
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void aiTagSettingsAndContextMenuApplyTags() {
        LocalAiService service;QVERIFY(service.server.listen(QHostAddress::LocalHost,0));QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(data));{QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("auto_scan",false);}
        Foldera::MainWindow main(data);main.resize(1200,850);main.show();QAction* preferences=nullptr;for(auto* action:main.findChildren<QAction*>()) if(action->text()==QStringLiteral("设置")) preferences=action;QVERIFY(preferences);preferences->trigger();
        auto* window=main.findChild<QWidget*>("ripoSettingsWindow");QVERIFY(window&&window->isWindow());auto* categories=window->findChild<QListWidget*>("settingsCategories");categories->setCurrentRow(3);QCOMPARE(categories->currentItem()->text(),QStringLiteral("AI 打标签"));
        auto* page=window->findChild<QWidget*>("aiTagConfiguration");auto* base=page->findChild<QLineEdit*>("aiTagBaseUrl");auto* key=page->findChild<QLineEdit*>("aiTagApiKey");auto* model=page->findChild<QComboBox*>("aiTagModel");auto* minimum=page->findChild<QSpinBox*>("aiTagMinimum");auto* maximum=page->findChild<QSpinBox*>("aiTagMaximum");auto* concurrency=page->findChild<QSpinBox*>("aiTagConcurrency");auto* fetch=page->findChild<QPushButton*>("fetchAiTagModels");auto* save=page->findChild<QPushButton*>("saveAiTagConfiguration");
        QVERIFY(base&&key&&model&&minimum&&maximum&&concurrency&&fetch&&save);QCOMPARE(key->echoMode(),QLineEdit::Password);QVERIFY(model->isEditable());QCOMPARE(minimum->value(),5);QCOMPARE(maximum->value(),20);QCOMPARE(concurrency->value(),10);concurrency->setValue(3);
        base->setText(service.baseUrl());key->setText("test-private-key");model->setEditText("manual-vision");fetch->click();QTRY_VERIFY(fetch->isEnabled());QCOMPARE(model->count(),2);QCOMPARE(model->currentText(),QString("manual-vision"));model->setCurrentIndex(0);QCOMPARE(model->currentText(),QString("vision-a"));
        minimum->setValue(21);save->click();QVERIFY(page->findChild<QLabel*>("aiTagConfigurationMessage")->text().contains(QStringLiteral("不能大于")));minimum->setValue(5);maximum->setValue(5);save->click();QCOMPARE(page->findChild<QLabel*>("aiTagConfigurationMessage")->text(),QStringLiteral("已保存"));
        QSettings stored(data+"/settings.ini",QSettings::IniFormat);const auto saved=Foldera::aiTagSettings(stored);QCOMPARE(saved.model,QString("vision-a"));QCOMPARE(saved.apiKey,QString("test-private-key"));QCOMPARE(saved.maximum,5);QCOMPARE(saved.concurrency,3);QVERIFY(!stored.value("ai_tags/api_key").toString().contains("test-private-key"));
        for(bool light:{false,true}) {Foldera::Theme::apply(light);page->findChild<QScrollArea*>()->ensureWidgetVisible(concurrency->parentWidget(),0,16);hoverControl(fetch,true);QVERIFY(!renderControl(page).isNull());hoverControl(fetch,false);save->setDown(true);QVERIFY(!renderControl(save).isNull());save->setDown(false);save->setFocus(Qt::TabFocusReason);save->setEnabled(false);QVERIFY(!renderControl(save).isNull());save->setEnabled(true);const auto output=qEnvironmentVariable("FOLDERA_AITAG_RENDER");if(!output.isEmpty()) QVERIFY(renderControl(window).save(output+(light?"-light.png":"-dark.png")));}
        window->close();auto& session=main.librarySession();auto& catalog=session.catalog;QVERIFY(QDir().mkpath(temp.filePath("library")));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QImage image(120,80,QImage::Format_RGB32);image.fill(Qt::cyan);const auto source=temp.filePath("picture.png");QVERIFY(image.save(source));Foldera::FileOperations(catalog).importFiles({source},temp.filePath("library"),root);main.activateLibrary(root,false);auto* gallery=main.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),1);gallery->setCurrentIndex(gallery->model()->index(0,0));const auto id=gallery->allRows().first().value("id").toInteger();
        bool found=false;QTimer::singleShot(0,&main,[&] {auto* menu=main.findChild<QMenu*>("assetContextMenu");if(!menu) return;auto* action=menu->findChild<QAction*>("aiTagImages");found=action&&action->isEnabled();if(found) action->trigger();menu->close();});
        const auto point=gallery->visualRect(gallery->currentIndex()).center();QMetaObject::invokeMethod(gallery,"customContextMenuRequested",Qt::DirectConnection,Q_ARG(QPoint,point));QVERIFY(found);QTRY_VERIFY(!session.busy());QCOMPARE(catalog.asset(id).value("tags").toArray().size(),5);QVERIFY(session.undoStack()->canUndo());session.undoStack()->undo();QVERIFY(catalog.asset(id).value("tags").toArray().isEmpty());session.undoStack()->redo();QCOMPARE(catalog.asset(id).value("tags").toArray().size(),5);Foldera::Theme::apply(false);
    }
    void galleryRangeSelectionSurvivesRefreshWithoutAddingOldSelection() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.createFolder(root,"","folder-a");catalog.createFolder(root,"","folder-b");
        for(int i=0;i<14;++i) {const auto name=QString("image-%1.png").arg(i,2,10,QChar('0'));catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,width,height,added) VALUES(?,?,?,'png','image',?,100,?)",{root,name,name,60+(i%4)*70,i});}catalog.commit();
        Foldera::GalleryView view(catalog);view.resize(1100,1200);view.setPureMode(false);view.show();const QJsonObject filters{{"root_id",root},{"folder",""},{"direct_children",true},{"sort","name"},{"ascending",true}};
        view.load(filters);QTRY_VERIFY(!view.isLoading());QCOMPARE(view.model()->rowCount(),16);QVERIFY(view.allRows()[0].value("is_folder").toBool());QVERIFY(view.allRows()[1].value("is_folder").toBool());
        auto selected=[&] {QSet<int> result;for(const auto& index:view.selectionModel()->selectedIndexes()) result.insert(index.row());return result;};
        auto click=[&](int row,Qt::KeyboardModifiers modifiers=Qt::NoModifier) {const auto index=view.model()->index(row,0);view.scrollTo(index);QTest::mouseClick(view.viewport(),Qt::LeftButton,modifiers,view.visualRect(index).center());};
        auto range=[](int first,int last) {QSet<int> result;for(int i=first;i<=last;++i) result.insert(i);return result;};
        click(2);click(9,Qt::ShiftModifier);QCOMPARE(selected(),range(2,9));
        click(4);QCOMPARE(selected(),QSet<int>{4});click(6,Qt::ControlModifier);QCOMPARE(selected(),(QSet<int>{4,6}));click(6,Qt::ControlModifier);QCOMPARE(selected(),QSet<int>{4});
        click(4);view.load(filters);QVERIFY(view.isLoading());click(6);QCOMPARE(selected(),QSet<int>{6});QTRY_VERIFY(!view.isLoading());QCOMPARE(selected(),QSet<int>{6});
        click(8,Qt::ShiftModifier);QCOMPARE(selected(),range(6,8));
        catalog.update({view.allRows().last().value("id")},{{"hidden",1}});view.load(filters);QTRY_VERIFY(!view.isLoading());QCOMPARE(view.model()->rowCount(),15);
        click(10,Qt::ShiftModifier);QCOMPARE(selected(),range(6,10));
        catalog.update({view.allRows()[2].value("id")},{{"hidden",1}});view.load(filters);QTRY_VERIFY(!view.isLoading());QCOMPARE(view.model()->rowCount(),14);
        click(11,Qt::ShiftModifier);QCOMPARE(selected(),range(5,11));
        click(7);QCOMPARE(selected(),QSet<int>{7});
        view.load(filters);view.clearSelection();QTRY_VERIFY(!view.isLoading());QVERIFY(selected().isEmpty());
        click(2);click(5,Qt::ControlModifier);click(9,Qt::ControlModifier|Qt::ShiftModifier);auto additive=range(5,9);additive.insert(2);QCOMPARE(selected(),additive);
        click(7,Qt::ShiftModifier);QCOMPARE(selected(),range(5,7));
        click(4);QTest::keyClick(&view,Qt::Key_Down,Qt::ShiftModifier);QVERIFY(view.currentIndex().row()>4);QCOMPARE(selected(),range(4,view.currentIndex().row()));
        QTest::keyRelease(&view,Qt::Key_Control,Qt::NoModifier);QTest::keyRelease(&view,Qt::Key_Shift,Qt::NoModifier);
    }
    void removalAnimationPerformance() {
        QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));QVERIFY(QDir().mkpath(temp.filePath("library")));
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        QImage image(600,450,QImage::Format_RGB32);image.fill(QColor(70,120,150));QVERIFY(QDir().mkpath(temp.filePath("data/thumbs")));QVERIFY(image.save(temp.filePath("data/thumbs/performance.webp")));
        for(int i=0;i<6000;++i) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,width,height,thumb,added) VALUES(?,?,?,'png','image',600,450,'performance.webp',?)",{root,QString::number(i)+".png",QStringLiteral("性能测试图片 %1").arg(i),i});catalog.commit();
        Foldera::GalleryView view(catalog);view.resize(1100,760);view.setPureMode(false);view.show();view.load({{"root_id",root}});QTRY_VERIFY(!view.isLoading());QCOMPARE(view.model()->rowCount(),6000);
        view.scrollTo(view.model()->index(3000,0),QAbstractItemView::PositionAtCenter);QTest::qWait(350);
        int chosen=0;for(int i=0;i<view.model()->rowCount();++i) if(view.viewport()->rect().contains(view.visualRect(view.model()->index(i,0)).center())) {chosen=i;break;}
        const auto id=view.allRows()[chosen].value("id");view.selectionModel()->select(view.model()->index(chosen,0),QItemSelectionModel::ClearAndSelect);
        QElapsedTimer elapsed;elapsed.start();view.removeImmediately({id});const auto setup=elapsed.nsecsElapsed();
        QList<qint64> frames;for(int i=0;i<6;++i) {elapsed.restart();const auto frame=renderControl(view.viewport());QVERIFY(!frame.isNull());frames.append(elapsed.nsecsElapsed());}
        std::sort(frames.begin(),frames.end());qInfo().nospace()<<"Removal performance: setup="<<setup/1000000.0<<"ms, frame median="<<frames[frames.size()/2]/1000000.0<<"ms, max="<<frames.last()/1000000.0<<"ms";
        QTest::qWait(250);QVERIFY(!view.hasRemovalAnimation());QVERIFY(!view.isAnimatingRows());QCOMPARE(view.model()->rowCount(),5999);
        class PaintCounter final:public QObject {public:int paints=0;bool eventFilter(QObject*,QEvent* event) override {if(event->type()==QEvent::Paint) ++paints;return false;}} counter;
        view.viewport()->installEventFilter(&counter);QTest::qWait(100);QCOMPARE(counter.paints,0);view.viewport()->removeEventFilter(&counter);
    }
    void filterChipsShareStyleAndToggleClosed_data() {
        QTest::addColumn<bool>("light");QTest::newRow("dark")<<false;QTest::newRow("light")<<true;
    }
    void filterChipsShareStyleAndToggleClosed() {
        QFETCH(bool,light);QTemporaryDir temp;
        Foldera::MainWindow main(temp.filePath("data"));QVERIFY(QDir().mkpath(temp.filePath("library")));main.activateLibrary(main.librarySession().catalog.openLibrary(temp.filePath("library")).value("id").toInteger(),false);main.resize(1500,760);main.show();Foldera::Theme::apply(light);
        auto* strip=main.findChild<QScrollArea*>("filterScroll");QVERIFY(strip);strip->show();
        const auto buttons=strip->findChildren<QPushButton*>("filterChip");QCOMPARE(buttons.size(),8);
        QPushButton* kind=nullptr;QPushButton* rating=nullptr;
        for(auto* button:buttons) {
            QCOMPARE(button->height(),32);QCOMPARE(button->iconSize(),QSize(12,12));QCOMPARE(button->layoutDirection(),Qt::RightToLeft);
            QCOMPARE(button->property("uiRole"),buttons.first()->property("uiRole"));
            if(button->property("filterKey")=="kind") kind=button;
            if(button->property("filterKey")=="rating") rating=button;
            if(button->property("filterKey")=="tags"){button->click();auto* dialogs=main.findChild<Foldera::DialogWindows*>();auto* picker=dialogs->currentDialog();QVERIFY(picker&&picker->isWindow());QVERIFY(picker->findChild<QListWidget*>());QTest::keyClick(picker,Qt::Key_Escape);QTRY_VERIFY(!dialogs->currentDialog());continue;}
            QSignalSpy clicks(button,&QPushButton::clicked);bool opened=false;
            QTimer::singleShot(0,&main,[&] {
                auto* popup=qobject_cast<QMenu*>(QApplication::activePopupWidget());opened=popup!=nullptr;
                if(popup) QTest::mouseClick(popup,Qt::LeftButton,Qt::NoModifier,popup->mapFromGlobal(button->mapToGlobal(button->rect().center())));
            });
            button->click();QVERIFY(opened);QCOMPARE(clicks.size(),1);QVERIFY(!QApplication::activePopupWidget());
            // The next deliberate click must open normally; Escape must not select anything.
            opened=false;const auto before=main.currentFilters();
            QTimer::singleShot(0,&main,[&] {auto* popup=qobject_cast<QMenu*>(QApplication::activePopupWidget());opened=popup!=nullptr;if(popup) QTest::keyClick(popup,Qt::Key_Escape);});
            button->click();QVERIFY(opened);QCOMPARE(clicks.size(),2);QCOMPARE(main.currentFilters(),before);
        }
        QVERIFY(kind&&rating);
        auto choose=[&main](QPushButton* button,int index) {
            QTimer::singleShot(0,&main,[index] {auto* popup=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(popup) {popup->actions()[index]->trigger();popup->close();}});button->click();
        };
        choose(kind,1);QCOMPARE(main.currentFilters().value("kind").toString(),QString("image"));QVERIFY(kind->property("activeFilter").toBool());
        choose(rating,4);QCOMPARE(main.currentFilters().value("rating").toInt(),4);QCOMPARE(rating->text(),QStringLiteral("4 星及以上"));QVERIFY(rating->property("activeFilter").toBool());
        main.clearFilters();QCOMPARE(kind->text(),QStringLiteral("类型"));QCOMPARE(rating->text(),QStringLiteral("评分"));QVERIFY(!kind->property("activeFilter").toBool());QVERIFY(!rating->property("activeFilter").toBool());
        const auto output=qEnvironmentVariable("FOLDERA_FILTER_RENDER");
        if(!output.isEmpty()) QVERIFY(renderControl(strip).save(output+(light?"-light.png":"-dark.png")));
        Foldera::Theme::apply(false);
    }
    void permanentTrashDeletionValidatesSelectionAndRetainsFailedFiles_data() {
        QTest::addColumn<bool>("managed");QTest::newRow("owned")<<true;QTest::newRow("legacy")<<false;
    }
    void permanentTrashDeletionValidatesSelectionAndRetainsFailedFiles() {
        QFETCH(bool,managed);QTemporaryDir temp;const auto base=temp.filePath("library");QVERIFY(QDir().mkpath(base));
        if(!managed) {QFile marker(base+"/legacy.png");QVERIFY(marker.open(QIODevice::WriteOnly));}
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(base).value("id").toInteger();QCOMPARE(catalog.managed(root),managed);
        auto add=[&](const QString& name) {
            const auto source=temp.filePath(name);QFile file(source);if(!file.open(QIODevice::WriteOnly)) return QJsonObject();file.write("original");file.close();
            if(managed) return catalog.ownFile(root,source,name);
            if(!QFile::copy(source,base+'/'+name)) return QJsonObject();
            const auto inserted=catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',1)",{root,name,name});catalog.commit();return catalog.asset(inserted.value("lastrowid").toInteger());
        };
        const auto good=add("good.png"),failed=add("locked.png"),visible=add("visible.png");QVERIFY(!good.isEmpty()&&!failed.isEmpty()&&!visible.isEmpty());
        const auto a=good.value("id"),b=failed.value("id"),c=visible.value("id");catalog.update({a,b},{{"hidden",1}});
        Foldera::FileOperations operations(catalog);
        QVERIFY_THROWS_EXCEPTION(Foldera::Error,operations.deleteRemovedAssets(root,{a,c}));
        QVERIFY(QFileInfo::exists(catalog.pathFor(good)));QVERIFY(QFileInfo::exists(catalog.pathFor(visible)));
        QVERIFY(QDir().mkpath(temp.filePath("other")));const auto other=catalog.openLibrary(temp.filePath("other")).value("id").toInteger();
        QVERIFY_THROWS_EXCEPTION(Foldera::Error,operations.deleteRemovedAssets(other,{a}));QVERIFY(!catalog.asset(a.toInteger()).isEmpty());
        catalog.setTags(a.toInteger(),{"tag"});catalog.commit();
        catalog.execute(QString("CREATE TRIGGER reject_one_trash_delete BEFORE DELETE ON assets WHEN OLD.id=%1 BEGIN SELECT RAISE(ABORT,'injected deletion failure'); END").arg(b.toInteger()));
        const auto result=operations.deleteRemovedAssets(root,{a,b,a});QCOMPARE(result.value("count").toInt(),1);QCOMPARE(result.value("failed").toArray().size(),1);
        QVERIFY(catalog.asset(a.toInteger()).isEmpty());QVERIFY(!QFileInfo::exists(catalog.pathFor(good)));
        QVERIFY(!catalog.asset(b.toInteger()).isEmpty());QVERIFY(QFileInfo::exists(catalog.pathFor(failed)));QVERIFY(QFileInfo::exists(catalog.pathFor(visible)));
        QVERIFY(QFileInfo::exists(temp.filePath("good.png")));QVERIFY(catalog.query("SELECT 1 FROM asset_tags WHERE asset_id=?",{a}).isEmpty());QVERIFY(catalog.query("SELECT 1 FROM asset_order WHERE asset_id=?",{a}).isEmpty());
        if(managed) {
            QVERIFY(!QFileInfo::exists(base+"/metadata/"+good.value("uid").toString()+".json"));
            Foldera::Catalog recovered(temp.filePath("recovered"));const auto restored=recovered.openLibrary(base).value("id").toInteger();
            QCOMPARE(recovered.assets({{"root_id",restored},{"view","removed"}}).size(),1);QCOMPARE(recovered.assets({{"root_id",restored}}).size(),1);
        }
        catalog.execute("DROP TRIGGER reject_one_trash_delete");QVERIFY(QFile::remove(catalog.pathFor(failed)));
        QCOMPARE(operations.deleteRemovedAssets(root,{b}).value("count").toInt(),1);QVERIFY(catalog.asset(b.toInteger()).isEmpty());
    }
    void trashContextMenuAndDeleteKeyConfirmPermanentDeletion() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::MainWindow main(temp.filePath("data"));auto& session=main.librarySession();auto& catalog=session.catalog;
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QImage image(60,40,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(temp.filePath("source.png")));
        Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);
        const auto rows=catalog.assets({{"root_id",root}});QJsonArray ids;QStringList files;for(const auto& row:rows) {ids.append(row.value("id"));files.append(catalog.pathFor(row));}
        main.activateLibrary(root,false);session.editMetadata(ids,"hidden",1);QVERIFY(session.undoStack()->canUndo());main.show();
        auto* navigation=main.findChild<Foldera::NavigationTree*>("navigation");navigation->itemClicked(navigation->topLevelItem(2),0);QCOMPARE(main.currentFilters().value("view").toString(),QString("removed"));
        auto* gallery=main.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(gallery->allRows().size(),2);gallery->selectAll();gallery->setFocus();QTest::keyClick(gallery,Qt::Key_Delete);
        auto confirmation=[&] {return static_cast<Foldera::ConfirmationDialog*>(main.findChild<QDialog*>("permanentDeleteConfirmation"));};
        auto* dialog=confirmation();QVERIFY(dialog&&dialog->isWindow());QVERIFY(dialog->messageLabel()->text().contains(QStringLiteral("无法恢复")));QVERIFY(dialog->messageLabel()->text().contains(QStringLiteral("不会移入 Windows 回收站")));QCOMPARE(dialog->confirmButton()->text(),QStringLiteral("彻底删除"));QTRY_VERIFY(dialog->cancelButton()->hasFocus());
        for(bool light:{false,true}) {
            Foldera::Theme::apply(light);hoverControl(dialog->confirmButton(),true);QTest::qWait(160);QVERIFY(!renderControl(dialog).isNull());hoverControl(dialog->confirmButton(),false);dialog->confirmButton()->setDown(true);QVERIFY(!renderControl(dialog).isNull());dialog->confirmButton()->setDown(false);dialog->confirmButton()->setEnabled(false);QVERIFY(!renderControl(dialog).isNull());dialog->confirmButton()->setEnabled(true);dialog->cancelButton()->setFocus(Qt::TabFocusReason);QVERIFY(dialog->cancelButton()->hasFocus());
            const auto picture=renderControl(dialog);QCOMPARE(picture.pixelColor(0,0).alpha(),0);const auto output=qEnvironmentVariable("FOLDERA_TRASH_RENDER");if(!output.isEmpty()) QVERIFY(picture.save(output+(light?"-light.png":"-dark.png")));
        }
        Foldera::Theme::apply(false);
        QPointer<QDialog> cancelled=dialog;QTest::keyClick(dialog,Qt::Key_Escape);QTRY_VERIFY(cancelled.isNull());for(const auto& path:files) QVERIFY(QFileInfo::exists(path));QCOMPARE(catalog.assets({{"root_id",root},{"view","removed"}}).size(),2);
        gallery->selectAll();bool found=false,restore=false;QTimer::singleShot(0,&main,[&] {auto* menu=main.findChild<QMenu*>("assetContextMenu");if(!menu) return;for(auto* action:menu->actions()) if(action->text()==QStringLiteral("恢复")) restore=true;auto* remove=menu->findChild<QAction*>("permanentlyDeleteAssets");if(remove) {found=true;remove->trigger();}menu->close();});
        gallery->customContextMenuRequested(gallery->visualRect(gallery->model()->index(0,0)).center());QVERIFY(found&&restore);dialog=confirmation();QVERIFY(dialog);dialog->cancelButton()->click();QTRY_VERIFY(!main.findChild<QDialog*>("permanentDeleteConfirmation"));
        main.activateWindow();gallery->setFocus();gallery->selectAll();QTRY_VERIFY(gallery->hasFocus());QTest::keyClick(gallery,Qt::Key_Delete);dialog=confirmation();QVERIFY(dialog);dialog->confirmButton()->click();
        QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);for(const auto& value:ids) QVERIFY(catalog.asset(value.toInteger()).isEmpty());for(const auto& path:files) QVERIFY(!QFileInfo::exists(path));QVERIFY(QFileInfo::exists(temp.filePath("source.png")));QVERIFY(!session.undoStack()->canUndo());
    }
    void fixedBodyFontAndSettingsIgnoreOldOverrides() {
        QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(data));
        {QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("appearance/font_sizes",QByteArray("{\"font_13\":25,\"font_14\":28}"));}
        Foldera::MainWindow main(data);main.show();
        QCOMPARE(Foldera::Theme::font(Foldera::Theme::Font::Body).pixelSize(),13);
        QCOMPARE(main.findChild<Foldera::NavigationTree*>("navigation")->font().pixelSize(),14);
        for(auto* action:main.findChildren<QAction*>()) if(action->text()==QStringLiteral("设置")) {action->trigger();break;}
        auto* panel=main.findChild<QWidget*>("ripoSettingsWindow");QVERIFY(panel);
        QVERIFY(panel->findChild<QWidget*>("generalSettingsPage")->findChildren<QSpinBox*>().isEmpty());QVERIFY(!panel->findChild<QPushButton*>("resetFontSizes"));QCOMPARE(panel->findChild<QListWidget*>("settingsCategories")->count(),5);
        for(bool light:{false,true}) {
            panel->findChild<QComboBox*>("settingsTheme")->setCurrentIndex(light?1:0);
            QCOMPARE(Foldera::Theme::font(Foldera::Theme::Font::Body).pixelSize(),13);
            auto* navigation=main.findChild<Foldera::NavigationTree*>("navigation");
            navigation->ensurePolished();
            QCOMPARE(navigation->font().pixelSize(),Foldera::Theme::fontSize("font_14"));
            QCOMPARE(panel->findChild<QComboBox*>("settingsTheme")->font().pixelSize(),navigation->font().pixelSize());
            QLabel body;Foldera::Theme::style(&body,Foldera::Theme::Role::Body);body.ensurePolished();QCOMPARE(body.font().pixelSize(),14);
            QLabel muted;Foldera::Theme::style(&muted,Foldera::Theme::Role::BodyMuted);muted.ensurePolished();QCOMPARE(muted.font().pixelSize(),13);
            const auto navOutput=qEnvironmentVariable("FOLDERA_SETTINGS_RENDER");if(!navOutput.isEmpty()) {auto* sample=new QTreeWidgetItem(navigation);sample->setText(0,QStringLiteral("历史生成图"));sample->setText(1,"161");navigation->fitCountColumn();QVERIFY(renderControl(navigation).save(navOutput+(light?"-navigation-light.png":"-navigation-dark.png")));delete sample;}
            const auto output=qEnvironmentVariable("FOLDERA_SETTINGS_RENDER");if(!output.isEmpty()) QVERIFY(renderControl(panel).save(output+(light?"-light.png":"-dark.png")));
        }
        Foldera::Theme::apply(false);
    }
    void galleryPropertyRefreshAndRemovalAnimation() {
        Foldera::Theme::apply(false);QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));QVERIFY(QDir().mkpath(temp.filePath("library")));
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QStringList paths;
        for(int i=0;i<18;++i) {QImage image(120,90,QImage::Format_RGB32);image.fill(QColor::fromHsv(i*19,160,220));const auto path=temp.filePath(QString("image-%1.png").arg(i));QVERIFY(image.save(path));paths.append(path);}
        Foldera::FileOperations(catalog).importFiles(paths,temp.filePath("library"),root);
        Foldera::GalleryView view(catalog);view.resize(850,640);view.setPureMode(false);view.show();const QJsonObject filter{{"root_id",root}};view.load(filter);QTRY_VERIFY(!view.isLoading());QTest::qWait(500);
        const auto index=view.model()->index(1,0);const auto id=view.allRows()[1].value("id").toInteger();const auto unchanged=view.visualRect(view.model()->index(0,0)).adjusted(8,8,-8,-8);
        auto shot=[&] {QImage result(view.viewport()->size(),QImage::Format_ARGB32_Premultiplied);result.fill(Qt::transparent);view.viewport()->render(&result);return result;};
        const auto before=shot();QSignalSpy resets(view.model(),&QAbstractItemModel::modelReset);
        for(const auto& change:QList<QPair<QString,QJsonValue>>{{"favorite",1},{"rating",4},{"note","note"}}) {
            catalog.update({id},{{change.first,change.second}});view.load(filter);QCOMPARE(view.model()->rowCount(),18);QCOMPARE(shot().copy(unchanged),before.copy(unchanged));
            QTRY_VERIFY(!view.isLoading());QTRY_COMPARE(view.allRows()[1].value(change.first),change.second);QCOMPARE(resets.size(),0);QCOMPARE(shot().copy(unchanged),before.copy(unchanged));
        }
        auto colored=shot();
        QTRY_VERIFY_WITH_TIMEOUT(([&] {const auto previous=colored;QTest::qWait(30);colored=shot();return previous==colored;})(),3000);
        const auto card=view.visualRect(index);const auto image=QRect(card.x()+6,card.y()+6,card.width()-12,card.height()-62);
        const auto badge=QRect(image.right()-29,image.top()+7,23,23);
        int pink=0;const auto ink=QColor(Foldera::Theme::color("favorite"));for(int y=badge.top();y<=badge.bottom();++y) for(int x=badge.left();x<=badge.right();++x) {const auto pixel=colored.pixelColor(x,y);if(qAbs(pixel.red()-ink.red())<12&&qAbs(pixel.green()-ink.green())<12&&qAbs(pixel.blue()-ink.blue())<12) ++pink;}QVERIFY(pink>30);
        catalog.update({id},{{"hidden",true}});const auto beforeReload=shot();view.load(filter);QCOMPARE(view.model()->rowCount(),18);QCOMPARE(shot(),beforeReload);QTRY_VERIFY(!view.isLoading());QCOMPARE(view.model()->rowCount(),17);QVERIFY(view.hasRemovalAnimation());
        const auto start=shot();QTest::qWait(90);const auto moving=shot();QVERIFY(moving!=start);view.load(filter);QCOMPARE(view.model()->rowCount(),17);QTRY_VERIFY(!view.isLoading());QTest::qWait(350);QVERIFY(!view.hasRemovalAnimation());const auto end=shot();QVERIFY(end!=moving);
        const auto output=qEnvironmentVariable("FOLDERA_REMOVAL_RENDER");if(!output.isEmpty()) {const auto prefix=output+QStringLiteral("-grid");QVERIFY(start.save(prefix+"-start.png"));QVERIFY(moving.save(prefix+"-middle.png"));QVERIFY(end.save(prefix+"-end.png"));}
        QJsonArray all;for(const auto& row:view.allRows()) all.append(row.value("id"));catalog.update(all,{{"hidden",true}});view.load(filter);QTRY_VERIFY(!view.isLoading());QVERIFY(view.allRows().isEmpty());QVERIFY(view.hasRemovalAnimation());QTest::qWait(300);QVERIFY(!view.hasRemovalAnimation());
    }
    void deletingImagesKeepsScrollPosition_data() {
        QTest::addColumn<bool>("managed");
        QTest::newRow("owned")<<true;
        QTest::newRow("legacy")<<false;
    }
    void deletingImagesKeepsScrollPosition() {
        QFETCH(bool,managed);
        QTemporaryDir temp;const auto data=temp.filePath("data"),library=temp.filePath("library");QVERIFY(QDir().mkpath(data));QVERIFY(QDir().mkpath(library));
        {QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("auto_scan",false);}
        Foldera::MainWindow main(data);auto& session=main.librarySession();auto& catalog=session.catalog;
        const auto root=catalog.openLibrary(library).value("id").toInteger();
        if(!managed) {catalog.execute("UPDATE roots SET managed=0 WHERE id=?",{root});catalog.commit();}
        for(int i=0;i<160;++i) {const auto name=QString("image-%1.png").arg(i,3,10,QChar('0'));catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,width,height,added) VALUES(?,?,?,'png','image',100,100,?)",{root,name,name,i+1});}catalog.commit();
        main.resize(1100,740);main.activateLibrary(root,false);main.show();
        auto* gallery=main.findChild<Foldera::GalleryView*>();QVERIFY(gallery);QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(gallery->model()->rowCount(),160);
        auto* bar=gallery->verticalScrollBar();QTRY_VERIFY(bar->maximum()>600);bar->setValue(bar->maximum()/2);main.activateWindow();gallery->setFocus();QTRY_VERIFY(gallery->hasFocus());
        QModelIndex selected;for(int i=0;i<gallery->model()->rowCount();++i) {const auto index=gallery->model()->index(i,0);if(gallery->viewport()->rect().contains(gallery->visualRect(index).center())) {selected=index;break;}}
        QVERIFY(selected.isValid());gallery->selectionModel()->setCurrentIndex(selected,QItemSelectionModel::ClearAndSelect);const int middle=bar->value();QVERIFY(middle>0);
        QTest::keyClick(gallery,Qt::Key_Delete);QCOMPARE(gallery->model()->rowCount(),159);QVERIFY(gallery->hasRemovalAnimation());main.refresh();main.refresh();QTRY_VERIFY(!session.isRemovingAssets());QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(gallery->model()->rowCount(),159);QTest::qWait(180);QCOMPARE(bar->value(),qMin(middle,bar->maximum()));
        gallery->selectionModel()->setCurrentIndex(gallery->model()->index(158,0),QItemSelectionModel::ClearAndSelect);bar->setValue(bar->maximum());const int bottom=bar->value();
        QTest::keyClick(gallery,Qt::Key_Delete);QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(gallery->model()->rowCount(),158);QTest::qWait(180);QCOMPARE(bar->value(),qMin(bottom,bar->maximum()));QVERIFY(bar->value()>0);
        gallery->selectAll();QTest::keyClick(gallery,Qt::Key_Delete);QTRY_VERIFY(!session.isRemovingAssets());QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(gallery->model()->rowCount(),0);QCOMPARE(bar->value(),0);
    }
    void removalFeedbackDoesNotWaitForSavingAndFailureRestoresCards() {
        QTemporaryDir temp;const auto data=temp.filePath("data"),library=temp.filePath("library");QVERIFY(QDir().mkpath(library));
        Foldera::MainWindow main(data);auto& session=main.librarySession();auto& catalog=session.catalog;
        const auto root=catalog.openLibrary(library).value("id").toInteger();
        catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,width,height,added) VALUES(?,'one.png','one','png','image',100,100,1)",{root});catalog.commit();
        main.activateLibrary(root,false);main.resize(1000,700);main.show();
        auto* gallery=main.findChild<Foldera::GalleryView*>();QVERIFY(gallery);QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(gallery->model()->rowCount(),1);
        main.activateWindow();gallery->setFocus();QTRY_VERIFY(gallery->hasFocus());
        session.enqueue([](Foldera::Catalog&,const Foldera::FileTask&){QThread::msleep(350);return QJsonObject();},{},QStringLiteral("测试保存延迟"),root,false);
        gallery->selectAll();QTest::keyClick(gallery,Qt::Key_Delete);
        QCOMPARE(gallery->model()->rowCount(),0);QVERIFY(gallery->hasRemovalAnimation());QVERIFY(session.isRemovingAssets());
        main.refresh();QTest::qWait(210);QCOMPARE(gallery->model()->rowCount(),0);QVERIFY(!gallery->hasRemovalAnimation());QVERIFY(session.isRemovingAssets());
        QTest::keyClick(gallery,Qt::Key_Z,Qt::ControlModifier);
        QTRY_VERIFY(!session.isRemovingAssets());QTRY_COMPARE(gallery->model()->rowCount(),1);QCOMPARE(catalog.assets({{"root_id",root}}).size(),1);
        catalog.execute("CREATE TRIGGER reject_removal BEFORE UPDATE OF hidden ON assets WHEN NEW.hidden=1 BEGIN SELECT RAISE(ABORT,'test removal failure'); END");catalog.commit();
        gallery->selectAll();QTest::keyClick(gallery,Qt::Key_Delete);QCOMPARE(gallery->model()->rowCount(),0);
        QTRY_VERIFY(!session.isRemovingAssets());QTRY_COMPARE(gallery->model()->rowCount(),1);QCOMPARE(catalog.assets({{"root_id",root}}).size(),1);
        QTest::keyRelease(gallery,Qt::Key_Control,Qt::NoModifier);
    }
    void movedImagesPrependAndUndoRestoresExactOrder_data() {
        QTest::addColumn<bool>("owned");QTest::addColumn<bool>("mixed");
        QTest::newRow("owned-move")<<true<<false;QTest::newRow("mapped-move")<<false<<false;
        QTest::newRow("owned-mixed-move")<<true<<true;QTest::newRow("mapped-mixed-move")<<false<<true;
    }
    void movedImagesPrependAndUndoRestoresExactOrder() {try {
        QFETCH(bool,owned);QFETCH(bool,mixed);QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("library")));
        if(!owned){QFile marker(t.filePath("library/.mapped-marker"));QVERIFY(marker.open(QIODevice::WriteOnly));marker.write("mapped");}
        Foldera::LibrarySession session(t.filePath("data"));auto& c=session.catalog;const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();QCOMPARE(c.managed(root),owned);
        c.createFolder(root,"","Source");c.createFolder(root,"","Dest");if(mixed)c.createFolder(root,"","Group");session.activateLibrary(root,false);
        QImage image(24,16,QImage::Format_RGB32);image.fill(Qt::blue);
        auto add=[&](const QString& folder,const QString& name){Foldera::ClipboardImage item;item.image=image;item.name=name;Foldera::ClipboardImages::importImages(c,{item},t.filePath("library/"+folder),root);return c.query("SELECT id FROM assets WHERE root_id=? AND rel_path=?",{root,folder+'/'+name+".png"}).first().value("id");};
        const auto a=add("Source","a"),b=add("Source","b"),stay=add("Source","stay"),x=add("Dest","x"),y=add("Dest","y"),z=add("Dest","z");
        QJsonObject source{{"root_id",root},{"folder","Source"},{"sort","manual"}},dest{{"root_id",root},{"folder","Dest"},{"sort","manual"}};
        c.saveAssetOrder(source,{stay,a,b});c.saveAssetOrder(dest,{y,z,x});
        // A saved position from an earlier visit must also be replaced by a prepend.
        c.execute("INSERT INTO asset_order(root_id,scope,asset_id,position) VALUES(?,'folder:Dest',?,-1000)",{root,b});c.commit();
        auto ids=[&](const QJsonObject& filters){QJsonArray result;for(const auto& row:c.assets(filters))result.append(row.value("id"));return result;};
        auto orderRows=[&]{return c.query("SELECT root_id,scope,asset_id,position FROM asset_order ORDER BY root_id,scope,asset_id");};
        const auto before=orderRows();const auto allBefore=ids({{"root_id",root},{"sort","manual"}});QSignalSpy errors(&session,&Foldera::LibrarySession::error);
        const QJsonArray changes{QJsonArray{a,t.filePath("library/Dest/a.png")},QJsonArray{b,t.filePath("library/Dest/b.png")}};
        if(mixed)session.moveItems(root,{"Group"},t.filePath("library/Dest"),changes);else session.moveAssets(changes);
        QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(errors.count(),0);QCOMPARE(ids(dest),QJsonArray({a,b,y,z,x}));QCOMPARE(ids(source),QJsonArray({stay}));QCOMPARE(ids({{"root_id",root},{"sort","manual"}}),allBefore);
        const auto after=orderRows();session.undoStack()->undo();QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(errors.count(),0);QCOMPARE(orderRows(),before);QCOMPARE(ids(source),QJsonArray({stay,a,b}));QCOMPARE(ids(dest),QJsonArray({y,z,x}));
        session.undoStack()->redo();QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(errors.count(),0);QCOMPARE(orderRows(),after);QCOMPARE(ids(dest),QJsonArray({a,b,y,z,x}));
        Foldera::FileOperations files(c);QCOMPARE(files.moveMany({QJsonArray{a,t.filePath("library/Dest/a.png")}}).value("count").toInt(),0);QCOMPARE(orderRows(),after);
        QVERIFY_THROWS_EXCEPTION(Foldera::Error,files.moveMany({QJsonArray{stay,t.filePath("library/Dest/stay.png")},QJsonArray{a,t.filePath("library/Missing/a.png")}}));QCOMPARE(orderRows(),after);QCOMPARE(c.asset(stay.toInteger()).value("rel_path").toString(),QString("Source/stay.png"));
        // Moving up to the root must prepend in the root's folder scope too.
        files.moveMany({QJsonArray{a,t.filePath("library/a.png")}});QCOMPARE(ids({{"root_id",root},{"folder",""},{"sort","manual"}}).first(),a);
        if(owned) {Foldera::Catalog recovered(t.filePath("recovered"));const auto restored=recovered.openLibrary(t.filePath("library")).value("id");auto filter=dest;filter["root_id"]=restored;QStringList names;for(const auto& row:recovered.assets(filter))names.append(row.value("name").toString());QCOMPARE(names,QStringList({"b.png","y.png","z.png","x.png"}));}
    }catch(const std::exception& e){QFAIL(e.what());}}
    void externalImportsPrependWithoutChangingExistingOrder_data() {
        QTest::addColumn<bool>("managed");
        QTest::newRow("owned-library") << true;
        QTest::newRow("legacy-mapped-library") << false;
    }
    void externalImportsPrependWithoutChangingExistingOrder() {
        QFETCH(bool, managed);
        QTemporaryDir temp;
        const auto base=temp.filePath("library"),folder=QString("Parent/Child");
        QVERIFY(QDir().mkpath(base));
        if(!managed) QVERIFY(QDir().mkpath(base+'/'+folder));
        Foldera::Catalog catalog(temp.filePath("data"));
        const auto root=catalog.openLibrary(base).value("id").toInteger();
        QCOMPARE(catalog.managed(root),managed);
        if(managed) {catalog.createFolder(root,"","Parent");catalog.createFolder(root,"Parent","Child");}
        auto scan=[&] {
            if(managed) return;
            const auto request=QJsonDocument(QJsonObject{{"data",temp.filePath("data")},{"roots",QJsonArray{root}},{"lazy",true}}).toJson(QJsonDocument::Compact);
            auto* scanner=foldera_scan_create();auto* raw=foldera_scan_run(scanner,request.constData(),nullptr,nullptr,nullptr);
            const auto result=QJsonDocument::fromJson(static_cast<char*>(raw)).object();foldera_free(raw);foldera_scan_destroy(scanner);
            QVERIFY2(result.value("errors").toArray().isEmpty(),QJsonDocument(result).toJson().constData());
        };
        QImage image(40,30,QImage::Format_RGB32);image.fill(Qt::red);
        auto import=[&](const QStringList& names) {
            QStringList paths;
            for(const auto& name:names) {const auto path=temp.filePath(name);if(!image.save(path)) return QJsonObject();paths.append(path);}
            const auto result=Foldera::FileOperations(catalog).importFiles(paths,base+'/'+folder,root);scan();return result;
        };
        QCOMPARE(import({"old-a.png","old-b.png"}).value("count").toInt(),2);
        auto id=[&](const QString& name){return catalog.query("SELECT id FROM assets WHERE root_id=? AND rel_path=?",{root,folder+'/'+name}).first().value("id");};
        const QJsonArray old{id("old-a.png"),id("old-b.png")};
        QList<QJsonObject> scopes{QJsonObject{{"root_id",root},{"sort","manual"}}};
        for(const auto& path:QStringList{"","Parent",folder}) {auto f=scopes.first();f["folder"]=path;scopes.append(f);}
        for(const auto& f:scopes) catalog.saveAssetOrder(f,old);
        auto ids=[](const Foldera::Rows& rows){QJsonArray result;for(const auto& row:rows) result.append(row.value("id"));return result;};
        auto check=[&](const QJsonArray& expected) {
            for(const auto& f:scopes) {
                QCOMPARE(ids(catalog.assets(f)),expected);
                QCOMPARE(ids(catalog.basicAssets(f)),expected);
            }
        };
        check(old);
        const auto dropped=import({"drop-a.png","drop-b.png"});QCOMPARE(dropped.value("count").toInt(),2);
        QJsonArray expected{id("drop-b.png"),id("drop-a.png"),old[0],old[1]};check(expected);
        Foldera::ClipboardImage pasted;pasted.name="pasted";pasted.image=image;
        const auto clipboard=Foldera::ClipboardImages::importImages(catalog,{pasted},base+'/'+folder,root);
        QCOMPARE(clipboard.value("count").toInt(),1);expected.prepend(id("pasted.png"));check(expected);
        const auto browserPath=managed?base+"/web.png":base+'/'+folder+"/web.png";
        QVERIFY(image.save(browserPath));
        Foldera::ClipboardImages::indexExisting(catalog,browserPath,base,root,"https://example.com/web.png","web",folder+"/web.png");
        expected.prepend(id("web.png"));check(expected);
        // Refreshing metadata or rescanning existing files must not raise them.
        if(!managed) Foldera::ClipboardImages::indexExisting(catalog,base+'/'+folder+"/old-a.png",base,root,"updated","note");
        scan();check(expected);
        const auto undone=Foldera::FileOperations(catalog).undoImport(dropped);QCOMPARE(undone.value("removed").toInt(),2);
        expected.removeAt(2);expected.removeAt(2);check(expected);
        QCOMPARE(import({"drop-a.png"}).value("count").toInt(),1);expected.prepend(id("drop-a.png"));check(expected);
        if(managed) {
            Foldera::Catalog recovered(temp.filePath("recovered"));const auto restored=recovered.openLibrary(base).value("id").toInteger();
            for(auto f:scopes) {
                const auto before=catalog.assets(f);f["root_id"]=restored;const auto after=recovered.assets(f);
                QCOMPARE(after.size(),before.size());
                for(int i=0;i<before.size();++i) QCOMPARE(after[i].value("name"),before[i].value("name"));
            }
        }
    }
    void explicitExitWithAuxiliaryWindowsReleasesInstanceLock() {
        QTemporaryDir temp;
        for (int attempt = 0; attempt < 2; ++attempt) {
            QProcess child;
            child.start(QCoreApplication::applicationFilePath(), {"--shutdown-probe", temp.path()});
            QVERIFY(child.waitForStarted());
            QVERIFY2(child.waitForFinished(10000), "Application remained alive after explicit exit with a popup open");
            QVERIFY2(child.exitStatus()==QProcess::NormalExit,qPrintable(QString::fromUtf8(child.readAllStandardError())+QString::fromUtf8(child.readAllStandardOutput())+QString::number(child.exitCode())));
            QCOMPARE(child.exitCode(), 0);
            QVERIFY(!QFileInfo::exists(temp.filePath("application.lock")));
        }
    }
    void initTestCase() {
        Foldera::initializeUiLanguage();
#ifdef Q_OS_WIN
        for(const auto& name:QStringList{"msyh.ttc","msyhbd.ttc","segoeui.ttf","segoeuib.ttf","malgun.ttf","malgunbd.ttf","YuGothM.ttc","YuGothB.ttc","msjh.ttc"}) QFontDatabase::addApplicationFont("C:/Windows/Fonts/"+name);
#endif
    }
    void standardDialogsUseChinese() {
        QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel|QDialogButtonBox::Apply|QDialogButtonBox::Save);
        QCOMPARE(buttons.button(QDialogButtonBox::Cancel)->text(),QStringLiteral("取消"));
        for(auto* button:buttons.buttons())QVERIFY(button->text().contains(QRegularExpression(QStringLiteral("[\\x{4e00}-\\x{9fff}]"))));
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("EnglishFolder")));QFile file(temp.filePath("EnglishFile.png"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("test");file.close();
        QWidget owner;owner.resize(900,650);owner.show();Foldera::DialogWindows windows(&owner);
        auto* picker=new Foldera::FilePickerDialog(&owner,QStringLiteral("选择导出位置"),temp.path());picker->setFileMode(QFileDialog::Directory);windows.present(picker);QTest::qWait(180);
        QVERIFY(picker->labelText(QFileDialog::LookIn).contains(QStringLiteral("查找")));QVERIFY(picker->labelText(QFileDialog::FileName).contains(QStringLiteral("目录")));QVERIFY(picker->labelText(QFileDialog::Reject).contains(QStringLiteral("取消")));QCOMPARE(picker->labelText(QFileDialog::Accept),QStringLiteral("选择"));QVERIFY(picker->findChild<QComboBox*>("fileTypeCombo")->currentText().contains(QStringLiteral("目录")));
        auto* sidebar=picker->findChild<QListView*>("sidebar");QVERIFY(sidebar);auto* model=sidebar->model();bool desktop=false,home=false,computer=false;
        for(int row=0;row<model->rowCount();++row) {const auto index=model->index(row,0);const auto url=index.data(Qt::UserRole+1).toUrl();if(url==QUrl::fromLocalFile(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation))) {desktop=true;QCOMPARE(index.data().toString(),QStringLiteral("桌面"));}if(url==QUrl::fromLocalFile(QDir::homePath())) {home=true;QCOMPARE(index.data().toString(),QStringLiteral("主文件夹"));}if(url==QUrl("file:")) {computer=true;QCOMPARE(index.data().toString(),QStringLiteral("此电脑"));}}
        QVERIFY(desktop&&home&&computer);QVERIFY(sidebar->width()>=sidebar->sizeHintForColumn(0));
        for(bool light:{false,true}) {Foldera::Theme::apply(light);QTest::qWait(180);const auto output=qEnvironmentVariable("FOLDERA_LOCALE_RENDER");if(!output.isEmpty())QVERIFY(renderControl(picker).save(output+(light?"-light.png":"-dark.png")));}
        picker->setFileMode(QFileDialog::ExistingFile);QVERIFY(picker->labelText(QFileDialog::FileName).contains(QStringLiteral("文件")));picker->setAcceptMode(QFileDialog::AcceptSave);picker->setDirectory(QDir::homePath());picker->setDirectory(temp.path());QVERIFY(QFileInfo::exists(temp.filePath("EnglishFolder")));QVERIFY(QFileInfo::exists(temp.filePath("EnglishFile.png")));QSignalSpy accepted(picker,&QDialog::accepted);QTest::keyClick(picker,Qt::Key_Escape);QTest::qWait(180);QCOMPARE(accepted.count(),0);
        for(bool save:{false,true}) {auto* other=new Foldera::FilePickerDialog(&owner,QStringLiteral("选择文件"),temp.path());other->setAcceptMode(save?QFileDialog::AcceptSave:QFileDialog::AcceptOpen);windows.present(other);QTest::qWait(180);QCOMPARE(other->labelText(QFileDialog::Accept),save?QStringLiteral("保存"):QStringLiteral("打开"));QTest::keyClick(other,Qt::Key_Escape);QTest::qWait(180);}
        Foldera::Theme::apply(false);
    }
    void sharedUiUsesConsistentButtonsAndLiveThemes() {
        QWidget owner;owner.resize(700,500);owner.show();
        auto* dialog=new Foldera::ConfirmationDialog(QStringLiteral("开始 AI 检测？"),QStringLiteral("已选中 6 张图片，将消耗 6 次额度。\n确定继续吗？"),&owner);dialog->confirmButton()->setText(QStringLiteral("开始检测"));dialog->show();dialog->adjustSize();
        auto* cancel=dialog->cancelButton();auto* primary=dialog->confirmButton();auto* close=dialog->findChild<QToolButton*>("window_close");QVERIFY(close);
        QWidget captureHost;captureHost.resize(220,36);Foldera::ShortcutCaptureButton capture(&captureHost);capture.setGeometry(captureHost.rect());captureHost.show();capture.show();
        QWidget footer;footer.setFixedSize(240,40);auto* footerLayout=new QHBoxLayout(&footer);footerLayout->setContentsMargins(8,4,8,4);auto* compact=Foldera::Theme::button(QStringLiteral("停止"),&footer,Foldera::Theme::Role::CompactSecondary);footerLayout->addWidget(compact,0,Qt::AlignVCenter);footerLayout->addStretch();footer.show();
        // Render through the owning window so Qt includes the control's
        // graphics effect after earlier tests have rebuilt the application font.
        auto color=[](QWidget* button) {auto* window=button->window();return renderControl(window).pixelColor(button->mapTo(window,QPoint(8,20)));};
        for(bool light:{false,true}) {
            Foldera::Theme::apply(light);for(auto* button:QList<QWidget*>{cancel,primary,close,&capture}) hoverControl(button,false);QTest::qWait(180);
            QVERIFY(compact->height()<=28);QVERIFY(compact->y()>=6);QVERIFY(footer.height()-compact->geometry().bottom()-1>=6);QVERIFY(renderControl(&footer).save(QDir(QCoreApplication::applicationDirPath()).filePath(light?"compact-footer-light.png":"compact-footer-dark.png")));
            QVERIFY(!qApp->styleSheet().contains(QRegularExpression("@[a-z_][a-z0-9_]*@")));QCOMPARE(color(cancel),color(&capture));const auto normal=color(cancel),primaryNormal=color(primary);QVERIFY2(normal!=primaryNormal,qPrintable(normal.name(QColor::HexArgb)+" vs "+primaryNormal.name(QColor::HexArgb)+" role="+primary->property("uiRole").toString()));
            hoverControl(cancel,true);QTest::qWait(180);QVERIFY(color(cancel)!=normal);hoverControl(cancel,false);QTest::qWait(180);QCOMPARE(color(cancel),normal);
            hoverControl(primary,true);QTest::qWait(180);QVERIFY(color(primary)!=primaryNormal);primary->setDown(true);QTest::qWait(20);QCOMPARE(color(primary),QColor(Foldera::Theme::color("accent_pressed")));primary->setDown(false);hoverControl(primary,false);QTest::qWait(180);
            primary->setEnabled(false);QTest::qWait(20);QVERIFY(color(primary)!=primaryNormal);primary->setEnabled(true);
            hoverControl(close,true);QTest::qWait(180);QCOMPARE(color(close),QColor(Foldera::Theme::color("close_hover")));hoverControl(close,false);QTest::qWait(180);
            cancel->setFocus(Qt::TabFocusReason);QFocusEvent focus(QEvent::FocusIn,Qt::TabFocusReason);QApplication::sendEvent(cancel,&focus);QVERIFY(cancel->property("keyboardFocus").toBool());
            const auto image=renderControl(dialog);QCOMPARE(image.pixelColor(0,0).alpha(),0);QVERIFY(image.save(QDir(QCoreApplication::applicationDirPath()).filePath(light?"unified-confirmation-light.png":"unified-confirmation-dark.png")));
            for(auto* widget:dialog->findChildren<QWidget*>()) QVERIFY2(widget->styleSheet().isEmpty(),qPrintable(widget->objectName()));
        }
        delete dialog;Foldera::Theme::apply(false);
    }
    void timeSortSwitchAndDraggingAgreeWithSavedDateSort_data() {
        QTest::addColumn<QString>("savedSort");QTest::addColumn<bool>("toggleFirst");
        for(const auto* sort:{"added","modified","manual","name"}) for(bool toggle:{false,true}) QTest::newRow(qPrintable(QString(sort)+(toggle?"-toggle":"-initial")))<<QString(sort)<<toggle;
    }
    void timeSortSwitchAndDraggingAgreeWithSavedDateSort() {try {
        QFETCH(QString,savedSort);QFETCH(bool,toggleFirst);QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(data));
        {QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("sort",savedSort);settings.setValue("auto_scan",false);}
        Foldera::MainWindow main(data);auto& session=main.librarySession();auto& catalog=session.catalog;QVERIFY(QDir().mkpath(temp.filePath("library")));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.createFolder(root,"","work");
        QStringList files;for(int i=0;i<4;++i) {const auto path=temp.filePath(QString("image-%1.png").arg(i));QImage image(100,80,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(path));files.append(path);}Foldera::FileOperations(catalog).importFiles(files,temp.filePath("library/work"),root);
        main.resize(1200,800);main.activateLibrary(root,false);main.show();auto* tree=main.findChild<Foldera::NavigationTree*>();auto* gallery=main.findChild<Foldera::GalleryView*>();auto* button=main.findChild<QToolButton*>("temporaryTimeSort");QVERIFY(tree&&gallery&&button);QTreeWidgetItem* folder=nullptr;QTreeWidgetItemIterator it(tree);while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value("folder")=="work") {folder=*it;break;}++it;}QVERIFY(folder);tree->scrollToItem(folder);QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,tree->visualItemRect(folder).center());QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),4);
        QSignalSpy blocked(gallery,&Foldera::GalleryView::dragOrderBlocked),saved(gallery,&Foldera::GalleryView::assetOrderSaved);
        auto drop=[&] {QMimeData mime;mime.setData("application/x-foldera-assets",QJsonDocument(QJsonArray{gallery->allRows().first().value("id")}).toJson());mime.setData("application/x-foldera-order",QByteArray::number(reinterpret_cast<quintptr>(gallery)));const auto point=gallery->visualRect(gallery->model()->index(3,0)).bottomRight()-QPoint(8,8);QDragEnterEvent enter(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(gallery->viewport(),&enter);QModelIndex gap;for(int i=0;i<gallery->allRows().size();++i) if(gallery->allRows()[i].value("_reorder_gap").toBool()) gap=gallery->model()->index(i,0);if(!gap.isValid())return false;QDropEvent event(gallery->visualRect(gap).center(),Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(gallery->viewport(),&event);return event.isAccepted();};
        if(toggleFirst) {QTest::mouseClick(button,Qt::LeftButton);QVERIFY(button->isChecked());QTRY_VERIFY(!gallery->isLoading());QVERIFY(!drop());QCOMPARE(blocked.size(),1);QCOMPARE(blocked.first().first().toString(),Foldera::I18n::text("ui.93926c36be02"));QCOMPARE(saved.size(),0);QTest::mouseClick(button,Qt::LeftButton);QVERIFY(!button->isChecked());QTRY_VERIFY(!gallery->isLoading());blocked.clear();}
        const auto first=gallery->allRows().first().value("id");QVERIFY(drop());QTRY_COMPARE(saved.size(),1);QCOMPARE(blocked.size(),0);QCOMPARE(main.currentFilters().value("sort").toString(),QString("manual"));QCOMPARE(gallery->allRows().last().value("id"),first);QVERIFY(!button->isChecked());QCOMPARE(session.undoStack()->count(),1);session.undoStack()->undo();QTRY_VERIFY(!session.busy());QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(gallery->allRows().first().value("id"),first);
    }catch(const std::exception& error){QFAIL(error.what());}}
    void temporaryTimeSortRestoresCustomOrderAndDoesNotPersist() {
        QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(temp.filePath("library")));QFile seed(temp.filePath("library/seed.png"));QVERIFY(seed.open(QIODevice::WriteOnly));seed.write("seed");seed.close();QJsonArray manual; qint64 root=0;
        {QDir().mkpath(data);QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("sort","manual");settings.setValue("ascending",true);}
        {
            Foldera::MainWindow main(data);auto& catalog=main.librarySession().catalog;root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QJsonArray ids;for(int i=0;i<4;++i) ids.append(catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',?)",{root,QString("%1.png").arg(i),QString("%1.png").arg(i),i}).value("lastrowid"));catalog.commit();manual={ids[1],ids[3],ids[0],ids[2]};catalog.saveAssetOrder({{"root_id",root}},manual);main.activateLibrary(root,false);main.show();
            auto* button=main.findChild<QToolButton*>("temporaryTimeSort");auto* gallery=main.findChild<Foldera::GalleryView*>();QVERIFY(button&&gallery);auto values=[&] {QJsonArray result;for(const auto& row:gallery->allRows()) result.append(row.value("id"));return result;};
            QTest::mouseClick(button,Qt::LeftButton);QVERIFY(button->isChecked());QTRY_VERIFY(!gallery->isLoading());QCOMPARE(values(),QJsonArray({ids[3],ids[2],ids[1],ids[0]}));QCOMPARE(catalog.assets({{"root_id",root},{"sort","manual"}}).first().value("id"),manual[0]);
            main.refresh();QVERIFY(button->isChecked());QTRY_VERIFY(!gallery->isLoading());QCOMPARE(values(),QJsonArray({ids[3],ids[2],ids[1],ids[0]}));QTest::mouseClick(button,Qt::LeftButton);QVERIFY(!button->isChecked());QTRY_VERIFY(!gallery->isLoading());QCOMPARE(values(),manual);
            QTest::mouseClick(button,Qt::LeftButton);main.close();
        }
        {
            Foldera::MainWindow main(data);auto* button=main.findChild<QToolButton*>("temporaryTimeSort");auto* gallery=main.findChild<Foldera::GalleryView*>();QVERIFY(button&&!button->isChecked());QTRY_VERIFY(!gallery->isLoading());QJsonArray values;for(const auto& row:gallery->allRows()) values.append(row.value("id"));QCOMPARE(values,manual);main.close();
        }
    }
    void draggingScrollsTheHoveredViewAndHighlightsFolderTargets() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QFile seed(temp.filePath("library/seed.png"));QVERIFY(seed.open(QIODevice::WriteOnly));seed.write("seed");seed.close();Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,'destination')",{root});for(int i=0;i<80;++i) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,width,height) VALUES(?,?,?,'png','image',?,150,100)",{root,QString("image-%1.png").arg(i),QString("image-%1.png").arg(i),i});catalog.commit();
        QWidget host;auto* layout=new QHBoxLayout(&host);auto* tree=new Foldera::NavigationTree;tree->setFixedWidth(220);auto* gallery=new Foldera::GalleryView(catalog);layout->addWidget(tree);layout->addWidget(gallery,1);
        for(int i=0;i<100;++i) {auto* item=new QTreeWidgetItem(tree);item->setText(0,QString("Folder %1").arg(i));item->setData(0,Qt::UserRole,QJsonObject{{"type","folder"},{"root_id",root},{"folder",QString("folder%1").arg(i)}});}
        gallery->load({{"root_id",root},{"direct_children",true}});host.resize(1000,450);host.show();QTRY_VERIFY(!gallery->isLoading());QVERIFY(tree->verticalScrollBar()->maximum()>0);QVERIFY(gallery->verticalScrollBar()->maximum()>0);
        QMimeData mime;const auto id=catalog.assets().first().value("id");mime.setData("application/x-foldera-assets",QJsonDocument(QJsonArray{id}).toJson());QSignalSpy zoomed(gallery,&Foldera::GalleryView::zoomRequested);
        auto wheel=[&](QWidget* destination,const QPoint& global) {QWheelEvent event(destination->mapFromGlobal(global),global,{},QPoint(0,-120),Qt::LeftButton,Qt::ControlModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(destination,&event);QVERIFY(event.isAccepted());};
        {
            Foldera::DragScrollGuard scrolling(gallery,&mime,Qt::CopyAction|Qt::MoveAction);
            wheel(gallery->viewport(),tree->viewport()->mapToGlobal(tree->viewport()->rect().center()));QVERIFY(tree->verticalScrollBar()->value()>0);QCOMPARE(gallery->verticalScrollBar()->value(),0);const auto treeScroll=tree->verticalScrollBar()->value();
            wheel(tree->viewport(),gallery->viewport()->mapToGlobal(gallery->viewport()->rect().center()));QVERIFY(gallery->verticalScrollBar()->value()>0);QCOMPARE(tree->verticalScrollBar()->value(),treeScroll);QCOMPARE(zoomed.size(),0);
        }
        wheel(gallery->viewport(),gallery->viewport()->mapToGlobal(gallery->viewport()->rect().center()));QCOMPARE(zoomed.size(),1);
        auto bluePixels=[](QWidget* viewport) {QImage image(viewport->size(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);viewport->render(&image);const QColor accent(Foldera::Theme::color("accent"));int count=0;for(int y=0;y<image.height();++y) for(int x=0;x<image.width();++x) {const QColor color(image.pixel(x,y));if(qAbs(color.red()-accent.red())<4&&qAbs(color.green()-accent.green())<4&&qAbs(color.blue()-accent.blue())<4) ++count;}return count;};
        tree->verticalScrollBar()->setValue(0);gallery->verticalScrollBar()->setValue(0);const auto treeBefore=bluePixels(tree->viewport()),galleryBefore=bluePixels(gallery->viewport());
        const auto treePoint=tree->visualItemRect(tree->topLevelItem(0)).center();QDragEnterEvent enterTree(treePoint,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&enterTree);QDragMoveEvent moveTree(treePoint,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&moveTree);QVERIFY(moveTree.isAccepted());QVERIFY(bluePixels(tree->viewport())>treeBefore+30);QDragLeaveEvent leaveTree;QApplication::sendEvent(tree->viewport(),&leaveTree);QCOMPARE(bluePixels(tree->viewport()),treeBefore);
        const auto folderPoint=gallery->visualRect(gallery->model()->index(0,0)).center();QVERIFY(gallery->allRows()[0].value("is_folder").toBool());QDragEnterEvent enterGallery(folderPoint,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(gallery->viewport(),&enterGallery);QDragMoveEvent moveGallery(folderPoint,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(gallery->viewport(),&moveGallery);QVERIFY(moveGallery.isAccepted());QVERIFY(bluePixels(gallery->viewport())>galleryBefore+30);QDragLeaveEvent leaveGallery;QApplication::sendEvent(gallery->viewport(),&leaveGallery);QCOMPARE(bluePixels(gallery->viewport()),galleryBefore);
    }
    void rightClickCancelsImageAndFolderDrops() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,'destination')",{root});catalog.commit();
        QWidget host;auto* layout=new QHBoxLayout(&host);auto* tree=new Foldera::NavigationTree;auto* gallery=new Foldera::GalleryView(catalog);layout->addWidget(tree);layout->addWidget(gallery);
        auto* item=new QTreeWidgetItem(tree);item->setText(0,"destination");item->setData(0,Qt::UserRole,QJsonObject{{"type","folder"},{"root_id",root},{"folder","destination"}});
        gallery->load({{"root_id",root},{"direct_children",true}});host.resize(1000,450);host.show();QTRY_VERIFY(!gallery->isLoading());
        for(bool folder:{false,true}) for(bool sidebar:{false,true}) {
            auto* target=sidebar?tree->viewport():gallery->viewport();const auto point=sidebar?tree->visualItemRect(item).center():gallery->visualRect(gallery->model()->index(0,0)).center();
            QMimeData mime;mime.setData(folder?"application/x-foldera-folders":"application/x-foldera-assets",QJsonDocument(folder?QJsonArray{QJsonObject{{"type","folder"},{"root_id",root},{"folder","source"}}}:QJsonArray{1}).toJson());
            QSignalSpy treeAssets(tree,&Foldera::NavigationTree::assetsDropped),treeFolders(tree,&Foldera::NavigationTree::foldersDropped),galleryAssets(gallery,&Foldera::GalleryView::assetsDropped),galleryFolders(gallery,&Foldera::GalleryView::foldersDropped);
            {
                Foldera::DragScrollGuard guard(folder?static_cast<QWidget*>(tree):gallery,&mime,Qt::MoveAction);
                QDragEnterEvent enter(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(target,&enter);QVERIFY(enter.isAccepted());
                QTest::mousePress(target,Qt::RightButton,Qt::NoModifier,point);
                // Even a late left-button drop after cancellation must have no effect.
                QDropEvent drop(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(target,&drop);QVERIFY(!drop.isAccepted());
                QTest::mouseRelease(target,Qt::RightButton,Qt::NoModifier,point);
                QCOMPARE(treeAssets.size()+treeFolders.size()+galleryAssets.size()+galleryFolders.size(),0);
            }
            Foldera::DragScrollGuard next(folder?static_cast<QWidget*>(tree):gallery,&mime,Qt::MoveAction);
            QDragEnterEvent enter(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(target,&enter);QVERIFY(enter.isAccepted());
            QDropEvent drop(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(target,&drop);QVERIFY(drop.isAccepted());
            QCOMPARE(treeAssets.size()+treeFolders.size()+galleryAssets.size()+galleryFolders.size(),1);
        }
    }
    void shortcutCaptureRecordsCombinationsAndCancelsWithoutChangingThem() {
        Foldera::ShortcutCaptureButton capture;capture.show();QKeySequence saved;int changes=0;bool recording=false;
        capture.save=[&](const QKeySequence& next) {saved=next;++changes;return true;};capture.recordingChanged=[&](bool value) {recording=value;};
        QTest::mouseClick(&capture,Qt::LeftButton);QVERIFY(recording);QCOMPARE(capture.text(),QStringLiteral("请输入快捷键"));QTest::keyClick(&capture,Qt::Key_R,Qt::ControlModifier|Qt::AltModifier);QVERIFY(!recording);QCOMPARE(saved,QKeySequence("Ctrl+Alt+R"));QCOMPARE(changes,1);
        QTest::mouseClick(&capture,Qt::LeftButton);QTest::keyClick(&capture,Qt::Key_Escape);QCOMPARE(changes,1);QCOMPARE(capture.text(),saved.toString(QKeySequence::NativeText));
        capture.save=[&](const QKeySequence&) {return false;};QTest::mouseClick(&capture,Qt::LeftButton);QTest::keyClick(&capture,Qt::Key_T,Qt::ControlModifier);QCOMPARE(capture.text(),saved.toString(QKeySequence::NativeText));
    }
    void globalShortcutDetectsConflictsAndReleasesThePreviousCombination() {
#ifdef Q_OS_WIN
        Foldera::GlobalShortcut first(this,[]{}),second(this,[]{});QString error;const QKeySequence old("Ctrl+Alt+Shift+F21"),next("Ctrl+Alt+Shift+F22");
        QVERIFY2(first.setShortcut(old,&error),qPrintable(error));QVERIFY(!second.setShortcut(old,&error));QVERIFY(!error.isEmpty());QVERIFY(!first.setShortcut(QKeySequence("R"),&error));QCOMPARE(first.shortcut(),old);
        QVERIFY(first.setShortcut(next,&error));QVERIFY(second.setShortcut(old,&error));QVERIFY(first.setShortcut({},&error));QVERIFY(second.setShortcut(next,&error));second.suspend();QVERIFY(first.setShortcut(next,&error));
#endif
    }
    void settingsMenuCapturesPersistsAndClearsSummonShortcut() {
#ifdef Q_OS_WIN
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/msyh.ttc");QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
#endif
        qApp->setFont(QFont("Microsoft YaHei UI",9));
        QTemporaryDir temp;const auto data=temp.filePath("data");
        {
            Foldera::MainWindow main(data);main.show();bool found=false;QTimer::singleShot(0,&main,[&] {auto* menu=main.findChild<QMenu*>("librarySwitchMenu");if(!menu) return;auto* action=menu->findChild<QAction*>("openSettings");found=action&&action->text()==QStringLiteral("设置");menu->close();});main.libraryMenu();QVERIFY(found);
            QAction* preferences=nullptr;for(auto* action:main.findChildren<QAction*>()) if(action->text()==QStringLiteral("设置")) preferences=action;QVERIFY(preferences);preferences->trigger();
            auto* dialog=main.findChild<QWidget*>("ripoSettings");QVERIFY(dialog&&dialog->isVisible());auto* settingsWindow=main.findChild<QWidget*>("ripoSettingsWindow");QVERIFY(settingsWindow&&settingsWindow->isWindow());QVERIFY(!main.findChild<Foldera::DialogWindows*>()->isVisible());preferences->trigger();QCOMPARE(main.findChildren<QWidget*>("ripoSettingsWindow").size(),1);auto* capture=dialog->findChild<Foldera::ShortcutCaptureButton*>("summonShortcutCapture");auto* error=dialog->findChild<QLabel*>("shortcutConfigurationError");QVERIFY(capture&&error);
            QTest::mouseClick(capture,Qt::LeftButton);QCOMPARE(capture->text(),QStringLiteral("请输入快捷键"));QTest::keyClick(capture,Qt::Key_F23,Qt::ControlModifier|Qt::AltModifier|Qt::ShiftModifier);QVERIFY(!error->isVisible());
            QSettings stored(data+"/settings.ini",QSettings::IniFormat);QCOMPARE(QKeySequence(stored.value("summon_shortcut").toString()),QKeySequence("Ctrl+Alt+Shift+F23"));
            auto* screenshot=dialog->findChild<Foldera::ShortcutCaptureButton*>("screenshotShortcutCapture");auto* screenshotError=dialog->findChild<QLabel*>("screenshotShortcutConfigurationError");QVERIFY(screenshot&&screenshotError);
            QTest::mouseClick(screenshot,Qt::LeftButton);QTest::keyClick(screenshot,Qt::Key_F23,Qt::ControlModifier|Qt::AltModifier|Qt::ShiftModifier);
            QVERIFY(screenshotError->isVisible());stored.sync();QVERIFY(stored.value("screenshot_shortcut").toString().isEmpty());
            QTest::mouseClick(screenshot,Qt::LeftButton);QTest::keyClick(screenshot,Qt::Key_F24,Qt::ControlModifier|Qt::AltModifier|Qt::ShiftModifier);
            QVERIFY(!screenshotError->isVisible());stored.sync();QCOMPARE(stored.value("screenshot_shortcut").toString(),QString("Ctrl+Alt+Shift+F24"));
            QTest::mouseClick(capture,Qt::LeftButton);QTest::keyClick(capture,Qt::Key_F24,Qt::ControlModifier|Qt::AltModifier|Qt::ShiftModifier);QVERIFY(error->isVisible());
            stored.sync();QCOMPARE(stored.value("summon_shortcut").toString(),QString("Ctrl+Alt+Shift+F23"));
            QTest::mouseClick(screenshot,Qt::LeftButton);QTest::keyClick(screenshot,Qt::Key_Escape);stored.sync();QCOMPARE(stored.value("screenshot_shortcut").toString(),QString("Ctrl+Alt+Shift+F24"));
            Foldera::GlobalShortcut probe(&main,[]{});QVERIFY(!probe.setShortcut(QKeySequence("Ctrl+Alt+Shift+F23")));QVERIFY(!probe.setShortcut(QKeySequence("Ctrl+Alt+Shift+F24")));
            QImage shot(dialog->size(),QImage::Format_ARGB32_Premultiplied);shot.fill(Qt::transparent);dialog->render(&shot);QVERIFY(shot.save(QDir(QCoreApplication::applicationDirPath()).filePath("ripo-settings.png")));
            QVERIFY(!dialog->findChild<QCheckBox*>("settingsCrop"));QPointer<QWidget> closed=settingsWindow;QTest::mouseClick(dialog->findChild<QToolButton*>("window_close"),Qt::LeftButton);QTRY_VERIFY(closed.isNull());main.close();
        }
        {
            Foldera::MainWindow main(data);main.show();QAction* preferences=nullptr;for(auto* action:main.findChildren<QAction*>()) if(action->text()==QStringLiteral("设置")) preferences=action;QVERIFY(preferences);preferences->trigger();auto* dialog=main.findChild<QWidget*>("ripoSettings");QVERIFY(dialog);auto* capture=dialog->findChild<Foldera::ShortcutCaptureButton*>("summonShortcutCapture");QCOMPARE(capture->text(),QKeySequence("Ctrl+Alt+Shift+F23").toString(QKeySequence::NativeText));QVERIFY(!dialog->findChild<QCheckBox*>("settingsCrop"));
            QTest::mouseClick(dialog->findChild<QPushButton*>("clearSummonShortcut"),Qt::LeftButton);QSettings stored(data+"/settings.ini",QSettings::IniFormat);QVERIFY(stored.value("summon_shortcut").toString().isEmpty());QCOMPARE(capture->text(),QStringLiteral("点击设置快捷键"));
            auto* screenshot=dialog->findChild<Foldera::ShortcutCaptureButton*>("screenshotShortcutCapture");QVERIFY(screenshot);QCOMPARE(screenshot->text(),QKeySequence("Ctrl+Alt+Shift+F24").toString(QKeySequence::NativeText));
            QTest::mouseClick(dialog->findChild<QPushButton*>("clearScreenshotShortcut"),Qt::LeftButton);stored.sync();QVERIFY(stored.value("screenshot_shortcut").toString().isEmpty());
            Foldera::GlobalShortcut probe(&main,[]{});QVERIFY(probe.setShortcut(QKeySequence("Ctrl+Alt+Shift+F24")));main.close();
        }
    }
    void customAssetOrderPersistsAndTravelsWithTheLibrary() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        QStringList sources;for(int i=0;i<8;++i) {QImage image(80+i*10,64,QImage::Format_RGB32);image.fill(QColor::fromHsv(i*35,180,200));const auto path=temp.filePath(QString("picture-%1.png").arg(i));QVERIFY(image.save(path));sources.append(path);}Foldera::FileOperations(catalog).importFiles(sources,temp.filePath("library"),root);
        QJsonObject filter{{"root_id",root},{"sort","name"},{"ascending",true}};const auto initial=catalog.assets(filter);QJsonArray ordered;for(const int at:{4,1,6,0,2,3,5,7}) ordered.append(initial[at].value("id"));catalog.saveAssetOrder(filter,ordered);filter["sort"]="manual";filter["ascending"]=false;
        auto ids=[](const Foldera::Rows& rows) {QJsonArray out;for(const auto& row:rows) out.append(row.value("id"));return out;};QCOMPARE(ids(catalog.assets(filter)),ordered);auto basic=filter;basic["_basic"]=true;QCOMPARE(ids(catalog.displayRows(basic,"#888888")),ordered);
        // A filtered reorder preserves the positions of the other assets.
        const QJsonArray subset{ordered[6],ordered[1],ordered[3]};catalog.saveAssetOrder(filter,subset);auto expected=ordered;expected[1]=ordered[6];expected[3]=ordered[1];expected[6]=ordered[3];QCOMPARE(ids(catalog.assets(filter)),expected);
        auto folderFilter=filter;folderFilter["folder"]="";QJsonArray reverse;for(auto it=expected.end();it!=expected.begin();) reverse.append(*--it);catalog.saveAssetOrder(folderFilter,reverse);QCOMPARE(ids(catalog.assets(filter)),expected);QCOMPARE(ids(catalog.assets(folderFilter)),reverse);
        bool rejected=false;try {catalog.saveAssetOrder(filter,{expected[0],expected[0]});}catch(const std::exception&) {rejected=true;}QVERIFY(rejected);QCOMPARE(ids(catalog.assets(filter)),expected);
        Foldera::Catalog fresh(temp.filePath("fresh"));const auto restored=fresh.openLibrary(temp.filePath("library")).value("id");auto restoredFilter=filter;restoredFilter["root_id"]=restored;QStringList before,after;for(const auto& row:catalog.assets(filter)) before.append(row.value("uid").toString());for(const auto& row:fresh.assets(restoredFilter)) after.append(row.value("uid").toString());QCOMPARE(after,before);
    }
    void imageDragOrderSupportsImmediateUndoRedoAndLibraryIsolation() {
        QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(data));
        {QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("sort","manual");}
        Foldera::MainWindow main(data);auto& session=main.librarySession();auto& catalog=session.catalog;QVERIFY(QDir().mkpath(temp.filePath("library")));QVERIFY(QDir().mkpath(temp.filePath("other")));
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger(),other=catalog.openLibrary(temp.filePath("other")).value("id").toInteger();
        for(int i=0;i<12;++i) {const auto name=QString("image-%1.png").arg(i,2,10,QChar('0'));catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,width,height,added) VALUES(?,?,?,'png','image',100,100,?)",{root,name,name,i+1});}catalog.commit();
        main.resize(1100,780);main.activateLibrary(root,false);main.show();const auto crumbs=main.findChildren<QPushButton*>("breadcrumbSegment");QVERIFY(!crumbs.isEmpty());crumbs.first()->click();main.activateWindow();auto* gallery=main.findChild<Foldera::GalleryView*>();QVERIFY(gallery);QTRY_VERIFY(!gallery->isLoading());gallery->setFocus();QTRY_VERIFY(gallery->hasFocus());
        auto ids=[](const Foldera::Rows& rows) {QJsonArray out;for(const auto& row:rows) if(!row.value("is_folder").toBool()) out.append(row.value("id"));return out;};const auto original=ids(gallery->allRows());QCOMPARE(original.size(),12);
        auto mime=std::make_unique<QMimeData>();mime->setData("application/x-foldera-assets",QJsonDocument(QJsonArray{original[0],original[2]}).toJson());mime->setData("application/x-foldera-order",QByteArray::number(reinterpret_cast<quintptr>(gallery)));
        const auto target=gallery->visualRect(gallery->model()->index(7,0));const auto point=target.topLeft()+QPoint(15,target.height()/2);QDragEnterEvent enter(point,Qt::CopyAction|Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(gallery->viewport(),&enter);QVERIFY(enter.isAccepted());
        QModelIndex gap;for(int i=0;i<gallery->allRows().size();++i) if(gallery->allRows()[i].value("_reorder_gap").toBool()) gap=gallery->model()->index(i,0);QVERIFY(gap.isValid());
        QDropEvent drop(gallery->visualRect(gap).center(),Qt::CopyAction|Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(gallery->viewport(),&drop);QVERIFY(drop.isAccepted());const auto moved=ids(gallery->allRows());QVERIFY(moved!=original);
        QTest::keyClick(gallery,Qt::Key_Z,Qt::ControlModifier);QTRY_VERIFY(!gallery->isSavingOrder());QTRY_VERIFY(!session.busy());QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(ids(gallery->allRows()),original);QVERIFY(session.undoStack()->canRedo());
        QTest::keyClick(gallery,Qt::Key_Y,Qt::ControlModifier);QTRY_VERIFY(!session.busy());QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(ids(gallery->allRows()),moved);
        main.activateLibrary(other,false);QVERIFY(!session.undoStack()->canUndo());QVERIFY(session.stackFor(root)->canUndo());main.activateLibrary(root,false);main.findChildren<QPushButton*>("breadcrumbSegment").first()->click();QTRY_VERIFY(!gallery->isLoading());
        gallery->setFocus();QTRY_VERIFY(gallery->hasFocus());QTest::keyClick(gallery,Qt::Key_Z,Qt::ControlModifier);QTRY_VERIFY(!session.busy());QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(ids(gallery->allRows()),original);
        QJsonObject manual{{"root_id",root},{"folder",""},{"sort","manual"},{"ascending",true}};QCOMPARE(ids(catalog.assets(manual)),original);
        QTest::keyRelease(gallery,Qt::Key_Control,Qt::NoModifier);QCOMPARE(QApplication::keyboardModifiers(),Qt::NoModifier);
    }
    void galleryDragReordersWithOnePreviewSlotAndCanCancel() {
#ifdef Q_OS_WIN
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/msyh.ttc");QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
#endif
        Foldera::Theme::apply(false);
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QImage image(150,100,QImage::Format_RGB32);image.fill(Qt::cyan);QVERIFY(image.save(temp.filePath("library/seed.png")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QVERIFY(QDir().mkpath(temp.filePath("data/thumbs")));
        for(int i=0;i<16;++i) {image.fill(QColor::fromHsv(i*21,160,190));const auto thumb=QString("tile-%1.png").arg(i);QVERIFY(image.save(temp.filePath("data/thumbs/")+thumb));catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,width,height,thumb) VALUES(?,?,?,?,?,?,?,?,?)",{root,QString("tile-%1.png").arg(i),QString("tile-%1.png").arg(i),"png","image",i,150,100,thumb});}catalog.commit();
        Foldera::GalleryView view(catalog);view.resize(800,700);view.show();QJsonObject filter{{"root_id",root},{"folder",""},{"view","all"},{"sort","manual"}};view.load(filter);QTRY_VERIFY(!view.isLoading());QTest::qWait(250);
        auto ids=[](const Foldera::Rows& rows) {QJsonArray out;for(const auto& row:rows) if(!row.value("_reorder_gap").toBool()) out.append(row.value("id"));return out;};const auto original=ids(view.allRows());QCOMPARE(original.size(),16);const QJsonArray moving{original[0],original[2]};
        auto mime=std::make_unique<QMimeData>();mime->setData("application/x-foldera-assets",QJsonDocument(moving).toJson());mime->setData("application/x-foldera-order",QByteArray::number(reinterpret_cast<quintptr>(&view)));
        for(const auto* sort:{"added","modified"}) {
            auto timed=filter;timed["sort"]=sort;timed["_temporary_time_sort"]=true;view.load(timed);QTRY_VERIFY(!view.isLoading());const auto before=ids(view.allRows());QSignalSpy blocked(&view,&Foldera::GalleryView::dragOrderBlocked),saved(&view,&Foldera::GalleryView::customOrderChanged);
            const auto p=view.visualRect(view.model()->index(7,0)).center();QDragEnterEvent enter(p,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&enter);QVERIFY(enter.isAccepted());
            QDropEvent drop(p,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&drop);QVERIFY(!drop.isAccepted());QCOMPARE(blocked.size(),1);QCOMPARE(saved.size(),0);QCOMPARE(ids(view.allRows()),before);
        }
        view.load(filter);QTRY_VERIFY(!view.isLoading());
        const auto target=view.visualRect(view.model()->index(7,0));const QPoint point=target.topLeft()+QPoint(15,target.height()/2);QDragEnterEvent enter(point,Qt::CopyAction|Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QVERIFY(view.viewport()->acceptDrops());QApplication::sendEvent(view.viewport(),&enter);QVERIFY(enter.isAccepted());
        int gaps=0;QModelIndex gap;for(int i=0;i<view.allRows().size();++i) if(view.allRows()[i].value("_reorder_gap").toBool()) {++gaps;gap=view.model()->index(i,0);}QCOMPARE(gaps,1);QCOMPARE(view.allRows().size(),15);QVERIFY(!ids(view.allRows()).contains(original[0]));QVERIFY(!ids(view.allRows()).contains(original[2]));QTest::qWait(170);
        auto render=[&](const QString& name) {QImage shot(view.size(),QImage::Format_ARGB32_Premultiplied);shot.fill(Qt::transparent);view.render(&shot);QVERIFY(shot.save(QDir(QCoreApplication::applicationDirPath()).filePath(name)));};render("custom-order-preview.png");
        QDragLeaveEvent leave;QApplication::sendEvent(view.viewport(),&leave);QCOMPARE(ids(view.allRows()),original);
        {
            Foldera::DragScrollGuard guard(&view,mime.get(),Qt::CopyAction|Qt::MoveAction);QSignalSpy cancelledSave(&view,&Foldera::GalleryView::customOrderChanged);
            QDragEnterEvent preview(point,Qt::CopyAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&preview);QVERIFY(preview.isAccepted());QVERIFY(ids(view.allRows())!=original);
            QTest::mousePress(view.viewport(),Qt::RightButton,Qt::NoModifier,point);QCOMPARE(ids(view.allRows()),original);
            auto frame=[&] {QImage shot(view.viewport()->size(),QImage::Format_ARGB32_Premultiplied);shot.fill(Qt::transparent);view.viewport()->render(&shot);return shot;};
            const auto returning=frame();QTest::qWait(330);const auto returned=frame();QVERIFY(returning!=returned);QCOMPARE(ids(view.allRows()),original);
            QDropEvent late(point,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&late);QVERIFY(!late.isAccepted());QCOMPARE(cancelledSave.size(),0);
            QTest::mouseRelease(view.viewport(),Qt::RightButton,Qt::NoModifier,point);
        }
        QDragEnterEvent again(point,Qt::CopyAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&again);QVERIFY(again.isAccepted());for(int i=0;i<view.allRows().size();++i) if(view.allRows()[i].value("_reorder_gap").toBool()) gap=view.model()->index(i,0);
        QSignalSpy saved(&view,&Foldera::GalleryView::customOrderChanged),failed(&view,&Foldera::GalleryView::orderSaveFailed);QDropEvent drop(view.visualRect(gap).center(),Qt::CopyAction|Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&drop);QVERIFY(drop.isAccepted());QCOMPARE(saved.size(),1);QCOMPARE(drop.dropAction(),Qt::MoveAction);QCOMPARE(view.allRows().size(),16);
        QJsonArray expected;for(int i=0;i<original.size();++i) {if(i==7) {expected.append(original[0]);expected.append(original[2]);}if(i!=0&&i!=2) expected.append(original[i]);}QCOMPARE(ids(view.allRows()),expected);QCOMPARE(view.selectedRows().size(),2);render("custom-order-deal-start.png");QTest::qWait(350);render("custom-order-deal-middle.png");QTest::qWait(370);render("custom-order-deal-end.png");QCOMPARE(failed.size(),0);
        filter["sort"]="manual";QTRY_COMPARE(ids(catalog.assets(filter)),expected);view.load(filter);QTRY_VERIFY(!view.isLoading());QCOMPARE(ids(view.allRows()),expected);
    }
    void reopeningOwnedLibraryDoesNotStartBackgroundScan() {
        for(int scenario=0;scenario<3;++scenario) {
            QTemporaryDir temp;const auto data=temp.filePath("data"),path=temp.filePath("library");QVERIFY(QDir().mkpath(path));
            if(scenario) {QFile source(path+"/seed.png");QVERIFY(source.open(QIODevice::WriteOnly));source.write("seed");}
            qint64 root=0;{Foldera::Catalog catalog(data);root=catalog.openLibrary(path).value("id").toInteger();QCOMPARE(catalog.managed(root),scenario==0);}
            {QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("active_library",root);settings.setValue("auto_scan",scenario!=1);}
            Foldera::MainWindow main(data);auto& session=main.librarySession();QSignalSpy busy(&session,&Foldera::LibrarySession::busyChanged),completed(&session,&Foldera::LibrarySession::scanCompleted);main.show();QTest::qWait(450);
            if(scenario==2) {QTRY_VERIFY_WITH_TIMEOUT(!completed.isEmpty(),5000);QVERIFY(!busy.isEmpty());}
            else {QCOMPARE(busy.size(),0);QCOMPARE(completed.size(),0);QVERIFY(!session.busy());}
            if(scenario==0) {
                main.activateLibrary(0);main.openLibrary(path);QTest::qWait(350);QCOMPARE(busy.size(),0);QCOMPARE(completed.size(),0);QCOMPARE(session.activeLibrary(),root);
                session.requestScan();QVERIFY(session.busy());QTRY_VERIFY_WITH_TIMEOUT(!completed.isEmpty(),5000);QTRY_VERIFY(!session.busy());
            }
        }
    }
    void screenshotFeedbackFlashesOnlyTheBorderWithoutActivating() {
        const auto restore=qScopeGuard([]{Foldera::Theme::apply(false);});
        QWidget owner;owner.setObjectName("feedbackTestOwner");QVERIFY(!Foldera::Screenshots::showFeedback(nullptr,&owner));
        for(const bool light:{false,true}) {
            Foldera::Theme::apply(light);
            QPointer<QWidget> feedback=Foldera::Screenshots::showFeedback(QGuiApplication::primaryScreen(),&owner);QVERIFY(feedback);
            QVERIFY(feedback->isWindow()&&feedback->isVisible());QVERIFY(!owner.isVisible());
            QCOMPARE(feedback->geometry(),QGuiApplication::primaryScreen()->geometry());
            QVERIFY(feedback->windowFlags().testFlag(Qt::WindowTransparentForInput));QVERIFY(feedback->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));QVERIFY(feedback->testAttribute(Qt::WA_ShowWithoutActivating));
            // Render only this small feedback widget; no desktop pixels are read.
            feedback->resize(320,180);QTest::qWait(Foldera::Theme::metric("screenshot_flash_fade_ms")+10);QVERIFY(feedback);
            const auto frame=renderControl(feedback);const QColor blue(Foldera::Theme::color("screenshot_flash"));
            for(const QPoint edge:{QPoint(160,1),QPoint(1,90),QPoint(318,90),QPoint(160,178)}) {
                const auto pixel=frame.pixelColor(edge);QCOMPARE(pixel.red(),blue.red());QCOMPARE(pixel.green(),blue.green());QCOMPARE(pixel.blue(),blue.blue());QVERIFY(pixel.alpha()>200);
            }
            QCOMPARE(frame.pixelColor(160,90).alpha(),0);QVERIFY(!feedback->mask().contains(QPoint(160,90)));
            const auto output=qEnvironmentVariable("FOLDERA_SCREENSHOT_FEEDBACK_RENDER");if(!output.isEmpty())QVERIFY(frame.save(output+(light?"-light.png":"-dark.png")));
            QTRY_VERIFY_WITH_TIMEOUT(feedback.isNull(),1000);QVERIFY(!owner.isVisible());
        }
    }
    void screenshotAssetsPersistAndStayInTheirSmartFolder_data() {
        QTest::addColumn<bool>("managed");QTest::newRow("owned")<<true;QTest::newRow("mapped")<<false;
    }
    void screenshotAssetsPersistAndStayInTheirSmartFolder() {try {
        QFETCH(bool,managed);QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("library")));
        if(!managed){QFile marker(t.filePath("library/marker.png"));QVERIFY(marker.open(QIODevice::WriteOnly));marker.write("mapped");}
        Foldera::Catalog c(t.filePath("data"));const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();QCOMPARE(c.managed(root),managed);
        QImage image(160,90,QImage::Format_ARGB32);image.fill(QColor(30,80,150));image.setDevicePixelRatio(2);
        QVERIFY_THROWS_EXCEPTION(Foldera::Error,Foldera::Screenshots::save(c,root,QImage()));
        QVERIFY_THROWS_EXCEPTION(Foldera::Error,Foldera::Screenshots::save(c,0,image));QVERIFY(c.assets().isEmpty());
        const auto saved=Foldera::Screenshots::save(c,root,image),second=Foldera::Screenshots::save(c,root,image);QVERIFY(saved.value("id")!=second.value("id"));
        const auto id=saved.value("id");auto row=c.asset(id.toInteger());QCOMPARE(row.value("screenshot").toInt(),1);QVERIFY(!row.value("rel_path").toString().contains('/'));
        QCOMPARE(QImage(c.pathFor(row)).size(),QSize(160,90));QCOMPARE(QImage(c.pathFor(row)).pixelColor(10,10),image.pixelColor(10,10));
        if(managed)QVERIFY(row.value("storage_path").toString().startsWith("images/"));
        QJsonObject filter{{"root_id",root},{"view","screenshots"}};QCOMPARE(c.assets(filter).size(),2);QCOMPARE(c.counts(root).value("screenshots").toInt(),2);
        QDir().mkpath(t.filePath("other"));const auto other=c.openLibrary(t.filePath("other")).value("id").toInteger();QVERIFY(c.assets({{"root_id",other},{"view","screenshots"}}).isEmpty());
        // Regular imports and editable metadata cannot accidentally change this classification.
        Foldera::ClipboardImage regular;regular.image=image;regular.name="ordinary";Foldera::ClipboardImages::importImages(c,{regular},t.filePath("library"),root);
        c.update({id},{{"source","https://example.com"},{"note","edited"}});Foldera::FileOperations files(c);files.renameMany({QJsonArray{id,"renamed.png"}});
        c.createFolder(root,"","Moved");files.moveMany({QJsonArray{id,t.filePath("library/Moved/renamed.png")}});
        QCOMPARE(c.assets(filter).size(),2);c.update({id},{{"hidden",1}});QCOMPARE(c.assets(filter).size(),1);QCOMPARE(c.counts(root).value("screenshots").toInt(),1);
        c.update({id},{{"hidden",0}});QCOMPARE(c.assets(filter).size(),2);
        if(managed) {
            Foldera::Catalog recovered(t.filePath("recovered"));const auto restored=recovered.openLibrary(t.filePath("library")).value("id").toInteger();
            const auto shots=recovered.assets({{"root_id",restored},{"view","screenshots"}});QCOMPARE(shots.size(),2);QCOMPARE(recovered.assets({{"root_id",restored}}).size(),3);
            for(const auto& shot:shots)QVERIFY(QFileInfo::exists(recovered.pathFor(shot)));
        }
    }catch(const std::exception& e){QFAIL(e.what());}}
    void screenshotsSmartFolderNavigatesAndRestoresScope() {try {
        QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("library")));QVERIFY(QDir().mkpath(t.filePath("data")));
        {QSettings settings(t.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("folder_hierarchy",true);}
        qint64 root=0;
        {
            Foldera::MainWindow window(t.filePath("data"));auto& c=window.librarySession().catalog;
            root=c.openLibrary(t.filePath("library")).value("id").toInteger();
            QImage image(160,90,QImage::Format_RGB32);image.fill(Qt::blue);const auto result=Foldera::Screenshots::save(c,root,image);const auto id=result.value("id");
            c.createFolder(root,"","Nested");Foldera::FileOperations(c).moveMany({QJsonArray{id,t.filePath("library/Nested/capture.png")}});
            Foldera::ClipboardImage ordinary;ordinary.image=image;ordinary.name="ordinary";Foldera::ClipboardImages::importImages(c,{ordinary},t.filePath("library"),root);
            window.activateLibrary(root,false);window.resize(1100,800);window.show();
            auto* nav=window.findChild<Foldera::NavigationTree*>();auto* gallery=window.findChild<Foldera::GalleryView*>();QVERIFY(nav&&gallery);
            QTreeWidgetItem* screenshots=nullptr;QTreeWidgetItemIterator it(nav);while(*it){if((*it)->data(0,Qt::UserRole).toJsonObject().value("view")=="screenshots")screenshots=*it;++it;}
            QVERIFY(screenshots);QCOMPARE(screenshots->text(0),Foldera::I18n::text("screenshot.name"));QCOMPARE(screenshots->text(1),QString("1"));
            QVERIFY(window.findChild<QToolButton*>("takeScreenshotButton"));QVERIFY(window.findChild<QAction*>("takeScreenshot"));
            nav->itemClicked(screenshots,0);QCOMPARE(window.currentFilters().value("view").toString(),QString("screenshots"));QVERIFY(!window.currentFilters().value("direct_children").toBool());
            QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(gallery->allRows().size(),1);QCOMPARE(gallery->allRows().first().value("id"),id);
            const auto output=qEnvironmentVariable("FOLDERA_I18N_RENDER_DIR");
            for(const bool light:{false,true}) {Foldera::Theme::apply(light);if(!output.isEmpty())QVERIFY(renderControl(&window).save(output+(light?"/screenshots-light.png":"/screenshots-dark.png")));}
            c.update({id},{{"hidden",1}});window.refresh();QTRY_VERIFY(!gallery->isLoading());QTRY_VERIFY(gallery->allRows().isEmpty());
            QCOMPARE(window.findChild<QLabel*>("emptyTitle")->text(),Foldera::I18n::text("screenshot.empty"));window.close();
        }
        Foldera::MainWindow reopened(t.filePath("data"));QCOMPARE(reopened.librarySession().activeLibrary(),root);QCOMPARE(reopened.currentFilters().value("view").toString(),QString("screenshots"));reopened.close();
        Foldera::Theme::apply(false);
    }catch(const std::exception& e){Foldera::Theme::apply(false);QFAIL(e.what());}}
    void folderCreationUsesContextTarget_data() {
        QTest::addColumn<QString>("context");QTest::addColumn<QString>("parent");
        QTest::newRow("sidebar-blank")<<QString("blank")<<QString();
        QTest::newRow("sidebar-folders-heading")<<QString("heading")<<QString();
        QTest::newRow("sidebar-other-folder")<<QString("folder")<<QString("Other");
        QTest::newRow("gallery-blank")<<QString("gallery")<<QString("Selected/Nested");
    }
    void folderCreationUsesContextTarget() {try {
        QFETCH(QString,context);QFETCH(QString,parent);
        QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("library")));QVERIFY(QDir().mkpath(t.filePath("data")));
        {QSettings settings(t.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);}
        Foldera::MainWindow window(t.filePath("data"));auto& session=window.librarySession();auto& c=session.catalog;
        const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();
        c.createFolder(root,"","Selected");c.createFolder(root,"Selected","Nested");c.createFolder(root,"","Other");
        window.activateLibrary(root,false);window.resize(1050,800);window.show();
        auto* nav=window.findChild<Foldera::NavigationTree*>();auto* gallery=window.findChild<Foldera::GalleryView*>();QVERIFY(nav&&gallery);
        auto itemFor=[&](const QString& key,const QString& value){QTreeWidgetItemIterator it(nav);while(*it){if((*it)->data(0,Qt::UserRole).toJsonObject().value(key)==value)return *it;++it;}return static_cast<QTreeWidgetItem*>(nullptr);};
        auto* selected=itemFor("folder","Selected/Nested");QVERIFY(selected);nav->setCurrentItem(selected);nav->itemClicked(selected,0);
        QTRY_VERIFY(!gallery->isLoading());QCOMPARE(window.currentFilters().value("folder").toString(),QString("Selected/Nested"));
        QPoint point(4,nav->viewport()->height()-4);QVERIFY(!nav->itemAt(point));
        if(context=="heading"||context=="folder") {
            auto* target=context=="heading"?itemFor("key","folders"):itemFor("folder","Other");QVERIFY(target);point=nav->visualItemRect(target).center();
        }
        bool invoked=false;
        QTimer::singleShot(0,&window,[&]{
            auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(!menu)return;
            auto* action=menu->findChild<QAction*>(context=="folder"?"newSubfolder":"newFolder");
            if(action){invoked=true;action->trigger();}menu->close();
        });
        if(context=="gallery")gallery->customContextMenuRequested(QPoint(gallery->viewport()->width()-4,gallery->viewport()->height()-4));
        else nav->customContextMenuRequested(point);
        QVERIFY(invoked);QTRY_VERIFY(!session.hasPendingOperations());
        const auto name=Foldera::I18n::text("ui.84244abc71de");const auto expected=parent.isEmpty()?name:parent+'/'+name;
        const auto paths=c.folderPaths(root);QCOMPARE(paths.size(),4);QVERIFY2(paths.contains(expected),qPrintable(paths.join('\n')));
        QTRY_VERIFY(window.findChild<Foldera::InlineNameEditor*>());QTest::keyClick(window.findChild<Foldera::InlineNameEditor*>(),Qt::Key_Escape);
    }catch(const std::exception& e){QFAIL(e.what());}}
    void newFolderEditorIsReadyBeforeActionReturns() {try {
        QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("library")));QVERIFY(QDir().mkpath(t.filePath("data")));
        {QSettings settings(t.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);}
        Foldera::MainWindow window(t.filePath("data"));auto& session=window.librarySession();auto& c=session.catalog;const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();
        for(int i=0;i<40;++i)c.createFolder(root,"",QString("Folder %1").arg(i,2,10,QChar('0')));
        window.activateLibrary(root,false);window.resize(1050,640);window.show();auto* nav=window.findChild<Foldera::NavigationTree*>();auto* gallery=window.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!gallery->isLoading());nav->doItemsLayout();QVERIFY(nav->verticalScrollBar()->maximum()>0);nav->verticalScrollBar()->setValue(0);window.activateWindow();nav->setFocus();QTRY_VERIFY(nav->hasFocus());
        QSignalSpy busy(&session,&Foldera::LibrarySession::busyChanged);bool immediate=false;QTimer::singleShot(0,&window,[&]{
            auto* menu=window.findChild<QMenu*>("navigationContextMenu");if(!menu)return;auto* action=menu->findChild<QAction*>("newFolder");if(!action){menu->close();return;}
            QElapsedTimer timer;timer.start();action->trigger();auto* editor=window.findChild<Foldera::InlineNameEditor*>();
            immediate=editor&&editor->isVisible()&&nav->viewport()->rect().contains(editor->geometry())&&editor->selectedText()==editor->text();qInfo()<<"new folder editor ready in"<<timer.elapsed()<<"ms";menu->close();
        });nav->customContextMenuRequested(nav->visualItemRect(nav->topLevelItem(0)).center());
        QVERIFY(immediate);QCOMPARE(busy.count(),0);QVERIFY(!session.hasPendingOperations());QPointer<Foldera::InlineNameEditor> editor=window.findChild<Foldera::InlineNameEditor*>();QVERIFY(editor);QTRY_VERIFY(editor&&editor->hasFocus());QVERIFY(nav->verticalScrollBar()->value()>0);
        nav->verticalScrollBar()->setValue(qMax(0,nav->verticalScrollBar()->value()-20));QCOMPARE(editor->y(),nav->visualItemRect(nav->currentItem()).y()+2);
        QTest::keyClick(editor,Qt::Key_Escape);QVERIFY(c.folderPaths(root).contains(Foldera::I18n::text("ui.84244abc71de")));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void localEditsKeepGalleryAndNavigationStable_data() {
        QTest::addColumn<bool>("light");QTest::newRow("dark")<<false;QTest::newRow("light")<<true;
    }
    void localEditsKeepGalleryAndNavigationStable() {try {
        QFETCH(bool,light);QTemporaryDir t;QVERIFY(QDir().mkpath(t.filePath("library")));QVERIFY(QDir().mkpath(t.filePath("data")));
        {QSettings settings(t.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("folder_hierarchy",true);}
        Foldera::MainWindow window(t.filePath("data"));auto& session=window.librarySession();auto& c=session.catalog;
        const auto root=c.openLibrary(t.filePath("library")).value("id").toInteger();c.createFolder(root,"","Existing");
        QImage image(60,40,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(t.filePath("source.png")));Foldera::FileOperations(c).importFiles({t.filePath("source.png")},t.filePath("library"),root);
        window.activateLibrary(root,false);window.resize(1100,800);window.show();Foldera::Theme::apply(light);
        auto* view=window.findChild<Foldera::GalleryView*>();auto* nav=window.findChild<Foldera::NavigationTree*>();QTRY_VERIFY(!view->isLoading()&&view->allRows().size()==2);
        auto itemFor=[&](const QString& folder){QTreeWidgetItemIterator it(nav);while(*it){const auto data=(*it)->data(0,Qt::UserRole).toJsonObject();if(data.value("type")=="folder"&&data.value("folder")==folder)return *it;++it;}return static_cast<QTreeWidgetItem*>(nullptr);};
        auto* existing=itemFor("Existing");QVERIFY(existing);QPersistentModelIndex asset(view->model()->index(1,0));const auto id=view->allRows()[1].value("id");view->setCurrentIndex(asset);
        QSignalSpy resets(view->model(),&QAbstractItemModel::modelReset),layouts(view,&Foldera::GalleryView::layoutReady),refreshes(&session,&Foldera::LibrarySession::refreshed);
        bool invoked=false;QTimer::singleShot(0,&window,[&]{auto* menu=window.findChild<QMenu*>("navigationContextMenu");if(!menu)return;auto* action=menu->findChild<QAction*>("newFolder");if(action){invoked=true;action->trigger();}menu->close();});nav->customContextMenuRequested(QPoint(4,nav->viewport()->height()-4));QVERIFY(invoked);
        QTRY_VERIFY(window.findChild<Foldera::InlineNameEditor*>());QTRY_VERIFY(!session.hasPendingOperations()&&!view->isLoading());
        QCOMPARE(view->allRows().size(),3);QCOMPARE(itemFor("Existing"),existing);QCOMPARE(resets.count(),0);QCOMPARE(refreshes.count(),0);QVERIFY(asset.isValid());QCOMPARE(asset.data(Foldera::AssetRole).toMap().value("id").toLongLong(),id.toInteger());QCOMPARE(view->selectedRows().size(),1);
        const auto updates=layouts.count();auto* editor=window.findChild<Foldera::InlineNameEditor*>();QTest::keyClick(editor,Qt::Key_Escape);QTest::qWait(100);QCOMPARE(layouts.count(),updates);QCOMPARE(resets.count(),0);
        session.editMetadata({id},"rating",4);QCOMPARE(view->allRows()[asset.row()].value("rating").toInt(),4);session.undoStack()->undo();QCOMPARE(view->allRows()[asset.row()].value("rating").toInt(),0);
        session.editMetadata({id},"note","note");session.editMetadata({id},"source","https://example.com");QCOMPARE(view->allRows()[asset.row()].value("note").toString(),QString("note"));QCOMPARE(layouts.count(),updates);QCOMPARE(refreshes.count(),0);QCOMPARE(itemFor("Existing"),existing);
        session.editTags(root,{id},{"tag"},"add");QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(view->allRows()[asset.row()].value("tags").toArray(),QJsonArray{"tag"});QCOMPARE(layouts.count(),updates);
        session.undoStack()->undo();QTRY_VERIFY(!session.hasPendingOperations());QVERIFY(view->allRows()[asset.row()].value("tags").toArray().isEmpty());QCOMPARE(layouts.count(),updates);
        QPushButton* kind=nullptr;for(auto* button:window.findChildren<QPushButton*>("filterChip"))if(button->property("filterKey")=="kind")kind=button;QVERIFY(kind);
        auto chooseKind=[&]{QTimer::singleShot(0,&window,[]{auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(menu){menu->actions()[1]->trigger();menu->close();}});kind->click();};chooseKind();QTRY_VERIFY(!view->isLoading());QCOMPARE(itemFor("Existing"),existing);const auto filteredUpdates=layouts.count();chooseKind();QTest::qWait(50);QCOMPARE(layouts.count(),filteredUpdates);
        session.enqueue([](Foldera::Catalog&,const Foldera::FileTask&){return QJsonObject();},{},"read-only",root,false,false,{},false,false);QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(refreshes.count(),0);QCOMPARE(layouts.count(),filteredUpdates);
        c.createFolder(root,"","Deferred");session.refreshed();window.refresh(false);QVERIFY(itemFor("Deferred"));QTRY_VERIFY(!view->isLoading());
        Foldera::Theme::apply(false);
    }catch(const std::exception& e){Foldera::Theme::apply(false);QFAIL(e.what());}}
    void galleryStaysInGridWithOldPreferencesAndNoViewSwitches() {
        QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(data));
        {QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("list_mode",true);settings.setValue("auto_scan",false);settings.sync();}
        for(bool light:{false,true}){
            Foldera::MainWindow window(data);window.resize(1050,740);window.show();Foldera::Theme::apply(light);auto* gallery=window.findChild<Foldera::GalleryView*>();QVERIFY(gallery);
            QCOMPARE(gallery->viewMode(),QListView::IconMode);QVERIFY(gallery->isWrapping());QCOMPARE(gallery->flow(),QListView::LeftToRight);
            for(auto* action:window.findChildren<QAction*>()){QVERIFY(action->shortcut()!=QKeySequence("Ctrl+1"));QVERIFY(action->shortcut()!=QKeySequence("Ctrl+2"));}
            QPushButton* options=nullptr;for(auto* button:window.findChildren<QPushButton*>("filterChip"))if(button->property("displayOptions").toBool())options=button;QVERIFY(options);bool inspected=false;
            QTimer::singleShot(0,&window,[&]{auto* menu=window.findChild<QMenu*>("displayOptionsMenu");if(!menu)return;inspected=menu->actions().size()==3;for(auto* action:menu->actions())inspected&=action->isCheckable();const auto output=qEnvironmentVariable("FOLDERA_GRID_ONLY_RENDER");if(!output.isEmpty())inspected&=renderControl(menu).save(output+(light?"-light.png":"-dark.png"));menu->close();});options->click();QVERIFY(inspected);
            gallery->setFocus();QTest::keyClick(gallery,Qt::Key_2,Qt::ControlModifier);QTest::keyRelease(gallery,Qt::Key_Control);QCOMPARE(gallery->viewMode(),QListView::IconMode);
            window.findChild<QCheckBox*>("pureMode")->setChecked(true);QCOMPARE(gallery->viewMode(),QListView::IconMode);window.findChild<QCheckBox*>("pureMode")->setChecked(false);
        }Foldera::Theme::apply(false);
    }
    void interfacePreferencesSurviveReopeningAndLibrarySwitches() {
        QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(data));
        {QSettings seed(data+"/settings.ini",QSettings::IniFormat);seed.setValue("card_width",248);seed.setValue("auto_scan",false);}
        qint64 root=0;
        {
            Foldera::MainWindow main(data);main.show();QVERIFY(QDir().mkpath(temp.filePath("library")));
            auto& catalog=main.librarySession().catalog;root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
            catalog.createFolder(root,"","sketches");catalog.commit();main.activateLibrary(root,false);
            QCOMPARE(main.findChild<QSlider*>("thumbnailSize")->value(),248);
            main.toggleInspector();main.findChild<QToolButton*>("toggleFilterBar")->click();
            main.findChild<QCheckBox*>("hierarchy")->setChecked(true);main.findChild<QCheckBox*>("pureMode")->setChecked(true);main.findChild<QCheckBox*>("hideSubfolders")->setChecked(true);
            auto* nav=main.findChild<Foldera::NavigationTree*>();
            QTreeWidgetItemIterator it(nav);QTreeWidgetItem* folder=nullptr;QTreeWidgetItem* tags=nullptr;
            while(*it) {const auto row=(*it)->data(0,Qt::UserRole).toJsonObject();if(row.value("folder")=="sketches") folder=*it;if(row.value("key")=="tags") tags=*it;++it;}
            QVERIFY(folder&&tags);nav->itemClicked(folder,0);
            // Navigation may keep the current tree, but a filter refresh rebuilds it.
            QPushButton* kind=nullptr;for(auto* button:main.findChildren<QPushButton*>("filterChip")) if(button->property("filterKey")=="kind") kind=button;
            QVERIFY(kind);
            QTimer::singleShot(0,&main,[]{auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(menu) {menu->actions()[1]->trigger();menu->close();}});
            kind->click();
            it=QTreeWidgetItemIterator(nav);while(*it) {const auto row=(*it)->data(0,Qt::UserRole).toJsonObject();if(row.value("key")=="tags" || row.value("key")=="folders") (*it)->setExpanded(false);++it;}
            main.findChild<QLineEdit*>("search")->setText(QStringLiteral("参考"));
            main.activateLibrary(0,false);main.activateLibrary(root,false);
            QCOMPARE(main.currentFilters().value("folder").toString(),QString("sketches"));QCOMPARE(main.currentFilters().value("query").toString(),QStringLiteral("参考"));
            QVERIFY(QDir().mkpath(temp.filePath("second")));const auto second=catalog.openLibrary(temp.filePath("second")).value("id").toInteger();main.activateLibrary(second,false);main.activateLibrary(root,false);
            main.close();
        }
        {
            Foldera::MainWindow main(data);main.show();
            QCOMPARE(main.librarySession().activeLibrary(),root);QCOMPARE(main.currentFilters().value("folder").toString(),QString("sketches"));QCOMPARE(main.currentFilters().value("kind").toString(),QString("image"));
            QCOMPARE(main.findChild<QLineEdit*>("search")->text(),QStringLiteral("参考"));
            QVERIFY(main.findChild<Foldera::Inspector*>()->isHidden());QVERIFY(!main.findChild<QToolButton*>("toggleInspector")->isChecked());
            QVERIFY(main.findChild<QScrollArea*>("filterScroll")->isHidden());QVERIFY(!main.findChild<QToolButton*>("toggleFilterBar")->isChecked());QCOMPARE(main.findChild<Foldera::GalleryView*>()->viewMode(),QListView::IconMode);
            QVERIFY(main.findChild<QCheckBox*>("hierarchy")->isChecked());QVERIFY(main.findChild<QCheckBox*>("pureMode")->isChecked());QVERIFY(main.findChild<QCheckBox*>("hideSubfolders")->isChecked());QCOMPARE(main.findChild<QSlider*>("thumbnailSize")->value(),248);
            auto* nav=main.findChild<Foldera::NavigationTree*>();QTreeWidgetItemIterator it(nav);bool found=false;while(*it) {if(QStringList{"tags","folders"}.contains((*it)->data(0,Qt::UserRole).toJsonObject().value("key").toString())) {found=true;QVERIFY(!(*it)->isExpanded());}++it;}QVERIFY(found);
            main.clearFilters();main.toggleInspector();main.findChild<QToolButton*>("toggleFilterBar")->click();main.close();
        }
        {
            Foldera::MainWindow main(data);main.show();QVERIFY(!main.findChild<Foldera::Inspector*>()->isHidden());QVERIFY(main.findChild<QToolButton*>("toggleInspector")->isChecked());QVERIFY(!main.findChild<QScrollArea*>("filterScroll")->isHidden());QVERIFY(!main.findChild<QToolButton*>("gridViewButton"));QCOMPARE(main.findChild<Foldera::GalleryView*>()->viewMode(),QListView::IconMode);QVERIFY(main.currentFilters().value("query").toString().isEmpty());main.close();
        }
    }
    void missingSavedFolderFallsBackToAllAssets() {
        QTemporaryDir temp;const auto data=temp.filePath("data");qint64 root=0;
        {Foldera::Catalog catalog(data);QVERIFY(QDir().mkpath(temp.filePath("library")));root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();}
        {QSettings saved(data+"/settings.ini",QSettings::IniFormat);saved.setValue("auto_scan",false);saved.setValue("active_library",root);saved.setValue(QString("browsing/%1").arg(root),QJsonDocument(QJsonObject{{"filters",QJsonObject{{"view","all"},{"folder","deleted"}}},{"key",QJsonObject{{"type","folder"},{"root_id",root},{"folder","deleted"}}},{"title","deleted"}}).toJson());}
        Foldera::MainWindow main(data);QCOMPARE(main.librarySession().activeLibrary(),root);QVERIFY(main.currentFilters().value("folder").toString().isEmpty());QCOMPARE(main.currentFilters().value("view").toString(),QString("all"));
    }
    void filePickerNewFolderEditorFitsViewport() {
        const auto restoreTheme=qScopeGuard([] {Foldera::Theme::apply(false);});
        for(bool light:{false,true}) for(auto mode:{QFileDialog::List,QFileDialog::Detail}) {
            Foldera::Theme::apply(light);
            QTemporaryDir temp;
            for(int i=0;i<60;++i) QVERIFY(QDir().mkpath(temp.filePath(QString("folder-%1").arg(i,2,10,QChar('0')))));
            QWidget owner;owner.resize(900,600);owner.show();
            Foldera::DialogWindows windows(&owner);
            auto* dialog=new Foldera::FilePickerDialog(&owner,QStringLiteral("Picker"),temp.path());
            dialog->setFileMode(QFileDialog::Directory);dialog->setViewMode(mode);
            windows.present(dialog,{},QSize(760,520));
            auto* view=mode==QFileDialog::List?static_cast<QAbstractItemView*>(dialog->findChild<QListView*>("listView")):dialog->findChild<QTreeView*>("treeView");
            QVERIFY(view);QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),60);
            view->scrollToBottom();
            auto* create=dialog->findChild<QToolButton*>("newFolderButton");QVERIFY(create);
            QTest::mouseClick(create,Qt::LeftButton);
            QTRY_VERIFY(view->viewport()->findChild<QLineEdit*>());
            auto* editor=view->viewport()->findChild<QLineEdit*>();
            QTRY_VERIFY(editor->isVisible());
            QTRY_VERIFY(view->viewport()->rect().contains(QRect(editor->mapTo(view->viewport(),QPoint()),editor->size())));
            QVERIFY(editor->height()>=editor->minimumSizeHint().height());
            QVERIFY(editor->height()>=editor->fontMetrics().height());
            const auto output=qEnvironmentVariable("FOLDERA_PICKER_RENDER");
            if(!output.isEmpty()) QVERIFY(renderControl(dialog).save(output+QString("-%1-%2.png").arg(light?"light":"dark",mode==QFileDialog::List?"list":"detail")));
            editor->selectAll();QTest::keyClicks(editor,"Renamed folder");QTest::keyClick(editor,Qt::Key_Return);
            QTRY_VERIFY(QDir(temp.filePath("Renamed folder")).exists());
            windows.dismiss();QTRY_VERIFY(!windows.currentDialog());
        }
    }
    void welcomeOnlyShowsLogoAndLibraryActions() {
#ifdef Q_OS_WIN
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/msyh.ttc");QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
#endif
        QTemporaryDir temp;Foldera::MainWindow main(temp.filePath("data"));main.resize(1200,800);main.show();QTest::qWait(20);
        auto* welcome=main.findChild<QWidget*>("libraryWelcome");auto* workspace=main.findChild<QWidget*>("libraryWorkspace");auto* create=main.findChild<QPushButton*>("welcomeCreateLibrary");auto* open=main.findChild<QPushButton*>("welcomeOpenLibrary");auto* dialogs=main.findChild<Foldera::DialogWindows*>();QVERIFY(welcome&&workspace&&create&&open&&dialogs);QVERIFY(welcome->isVisible());QVERIFY(!workspace->isVisible());QCOMPARE(welcome->findChildren<QPushButton*>().size(),2);QVERIFY(!welcome->findChild<QLabel*>("welcomeLogo")->pixmap().isNull());
        const auto output=qEnvironmentVariable("FOLDERA_LIBRARY_RENDER");if(!output.isEmpty()) {QImage shot(main.size(),QImage::Format_ARGB32_Premultiplied);shot.fill(Qt::transparent);main.render(&shot);QVERIFY(shot.save(output));}
        QTest::mouseClick(open,Qt::LeftButton);QVERIFY(dialogs->isVisible());QVERIFY(dialogs->currentDialog()->isWindow());QVERIFY(dialogs->currentDialog()->window()!=main.window());dialogs->dismiss();QTRY_VERIFY(!dialogs->currentDialog());
        QTest::mouseClick(create,Qt::LeftButton);auto* dialog=qobject_cast<QFileDialog*>(dialogs->currentDialog());QVERIFY(dialog);const auto path=temp.filePath("My library");QFile existing(temp.filePath("existing.txt"));QVERIFY(existing.open(QIODevice::WriteOnly));existing.close();QVERIFY(QDir().mkpath(temp.filePath("Parent")));dialog->setDirectory(temp.path());QVERIFY(!(dialog->filter()&QDir::Files));auto* filename=dialog->findChild<QLineEdit*>("fileNameEdit");QVERIFY(filename);filename->setText("My library");auto* view=dialog->findChild<QListView*>("listView");QVERIFY(view);QTRY_VERIFY(view->model()->rowCount(view->rootIndex())>=2);for(int row=0;row<view->model()->rowCount(view->rootIndex());++row) QVERIFY(view->model()->index(row,0,view->rootIndex()).data().toString()!="existing.txt");const auto folder=view->model()->index(0,0,view->rootIndex());QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(folder).center());QCOMPARE(filename->text(),QString("My library"));filename->selectAll();QTest::keyClicks(filename,"My library");QVERIFY(QMetaObject::invokeMethod(dialog,"accept",Qt::DirectConnection));QTRY_VERIFY(QDir(path).exists());QTRY_VERIFY(main.librarySession().activeLibrary()>0);QVERIFY(workspace->isVisible());QVERIFY(!welcome->isVisible());QTRY_VERIFY(!dialogs->isVisible());QCOMPARE(main.findChild<QLabel*>("currentLibraryName")->text(),QString("My library"));
        main.activateLibrary(0,false);QVERIFY(welcome->isVisible());QVERIFY(!workspace->isVisible());QTest::mouseClick(open,Qt::LeftButton);dialog=qobject_cast<QFileDialog*>(dialogs->currentDialog());QVERIFY(dialog);dialog->setDirectory(path);QVERIFY(QMetaObject::invokeMethod(dialog,"accept",Qt::DirectConnection));QTRY_VERIFY(main.librarySession().activeLibrary()>0);QVERIFY(workspace->isVisible());
    }
    void libraryMenuOpensAtPointerAndShowsOnlyThreeRecentLibraries() {
        QTemporaryDir temp;Foldera::MainWindow main(temp.filePath("data"));main.resize(1200,800);main.show();QList<qint64> roots;
        for(int i=0;i<4;++i) {const auto path=temp.filePath(QString("Library-%1").arg(i));QVERIFY(QDir().mkpath(path));const auto id=main.librarySession().catalog.openLibrary(path).value("id").toInteger();roots.append(id);main.activateLibrary(id,false);}
        const auto longName=QStringLiteral("画师与设计师的素材收藏库").repeated(6);main.librarySession().catalog.dispatch({{"method","rename_library"},{"root_id",roots[0]},{"name",longName}});main.activateLibrary(roots[0],false);QTest::qWait(40);
        auto* button=main.findChild<QToolButton*>("libraryMenuButton");auto* name=main.findChild<QLabel*>("currentLibraryName");QVERIFY(button&&name);QCOMPARE(name->text(),longName);QVERIFY(name->width()<name->fontMetrics().horizontalAdvance(longName));QVERIFY(name->geometry().right()<button->geometry().left());
        const auto pointer=QCursor::pos();QStringList actions;QList<qint64> recent;QRect popup;bool found=false;QTimer::singleShot(0,&main,[&] {auto* menu=main.findChild<QMenu*>("librarySwitchMenu");if(!menu) return;found=true;popup=menu->geometry();for(auto* action:menu->actions()) if(!action->isSeparator()) {actions.append(action->text());if(action->data().isValid()) recent.append(action->data().toLongLong());}const auto output=qEnvironmentVariable("FOLDERA_LIBRARY_RENDER");if(!output.isEmpty()) {QImage shot(menu->size(),QImage::Format_ARGB32_Premultiplied);shot.fill(Qt::transparent);menu->render(&shot);shot.save(output+"-menu.png");}menu->close();});QTest::mouseClick(button,Qt::LeftButton);QVERIFY(found);QCOMPARE(actions.size(),9);QCOMPARE(actions.last(),Foldera::I18n::text("about.action"));QVERIFY(actions.contains(QStringLiteral("当前库操作")));QCOMPARE(actions[2],QStringLiteral("导入 Eagle 库"));QCOMPARE(actions[0],QStringLiteral("新建库"));QCOMPARE(actions[1],QStringLiteral("选择库"));QCOMPARE(recent,QList<qint64>({roots[0],roots[3],roots[2]}));QCOMPARE(popup.topLeft(),pointer);
        QSettings saved(temp.filePath("data/settings.ini"),QSettings::IniFormat);QCOMPARE(saved.value("recent_libraries").toStringList(),QStringList({QString::number(roots[0]),QString::number(roots[3]),QString::number(roots[2])}));
    }
    void aiDetectionRequiresQuotaConfirmationAndCancelKeepsSelection() {
        QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(data));QVERIFY(QDir().mkpath(temp.filePath("library")));
        QImage seed(32,32,QImage::Format_RGB32);seed.fill(Qt::blue);QVERIFY(seed.save(temp.filePath("library/missing-a.png")));
        {QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("auto_scan",false);Foldera::saveSightengineCredentials(settings,{{"test-user","test-secret"}});}
        Foldera::MainWindow main(data);auto& session=main.librarySession();const auto root=session.catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        for(const auto& name:QStringList{"missing-a.png","missing-b.png"}) session.catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',1)",{root,name,name});session.catalog.commit();main.activateLibrary(root,false);main.show();
        auto* gallery=main.findChild<Foldera::GalleryView*>();QVERIFY(gallery);auto* detect=main.findChild<QAction*>("detectAiImages");QVERIFY(detect);
        detect->trigger();QVERIFY(!main.findChild<QDialog*>("aiDetectionConfirmation"));QTRY_VERIFY(!gallery->isLoading());gallery->selectAll();QCOMPARE(gallery->selectedRows().size(),2);
        QSignalSpy completed(&session,&Foldera::LibrarySession::taskCompleted);detect->trigger();auto* dialog=main.findChild<QDialog*>("aiDetectionConfirmation");QVERIFY(dialog&&dialog->isVisible());QVERIFY(dialog->isModal());QVERIFY(dialog->findChild<QLabel*>("aiDetectionQuotaMessage")->text().contains(QStringLiteral("可检测 1 张，跳过 1 项")));QVERIFY(!session.busy());QCOMPARE(gallery->selectedRows().size(),2);
        auto* close=dialog->findChild<QToolButton*>("window_close");QVERIFY(close);auto* confirm=dialog->findChild<QPushButton*>("confirmAiDetection");auto* cancel=dialog->findChild<QPushButton*>("cancelAiDetection");
        auto pixel=[&](QWidget* button) {QImage image(dialog->size(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);dialog->render(&image);return image.pixelColor(button->mapTo(dialog,QPoint(8,20)));};
        auto hover=[&](QWidget* target) {for(auto* button:QList<QWidget*>{close,confirm,cancel}) hoverControl(button,false);if(target) hoverControl(target,true);QTest::qWait(180);};
        hover(nullptr);const auto closeNormal=pixel(close),confirmNormal=pixel(confirm),cancelNormal=pixel(cancel);
        hover(close);const auto closeHovered=pixel(close);QVERIFY2(closeHovered.red()>closeHovered.green()*2,qPrintable(QString("normal=%1 hover=%2 underMouse=%3 enabled=%4").arg(closeNormal.name(),closeHovered.name()).arg(close->underMouse()).arg(close->isEnabled())));QVERIFY(closeHovered!=closeNormal);
        hover(confirm);QCOMPARE(pixel(close),closeNormal);QVERIFY2(pixel(confirm)!=confirmNormal,qPrintable(QString("normal=%1 hover=%2 underMouse=%3").arg(confirmNormal.name(),pixel(confirm).name()).arg(confirm->underMouse())));
        hover(cancel);QVERIFY(pixel(cancel)!=cancelNormal);QCOMPARE(pixel(confirm),confirmNormal);
        QPointer<QDialog> closed=dialog;dialog->findChild<QPushButton*>("cancelAiDetection")->click();QTRY_VERIFY(closed.isNull());QCOMPARE(gallery->selectedRows().size(),2);QCOMPARE(completed.size(),0);QVERIFY(!session.busy());
        detect->trigger();dialog=main.findChild<QDialog*>("aiDetectionConfirmation");QVERIFY(dialog);closed=dialog;QTest::keyClick(dialog,Qt::Key_Escape);QTRY_VERIFY(closed.isNull());QCOMPARE(gallery->selectedRows().size(),2);QCOMPARE(completed.size(),0);
        detect->trigger();dialog=main.findChild<QDialog*>("aiDetectionConfirmation");QVERIFY(dialog);QVERIFY(QFile::remove(temp.filePath("library/missing-a.png")));dialog->findChild<QPushButton*>("confirmAiDetection")->click();QTRY_COMPARE(completed.size(),1);QCOMPARE(completed[0][2].toJsonObject().value("failed").toInt(),1);
    }
    void operationDialogsStayTopLevelAndKeepChainedWindowsAlive() {
        QWidget owner;owner.resize(1100,780);auto* layout=new QVBoxLayout(&owner);auto* content=new QLabel("workspace");layout->addWidget(content);owner.show();QTest::qWait(10);
        Foldera::DialogWindows dialogs(&owner);const auto original=content->geometry();
        for(bool light:{false,true}) {
            Foldera::Theme::apply(light);
            for(int kind=0;kind<3;++kind) {
                QDialog* popup=nullptr;
                if(kind==0) {auto* form=new Foldera::OperationDialog(&owner);form->setWindowTitle(QStringLiteral("编辑标签"));auto* body=new QVBoxLayout(form);body->addWidget(new QLineEdit);auto* box=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);body->addWidget(box);connect(box,&QDialogButtonBox::accepted,form,&QDialog::accept);connect(box,&QDialogButtonBox::rejected,form,&QDialog::reject);popup=form;}
                else if(kind==1) {auto* picker=new Foldera::FilePickerDialog(&owner,QStringLiteral("选择 Eagle 库"));picker->setOption(QFileDialog::DontUseNativeDialog);picker->setFileMode(QFileDialog::Directory);popup=picker;}
                else {auto* color=new Foldera::ColorPickerDialog(&owner);color->setOption(QColorDialog::DontUseNativeDialog);color->setWindowTitle(QStringLiteral("自定义颜色"));popup=color;}
                int accepted=0;dialogs.present(popup,[&]{++accepted;});QTest::qWait(180);
                QVERIFY(popup->isWindow());QVERIFY(popup->window()!=owner.window());QCOMPARE(popup->windowModality(),Qt::WindowModal);QCOMPARE(content->geometry(),original);QVERIFY(popup->findChild<QWidget*>("dialogWindowHeader"));QVERIFY(popup->findChild<QToolButton*>("window_close"));QVERIFY(popup->height()>400||kind==0);
                const auto image=renderControl(popup);for(const auto& corner:{QPoint(0,0),QPoint(image.width()-1,0),QPoint(0,image.height()-1),QPoint(image.width()-1,image.height()-1)}) QCOMPARE(image.pixelColor(corner).alpha(),0);const auto output=qEnvironmentVariable("FOLDERA_DIALOG_RENDER");if(!output.isEmpty()) QVERIFY(image.save(output+QString("-%1-%2.png").arg(kind).arg(light?"light":"dark")));
                QPointer<QDialog> closed=popup;if(kind==1) popup->findChild<QToolButton*>("window_close")->click();else QTest::keyClick(popup,Qt::Key_Escape);QTRY_VERIFY(closed.isNull());QCOMPARE(accepted,0);QVERIFY(!dialogs.currentDialog());
            }
        }
        int accepted=0;auto* first=new Foldera::OperationDialog(&owner);new QVBoxLayout(first);auto* second=new Foldera::OperationDialog(&owner);new QVBoxLayout(second);QPointer<QDialog> firstGuard=first,secondGuard=second;
        dialogs.present(first,[&]{++accepted;dialogs.present(second);});first->accept();first->accept();QTRY_COMPARE(accepted,1);QCOMPARE(dialogs.currentDialog(),second);QVERIFY(second->isVisible());QTRY_VERIFY(firstGuard.isNull());dialogs.dismiss();QTRY_VERIFY(secondGuard.isNull());Foldera::Theme::apply(false);
    }
    void browserSupportPageUsesSharedControlsAndExplainsInstallLimits() {
        QTemporaryDir temp;Foldera::MainWindow main(temp.filePath("data"));main.resize(1200,850);main.show();
        for(auto* action:main.findChildren<QAction*>()) if(action->text()==QStringLiteral("设置")) {action->trigger();break;}
        auto* panel=main.findChild<QWidget*>("ripoSettingsWindow");QVERIFY(panel&&panel->isWindow());
        panel->findChild<QListWidget*>("settingsCategories")->setCurrentRow(1);
        QVERIFY(!main.findChild<QToolButton*>("browserSupportButton"));
        auto* tabs=panel->findChild<QTabWidget*>("browserSupportTabs");QVERIFY(tabs);QCOMPARE(tabs->count(),4);
        for(bool light:{false,true}) {
            Foldera::Theme::apply(light);
            for(int i=0;i<3;++i) {
                tabs->setCurrentIndex(i);const auto id=QStringList{"chrome","edge","firefox"}[i];
                QVERIFY(!panel->findChild<QPushButton*>(id+"ChooseBrowser"));QVERIFY(!panel->findChild<QPushButton*>(id+"InstallExtension"));QVERIFY(!panel->findChild<QLineEdit*>(id+"BrowserFolder"));
                auto* choose=panel->findChild<QPushButton*>(id+"CheckConnection");QVERIFY(choose&&choose->isEnabled());
                for(const auto& name:QStringList{"CheckConnection","CopyInstallLocation","OpenExtensionFolder"}) {auto* button=panel->findChild<QPushButton*>(id+name);QVERIFY(button);QCOMPARE(button->property("uiRole").toString(),QString("secondary"));}
                hoverControl(choose,true);QTest::qWait(160);QVERIFY(!renderControl(choose).isNull());hoverControl(choose,false);choose->setDown(true);QVERIFY(!renderControl(choose).isNull());choose->setDown(false);choose->setFocus(Qt::TabFocusReason);QVERIFY(choose->hasFocus());choose->setEnabled(false);QVERIFY(!renderControl(choose).isNull());choose->setEnabled(true);
                const auto output=qEnvironmentVariable("FOLDERA_BROWSER_SETUP_RENDER");if(!output.isEmpty()) {QTest::qWait(160);QVERIFY(renderControl(panel).save(output+"-"+id+(light?"-light.png":"-dark.png")));}
            }
        }
        tabs->setCurrentIndex(3);QVERIFY(panel->findChild<QWidget*>("bilibiliAccountPage"));QVERIFY(panel->findChild<QPushButton*>("biliLogin")->isVisible());
        QPointer<QWidget> closed=panel;QTest::keyClick(panel,Qt::Key_Escape);QTRY_VERIFY(closed.isNull());Foldera::Theme::apply(false);
    }
    void settingsCategoriesShareWindowAndSaveAiCredentials() {
        QTemporaryDir temp;Foldera::MainWindow main(temp.filePath("data"));main.resize(1200,850);main.show();
        QAction* preferences=nullptr;for(auto* action:main.findChildren<QAction*>()) if(action->text()==QStringLiteral("设置")) preferences=action;
        QVERIFY(preferences);preferences->trigger();
        auto* window=main.findChild<QWidget*>("ripoSettingsWindow");QVERIFY(window&&window->isWindow());
        auto* categories=window->findChild<QListWidget*>("settingsCategories");auto* pages=window->findChild<QStackedWidget*>("settingsPages");QVERIFY(categories&&pages);QCOMPARE(categories->count(),5);QCOMPARE(pages->count(),5);QVERIFY(!window->findChild<QPushButton*>("finishSettings"));
        QCOMPARE(categories->item(0)->text(),QStringLiteral("常规"));QCOMPARE(categories->item(1)->text(),QStringLiteral("浏览器插件"));QCOMPARE(categories->item(2)->text(),QStringLiteral("AI 生成检测"));
        QVERIFY(!main.findChild<QToolButton*>("detectAiImages"));QVERIFY(!main.findChild<QWidget*>("browserSupportWindow"));
        for(bool light:{false,true}) {
            window->findChild<QComboBox*>("settingsTheme")->setCurrentIndex(light?1:0);
            for(int page=0;page<5;++page) {
                categories->setCurrentRow(page);QCOMPARE(pages->currentIndex(),page);QVERIFY(pages->currentWidget()->isVisible());QVERIFY(!pages->currentWidget()->isWindow());QCOMPARE(pages->currentWidget()->window(),window);
                QTest::qWait(180);const auto output=qEnvironmentVariable("FOLDERA_SETTINGS_RENDER");if(!output.isEmpty()) QVERIFY(renderControl(window).save(output+QString("-%1-%2.png").arg(page).arg(light?"light":"dark")));
                if(page==2){pages->currentWidget()->findChild<QPushButton*>("openAiDetectionHelp")->click();auto* guide=window->findChild<QWidget*>("aiDetectionHelpWindow");QVERIFY(guide&&guide->isWindow()&&guide->isVisible());if(!output.isEmpty())QVERIFY(renderControl(guide).save(output+(light?"-help-light.png":"-help-dark.png")));QTest::keyClick(guide,Qt::Key_Escape);QVERIFY(!guide->isVisible());}
            }
        }
        categories->setCurrentRow(2);auto* config=window->findChild<QWidget*>("aiDetectionConfiguration");QVERIFY(config&&config->isVisible());
        auto* user=config->findChild<QLineEdit*>("sightengineApiUser");auto* secret=config->findChild<QLineEdit*>("sightengineApiSecret");auto* save=config->findChild<QPushButton*>("saveAiConfiguration");QVERIFY(user&&secret&&save);QCOMPARE(secret->echoMode(),QLineEdit::Password);
        user->setText("test-api-user");save->click();QVERIFY(config->findChild<QLabel*>("aiConfigurationError")->isVisible());
        secret->setText("test-api-secret");config->findChild<QPushButton*>("addSightengineAccount")->click();
        auto users=config->findChildren<QLineEdit*>("sightengineApiUser");auto secrets=config->findChildren<QLineEdit*>("sightengineApiSecret");QCOMPARE(users.size(),2);users.last()->setText("second-user");secrets.last()->setText("second-secret");
        save->click();QVERIFY(window->isVisible());QCOMPARE(config->findChild<QLabel*>("aiConfigurationError")->text(),QStringLiteral("已保存"));
        QSettings stored(temp.filePath("data/settings.ini"),QSettings::IniFormat);auto saved=Foldera::sightengineCredentials(stored);QCOMPARE(saved.size(),2);QCOMPARE(saved[0].user,QString("test-api-user"));QCOMPARE(saved[1].secret,QString("second-secret"));
        categories->setCurrentRow(0);categories->setCurrentRow(2);QCOMPARE(user->text(),QString("test-api-user"));
        user->setText("unsaved");QPointer<QWidget> closed=window;QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(closed.isNull());
        preferences->trigger();window=main.findChild<QWidget*>("ripoSettingsWindow");QVERIFY(window);QCOMPARE(window->findChild<QLineEdit*>("sightengineApiUser")->text(),QString("test-api-user"));
        preferences->trigger();QCOMPARE(main.findChildren<QWidget*>("ripoSettingsWindow").size(),1);Foldera::Theme::apply(false);
    }
    void sightengineCredentialMigrationAndFailureRotation() {try {
        QTemporaryDir temp;QSettings settings(temp.filePath("credentials.ini"),QSettings::IniFormat);settings.setValue("ai/sightengine_user","legacy-user");settings.setValue("ai/sightengine_secret",Foldera::protectAiSecret("legacy-secret"));QCOMPARE(Foldera::sightengineCredentials(settings).size(),1);
        const QList<Foldera::SightengineCredentials> accounts{{"A","secret-A"},{"B","secret-B"},{"C","secret-C"}};auto duplicate=accounts;duplicate.append(accounts.first());Foldera::saveSightengineCredentials(settings,duplicate);QCOMPARE(Foldera::sightengineCredentials(settings).size(),3);QVERIFY(!settings.contains("ai/sightengine_user"));QFile config(temp.filePath("credentials.ini"));QVERIFY(config.open(QIODevice::ReadOnly));QVERIFY(!config.readAll().contains("secret-A"));
        bool rejected=false;try {Foldera::saveSightengineCredentials(settings,{{"partial",""}});}catch(const std::exception&) {rejected=true;}QVERIFY(rejected);QCOMPARE(Foldera::sightengineCredentials(settings).size(),3);
        QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QStringList files;for(int i=0;i<3;++i) {QImage image(80,60,QImage::Format_RGB32);image.fill(Qt::cyan);auto path=temp.filePath(QString("image-%1.png").arg(i));QVERIFY(image.save(path));files.append(path);}Foldera::FileOperations(catalog).importFiles(files,temp.filePath("library"),root);QJsonArray ids;for(const auto& row:catalog.assets()) ids.append(row.value("id"));
        QStringList calls;int successful=0;const auto result=Foldera::detectSightengineImages(catalog,ids,duplicate,{},[&](qint64,double){++successful;},[&](const Foldera::SightengineCredentials& account,const QString&,const Foldera::FileTask&) {calls.append(account.user);if(calls.size()%2) throw Foldera::Error("request failed");return .91;});QCOMPARE(result.value("count").toInt(),3);QCOMPARE(successful,3);QCOMPARE(calls,QStringList({"A","B","B","C","C","A"}));for(const auto& id:ids) QCOMPARE(*Foldera::aiProbability(catalog.asset(id.toInteger())),.91);
        calls.clear();const auto failure=Foldera::detectSightengineImages(catalog,{ids[0]},accounts,{}, {},[&](const Foldera::SightengineCredentials& account,const QString&,const Foldera::FileTask&)->double {calls.append(account.user);throw Foldera::Error("failed");});QVERIFY(!failure.value("error").toString().isEmpty());QCOMPARE(failure.value("unprocessed").toInt(),1);QCOMPARE(calls,QStringList({"A","B","C"}));
        bool cancel=false;Foldera::FileTask task;task.cancelled=[&]{return cancel;};calls.clear();const auto cancelled=Foldera::detectSightengineImages(catalog,{ids[0]},accounts,task,{},[&](const Foldera::SightengineCredentials& account,const QString&,const Foldera::FileTask&)->double {calls.append(account.user);cancel=true;throw Foldera::Error("cancelled");});QVERIFY(cancelled.value("cancelled").toBool());QCOMPARE(calls.size(),1);
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void sightengineResponseValidationAndCredentialEncryption() {
        QCOMPARE(Foldera::sightengineProbability(R"({"status":"success","type":{"ai_generated":0.6001}})"),.6001);
        for(const auto& invalid:{QByteArray("not json"),QByteArray(R"({"status":"failure","error":{"message":"secret"}})"),QByteArray(R"({"status":"success","type":{"ai_generated":"0.9"}})"),QByteArray(R"({"status":"success","type":{"ai_generated":1.1}})"),QByteArray(R"({"status":"success"})")}) {
            bool rejected=false;try {Foldera::sightengineProbability(invalid);}catch(const std::exception& error) {rejected=true;QVERIFY(!QString::fromUtf8(error.what()).contains("secret"));}QVERIFY(rejected);
        }
        const auto encrypted=Foldera::protectAiSecret("test-private-api-secret");QVERIFY(!encrypted.contains("test-private-api-secret"));QCOMPARE(Foldera::unprotectAiSecret(encrypted),QString("test-private-api-secret"));QVERIFY(Foldera::unprotectAiSecret("invalid").isEmpty());
    }
    void aiPercentageBadgesDisappearAfterPageSwitch() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QImage image(180,120,QImage::Format_RGB32);image.fill(QColor("#446677"));QVERIFY(image.save(temp.filePath("image.png")));Foldera::FileOperations(catalog).importFiles({temp.filePath("image.png")},temp.filePath("library"),root);const auto id=catalog.assets().first().value("id").toInteger();catalog.execute("UPDATE assets SET ai_score=.99,ai_mtime_ns=mtime_ns,ai_size=size WHERE id=?",{id});catalog.commit();
        Foldera::GalleryView view(catalog);view.resize(600,400);view.show();const QJsonObject page{{"root_id",root}};view.load(page);QTRY_VERIFY(!view.isLoading());QTest::qWait(300);
        auto shot=[&] {QImage result(view.viewport()->size(),QImage::Format_ARGB32_Premultiplied);result.fill(Qt::transparent);view.viewport()->render(&result);return result;};
        const auto before=shot();view.applyAiResult(id,.99);view.clearSelection();const auto detected=shot();QVERIFY(detected!=before);
        // Same-page refresh retains the current detection badge.
        view.load(page);QTRY_VERIFY(!view.isLoading());view.clearSelection();QTest::qWait(300);QCOMPARE(shot(),detected);
        const auto epoch=view.aiResultEpoch();view.load({{"root_id",root},{"favorite",true}});QTRY_VERIFY(!view.isLoading());QVERIFY(view.aiResultEpoch()!=epoch);view.load(page);QTRY_VERIFY(!view.isLoading());view.clearSelection();QTest::qWait(300);QCOMPARE(shot(),before);QVERIFY(Foldera::aiProbability(catalog.asset(id)).has_value());
        view.applyAiResult(id,.99);view.clearSelection();view.hide();view.show();QTest::qWait(200);QCOMPARE(shot(),before);
    }
    void aiThresholdAndResultPersistence() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QVERIFY(QDir().mkpath(temp.filePath("external")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QStringList sources;
        for(int i=0;i<3;++i) {QImage image(90+i*10,70,QImage::Format_RGB32);image.fill(Qt::cyan);const auto path=temp.filePath(QString("external/%1.png").arg(i));QVERIFY(image.save(path));sources.append(path);}Foldera::FileOperations(catalog).importFiles(sources,temp.filePath("library"),root);const auto rows=catalog.assets({{"root_id",root},{"sort","name"},{"ascending",true}});QCOMPARE(rows.size(),3);QJsonArray ids;for(const auto& row:rows) ids.append(row.value("id"));
        const QList<double> scores{.6,.6001,.99};for(int i=0;i<ids.size();++i) catalog.execute("UPDATE assets SET ai_score=?,ai_model=?,ai_mtime_ns=mtime_ns,ai_size=size WHERE id=?",{scores[i],"Sightengine/genai",ids[i]});catalog.commit();QVERIFY(Foldera::aiProbability(catalog.asset(ids[0].toInteger())).has_value());QCOMPARE(*Foldera::aiProbability(catalog.asset(ids[0].toInteger())),.6);
        Foldera::GalleryView view(catalog);view.resize(900,500);view.show();view.load({{"root_id",root}});QTRY_VERIFY(!view.isLoading());view.clearSelection();for(int i=0;i<3;++i) view.applyAiResult(ids[i].toInteger(),scores[i]);QCOMPARE(view.selectedRows().size(),2);for(const auto& row:view.selectedRows()) QVERIFY(*Foldera::aiProbability(row)>.6);
        QImage shot(view.viewport()->size(),QImage::Format_ARGB32_Premultiplied);shot.fill(Qt::transparent);view.viewport()->render(&shot);int red=0;for(int y=0;y<shot.height();++y) for(int x=0;x<shot.width();++x) {const auto pixel=shot.pixelColor(x,y);if(pixel.red()>180&&pixel.green()<140&&pixel.blue()<160) ++red;}QVERIFY(red>40);
        Foldera::Catalog recovered(temp.filePath("recovered"));const auto reopened=recovered.openLibrary(temp.filePath("library")).value("id").toInteger();QCOMPARE(recovered.assets({{"root_id",reopened}}).size(),3);for(const auto& row:recovered.assets()) QVERIFY(Foldera::aiProbability(row).has_value());
        auto modified=catalog.asset(ids[0].toInteger());modified["mtime_ns"]=modified.value("mtime_ns").toInteger()+1;QVERIFY(!Foldera::aiProbability(modified));
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void delMovesDetectedSelectionIntoRecoverableLibraryTrash() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::MainWindow window(temp.filePath("data"));auto& catalog=window.librarySession().catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QImage image(60,40,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(temp.filePath("source.png")));Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);const auto id=catalog.assets().first().value("id").toInteger();const auto file=catalog.pathFor(catalog.asset(id));catalog.execute("UPDATE assets SET ai_score=.9,ai_mtime_ns=mtime_ns,ai_size=size WHERE id=?",{id});catalog.commit();window.activateLibrary(root,false);window.show();auto* gallery=window.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!gallery->isLoading());gallery->applyAiResult(id,.9);gallery->setFocus();QTest::keyClick(gallery,Qt::Key_Delete);QTRY_COMPARE(catalog.asset(id).value("hidden").toInt(),1);QVERIFY(QFileInfo::exists(file));window.librarySession().editMetadata({id},"hidden",0);QCOMPARE(catalog.asset(id).value("hidden").toInt(),0);
    }

    void tagRelationsAreScopedCountedAndUndoOnlyTheirOwnChanges() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("A")));QVERIFY(QDir().mkpath(temp.filePath("B")));Foldera::Catalog catalog(temp.filePath("data"));const auto a=catalog.openLibrary(temp.filePath("A")).value("id").toInteger(),b=catalog.openLibrary(temp.filePath("B")).value("id").toInteger();
        QImage image(24,16,QImage::Format_RGB32);image.fill(Qt::cyan);QVERIFY(image.save(temp.filePath("source.png")));Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("A"),a);const auto first=catalog.assets({{"root_id",a}}).first().value("id").toInteger();
        for(const auto root:{a,b}) for(int i=0;i<2;++i) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,hidden) VALUES(?,?,?,'png',?,1,?)",{root,QString::number(i)+".png",QString::number(i),i?"audio":"image",i?0:1});catalog.commit();
        QJsonArray owned;for(const auto& row:catalog.query("SELECT id FROM assets WHERE root_id=?",{a})) owned.append(row.value("id"));const auto foreign=catalog.query("SELECT id FROM assets WHERE root_id=? ORDER BY id",{b}).first().value("id");
        catalog.changeAssetTags(a,owned,{"A","B"},"add");catalog.changeAssetTags(b,{foreign},{"A"},"add");
        const auto tags=catalog.tags(a);QJsonArray tagIds;for(const auto& tag:tags) tagIds.append(tag.value("id"));const auto before=catalog.tagReferences(a,tagIds);QCOMPARE(before.value("images").toInt(),2);QCOMPARE(before.value("others").toInt(),1);QCOMPARE(before.value("removed").toInt(),1);QCOMPARE(before.value("assets").toInt(),3);QCOMPARE(before.value("links").toInt(),6);
        catalog.changeAssetTags(a,{first},{"B"},"remove");const auto stale=catalog.deleteLibraryTags(a,tagIds,before.value("fingerprint").toString());QVERIFY(stale.contains("referencesChanged"));QCOMPARE(catalog.asset(first).value("tags").toArray(),QJsonArray{"A"});
        const auto approved=catalog.tagReferences(a,tagIds);const auto delta=catalog.deleteLibraryTags(a,tagIds,approved.value("fingerprint").toString());QCOMPARE(delta.value("removed").toArray().size(),5);QVERIFY(catalog.tags(a).isEmpty());QCOMPARE(catalog.asset(foreign.toInteger()).value("tags").toArray(),QJsonArray{"A"});
        catalog.update({first},{{"note","keep this note"},{"rating",5},{"hidden",1}});catalog.changeAssetTags(a,{first},{"new"},"add");catalog.applyTagDelta(a,delta,true);auto restored=catalog.asset(first);QCOMPARE(restored.value("note").toString(),QString("keep this note"));QCOMPARE(restored.value("rating").toInt(),5);QCOMPARE(restored.value("hidden").toInt(),1);QVERIFY(restored.value("tags").toArray().contains("new"));QVERIFY(restored.value("tags").toArray().contains("A"));QVERIFY(!restored.value("tags").toArray().contains("B"));
        catalog.applyTagDelta(a,delta,false);QCOMPARE(catalog.asset(first).value("tags").toArray(),QJsonArray{"new"});QVERIFY(QFileInfo::exists(catalog.pathFor(restored)));QVERIFY(QFileInfo::exists(temp.filePath("source.png")));
        const auto old=catalog.tags(b).first().value("id").toInteger();const auto renamed=catalog.renameLibraryTag(b,old,"renamed");QCOMPARE(catalog.asset(foreign.toInteger()).value("tags").toArray(),QJsonArray{"renamed"});catalog.applyTagDelta(b,renamed,true);QCOMPARE(catalog.asset(foreign.toInteger()).value("tags").toArray(),QJsonArray{"A"});
        Foldera::Catalog recovered(temp.filePath("recovered"));const auto reopened=recovered.openLibrary(temp.filePath("A")).value("id").toInteger();const auto rows=recovered.assets({{"root_id",reopened},{"view","removed"}});QCOMPARE(rows.size(),1);QCOMPARE(rows.first().value("tags").toArray(),QJsonArray{"new"});QCOMPARE(rows.first().value("note").toString(),QString("keep this note"));
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void tagListMultiSelectionDeleteCancelConfirmAndUndo() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        for(int i=1;i<=3;++i) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,hidden) VALUES(?,?,?,'png','image',1,?)",{root,QString::number(i)+".png",QString::number(i),i==3?1:0});catalog.commit();QJsonArray ids;for(const auto& row:catalog.query("SELECT id FROM assets")) ids.append(row.value("id"));catalog.setTags(ids,{"one","two"},"add");window.activateLibrary(root,false);window.show();auto* tree=window.findChild<Foldera::NavigationTree*>();QVERIFY(tree);QTRY_VERIFY(!window.findChild<Foldera::GalleryView*>()->isLoading());
        auto findTag=[&](const QString& name)->QTreeWidgetItem* {QTreeWidgetItemIterator it(tree);while(*it) {const auto row=(*it)->data(0,Qt::UserRole).toJsonObject();if(row.value("type")=="tag"&&row.value("name")==name) return *it;++it;}return nullptr;};
        auto* one=findTag("one");auto* two=findTag("two");QVERIFY(one&&two);tree->scrollToItem(one);QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,tree->visualItemRect(one).center());QVERIFY(tree->hasFocus());QTRY_VERIFY(!window.findChild<Foldera::GalleryView*>()->isLoading());QTest::keyClick(tree,Qt::Key_A,Qt::ControlModifier);QCOMPARE(tree->selectedItems().size(),1);QCOMPARE(window.findChild<Foldera::GalleryView*>()->selectedRows().size(),2);tree->setFocus();two=findTag("two");QVERIFY(two);QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::ControlModifier,tree->visualItemRect(two).center());QCOMPARE(tree->selectedItems().size(),2);
        QTest::keyClick(tree,Qt::Key_Delete);QTRY_VERIFY(static_cast<Foldera::ConfirmationDialog*>(window.findChild<QDialog*>("tagDeleteConfirmation")));auto* dialog=static_cast<Foldera::ConfirmationDialog*>(window.findChild<QDialog*>("tagDeleteConfirmation"));QTRY_VERIFY(dialog->confirmButton()->isEnabled());QVERIFY(dialog->isWindow());QVERIFY(dialog->messageLabel()->text().contains(QStringLiteral("3 张图片")));QVERIFY(dialog->messageLabel()->text().contains(QStringLiteral("1 个在回收站")));QVERIFY(dialog->cancelButton()->isDefault());
        QPointer<QDialog> cancelled=dialog;QTest::keyClick(dialog,Qt::Key_Escape);QTRY_VERIFY(cancelled.isNull());QCOMPARE(catalog.tags(root).size(),2);QCOMPARE(tree->selectedItems().size(),2);
        bool menuMatched=false;QTimer::singleShot(0,&window,[&] {auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(!menu) return;auto* action=menu->findChild<QAction*>("deleteSelectedTags");menuMatched=action&&action->text().contains("2");if(action) action->trigger();menu->close();});one=findTag("one");QVERIFY(one);const auto point=tree->visualItemRect(one).center();QContextMenuEvent context(QContextMenuEvent::Mouse,point,tree->viewport()->mapToGlobal(point));QApplication::sendEvent(tree->viewport(),&context);QVERIFY(menuMatched);
        QTRY_VERIFY(static_cast<Foldera::ConfirmationDialog*>(window.findChild<QDialog*>("tagDeleteConfirmation")));dialog=static_cast<Foldera::ConfirmationDialog*>(window.findChild<QDialog*>("tagDeleteConfirmation"));QTRY_VERIFY(dialog->confirmButton()->isEnabled());QTest::mouseClick(dialog->confirmButton(),Qt::LeftButton);QTRY_VERIFY(!session.isEditingTags());QCOMPARE(catalog.tags(root).size(),0);QCOMPARE(catalog.query("SELECT COUNT(*) n FROM assets").first().value("n").toInt(),3);QCOMPARE(session.undoStack()->count(),1);
        session.undoStack()->undo();QTRY_VERIFY(!session.isEditingTags());QCOMPARE(catalog.tags(root).size(),2);session.undoStack()->redo();QTRY_VERIFY(!session.isEditingTags());QCOMPARE(catalog.tags(root).size(),0);
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void tagDeleteReconfirmsChangedReferencesAndCancelsOnLibrarySwitch() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("A")));QVERIFY(QDir().mkpath(temp.filePath("B")));Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("A")).value("id").toInteger(),other=catalog.openLibrary(temp.filePath("B")).value("id").toInteger();for(int i=1;i<=2;++i) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',1)",{root,QString::number(i),QString::number(i)});catalog.commit();auto rows=catalog.query("SELECT id FROM assets ORDER BY id");catalog.setTags({rows[0].value("id")},{"shared"},"add");window.activateLibrary(root,false);window.show();auto* tree=window.findChild<Foldera::NavigationTree*>();QTRY_VERIFY(!window.findChild<Foldera::GalleryView*>()->isLoading());
        auto choose=[&] {QTreeWidgetItemIterator it(tree);while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value("type")=="tag") {tree->setCurrentItem(*it);tree->setFocus();return;}++it;}};choose();QTest::keyClick(tree,Qt::Key_Delete);QTRY_VERIFY(static_cast<Foldera::ConfirmationDialog*>(window.findChild<QDialog*>("tagDeleteConfirmation")));auto* dialog=static_cast<Foldera::ConfirmationDialog*>(window.findChild<QDialog*>("tagDeleteConfirmation"));QTRY_VERIFY(dialog->confirmButton()->isEnabled());catalog.changeAssetTags(root,{rows[1].value("id")},{"shared"},"add");QPointer<QDialog> first=dialog;QTest::mouseClick(dialog->confirmButton(),Qt::LeftButton);QTRY_VERIFY(first.isNull());QTRY_VERIFY(static_cast<Foldera::ConfirmationDialog*>(window.findChild<QDialog*>("tagDeleteConfirmation")));dialog=static_cast<Foldera::ConfirmationDialog*>(window.findChild<QDialog*>("tagDeleteConfirmation"));QVERIFY(dialog->messageLabel()->text().contains(QStringLiteral("引用情况有变化")));QVERIFY(dialog->messageLabel()->text().contains(QStringLiteral("2 张图片")));QCOMPARE(catalog.tags(root).size(),1);QCOMPARE(session.stackFor(root)->count(),0);
        QPointer<QDialog> switched=dialog;window.activateLibrary(other,false);QTRY_VERIFY(switched.isNull());QVERIFY(catalog.asset(rows[0].value("id").toInteger()).value("tags").toArray().contains("shared"));QCOMPARE(catalog.tags(other).size(),0);
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void inspectorTagEditsAreImmediateQueuedAndRecoverFromWriteFailure() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'test.png','test','png','image',1)",{root});catalog.commit();const auto id=catalog.query("SELECT id FROM assets").first().value("id");catalog.setTags({id},{"one","two","three"},"add");window.activateLibrary(root,false);window.show();auto* gallery=window.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!gallery->isLoading());gallery->setCurrentIndex(gallery->model()->index(0,0));auto* inspector=window.findChild<Foldera::Inspector*>();QVERIFY(inspector);auto chips=inspector->findChild<QWidget*>("inspectorTags")->layout();QCOMPARE(chips->count(),4);
        auto button=[&](const QString& tag)->QToolButton* {for(auto* b:inspector->findChildren<QToolButton*>("inspectorRemoveTag")) if(b->property("tag")==tag&&!b->isHidden()&&b->parentWidget()->isVisible()) return b;return nullptr;};
        catalog.execute("CREATE TRIGGER reject_tag_delete BEFORE DELETE ON asset_tags BEGIN SELECT RAISE(ABORT,'test write failure'); END");catalog.commit();QSignalSpy errors(&session,&Foldera::LibrarySession::error);QVERIFY(button("one"));button("one")->click();QCOMPARE(chips->count(),3);inspector->setRows({catalog.asset(id.toInteger())});QCOMPARE(chips->count(),3);QTRY_VERIFY(!session.isEditingTags());QCOMPARE(chips->count(),4);QCOMPARE(errors.size(),1);QCOMPARE(session.undoStack()->count(),0);catalog.execute("DROP TRIGGER reject_tag_delete");catalog.commit();
        QPointer<QToolButton> retained=button("three");QVERIFY(retained);button("one")->click();button("two")->click();QCOMPARE(chips->count(),2);session.cancel();QTRY_VERIFY(!session.isEditingTags());QCOMPARE(catalog.asset(id.toInteger()).value("tags").toArray(),QJsonArray{"three"});QVERIFY(retained);QCOMPARE(session.undoStack()->count(),2);session.undoStack()->undo();QTRY_VERIFY(!session.isEditingTags());QVERIFY(catalog.asset(id.toInteger()).value("tags").toArray().contains("two"));QCOMPARE(chips->count(),3);
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void queuedTagEditsKeepHistoryOrderAndRejectReusedAssetIds() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::LibrarySession session(temp.filePath("data"));auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,uid) VALUES(?,'test.png','test','png','image',1,'00112233445566778899aabbccddeeff')",{root});catalog.commit();const auto id=catalog.query("SELECT id FROM assets").first().value("id");catalog.setTags({id},{"one"},"add");session.activateLibrary(root,false);
        session.enqueue([](Foldera::Catalog&,const Foldera::FileTask&) {QThread::msleep(80);return QJsonObject();},{},QStringLiteral("测试排队"),root,false);session.editTags(root,{id},{"one"},"remove");QElapsedTimer request;request.start();session.editMetadata({id},"rating",4);QVERIFY(request.elapsed()<100);QTRY_VERIFY(!session.isEditingTags());QCOMPARE(session.undoStack()->count(),2);QCOMPARE(catalog.asset(id.toInteger()).value("rating").toInt(),4);QVERIFY(catalog.asset(id.toInteger()).value("tags").toArray().isEmpty());
        session.undoStack()->undo();QTRY_VERIFY(!session.busy());QCOMPARE(catalog.asset(id.toInteger()).value("rating").toInt(),0);QVERIFY(catalog.asset(id.toInteger()).value("tags").toArray().isEmpty());session.undoStack()->undo();QTRY_VERIFY(!session.isEditingTags());QCOMPARE(catalog.asset(id.toInteger()).value("tags").toArray(),QJsonArray{"one"});
        session.enqueue([](Foldera::Catalog&,const Foldera::FileTask&) {QThread::msleep(100);return QJsonObject();},{},QStringLiteral("测试排队"),root,false);session.editTags(root,{id},{"should not apply"},"add");catalog.execute("DELETE FROM assets WHERE id=?",{id});catalog.execute("INSERT INTO assets(id,root_id,rel_path,name,ext,kind,added,uid) VALUES(?,?,'replacement.png','replacement','png','image',1,'ffeeddccbbaa99887766554433221100')",{id,root});catalog.commit();QTRY_VERIFY(!session.isEditingTags());QVERIFY(catalog.asset(id.toInteger()).value("tags").toArray().isEmpty());
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void tagBulkWritesKeepTheEventLoopResponsive() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::LibrarySession session(temp.filePath("data"));auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QJsonArray ids;for(int i=1;i<=1600;++i) {catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',1)",{root,QString::number(i),QString::number(i)});ids.append(i);}catalog.commit();session.activateLibrary(root,false);int beats=0;QTimer heartbeat;heartbeat.setInterval(1);connect(&heartbeat,&QTimer::timeout,&session,[&]{++beats;});heartbeat.start();QElapsedTimer click;click.start();session.editTags(root,ids,{"alpha","Alpha","beta"},"add");QVERIFY2(click.elapsed()<100,"Tag request blocked the GUI thread");QTRY_VERIFY(!session.isEditingTags());QVERIFY(beats>0);QCOMPARE(catalog.query("SELECT COUNT(*) n FROM asset_tags").first().value("n").toInt(),3200);session.editTags(root,ids,{"beta","gamma"},"replace");QTRY_VERIFY(!session.isEditingTags());QCOMPARE(catalog.query("SELECT COUNT(*) n FROM asset_tags").first().value("n").toInt(),3200);QCOMPARE(catalog.asset(1).value("tags").toArray(),(QJsonArray{"beta","gamma"}));
    }catch(const std::exception& error) {QFAIL(error.what());}}
    void tagRemoveControlHasExplicitHoverAndKeyboardFeedback() {
        QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));Foldera::Inspector inspector(catalog);inspector.resize(340,820);inspector.setRows({QJsonObject{{"id",1},{"name","tag.png"},{"kind","image"},{"tags",QJsonArray{QStringLiteral("测试标签")}}}});inspector.show();
        auto* button=inspector.findChild<QToolButton*>("inspectorRemoveTag");QVERIFY(button);QVERIFY(button->width()>=26);QVERIFY(!button->property("uiHoverHint").toString().isEmpty());
        for(const bool light:{false,true}) {Foldera::Theme::apply(light);QTest::qWait(20);QEvent enter(QEvent::Enter);QApplication::sendEvent(button,&enter);QFocusEvent focus(QEvent::FocusIn,Qt::TabFocusReason);QApplication::sendEvent(button,&focus);QVERIFY(button->property("keyboardFocus").toBool());QTest::mousePress(button,Qt::LeftButton);QVERIFY(button->isDown());QImage shot(inspector.size(),QImage::Format_ARGB32_Premultiplied);shot.fill(Qt::transparent);inspector.render(&shot);const auto directory=qEnvironmentVariable("FOLDERA_TAG_RENDER_DIR");if(!directory.isEmpty()) {QDir().mkpath(directory);QVERIFY(shot.save(QDir(directory).filePath(light?"tag-light.png":"tag-dark.png")));}QTest::mouseRelease(button,Qt::LeftButton,Qt::NoModifier,QPoint(-1,-1));button->setEnabled(false);inspector.render(&shot);button->setEnabled(true);QEvent leave(QEvent::Leave);QApplication::sendEvent(button,&leave);}
        QToolTip::hideText();Foldera::Theme::apply(false);
    }
    void inspectorPaletteCopiesOwnedColorValuesAcrossRefresh() {
        Foldera::Theme::apply(false);QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));Foldera::Inspector inspector(catalog);inspector.resize(340,850);
        QJsonObject row{{"id",1},{"name","image.png"},{"kind","image"},{"palette",QJsonArray{"#e4e4e4","#b7c5d6","#798692"}}};inspector.setRows({row});inspector.show();QTest::qWait(20);
        for(int pass=0;pass<3;++pass) {
            auto* palette=inspector.findChild<QWidget*>("inspectorPalette");const auto buttons=palette->findChildren<QPushButton*>();QCOMPARE(buttons.size(),3);
            for(int i=0;i<buttons.size();++i) {QApplication::clipboard()->clear();QTest::mouseClick(buttons[i],Qt::LeftButton);QCOMPARE(QApplication::clipboard()->text(),row.value("palette").toArray()[i].toString());}
            inspector.setRows({row});QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
    }
    void inspectorTagClickSurvivesSameSelectionRefresh() {
        Foldera::Theme::apply(false);QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));Foldera::Inspector inspector(catalog);inspector.resize(340,850);QJsonObject row{{"id",1},{"name","image.png"},{"kind","image"},{"tags",QJsonArray{"one","two","three"}}};inspector.setRows({row});inspector.show();QTest::qWait(20);QSignalSpy edits(&inspector,&Foldera::Inspector::tagEditRequested);
        QPointer<QToolButton> remove=inspector.findChild<QToolButton*>("inspectorRemoveTag");QVERIFY(remove);const auto tag=remove->property("tag").toString();QTest::mousePress(remove,Qt::LeftButton);row["rating"]=3;inspector.setRows({row});QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(remove);QTest::mouseRelease(remove,Qt::LeftButton);QCOMPARE(edits.size(),1);QCOMPARE(edits.first()[3].toJsonArray(),QJsonArray{tag});QCOMPARE(inspector.findChild<QWidget*>("inspectorTags")->layout()->count(),3);
    }
    void inspectorUsesSharedColumnsAndInlineTagChips() {
#ifdef Q_OS_WIN
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/msyh.ttc");QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf");
#endif
        Foldera::Theme::apply(false);QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));
        QImage image(640,450,QImage::Format_RGB32);image.fill(QColor("#b2b6b7"));const auto reference=qEnvironmentVariable("FOLDERA_INSPECTOR_REFERENCE");if(!reference.isEmpty()) {QImage sample(reference);if(!sample.isNull()) image=sample.copy(16,19,282,198);}
        QVERIFY(image.save(temp.filePath("data/thumbs/inspector.png")));
        QJsonObject row{{"id",7},{"name","Modern Workspace.jpg"},{"ext","jpg"},{"kind","image"},{"thumb","inspector.png"},{"root_path",temp.path()},{"rel_path","workspace.jpg"},{"size",2516582},{"width",2400},{"height",1600},{"added",1710253680},{"mtime_ns",1710253680000000000LL},{"rating",4},{"tags",QJsonArray{QStringLiteral("办公"),QStringLiteral("室内"),QStringLiteral("极简"),QStringLiteral("现代")}},{"palette",QJsonArray{"#e4e4e4","#b7c5d6","#798692","#62666b","#4d5056"}}};
        Foldera::Inspector inspector(catalog);inspector.resize(322,820);inspector.setRows({row});inspector.show();QTest::qWait(30);
        auto* rating=inspector.findChild<QWidget*>("inspectorRating");auto* palette=inspector.findChild<QWidget*>("inspectorPalette");auto* size=inspector.findChild<QLabel*>("inspectorValue_size");QVERIFY(rating&&palette&&size);const auto x=size->mapTo(&inspector,QPoint()).x();QCOMPARE(rating->mapTo(&inspector,QPoint()).x(),x);QCOMPARE(palette->mapTo(&inspector,QPoint()).x(),x);
        for(const auto key:{"dimensions","type","added","modified"}) {auto* value=inspector.findChild<QLabel*>(QString("inspectorValue_")+key);QVERIFY(value);QCOMPARE(value->mapTo(&inspector,QPoint()).x(),x);}
        auto chips=inspector.findChildren<QFrame*>("inspectorTagChip");QCOMPARE(chips.size(),4);auto* add=inspector.findChild<QToolButton*>("inspectorAddTag");QVERIFY(add);auto* tags=inspector.findChild<QWidget*>("inspectorTags");QVERIFY(tags);QVERIFY(add->geometry().right()<tags->width());QVERIFY(add->geometry().bottom()<=tags->height());
        const auto output=qEnvironmentVariable("FOLDERA_INSPECTOR_RENDER");if(!output.isEmpty()) {QImage shot(inspector.size(),QImage::Format_ARGB32_Premultiplied);shot.fill(Qt::transparent);inspector.render(&shot);QVERIFY(shot.save(output));}
        QSignalSpy edits(&inspector,&Foldera::Inspector::editRequested);QTest::mouseClick(inspector.findChild<QToolButton*>("ratingStar5"),Qt::LeftButton);QCOMPARE(edits.last()[1].toString(),QString("rating"));QCOMPARE(edits.last()[2].value<QJsonValue>().toInt(),5);
        QSignalSpy tagEdits(&inspector,&Foldera::Inspector::tagEditRequested);auto* remove=inspector.findChild<QToolButton*>("inspectorRemoveTag");QVERIFY(remove);QTest::mouseClick(remove,Qt::LeftButton);QCOMPARE(tagEdits.last()[2].toString(),QString("remove"));
        QTest::mouseClick(add,Qt::LeftButton);auto* input=inspector.findChild<QLineEdit*>("inspectorTagInput");QVERIFY(input->isVisible());input->setText(QStringLiteral("设计"));QTest::keyClick(input,Qt::Key_Return);QCOMPARE(tagEdits.last()[2].toString(),QString("add"));QVERIFY(!input->isVisible());
        row["id"]=8;row["tags"]=QJsonArray{};inspector.setRows({row});QTest::qWait(20);QVERIFY(inspector.findChildren<QFrame*>("inspectorTagChip").isEmpty());QVERIFY(add->isVisible());QCOMPARE(add->geometry().left(),0);QVERIFY(tags->height()<=30);
    }

    void firstGalleryRightClickAfterPreviewReturnOpensMenu() {
        Foldera::Theme::apply(false);QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QImage image(80,60,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(temp.filePath("library/image.png")));
        Foldera::MainWindow window(temp.filePath("data"));auto& catalog=window.librarySession().catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id");catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'image.png','image.png','png','image',1)",{root});catalog.commit();window.activateLibrary(root.toInteger(),false);window.show();QTRY_VERIFY(!window.findChild<Foldera::GalleryView*>()->isLoading());window.openPreview();auto* pane=window.findChild<Foldera::PreviewPane*>();QVERIFY(pane);auto* canvas=pane->findChild<QGraphicsView*>();QVERIFY(canvas);auto* viewport=canvas->viewport();QTest::mouseClick(viewport,Qt::RightButton);QContextMenuEvent exitEvent(QContextMenuEvent::Mouse,viewport->rect().center(),viewport->mapToGlobal(viewport->rect().center()));QApplication::sendEvent(viewport,&exitEvent);QVERIFY(exitEvent.isAccepted());QTRY_VERIFY(!pane->isVisible());
        auto* gallery=window.findChild<Foldera::GalleryView*>();QVERIFY(gallery);QTRY_VERIFY(!gallery->isLoading());QTRY_VERIFY(gallery->isVisible());QSignalSpy activation(gallery,&QAbstractItemView::doubleClicked);QSignalSpy menuRequests(gallery,&QWidget::customContextMenuRequested);
        for(const auto type:{QEvent::MouseButtonDblClick,QEvent::MouseButtonPress}) {
            const auto point=gallery->visualRect(gallery->model()->index(0,0)).center();QMouseEvent press(type,QPointF(point),QPointF(gallery->viewport()->mapToGlobal(point)),Qt::RightButton,Qt::RightButton,Qt::NoModifier);QApplication::sendEvent(gallery->viewport(),&press);QTest::mouseRelease(gallery->viewport(),Qt::RightButton,Qt::NoModifier,point);QCOMPARE(activation.count(),0);
            bool shown=false;QTimer::singleShot(0,&window,[&] {auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());shown=menu&&menu->isVisible();if(menu) menu->close();});QContextMenuEvent context(QContextMenuEvent::Mouse,point,gallery->viewport()->mapToGlobal(point));QApplication::sendEvent(gallery->viewport(),&context);QVERIFY(shown);
        }
        QCOMPARE(menuRequests.count(),2);
    }

    void previewSideArrowsAppearOnlyNearEdgesAndRespectBounds() {
        Foldera::Theme::apply(false);
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QImage image(40,30,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(temp.filePath("library/image.png")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id");for(int i=0;i<3;++i) {const auto path=QString("%1.png").arg(i);QVERIFY(image.save(temp.filePath("library/"+path)));catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',1)",{root,path,QString::number(i)});}catalog.commit();const auto rows=catalog.assets({{"sort","name"},{"ascending",true}});
        Foldera::PreviewPane pane(catalog,rows,1);pane.resize(900,600);pane.show();auto* canvas=pane.findChild<QGraphicsView*>();QVERIFY(canvas);auto* left=pane.findChild<QToolButton*>("previewSidePrevious");auto* right=pane.findChild<QToolButton*>("previewSideNext");QVERIFY(left&&right);
        auto opacity=[](QToolButton* button) {return static_cast<QGraphicsOpacityEffect*>(button->graphicsEffect())->opacity();};
        auto move=[&](int x) {const QPoint point(x,canvas->viewport()->height()/2);QMouseEvent event(QEvent::MouseMove,QPointF(point),QPointF(canvas->viewport()->mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(canvas->viewport(),&event);};
        QCOMPARE(opacity(left),0.);QCOMPARE(opacity(right),0.);move(10);QCOMPARE(opacity(left),0.);QTRY_COMPARE(opacity(left),1.);QCOMPARE(opacity(right),0.);QVERIFY(!left->testAttribute(Qt::WA_TransparentForMouseEvents));
        QTest::mouseClick(left,Qt::LeftButton);QCOMPARE(pane.currentId(),rows.first().value("id").toInteger());QTRY_COMPARE(opacity(left),0.);QVERIFY(left->testAttribute(Qt::WA_TransparentForMouseEvents));
        move(canvas->viewport()->width()-10);QTRY_COMPARE(opacity(right),1.);QTest::mouseClick(right,Qt::LeftButton);QCOMPARE(pane.currentId(),rows[1].value("id").toInteger());QTest::mouseClick(right,Qt::LeftButton);QCOMPARE(pane.currentId(),rows.last().value("id").toInteger());QTRY_COMPARE(opacity(right),0.);
        move(10);QTRY_COMPARE(opacity(left),1.);move(canvas->viewport()->width()/2);QTRY_COMPARE(opacity(left),0.);QCOMPARE(opacity(right),0.);QVERIFY(left->toolTip().isEmpty());QVERIFY(right->toolTip().isEmpty());
        pane.resize(1100,700);QTest::qWait(20);QVERIFY(left->geometry().center().y()-canvas->viewport()->rect().center().y()<=1);QVERIFY(right->geometry().right()<canvas->viewport()->width());pane.release();
    }

    void imageEditsUseImmutableMasterAndExportCurrentResult() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library/sub")));
        QImage original(7,5,QImage::Format_ARGB32);for(int y=0;y<5;++y) for(int x=0;x<7;++x) original.setPixelColor(x,y,QColor(x*30,y*40,80,(x+y)*20));
        auto bytes=[](const QString& path) {QFile file(path);if(!file.open(QIODevice::ReadOnly)) return QByteArray();return file.readAll();};
        for(const auto ext:{"png","jpg"}) {
            const auto path=temp.filePath(QString("library/sub/source.%1").arg(ext));QVERIFY(original.save(path));const auto initial=bytes(path);
            Foldera::Catalog catalog(temp.filePath(QString("data-%1").arg(ext)));const auto root=catalog.openLibrary(temp.filePath("library")).value("id");
            catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,?,?,1)",{root,QString("sub/source.%1").arg(ext),QString("source.%1").arg(ext),ext,"image"});catalog.commit();
            const auto id=catalog.assets().first().value("id").toInteger();Foldera::FileOperations operations(catalog);const QImage master(path);
            auto result=operations.transformImage(id,0);const auto backup=result.value("backup").toString();QCOMPARE(bytes(backup),initial);const auto rotated=bytes(path);
            QCOMPARE(QImage(path).size(),QSize(5,7));QCOMPARE(catalog.asset(id).value("width").toInt(),5);
            if(QString(ext)=="png") QCOMPARE(QImage(path),master.transformed(QTransform().rotate(90),Qt::FastTransformation));
            operations.transformImage(id,1);if(QString(ext)=="png") {const auto actual=QImage(path),expected=master.transformed(QTransform().rotate(90)).flipped(Qt::Vertical);QCOMPARE(actual.convertToFormat(QImage::Format_RGBA8888),expected.convertToFormat(QImage::Format_RGBA8888));}
            operations.transformImage(id,1);QCOMPARE(bytes(path),rotated);
            operations.transformImage(id,2);operations.transformImage(id,2);QCOMPARE(bytes(path),rotated);
            const auto exported=temp.filePath(QString("export-%1").arg(ext));QVERIFY(QDir().mkpath(exported));operations.exportCopies({catalog.asset(id)},exported);QCOMPARE(bytes(QDir(exported).filePath(catalog.asset(id).value("rel_path").toString())),rotated);
            for(int n=0;n<3;++n) operations.transformImage(id,0);QCOMPARE(bytes(path),initial);QCOMPARE(bytes(backup),initial);
            Foldera::FileTask cancelled;cancelled.cancelled=[]{return true;};bool rejected=false;try {operations.transformImage(id,0,cancelled);}catch(const std::exception&) {rejected=true;}QVERIFY(rejected);QCOMPARE(bytes(path),initial);
            QFile changed(path);QVERIFY(changed.open(QIODevice::Append));changed.write("external");changed.close();rejected=false;try {operations.transformImage(id,0);}catch(const std::exception&) {rejected=true;}QVERIFY(rejected);QCOMPARE(bytes(backup),initial);QCOMPARE(bytes(path),initial+"external");
        }
    }
    void managedImageEditPersistsAcrossCatalogRecovery() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QImage image(16,9,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(temp.filePath("source.png")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.createFolder(root,{},"Art");Foldera::FileOperations files(catalog);files.importFiles({temp.filePath("source.png")},temp.filePath("library/Art"),root);
        const auto row=catalog.assets().first();const auto id=row.value("id").toInteger();const auto result=files.transformImage(id,0);const auto path=catalog.pathFor(catalog.asset(id));QCOMPARE(QImage(path).size(),QSize(9,16));QVERIFY(result.value("backup").toString().startsWith(temp.filePath("library/.originals/")));
        QFile metadata(temp.filePath("library/metadata/"+row.value("uid").toString()+".json"));QVERIFY(metadata.open(QIODevice::ReadOnly));QCOMPARE(QJsonDocument::fromJson(metadata.readAll()).object().value("width").toInt(),9);metadata.close();
        QFile layout(temp.filePath("library/.cache/layout.bin"));QVERIFY(layout.open(QIODevice::ReadOnly));QVERIFY(layout.seek(layout.size()-12));QDataStream binary(&layout);binary.setByteOrder(QDataStream::LittleEndian);qint64 stored;quint16 width,height;binary>>stored>>width>>height;QCOMPARE(stored,id);QCOMPARE(width,quint16(9));QCOMPARE(height,quint16(16));layout.close();
        Foldera::Catalog recovered(temp.filePath("recovered"));recovered.openLibrary(temp.filePath("library"));const auto recoveredId=recovered.assets().first().value("id").toInteger();Foldera::FileOperations recoveredFiles(recovered);recoveredFiles.transformImage(recoveredId,1);recoveredFiles.transformImage(recoveredId,1);for(int i=0;i<3;++i) recoveredFiles.transformImage(recoveredId,0);
        QFile original(temp.filePath("source.png")),current(path);QVERIFY(original.open(QIODevice::ReadOnly));QVERIFY(current.open(QIODevice::ReadOnly));QCOMPARE(current.readAll(),original.readAll());
    }
    void previewBreadcrumbLinksReturnToLogicalFolders() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library/parent/child")));QImage image(12,8,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(temp.filePath("library/parent/child/picture.png")));
        Foldera::MainWindow window(temp.filePath("data"));auto& catalog=window.librarySession().catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id");catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,'picture.png','png','image',1)",{root,"parent/child/picture.png"});catalog.commit();window.activateLibrary(root.toInteger(),false);window.show();QTRY_VERIFY(!window.findChild<Foldera::GalleryView*>()->isLoading());window.openPreview();
        auto* heading=window.findChild<QWidget*>("breadcrumb");QVERIFY(heading);auto current=[&] {auto* label=heading->findChild<QLabel*>("breadcrumbCurrent");return label?label->text():QString();};
        auto segment=[&](const QString& folder)->QPushButton* {for(auto* button:heading->findChildren<QPushButton*>("breadcrumbSegment")) if(button->property("folder").toString()==folder) return button;return nullptr;};
        QCOMPARE(current(),QString("picture.png"));QVERIFY(segment("parent/child"));QVERIFY(!window.findChild<QWidget*>("previewToolbar"));
        const auto scope=window.currentFilters();window.travel(-1);QTRY_VERIFY(!window.findChild<Foldera::GalleryView*>()->isLoading());QCOMPARE(window.currentFilters(),scope);QVERIFY(current()!="picture.png");QVERIFY(!segment("parent/child"));
        window.openPreview();QCOMPARE(current(),QString("picture.png"));QVERIFY(segment("parent"));QTest::mouseClick(segment("parent"),Qt::LeftButton);QCOMPARE(window.currentFilters().value("folder").toString(),QString("parent"));
        QTRY_VERIFY(!window.findChild<Foldera::GalleryView*>()->isLoading());window.openPreview();auto* pane=window.findChild<Foldera::PreviewPane*>();QVERIFY(pane&&pane->isVisible());QTest::keyClick(pane,Qt::Key_Escape);QTRY_VERIFY(!pane->isVisible());QCOMPARE(window.currentFilters().value("folder").toString(),QString("parent"));
        QVERIFY(segment(""));QTest::mouseClick(segment(""),Qt::LeftButton);QCOMPARE(window.currentFilters().value("folder").toString(),QString());
    }

    void previewReturnKeepsSmartFolderScope_data() {
        QTest::addColumn<QString>("scope");
        QTest::newRow("favorites")<<QString("favorites");
        QTest::newRow("screenshots")<<QString("screenshots");
        QTest::newRow("saved-collection")<<QString("collection");
    }
    void previewReturnKeepsSmartFolderScope() {try {
        QFETCH(QString,scope);QTemporaryDir temp;QImage image(60,40,QImage::Format_RGB32);image.fill(Qt::green);
        for(const auto* folder:{"A","B","C"}) {QVERIFY(QDir().mkpath(temp.filePath(QString("library/")+folder)));QVERIFY(image.save(temp.filePath(QString("library/")+folder+"/picture.png")));}
        {QSettings settings(temp.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("folder_hierarchy",false);settings.setValue("sort","name");}
        Foldera::MainWindow window(temp.filePath("data"));auto& catalog=window.librarySession().catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        for(const auto* folder:{"A","B","C"}) {const bool included=QString(folder)!="C";catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,favorite,screenshot,rating,added) VALUES(?,?,?,'png','image',?,?,?,1)",{root,QString(folder)+"/picture.png",QString(folder)+".png",included?1:0,included?1:0,included?4:0});}
        catalog.commit();catalog.saveCollection("Rated",{{"view","all"},{"rating",4},{"sort","name"},{"ascending",true}},root);window.activateLibrary(root,false);window.show();
        auto* tree=window.findChild<Foldera::NavigationTree*>();auto* gallery=window.findChild<Foldera::GalleryView*>();QVERIFY(tree&&gallery);QTRY_VERIFY(!gallery->isLoading());
        QTreeWidgetItem* target=nullptr;QTreeWidgetItemIterator it(tree);while(*it) {const auto data=(*it)->data(0,Qt::UserRole).toJsonObject();if(scope=="collection"?data.value("type")=="collection":data.value("view")==scope) {target=*it;break;}++it;}QVERIFY(target);
        tree->itemClicked(target,0);QTRY_VERIFY(!gallery->isLoading()&&gallery->allRows().size()==2);QTRY_VERIFY(!gallery->allRows().first().value("_basic").toBool());
        const auto filters=window.currentFilters();const auto navigationScope=tree->property("scope");const auto first=gallery->allRows()[0].value("id"),second=gallery->allRows()[1].value("id");
        for(int method=0;method<4;++method) {
            gallery->setCurrentIndex(gallery->model()->index(0,0));window.openPreview();auto* pane=window.findChild<Foldera::PreviewPane*>();QVERIFY(pane&&pane->isVisible());QCOMPARE(pane->currentId(),first.toInteger());
            QTest::keyClick(pane,Qt::Key_Right);QCOMPARE(pane->currentId(),second.toInteger());
            if(method==0) QTest::keyClick(pane,Qt::Key_Escape);
            else if(method==1) {auto* viewport=pane->findChild<QGraphicsView*>()->viewport();QContextMenuEvent event(QContextMenuEvent::Mouse,viewport->rect().center(),viewport->mapToGlobal(viewport->rect().center()));QApplication::sendEvent(viewport,&event);QVERIFY(event.isAccepted());}
            else if(method==2) window.travel(-1);
            else QTest::keyClick(pane,Qt::Key_Space);
            QTRY_VERIFY(gallery->isVisible());QTRY_VERIFY(!window.findChild<Foldera::PreviewPane*>());QCOMPARE(window.currentFilters(),filters);QCOMPARE(tree->property("scope"),navigationScope);QVERIFY(target->isSelected());QCOMPARE(gallery->allRows().size(),2);QCOMPARE(gallery->currentIndex().data(Foldera::AssetRole).toMap().value("id").toLongLong(),second.toInteger());
        }
        const auto destination=QFileInfo(catalog.asset(second.toInteger()).value("rel_path").toString()).path();
        window.openPreview();auto* heading=window.findChild<QWidget*>("breadcrumb");QPushButton* folder=nullptr;for(auto* segment:heading->findChildren<QPushButton*>("breadcrumbSegment")) if(segment->property("folder")==destination) folder=segment;QVERIFY(folder);folder->click();QTRY_VERIFY(!gallery->isLoading());QCOMPARE(window.currentFilters().value("view").toString(),QString("all"));QCOMPARE(window.currentFilters().value("folder").toString(),destination);QVERIFY(!window.currentFilters().contains("rating"));
        QTRY_VERIFY(!window.findChild<Foldera::PreviewPane*>());window.openPreview();auto* pane=window.findChild<Foldera::PreviewPane*>();QVERIFY(pane&&pane->isVisible());QTest::keyClick(pane,Qt::Key_Escape);QTRY_VERIFY(gallery->isVisible());QCOMPARE(window.currentFilters().value("folder").toString(),destination);
    }catch(const std::exception& e) {QFAIL(e.what());}}

    void allHoverHintsAreRemovedWithoutHidingValidationErrors() {
        Foldera::Theme::apply(false);
        class Probe:public QWidget {
        public:int helpEvents=0;
            bool event(QEvent* event) override {if(event->type()==QEvent::ToolTip) {++helpEvents;return true;}return QWidget::event(event);}
        } probe;
        probe.setToolTip("Repeated label");QVERIFY(probe.toolTip().isEmpty());
        QHelpEvent help(QEvent::ToolTip,QPoint(5,5),QPoint(5,5));QApplication::sendEvent(&probe,&help);QCOMPARE(probe.helpEvents,0);
        QToolTip::showText(QPoint(5,5),"Direct tooltip",&probe);QApplication::processEvents();QVERIFY(!QToolTip::isVisible());
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();const auto root=session.catalog.openLibrary(temp.filePath("library")).value("id").toInteger();window.activateLibrary(root,false);window.show();QTest::qWait(50);
        for(auto* widget:window.findChildren<QWidget*>()) QVERIFY2(widget->toolTip().isEmpty(),qPrintable(QString(widget->metaObject()->className())+":"+widget->objectName()));
        auto* model=static_cast<QAbstractItemModel*>(foldera_model_create());QVERIFY(foldera_model_set(model,"[{\"name\":\"image.png\",\"kind\":\"image\"}]"));QVERIFY(!model->data(model->index(0,0),Qt::ToolTipRole).isValid());foldera_model_destroy(model);
        Foldera::InlineNameEditor editor(&probe,"old",[]{return QRect(0,0,160,28);},[](const QString&) {throw std::runtime_error("Name already exists");});QSignalSpy invalid(&editor,&Foldera::InlineNameEditor::invalid);QTest::keyClick(&editor,Qt::Key_Return);QCOMPARE(invalid.size(),1);QCOMPARE(editor.accessibleDescription(),QString("Name already exists"));QVERIFY(editor.toolTip().isEmpty());
    }

    void roundedMenusKeepCornersTransparentAndHoverLocal() {
        Foldera::Theme::apply(false);Foldera::AnimatedMenu menu;
        auto* first=menu.addAction(Foldera::Theme::icon("image"),QStringLiteral("预览"));first->setShortcut(Qt::Key_Space);first->setCheckable(true);
        auto* second=menu.addAction(QStringLiteral("用默认应用打开"));second->setShortcut(Qt::Key_Return);menu.addSeparator();
        auto* disabled=menu.addAction(QStringLiteral("不可用"));disabled->setEnabled(false);
        auto* child=Foldera::addAnimatedSubmenu(menu,QStringLiteral("设置评分"));child->addAction(QStringLiteral("五星"));
        menu.show();QTest::qWait(20);QVERIFY(menu.testAttribute(Qt::WA_TranslucentBackground));QVERIFY(!menu.autoFillBackground());QVERIFY(!menu.graphicsEffect());QVERIFY(dynamic_cast<Foldera::AnimatedMenu*>(child));
        auto render=[](QMenu& target) {QImage shot(target.size()*target.devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);shot.setDevicePixelRatio(target.devicePixelRatioF());shot.fill(Qt::transparent);QPainter painter(&shot);target.render(&painter,QPoint(),QRegion(),QWidget::DrawChildren);return shot;};
        auto pixel=[&](const QImage& image,const QPoint& point) {return image.pixelColor(point*menu.devicePixelRatioF());};
        const auto idle=render(menu);
        for(const auto corner:{QPoint(0,0),QPoint(idle.width()-1,0),QPoint(0,idle.height()-1),QPoint(idle.width()-1,idle.height()-1)}) QCOMPARE(idle.pixelColor(corner).alpha(),0);
        QCOMPARE(pixel(idle,QPoint(menu.width()/2,4)).alpha(),255);
        auto at=[&](QAction* action) {const auto rect=menu.actionGeometry(action);return QPoint(rect.right()-7,rect.center().y());};
        auto move=[&](QAction* action) {const auto point=at(action);QMouseEvent event(QEvent::MouseMove,QPointF(point),QPointF(menu.mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(&menu,&event);};
        move(first);QCOMPARE(pixel(render(menu),at(first)),pixel(idle,at(first)));
        QTest::qWait(65);const auto middle=render(menu);QVERIFY(pixel(middle,at(first))!=pixel(idle,at(first)));
        QTest::qWait(120);const auto full=render(menu);QVERIFY(pixel(full,at(first))!=pixel(middle,at(first)));
        const auto stable=QPoint(menu.width()/2,3);move(second);const auto switched=render(menu);const auto beforeMove=pixel(full,at(first)),afterMove=pixel(switched,at(first));QVERIFY(qAbs(beforeMove.red()-afterMove.red())<=2&&qAbs(beforeMove.green()-afterMove.green())<=2&&qAbs(beforeMove.blue()-afterMove.blue())<=2);QCOMPARE(pixel(switched,at(second)),pixel(idle,at(second)));
        QTest::qWait(65);const auto switching=render(menu);QVERIFY(pixel(switching,at(first))!=pixel(full,at(first)));QVERIFY(pixel(switching,at(second))!=pixel(idle,at(second)));QCOMPARE(pixel(switching,stable),pixel(idle,stable));
        move(first);const auto reverse=render(menu);const auto previous=pixel(switching,at(first)),current=pixel(reverse,at(first));QVERIFY(qAbs(previous.red()-current.red())<8);QVERIFY(qAbs(previous.blue()-current.blue())<8);
        QTest::qWait(180);move(disabled);QTest::qWait(180);QCOMPARE(pixel(render(menu),at(disabled)),pixel(idle,at(disabled)));
        child->show();QTest::qWait(20);const auto submenu=render(*child);QCOMPARE(submenu.pixelColor(0,0).alpha(),0);QCOMPARE(submenu.pixelColor(submenu.width()-1,submenu.height()-1).alpha(),0);child->hide();
        menu.setActiveAction(first);QSignalSpy triggered(first,&QAction::triggered);QTest::keyClick(&menu,Qt::Key_Return);QCOMPARE(triggered.size(),1);QVERIFY(first->isChecked());
    }

    void thumbnailAppearanceFadesAcrossMipUpgrades() { try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        QImage original(800,600,QImage::Format_RGB32);original.fill(QColor("#ee8844"));QVERIFY(original.save(temp.filePath("appearance.png")));
        Foldera::FileOperations files(catalog);QCOMPARE(files.importFiles({temp.filePath("appearance.png")},temp.filePath("library"),root).value("count").toInt(),1);
        const auto row=catalog.assets({{"root_id",root}}).first();const QString name="appearance.webp";QVERIFY(QDir().mkpath(QDir(catalog.dataDirectory).filePath("thumbs")));QVERIFY(original.save(QDir(catalog.dataDirectory).filePath("thumbs/"+name),"WEBP"));catalog.execute("UPDATE assets SET width=800,height=600,thumb=? WHERE id=?",{name,row.value("id")});catalog.commit();
        Foldera::Theme::apply(false);Foldera::GalleryView view(catalog);view.resize(700,600);view.setPureMode(true);view.setCardWidth(600);
        auto center=[&] {QImage shot(view.size()*view.devicePixelRatioF(),QImage::Format_ARGB32);shot.setDevicePixelRatio(view.devicePixelRatioF());view.render(&shot);const auto point=view.viewport()->mapTo(&view,view.visualRect(view.model()->index(0,0)).center())*view.devicePixelRatioF();return shot.pixelColor(point);};
        QColor first;int levels=0;connect(&view,&Foldera::GalleryView::thumbnailReady,&view,[&](const QString&,int,const QSize&) {++levels;if(!first.isValid()) first=center();});
        view.load({{"root_id",root}});view.show();QTRY_VERIFY_WITH_TIMEOUT(first.isValid(),5000);QVERIFY(first.red()<80);
        QTest::qWait(60);const auto middle=center();QVERIFY(middle.red()>first.red());QVERIFY(middle.red()<230);
        QTest::qWait(140);const auto full=center();QVERIFY(full.red()>230);QVERIFY(levels>=3);
        QTest::qWait(70);QCOMPARE(center(),full);
    }catch(const std::exception& e) {QFAIL(e.what());}}

    void thumbnailCrossfadePreservesTransparency() {
        Foldera::Theme::apply(false);auto* gallery=foldera_gallery_create();
        const auto config=QJsonDocument(QJsonObject{{"pure_mode",true},{"colors",Foldera::Theme::colors()},{"rows",QJsonArray{QJsonObject{{"kind","image"},{"width",40},{"height",40}}}}}).toJson(QJsonDocument::Compact);
        QVERIFY(foldera_gallery_configure(gallery,config.constData()));
        QPixmap next(40,40),previous(40,40);next.fill(QColor(255,0,0,128));previous.fill(QColor(0,0,255,128));
        QStyleOptionViewItem base;base.rect=QRect(0,0,120,120);Foldera::ThumbnailStyleOption option(base);option.previous=previous;option.mix=.5;
        QImage frame(120,120,QImage::Format_ARGB32);frame.fill(Qt::transparent);QPainter painter(&frame);foldera_gallery_paint(gallery,&painter,&option,0,&next,nullptr,0);painter.end();
        const QColor card(Foldera::Theme::color("card"));const auto pixel=frame.pixelColor(60,60);
        QVERIFY(qAbs(pixel.red()-(card.red()/2+64))<3);QVERIFY(qAbs(pixel.green()-card.green()/2)<3);QVERIFY(qAbs(pixel.blue()-(card.blue()/2+64))<3);
        // Identical layers must stay in exactly the same place when a fade ends.
        next.fill(Qt::black);{QPainter detail(&next);detail.fillRect(QRect(18,0,4,40),Qt::white);}option.previous=next;
        auto render=[&](qreal mix) {option.mix=mix;QImage result(120,120,QImage::Format_ARGB32);result.fill(Qt::transparent);QPainter p(&result);foldera_gallery_paint(gallery,&p,&option,0,&next,nullptr,0);return result;};
        const auto blended=render(.5),settled=render(1);int difference=0;
        for(int y=0;y<120;++y) for(int x=0;x<120;++x) difference=qMax(difference,qAbs(blended.pixelColor(x,y).red()-settled.pixelColor(x,y).red()));
        if(difference>=3) {blended.save("thumbnail-blended.png");settled.save("thumbnail-settled.png");}
        QVERIFY2(difference<3,qPrintable(QString("Fade endpoint pixel difference: %1").arg(difference)));
        foldera_gallery_destroy(gallery);
    }

    void hoverControlsCrossfadeAndReverse() {
        Foldera::Theme::apply(false);
        QWidget host;host.resize(240,100);QToolButton button(&host);button.setGeometry(30,20,100,50);
        button.setStyleSheet("QToolButton{background:#ff0000;border:0;border-radius:0;}QToolButton:hover{background:#00ff00;}");
        host.show();QTest::qWait(20);QVERIFY(button.graphicsEffect());
        auto frame=[&] {QImage image(host.size()*host.devicePixelRatioF(),QImage::Format_ARGB32);image.setDevicePixelRatio(host.devicePixelRatioF());host.render(&image);return image.pixelColor(QPoint(55,35)*host.devicePixelRatioF());};
        button.setAttribute(Qt::WA_UnderMouse,false);QEvent leave(QEvent::Leave);QApplication::sendEvent(&button,&leave);QTest::qWait(180);const auto idle=frame();QVERIFY(idle.red()>240);
        button.setAttribute(Qt::WA_UnderMouse,true);QEnterEvent enter(QPointF(25,15),QPointF(55,35),QPointF(55,35));QApplication::sendEvent(&button,&enter);button.update();
        QTest::qWait(65);const auto middle=frame();QVERIFY(middle.red()>10&&middle.green()>10);
        QTest::qWait(110);const auto full=frame();QVERIFY(full.green()>240&&full.red()<10);
        button.setAttribute(Qt::WA_UnderMouse,false);QApplication::sendEvent(&button,&leave);button.update();QTest::qWait(65);const auto fading=frame();QVERIFY(fading.red()>10&&fading.green()>10);
        button.setAttribute(Qt::WA_UnderMouse,true);QApplication::sendEvent(&button,&enter);button.update();const auto reversed=frame();QVERIFY(qAbs(reversed.green()-fading.green())<35);
        QTest::qWait(180);QVERIFY(frame().green()>240);
    }

    void galleryFavoriteFeedbackAndClickBoundaries_data() {
        QTest::addColumn<bool>("pure");QTest::addColumn<bool>("light");
        for(const bool light:{false,true}) {const auto theme=light?"light":"dark";QTest::newRow(qPrintable(QString(theme)+"-grid"))<<false<<light;QTest::newRow(qPrintable(QString(theme)+"-pure"))<<true<<light;}
    }
    void galleryFavoriteFeedbackAndClickBoundaries() {try {
        QFETCH(bool,pure);QFETCH(bool,light);Foldera::Theme::apply(light);QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        QImage image(180,120,QImage::Format_RGB32);image.fill(Qt::darkGreen);QVERIFY(image.save(temp.filePath("source.png")));Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);
        Foldera::GalleryView view(catalog);view.resize(680,340);view.setPureMode(pure);QSignalSpy ready(&view,&Foldera::GalleryView::thumbnailReady);view.show();view.load({{"root_id",root}});QTRY_VERIFY(!view.isLoading()&&view.allRows().size()==1&&!view.allRows().first().value("_basic").toBool());
        QTRY_VERIFY(!ready.isEmpty()&&ready.last().at(1).toInt()==180);QTest::qWait(200);
        const auto index=view.model()->index(0,0);view.setCurrentIndex(index);view.setFocus(Qt::TabFocusReason);const auto card=view.visualRect(index),badge=Foldera::Theme::galleryFavoriteRect(card,pure);const auto id=view.allRows().first().value("id");
        auto move=[&](const QPoint& at,Qt::MouseButtons buttons=Qt::NoButton) {QMouseEvent event(QEvent::MouseMove,at,view.viewport()->mapToGlobal(at),Qt::NoButton,buttons,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&event);};
        QSignalSpy clicked(&view,&Foldera::GalleryView::favoriteClicked),opened(&view,&QListView::doubleClicked);move(card.center());QTest::qWait(180);const auto normal=renderControl(view.viewport());move(badge.center());QTest::qWait(180);const auto hovered=renderControl(view.viewport());
        QCOMPARE(view.viewport()->cursor().shape(),Qt::PointingHandCursor);QCOMPARE(view.viewport()->property("uiHoverHint").toString(),QStringLiteral("收藏"));QVERIFY(normal.copy(badge)!=hovered.copy(badge));
        QTest::mousePress(view.viewport(),Qt::LeftButton,Qt::NoModifier,badge.center());const auto pressed=renderControl(view.viewport());QVERIFY(pressed.copy(badge)!=hovered.copy(badge));QCOMPARE(clicked.size(),0);move(card.center(),Qt::LeftButton);QTest::mouseRelease(view.viewport(),Qt::LeftButton,Qt::NoModifier,card.center());QCOMPARE(clicked.size(),0);QTest::qWait(180);QCOMPARE(renderControl(view.viewport()).copy(badge),normal.copy(badge));
        QTest::mouseRelease(view.viewport(),Qt::LeftButton,Qt::NoModifier,badge.center());QCOMPARE(clicked.size(),0);QTest::mouseClick(view.viewport(),Qt::LeftButton,Qt::NoModifier,badge.center());QCOMPARE(clicked.size(),1);QCOMPARE(clicked.first().first().toLongLong(),id.toInteger());QCOMPARE(view.selectionModel()->selectedIndexes(),QModelIndexList{index});
        QTest::mouseDClick(view.viewport(),Qt::LeftButton,Qt::NoModifier,badge.center());QTest::mouseRelease(view.viewport(),Qt::LeftButton,Qt::NoModifier,badge.center());QCOMPARE(clicked.size(),2);QCOMPARE(opened.size(),0);
        const auto uid=view.allRows().first().value("uid");view.applyFavorites(root,{QJsonObject{{"id",id},{"uid",uid},{"favorite",1},{"pending",true}}});QCOMPARE(view.viewport()->property("uiHoverHint").toString(),QStringLiteral("取消收藏"));QTest::qWait(180);const auto filled=renderControl(view.viewport());const auto pink=QColor(Foldera::Theme::color("favorite"));int pinkPixels=0;for(int y=badge.top();y<=badge.bottom();++y) for(int x=badge.left();x<=badge.right();++x) if(filled.pixelColor(x,y)==pink) ++pinkPixels;QVERIFY(pinkPixels>30);
        view.setEnabled(false);const auto disabled=renderControl(view.viewport());QVERIFY(disabled.copy(badge)!=filled.copy(badge));QTest::mouseClick(view.viewport(),Qt::LeftButton,Qt::NoModifier,badge.center());QCOMPARE(clicked.size(),2);view.setEnabled(true);move(badge.center());QTest::qWait(180);QTest::mousePress(view.viewport(),Qt::LeftButton,Qt::NoModifier,badge.center());const auto filledPress=renderControl(view.viewport());QTest::mouseRelease(view.viewport(),Qt::LeftButton,Qt::NoModifier,card.center());
        const auto output=qEnvironmentVariable("FOLDERA_FAVORITE_RENDER_DIR");if(!output.isEmpty()) {QDir().mkpath(output);const auto prefix=QDir(output).filePath(QString(light?"light":"dark")+(pure?"-pure":"-grid"));QVERIFY(normal.save(prefix+"-normal.png"));QVERIFY(hovered.save(prefix+"-hover.png"));QVERIFY(pressed.save(prefix+"-pressed.png"));QVERIFY(filledPress.save(prefix+"-favorite-pressed.png"));QVERIFY(disabled.save(prefix+"-disabled.png"));}
        QEvent leave(QEvent::Leave);QApplication::sendEvent(view.viewport(),&leave);QVERIFY(view.viewport()->property("uiHoverHint").toString().isEmpty());Foldera::Theme::apply(false);
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void favoriteClicksAreImmediateAndRecoverFromWriteFailure() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QImage image(180,120,QImage::Format_RGB32);image.fill(Qt::darkGreen);QVERIFY(image.save(temp.filePath("source.png")));Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);const auto id=catalog.assets({{"root_id",root}}).first().value("id");
        window.activateLibrary(root,false);window.show();auto* view=window.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!view->isLoading()&&view->allRows().size()==1&&!view->allRows().first().value("_basic").toBool());QTest::qWait(100);QSignalSpy resets(view->model(),&QAbstractItemModel::modelReset),errors(&session,&Foldera::LibrarySession::error);view->setCurrentIndex(view->model()->index(0,0));
        session.enqueue([](Foldera::Catalog&,const Foldera::FileTask&) {QThread::msleep(250);return QJsonObject();},{},QStringLiteral("测试排队"),root,false);QElapsedTimer click;click.start();const auto at=Foldera::Theme::galleryFavoriteRect(view->visualRect(view->model()->index(0,0)),false).center();
        for(const int expected:{1,0,1}) {QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,at);QCOMPARE(view->allRows().first().value("favorite").toInt(),expected);}QVERIFY2(click.elapsed()<100,"Favorite clicks blocked on background saves");QCOMPARE(catalog.asset(id.toInteger()).value("favorite").toInt(),0);
        bool eventLoopResponsive=false;QTimer::singleShot(0,&window,[&] {eventLoopResponsive=true;});window.refresh(false);QTRY_VERIFY(!view->isLoading());QCOMPARE(view->allRows().first().value("favorite").toInt(),1);QVERIFY(session.isEditingFavorites());QVERIFY(eventLoopResponsive);session.cancel();QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.asset(id.toInteger()).value("favorite").toInt(),1);QCOMPARE(session.undoStack()->count(),3);QCOMPARE(resets.size(),0);QCOMPARE(errors.size(),0);
        catalog.update({id},{{"note","keep note"},{"rating",4}});catalog.setTags({id},{"keep tag"},"add");session.undoStack()->undo();QCOMPARE(view->allRows().first().value("favorite").toInt(),0);QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.asset(id.toInteger()).value("favorite").toInt(),0);QCOMPARE(catalog.asset(id.toInteger()).value("note").toString(),QString("keep note"));QCOMPARE(catalog.asset(id.toInteger()).value("tags").toArray(),QJsonArray{"keep tag"});session.undoStack()->redo();QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(view->allRows().first().value("favorite").toInt(),1);
        catalog.execute("CREATE TRIGGER reject_favorite BEFORE UPDATE OF favorite ON assets BEGIN SELECT RAISE(ABORT,'test favorite failure'); END");catalog.commit();const int history=session.undoStack()->index();session.toggleFavorites({id});QCOMPARE(view->allRows().first().value("favorite").toInt(),0);QAction* undo=nullptr;for(auto* action:window.findChildren<QAction*>()) if(action->text()==QStringLiteral("撤销")) undo=action;QVERIFY(undo);view->setFocus();undo->trigger();QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(view->allRows().first().value("favorite").toInt(),1);QCOMPARE(catalog.asset(id.toInteger()).value("favorite").toInt(),1);QCOMPARE(errors.size(),1);QCOMPARE(session.undoStack()->index(),history);QCOMPARE(resets.size(),0);catalog.execute("DROP TRIGGER reject_favorite");catalog.commit();
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void favoriteImmediateUndoLibraryIsolationAndFavoritesView() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("A")));QVERIFY(QDir().mkpath(temp.filePath("B")));Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("A")).value("id").toInteger(),other=catalog.openLibrary(temp.filePath("B")).value("id").toInteger();QImage image(180,120,QImage::Format_RGB32);image.fill(Qt::darkGreen);QVERIFY(image.save(temp.filePath("source.png")));Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("A"),root);const auto id=catalog.assets({{"root_id",root}}).first().value("id");window.activateLibrary(root,false);window.show();auto* view=window.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!view->isLoading()&&!view->allRows().isEmpty());view->setFocus();QAction *undo=nullptr,*redo=nullptr;for(auto* action:window.findChildren<QAction*>()) {if(action->text()==QStringLiteral("撤销")) undo=action;if(action->text()==QStringLiteral("重做")) redo=action;}QVERIFY(undo&&redo);
        session.enqueue([](Foldera::Catalog&,const Foldera::FileTask&) {QThread::msleep(100);return QJsonObject();},{},QStringLiteral("测试排队"),root,false);session.toggleFavorites({id});undo->trigger();window.activateLibrary(other,false);QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.asset(id.toInteger()).value("favorite").toInt(),0);QCOMPARE(session.stackFor(root)->index(),0);QVERIFY(session.stackFor(root)->canRedo());QCOMPARE(session.undoStack()->count(),0);QTRY_VERIFY(!view->isLoading());QVERIFY(view->allRows().isEmpty());
        window.activateLibrary(root,false);QTRY_VERIFY(!view->isLoading()&&!view->allRows().isEmpty());view->setFocus();redo->trigger();undo->trigger();QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.asset(id.toInteger()).value("favorite").toInt(),0);redo->trigger();QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.asset(id.toInteger()).value("favorite").toInt(),1);
        auto* tree=window.findChild<Foldera::NavigationTree*>();QTreeWidgetItem* favorites=nullptr;QTreeWidgetItemIterator it(tree);while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value("view")=="favorites") favorites=*it;++it;}QVERIFY(favorites);tree->itemClicked(favorites,0);QTRY_VERIFY(!view->isLoading()&&view->allRows().size()==1);QTest::qWait(100);
        catalog.execute("CREATE TRIGGER reject_favorite BEFORE UPDATE OF favorite ON assets BEGIN SELECT RAISE(ABORT,'test favorite failure'); END");catalog.commit();session.toggleFavorites({id});QVERIFY(view->allRows().isEmpty());QVERIFY(view->hasRemovalAnimation());QTRY_VERIFY(!session.hasPendingOperations());QTRY_VERIFY(!view->isLoading()&&view->allRows().size()==1&&!view->allRows().first().value("_basic").toBool());QCOMPARE(view->allRows().first().value("favorite").toInt(),1);catalog.execute("DROP TRIGGER reject_favorite");catalog.commit();session.toggleFavorites({id});QVERIFY(view->allRows().isEmpty());QTRY_VERIFY(!session.hasPendingOperations());QTRY_VERIFY(!view->isLoading());QVERIFY(view->allRows().isEmpty());
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void unfavoritingLastItemKeepsOtherPagesLoadable_data() {
        QTest::addColumn<bool>("switchImmediately");
        QTest::newRow("after-save")<<false;QTest::newRow("during-save")<<true;
    }
    void unfavoritingLastItemKeepsOtherPagesLoadable() {try {
        QFETCH(bool,switchImmediately);QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));{QSettings settings(temp.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("sort","manual");settings.setValue("pure_mode",true);}
        Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.createFolder(root,"","A");catalog.createFolder(root,"","B");QImage image(180,120,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(temp.filePath("source.png")));Foldera::FileOperations files(catalog);files.importFiles({temp.filePath("source.png")},temp.filePath("library/A"),root);files.importFiles({temp.filePath("source.png")},temp.filePath("library/B"),root);const auto id=catalog.assets({{"root_id",root},{"folder","A"}}).first().value("id");catalog.update({id},{{"favorite",1}});window.activateLibrary(root,false);window.show();auto* view=window.findChild<Foldera::GalleryView*>();auto* tree=window.findChild<Foldera::NavigationTree*>();
        auto navigate=[&](const QString& key,const QString& value) {QTreeWidgetItemIterator it(tree);while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value(key)==value) {tree->itemClicked(*it,0);return true;}++it;}return false;};
        for(int attempt=0;attempt<3;++attempt) {
            if(attempt) {session.toggleFavorites({id});QTRY_VERIFY(!session.hasPendingOperations());}
            QVERIFY(navigate("view","favorites"));QTRY_VERIFY(!view->isLoading()&&view->allRows().size()==1&&!view->allRows().first().value("_basic").toBool());
            session.enqueue([](Foldera::Catalog&,const Foldera::FileTask&) {QThread::msleep(100);return QJsonObject();},{},QStringLiteral("测试排队"),root,false);const auto badge=Foldera::Theme::galleryFavoriteRect(view->visualRect(view->model()->index(0,0)),true);QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,badge.center());QVERIFY(view->allRows().isEmpty());
            if(!switchImmediately) {QTRY_VERIFY(!session.hasPendingOperations());QTRY_VERIFY(!view->isLoading());QTest::qWait(200);}
            QVERIFY(navigate("folder","A"));QVERIFY(navigate("folder","B"));QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading()&&view->allRows().size()==1,5000);QTRY_VERIFY(!view->allRows().first().value("_basic").toBool());QCOMPARE(view->allRows().first().value("rel_path").toString(),QString("B/source.png"));QVERIFY(view->isVisible());
            QVERIFY(navigate("view","all"));QTRY_VERIFY(!view->isLoading()&&!view->allRows().isEmpty());int images=0;for(const auto& row:view->allRows()) if(!row.value("is_folder").toBool()) ++images;QVERIFY(images==2||window.currentFilters().value("direct_children").toBool());QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.counts(root).value("total").toInt(),2);
        }
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void galleryReadsContinueWhileMetadataIsBeingSaved() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,width,height) VALUES(?,'image.png','image','png','image',1,180,120)",{root});catalog.commit();const QJsonObject filters{{"root_id",root},{"_basic",true}};QCOMPARE(catalog.displayRows(filters,Foldera::Theme::color("muted")).size(),1);
        Foldera::GalleryView view(catalog);view.resize(680,340);view.show();bool released=false;QTimer release;release.setSingleShot(true);connect(&release,&QTimer::timeout,&view,[&] {released=true;catalog.rollback();});catalog.execute("UPDATE assets SET note='saving metadata' WHERE root_id=?",{root});release.start(800);view.load(filters);QTRY_VERIFY_WITH_TIMEOUT(!view.isLoading()&&view.allRows().size()==1&&!view.allRows().first().value("_basic").toBool(),2500);release.stop();catalog.rollback();QVERIFY2(!released,"Reading the gallery waited for a metadata writer because the reader attempted database initialization");
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void favoriteEditsDoNotStrandLoadingMetadata() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::LibrarySession session(temp.filePath("data"));auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QImage image(180,120,QImage::Format_RGB32);image.fill(Qt::darkGreen);QVERIFY(image.save(temp.filePath("source.png")));Foldera::FileOperations(catalog).importFiles({temp.filePath("source.png")},temp.filePath("library"),root);const auto id=catalog.assets({{"root_id",root}}).first().value("id");catalog.update({id},{{"note","loaded metadata"}});session.activateLibrary(root,false);
        Foldera::GalleryView view(catalog);view.resize(680,340);view.show();connect(&session,&Foldera::LibrarySession::favoritesChanged,&view,&Foldera::GalleryView::applyFavorites);bool wasBasic=false;connect(&view,&Foldera::GalleryView::layoutReady,&view,[&] {wasBasic=view.allRows().first().value("_basic").toBool();renderControl(view.viewport());session.toggleFavorites({id});},Qt::SingleShotConnection);view.load({{"root_id",root}});QTRY_VERIFY(!view.isLoading()&&!view.allRows().isEmpty()&&!view.allRows().first().value("_basic").toBool());QVERIFY(wasBasic);QCOMPARE(view.allRows().first().value("note").toString(),QString("loaded metadata"));QTRY_VERIFY(!session.hasPendingOperations());QTRY_COMPARE(view.allRows().first().value("favorite").toInt(),1);
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void favoriteWritesRejectReusedIdsAndAcceptBooleanValues() {try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::LibrarySession session(temp.filePath("data"));auto& catalog=session.catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,uid) VALUES(?,'first.png','first','png','image',1,'00112233445566778899aabbccddeeff')",{root});catalog.commit();const auto id=catalog.query("SELECT id FROM assets").first().value("id");session.activateLibrary(root,false);session.editMetadata({id},"favorite",true);QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.asset(id.toInteger()).value("favorite").toInt(),1);session.undoStack()->clear();
        session.enqueue([](Foldera::Catalog&,const Foldera::FileTask&) {QThread::msleep(100);return QJsonObject();},{},QStringLiteral("测试排队"),root,false);session.toggleFavorites({id});catalog.execute("DELETE FROM assets WHERE id=?",{id});catalog.execute("INSERT INTO assets(id,root_id,rel_path,name,ext,kind,added,uid,favorite) VALUES(?,?,'replacement.png','replacement','png','image',1,'ffeeddccbbaa99887766554433221100',1)",{id,root});catalog.commit();QTRY_VERIFY(!session.hasPendingOperations());QCOMPARE(catalog.asset(id.toInteger()).value("favorite").toInt(),1);QCOMPARE(session.undoStack()->count(),0);
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void galleryHoverBorderHeartAndNoTooltip() { try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        QImage original(400,300,QImage::Format_RGB32);original.fill(QColor("#557755"));QVERIFY(original.save(temp.filePath("reference.png")));
        Foldera::FileOperations files(catalog);QCOMPARE(files.importFiles({temp.filePath("reference.png")},temp.filePath("library"),root).value("count").toInt(),1);
        auto row=catalog.assets({{"root_id",root}}).first();const QString name="hover-test.webp";QVERIFY(QDir().mkpath(QDir(catalog.dataDirectory).filePath("thumbs")));QVERIFY(original.save(QDir(catalog.dataDirectory).filePath("thumbs/"+name),"WEBP"));
        catalog.execute("UPDATE assets SET width=400,height=300,thumb=? WHERE id=?",{name,row.value("id")});catalog.commit();
        Foldera::Theme::apply(false);Foldera::GalleryView view(catalog);view.resize(700,450);view.setPureMode(true);QSignalSpy ready(&view,&Foldera::GalleryView::thumbnailReady);view.load({{"root_id",root}});view.show();
        QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(),5000);const auto index=view.model()->index(0,0);QVERIFY(!index.data(Qt::ToolTipRole).isValid());
        const auto card=view.visualRect(index),image=card.adjusted(6,6,-6,-6);
        const auto badge=QPoint(image.right()-18,image.top()+18),edge=QPoint(image.center().x(),image.top()-1);
        auto frame=[&] {QImage shot(view.size()*view.devicePixelRatioF(),QImage::Format_ARGB32);shot.setDevicePixelRatio(view.devicePixelRatioF());view.render(&shot);return shot;};
        auto pixel=[&](const QImage& shot,QPoint at) {return shot.pixelColor(view.viewport()->mapTo(&view,at)*view.devicePixelRatioF());};
        QEvent leave(QEvent::Leave);QApplication::sendEvent(view.viewport(),&leave);QTest::qWait(180);const auto idle=frame();
        auto move=[&] {const auto at=card.center();QMouseEvent event(QEvent::MouseMove,QPointF(at),QPointF(view.viewport()->mapToGlobal(at)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&event);};
        move();QTest::qWait(65);const auto partial=Foldera::itemHoverProgress(&view,index);QVERIFY(partial>0&&partial<1);const auto middle=frame();
        QTest::qWait(110);QCOMPARE(Foldera::itemHoverProgress(&view,index),1.0);const auto full=frame();QVERIFY(pixel(full,badge)!=pixel(idle,badge));QVERIFY(pixel(full,edge)!=pixel(idle,edge));QVERIFY(pixel(middle,badge)!=pixel(full,badge));
        QApplication::sendEvent(view.viewport(),&leave);QTest::qWait(65);const auto outgoing=Foldera::itemHoverProgress(&view,index);QVERIFY(outgoing>0&&outgoing<1);
        move();QVERIFY(qAbs(Foldera::itemHoverProgress(&view,index)-outgoing)<.1);QTest::qWait(180);QCOMPARE(Foldera::itemHoverProgress(&view,index),1.0);
        QApplication::sendEvent(view.viewport(),&leave);QTest::qWait(180);QCOMPARE(Foldera::itemHoverProgress(&view,index),0.0);QCOMPARE(pixel(frame(),badge),pixel(idle,badge));
        catalog.update({row.value("id").toInteger()},{{"favorite",1}});view.load({{"root_id",root}});QTRY_VERIFY_WITH_TIMEOUT(!view.isLoading()&&!view.allRows().first().value("_basic").toBool(),5000);
        QTest::qWait(180);const auto favorite=frame();QVERIFY(pixel(favorite,badge)!=pixel(idle,badge));move();QTest::qWait(180);QCOMPARE(pixel(frame(),badge),pixel(favorite,badge));
    }catch(const std::exception& e) {QFAIL(e.what());}}

    void thumbnailsProgressToExactVisibleSize() { try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
        QImage original(3000,750,QImage::Format_RGB32);original.fill(Qt::green);
        for(int x=0;x<original.width();x+=7) for(int y=0;y<original.height();++y) original.setPixelColor(x,y,Qt::black);
        QVERIFY(original.save(temp.filePath("detail.png")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        Foldera::FileOperations files(catalog);QCOMPARE(files.importFiles({temp.filePath("detail.png")},temp.filePath("library"),root).value("count").toInt(),1);
        const auto row=catalog.assets({{"root_id",root}}).first();
        const QString name="progressive-test.webp";
        catalog.execute("UPDATE assets SET width=3000,height=750,thumb=? WHERE id=?",{name,row.value("id")});catalog.commit();
        QVERIFY(QDir().mkpath(QDir(catalog.dataDirectory).filePath("thumbs")));
        QImage oldThumb(720,180,QImage::Format_RGB32);oldThumb.fill(Qt::red);
        QVERIFY(oldThumb.save(QDir(catalog.dataDirectory).filePath("thumbs/"+name),"WEBP"));
        Foldera::Theme::apply(false);Foldera::GalleryView view(catalog);view.resize(1000,700);view.setPureMode(true);view.setCardWidth(800);
        QSignalSpy ready(&view,&Foldera::GalleryView::thumbnailReady);view.load({{"root_id",root}});view.show();
        QTRY_VERIFY_WITH_TIMEOUT(!view.isLoading()&&view.model()->rowCount()==1,5000);
        const auto card=view.visualRect(view.model()->index(0,0));
        const auto fitted=original.size().scaled(QSize(card.width()-12,card.height()-12),Qt::KeepAspectRatio);
        const int target=qMin(3000,qCeil(qMax(fitted.width(),fitted.height())*view.devicePixelRatioF()));QVERIFY(target>720);
        QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty()&&ready.last().at(1).toInt()==target,10000);
        int last=0;QList<int> levels;
        for(const auto& event:ready) {const int level=event.at(1).toInt();QVERIFY(level>last);QVERIFY(level<=target);QCOMPARE(qMax(event.at(2).toSize().width(),event.at(2).toSize().height()),level);levels.append(level);last=level;}
        QCOMPARE(levels.mid(0,3),QList<int>({160,384,720}));
        const int completed=ready.size();QTest::qWait(150);QCOMPARE(ready.size(),completed);
        QImage painted(view.size()*view.devicePixelRatioF(),QImage::Format_ARGB32);painted.setDevicePixelRatio(view.devicePixelRatioF());view.render(&painted);
        const auto point=view.viewport()->mapTo(&view,card.center())*view.devicePixelRatioF();
        const auto color=painted.pixelColor(point);QVERIFY2(color.green()>color.red(),"Final thumbnail must use original detail, not upscale the old red 720px thumbnail");
        view.setCardWidth(100);QTest::qWait(100);QCOMPARE(ready.size(),completed);
        view.setCardWidth(800);QTest::qWait(100);QCOMPARE(ready.size(),completed);
        qInfo()<<"PROGRESSIVE_MIPMAP"<<levels<<"target"<<target<<"dpr"<<view.devicePixelRatioF();
    }catch(const std::exception& e) {QFAIL(e.what());}}

    void duplicateGroupsAreScopedAndComputedOnce() {try {
        QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));
        QVERIFY(QDir().mkpath(temp.filePath("one")));QVERIFY(QDir().mkpath(temp.filePath("two")));
        const auto one=catalog.addRoot(temp.filePath("one")),two=catalog.addRoot(temp.filePath("two"));
        catalog.execute("INSERT INTO assets(root_id,rel_path,name,fingerprint,hidden,missing,ext,kind,added) VALUES(?,?,?,?,?,?,'png','image',1)",{one,"a","a","pair",0,0});
        catalog.execute("INSERT INTO assets(root_id,rel_path,name,fingerprint,hidden,missing,ext,kind,added) VALUES(?,?,?,?,?,?,'png','image',1)",{one,"b","b","pair",0,0});
        for(const auto& entry:QList<QJsonArray>{{one,"hidden","hidden","hidden-pair",1,0},{one,"visible","visible","hidden-pair",0,0},{one,"missing","missing","missing-pair",0,1},{one,"present","present","missing-pair",0,0},{one,"solo","solo","cross-root",0,0},{two,"solo","solo","cross-root",0,0},{one,"empty","empty","",0,0}})
            catalog.execute("INSERT INTO assets(root_id,rel_path,name,fingerprint,hidden,missing,ext,kind,added) VALUES(?,?,?,?,?,?,'png','image',1)",entry);
        catalog.commit();QCOMPARE(catalog.assets({{"root_id",one},{"view","duplicates"}}).size(),2);QCOMPARE(catalog.assets({{"view","duplicates"}}).size(),2);
        catalog.execute("INSERT INTO assets(root_id,rel_path,name,fingerprint,ext,kind,added) WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM n WHERE x<24000) SELECT ?, 'bulk-'||x, 'bulk-'||x, 'unique-'||x, 'png', 'image', 1 FROM n",{one});catalog.commit();
        QElapsedTimer timer;timer.start();QCOMPARE(catalog.assets({{"root_id",one},{"view","duplicates"},{"sort","manual"}}).size(),2);QVERIFY2(timer.elapsed()<3000,"Duplicate grouping must not rescan the library for every asset");
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void galleryReaderCancelsBlockedQueriesAndRecovers() {try {
        QTemporaryDir temp;Foldera::Catalog blocked(temp.filePath("blocked")),available(temp.filePath("available"));
        QVERIFY(QDir().mkpath(temp.filePath("one")));QVERIFY(QDir().mkpath(temp.filePath("two")));
        const auto one=blocked.addRoot(temp.filePath("one")),two=available.addRoot(temp.filePath("two"));
        available.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',1)",{two,"ready.png","ready.png"});available.commit();
        blocked.execute("PRAGMA journal_mode=DELETE");blocked.commit();
        const QString connection="blocked-gallery-reader";
        {auto db=QSqlDatabase::addDatabase("QSQLITE",connection);db.setDatabaseName(temp.filePath("blocked/catalog.sqlite3"));QVERIFY(db.open());QSqlQuery lock(db);QVERIFY(lock.exec("BEGIN EXCLUSIVE"));
            Foldera::GalleryReader reader(nullptr,600);QSignalSpy done(&reader,&Foldera::GalleryReader::finished);
            auto request=[](const QString& directory,qint64 root) {return QJsonObject{{"directory",directory},{"filters",QJsonObject{{"root_id",root}}}};};
            reader.start(1,request(blocked.dataDirectory,one));QTest::qWait(200);QCOMPARE(done.size(),0);
            QElapsedTimer elapsed;elapsed.start();reader.start(2,request(available.dataDirectory,two));QTRY_COMPARE_WITH_TIMEOUT(done.size(),1,2000);
            QCOMPARE(done[0][0].toInt(),2);QVERIFY(done[0][2].toString().isEmpty());QCOMPARE(qvariant_cast<Foldera::Rows>(done[0][1]).size(),1);QVERIFY(elapsed.elapsed()<2000);
            reader.start(3,request(blocked.dataDirectory,one));QTRY_COMPARE_WITH_TIMEOUT(done.size(),2,2000);QCOMPARE(done[1][0].toInt(),3);QVERIFY(!done[1][2].toString().isEmpty());
            QVERIFY(lock.exec("ROLLBACK"));reader.start(4,request(blocked.dataDirectory,one));QTRY_COMPARE_WITH_TIMEOUT(done.size(),3,2000);QVERIFY(done[2][2].toString().isEmpty());
            QVERIFY(lock.exec("BEGIN EXCLUSIVE"));auto pending=std::make_unique<Foldera::GalleryReader>();pending->start(5,request(blocked.dataDirectory,one));QTest::qWait(150);elapsed.restart();pending.reset();QVERIFY(elapsed.elapsed()<200);QVERIFY(lock.exec("ROLLBACK"));
        }QSqlDatabase::removeDatabase(connection);
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void galleryNavigationAndMetadataKeepLatestRequest() {try {
        QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));QVERIFY(QDir().mkpath(temp.filePath("library")));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        catalog.createFolder(root,"","one");catalog.createFolder(root,"","empty");
        catalog.execute("INSERT INTO assets(root_id,rel_path,name,uid,storage_path,favorite,ext,kind,added) VALUES(?,?,?,?,?,?,'png','image',1)",{root,"one/a.png","a.png","navigation-id","images/navigation-id.png",1});catalog.commit();
        Foldera::GalleryView view(catalog);view.resize(700,500);view.show();QSignalSpy failures(&view,&Foldera::GalleryView::loadFailed);
        const QJsonObject all{{"root_id",root}},folder{{"root_id",root},{"folder","one"}},empty{{"root_id",root},{"folder","empty"}},favorites{{"root_id",root},{"view","favorites"}};
        view.load(all);view.load(empty);view.load(folder);view.updateMetadata(root,{1});view.refreshFolders();view.finishRemoval(root,{});view.applyFavorites(root,{QJsonObject{{"id",1},{"uid","navigation-id"},{"favorite",1}}});
        QTRY_VERIFY_WITH_TIMEOUT(!view.isLoading(),3000);QCOMPARE(view.allRows().size(),1);QVERIFY(view.lastLoadError().isEmpty());
        view.load(favorites);view.load(all);view.load(empty);QTRY_VERIFY_WITH_TIMEOUT(!view.isLoading(),3000);QVERIFY(view.allRows().isEmpty());QTest::qWait(250);QVERIFY(view.allRows().isEmpty());QCOMPARE(failures.size(),0);
    }catch(const std::exception& e) {QFAIL(e.what());}}

    void galleryTimeoutShowsRetryAndKeepsUiResponsive() {try {
        QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(data));QVERIFY(QDir().mkpath(temp.filePath("library")));
        {QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("auto_scan",false);}
        Foldera::MainWindow main(data);auto& catalog=main.librarySession().catalog;const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();main.activateLibrary(root,false);main.show();
        auto* view=main.findChild<Foldera::GalleryView*>();QVERIFY(view);QTRY_VERIFY(!view->isLoading());auto* search=main.findChild<QLineEdit*>("search");QVERIFY(search);search->setText("needle");QTRY_COMPARE(main.currentFilters().value("query").toString(),QString("needle"));QTRY_VERIFY(!view->isLoading());catalog.execute("PRAGMA journal_mode=DELETE");catalog.commit();
        const QString connection="gallery-timeout-ui";
        {auto db=QSqlDatabase::addDatabase("QSQLITE",connection);db.setDatabaseName(data+"/catalog.sqlite3");QVERIFY(db.open());QSqlQuery lock(db);QVERIFY(lock.exec("BEGIN EXCLUSIVE"));
            int beats=0;QTimer heartbeat;heartbeat.setInterval(20);connect(&heartbeat,&QTimer::timeout,&main,[&] {++beats;});heartbeat.start();
            QSignalSpy failed(view,&Foldera::GalleryView::loadFailed);view->load(main.currentFilters());QTRY_COMPARE_WITH_TIMEOUT(failed.size(),1,12500);QVERIFY(!view->isLoading());QVERIFY(beats>100);
            auto* retry=main.findChild<QPushButton*>("emptyStateAction");auto* title=main.findChild<QLabel*>("emptyTitle");QVERIFY(retry&&retry->isVisible());QCOMPARE(retry->text(),Foldera::I18n::text("gallery.retry"));QCOMPARE(title->text(),Foldera::I18n::text("gallery.load_failed"));
            QVERIFY(lock.exec("ROLLBACK"));QTest::mouseClick(retry,Qt::LeftButton);QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(),3000);QVERIFY(view->lastLoadError().isEmpty());QVERIFY(retry->isVisible());QCOMPARE(retry->text(),Foldera::I18n::text("ui.2c3eaadbf5d4"));QCOMPARE(main.currentFilters().value("query").toString(),QString("needle"));QCOMPARE(failed.size(),1);
        }QSqlDatabase::removeDatabase(connection);
    }catch(const std::exception& e) {QFAIL(e.what());}}

    void ownedCurrentLibraryBenchmark() {
        const auto data=qEnvironmentVariable("FOLDERA_BENCH_DATA_DIR");if(data.isEmpty()) return;
        try {
            Foldera::Theme::apply(false);Foldera::Catalog catalog(data);
            const auto root=qEnvironmentVariableIntValue("FOLDERA_BENCH_ROOT");QVERIFY(catalog.managed(root));
            Foldera::GalleryView view(catalog);view.resize(1536,864);view.setPureMode(true);view.setCardWidth(240);view.show();
            QElapsedTimer timer;timer.start();view.load({{"root_id",root}});const auto dispatch=timer.elapsed();
            QTRY_VERIFY_WITH_TIMEOUT(!view.isLoading(),10000);const auto ready=timer.elapsed();
            const auto count=view.allRows().size();QVERIFY(count>20000);
            QTRY_VERIFY_WITH_TIMEOUT(!view.allRows().first().value("_basic").toBool(),10000);
            view.scrollTo(view.model()->index(count-1,0),QAbstractItemView::PositionAtBottom);
            QTRY_VERIFY_WITH_TIMEOUT(!view.allRows().last().value("_basic").toBool(),10000);
            int detailed=0;for(const auto& row:view.allRows()) if(!row.value("_basic").toBool()) ++detailed;
            QVERIFY(detailed<1000);QVERIFY(view.verticalScrollBar()->maximum()>10000);
            qInfo()<<"OWNED_ACTUAL count"<<count<<"ui_dispatch_ms"<<dispatch<<"layout_ready_ms"<<ready<<"detailed_rows_after_first_and_last_page"<<detailed<<"scroll_max"<<view.verticalScrollBar()->maximum();
        }catch(const std::exception& e) {QFAIL(e.what());}
    }

    void ownedLibraryFlatStorageMetadataRecoveryAndVirtualOperations() { try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QVERIFY(QDir().mkpath(temp.filePath("external")));
        QImage image(160,90,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(temp.filePath("external/reference.png")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        QVERIFY(catalog.managed(root));
        catalog.createFolder(root,{},"Art");catalog.createFolder(root,{},"Other");
        Foldera::FileOperations files(catalog);
        const auto imported=files.importFiles({temp.filePath("external/reference.png")},temp.filePath("library/Art"),root);
        QCOMPARE(imported.value("count").toInt(),1);QVERIFY(QFileInfo::exists(temp.filePath("external/reference.png")));
        auto rows=catalog.assets({{"root_id",root}});QCOMPARE(rows.size(),1);auto row=rows.first();
        const auto id=row.value("id").toInteger();const auto uid=row.value("uid").toString();
        const auto original=catalog.pathFor(row);QVERIFY(original.contains("images"));QVERIFY(QFileInfo::exists(original));QVERIFY(!QFileInfo::exists(temp.filePath("library/Art")));
        QFile meta(temp.filePath("library/metadata/"+uid+".json"));QVERIFY(meta.open(QIODevice::ReadOnly));QVERIFY(QJsonDocument::fromJson(meta.readAll()).object().value("uid")==uid);meta.close();
        QFile layout(temp.filePath("library/.cache/layout.bin"));QVERIFY(layout.open(QIODevice::ReadOnly));QCOMPARE(layout.read(8),QByteArray("FLAYOUT2"));QDataStream binary(&layout);binary.setByteOrder(QDataStream::LittleEndian);qint64 stored;quint16 numerator,denominator;binary>>stored>>numerator>>denominator;QCOMPARE(stored,id);QCOMPARE(numerator,quint16(16));QCOMPARE(denominator,quint16(9));layout.close();
        catalog.update({id},{{"rating",5},{"note","Keep"},{"favorite",1}});catalog.setTags({id},{"layout","red"});
        files.renameMany({QJsonArray{id,"renamed.png"}});QCOMPARE(catalog.pathFor(catalog.asset(id)),original);
        const auto moved=files.moveMany({QJsonArray{id,temp.filePath("library/Other/renamed.png")}});
        QCOMPARE(moved.value("count").toInt(),1);QCOMPARE(catalog.pathFor(catalog.asset(id)),original);
        files.renameDirectory(root,"Other","Renamed");QCOMPARE(catalog.asset(id).value("rel_path").toString(),QString("Renamed/renamed.png"));
        QFile before(original);QVERIFY(before.open(QIODevice::ReadOnly));QCOMPARE(before.readAll(),([&]{QFile f(temp.filePath("external/reference.png"));f.open(QIODevice::ReadOnly);return f.readAll();})());
        Foldera::Catalog restored(temp.filePath("restored-data"));const auto reopened=restored.openLibrary(temp.filePath("library")).value("id").toInteger();
        const auto recovered=restored.assets({{"root_id",reopened}});QCOMPARE(recovered.size(),1);QCOMPARE(recovered.first().value("uid").toString(),uid);QCOMPARE(recovered.first().value("rating").toInt(),5);QVERIFY(recovered.first().value("tags").toArray().contains("layout"));QCOMPARE(recovered.first().value("note").toString(),QString("Keep"));
        before.close();
        const auto undone=files.undoImport(imported);QCOMPARE(undone.value("removed").toInt(),1);QVERIFY(!QFileInfo::exists(original));QVERIFY(!QFileInfo::exists(temp.filePath("library/metadata/"+uid+".json")));
        QVERIFY(catalog.basicAssets({{"root_id",root}}).isEmpty());
    }catch(const std::exception& e) {QFAIL(e.what());}}
    void ownedBrowserCollectionUsesVirtualFoldersAndUniqueIds() {
        try {
            QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
            Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();
            const auto root=session.catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
            session.catalog.createFolder(root,{},"Web");window.activateLibrary(root,false);
            Foldera::ApplicationBridge bridge(window,temp.filePath("data"),nullptr,Foldera::instanceChannel(temp.path()+"-browser"));
            const auto status=bridge.handleBrowser({{"action","status"}});QCOMPARE(status.value("library").toObject().value("managed").toInt(),1);
            for(int i=0;i<2;++i) {
                QVERIFY(QDir().mkpath(temp.filePath("library/.inbox")));
                const auto path=temp.filePath(QString("library/.inbox/%1.png").arg(i));QImage image(16,9,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(path));
                QJsonArray files;files.append(QJsonObject{{"path",path},{"logical","Web/ref.png"},{"url","https://example.org/art"},{"title","Reference"}});
                const auto reply=bridge.handleBrowser({{"action","files-added"},{"library_id",root},{"files",files}});
                QVERIFY(reply.value("queued").toBool());QVERIFY(!reply.value("indexed").toBool());QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);const auto completed=bridge.handleBrowser({{"action","files-status"},{"ticket",reply.value("ticket")}});QVERIFY(completed.value("indexed").toBool());QVERIFY(QFileInfo::exists(completed.value("files").toArray().first().toObject().value("path").toString()));
            }
            const auto rows=session.catalog.assets({{"root_id",root}});QCOMPARE(rows.size(),2);QVERIFY(rows[0].value("uid")!=rows[1].value("uid"));QVERIFY(rows[0].value("name")!=rows[1].value("name"));
            for(const auto& row:rows) {QVERIFY(QFileInfo::exists(session.catalog.pathFor(row)));QCOMPARE(row.value("source").toString(),QString("https://example.org/art"));QCOMPARE(row.value("note").toString(),QString("Reference"));}
            QVERIFY(!QFileInfo::exists(temp.filePath("library/Web")));QCOMPARE(QDir(temp.filePath("library/.inbox")).entryList(QDir::Files).size(),0);
            QCOMPARE(session.activeLibrary(),root);window.exitFromTray();
        }catch(const std::exception& e) {QFAIL(e.what());}
    }
    void ownedLargeFolderUsesCompactLayoutAndDemandMetadata() { try {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        catalog.createFolder(root,{},"Large");
        catalog.execute("WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM n WHERE x<30000) INSERT INTO assets(root_id,rel_path,name,ext,kind,width,height,added,note) SELECT ?,'Large/'||x||'.png',x||'.png','png','image',1600,900,x,'large note that must not be loaded for layout' FROM n",{root});catalog.commit();
        QElapsedTimer timer;timer.start();const auto basic=catalog.basicAssets({{"root_id",root},{"folder","Large"},{"direct_children",true}});
        const auto queryMs=timer.elapsed();QCOMPARE(basic.size(),30000);QVERIFY(!basic.first().contains("note"));QVERIFY(basic.first().value("_basic").toBool());
        QCOMPARE(QFileInfo(temp.filePath("library/.cache/layout.bin")).size(),qint64(8+30000*12));
        Foldera::GalleryView view(catalog);view.resize(1200,700);view.setPureMode(true);
        timer.restart();view.load({{"root_id",root},{"folder","Large"},{"direct_children",true}});const auto dispatchMs=timer.elapsed();
        QTRY_COMPARE_WITH_TIMEOUT(view.model()->rowCount(),30000,5000);const auto loadMs=timer.elapsed();QVERIFY(view.visualRect(view.model()->index(29999,0)).bottom()>700);
        QCOMPARE(view.allRows().size(),30000);
        int basicCount=0;for(const auto& row:view.allRows()) basicCount+=row.value("_basic").toBool();QCOMPARE(basicCount,30000);
        qInfo()<<"OWNED_LAYOUT_30000 query_ms"<<queryMs<<"model_layout_ms"<<loadMs<<"ui_dispatch_ms"<<dispatchMs;
        QVERIFY(dispatchMs<50);QVERIFY(loadMs<1500);
        view.load({{"root_id",root},{"folder","Large"}});view.load({{"root_id",root},{"folder","NoSuchFolder"}});QTRY_VERIFY_WITH_TIMEOUT(!view.isLoading(),5000);QVERIFY(view.allRows().isEmpty());
    }catch(const std::exception& e) {QFAIL(e.what());}}

    void maximizedCloseButtonReachesCorner() {
        QTemporaryDir temp;
        Foldera::MainWindow window(temp.filePath("data"));
        window.showMaximized();QTest::qWait(40);
        auto checkCorner=[&] {
            auto* close=qobject_cast<QToolButton*>(window.childAt(window.width()-1,0));
            QVERIFY(close);
            QCOMPARE(close->objectName(),QString("window_close"));
            QSignalSpy clicked(close,&QToolButton::clicked);
            const auto point=close->mapFrom(&window,QPoint(window.width()-1,0));
            QTest::mouseClick(close,Qt::LeftButton,Qt::NoModifier,point);
            QCOMPARE(clicked.count(),1);
            QVERIFY(!window.isVisible());
        };
        checkCorner();
        window.showMaximized();QTest::qWait(20);
        auto* inspector=window.findChild<Foldera::Inspector*>();QVERIFY(inspector);
        // Exercise the same corner with the details pane hidden.
        QToolButton* toggle=nullptr;
        for(auto* button:window.findChildren<QToolButton*>())
            if(button->accessibleName().startsWith(QStringLiteral("显示 / 隐藏详情面板"))) toggle=button;
        QVERIFY(toggle);toggle->click();QCoreApplication::processEvents();
        QVERIFY(inspector->isHidden());
        checkCorner();
        window.exitFromTray();
    }
    void hoverPreloadReusesPixelsAndInvalidatesChangedFiles() {
        QTemporaryDir temp;
        const auto path=temp.filePath("hover.png");
        QImage source(320,180,QImage::Format_RGB32);source.fill(Qt::red);QVERIFY(source.save(path));
        Foldera::preloadImage(path);
        auto first=Foldera::preloadedImage(path);
        QVERIFY(first.has_value());
        auto joined=Foldera::preloadedImage(path);
        QTRY_VERIFY_WITH_TIMEOUT(first->isFinished(),5000);
        QCOMPARE(joined->result(),source);
        QTRY_VERIFY_WITH_TIMEOUT(Foldera::preloadedImage(path)->isFinished(),5000);
        QWidget parent;parent.resize(800,600);
        Foldera::QuickImagePreview preview(&parent);
        preview.showImage(path,{});
        auto* canvas=preview.findChild<QGraphicsView*>();
        QVERIFY(canvas);
        auto* item=static_cast<QGraphicsPixmapItem*>(foldera_canvas_item(canvas));
        // A cache hit installs full-resolution pixels synchronously, before another event-loop turn.
        QCOMPARE(item->pixmap().toImage(),source);
        preview.release();
        source=QImage(321,181,QImage::Format_RGB32);source.fill(Qt::blue);QVERIFY(source.save(path));
        QVERIFY(!Foldera::preloadedImage(path).has_value());
        // Completion is delivered through the event loop; a finished worker may still occupy the speculative slot.
        QTRY_VERIFY_WITH_TIMEOUT(([&] {Foldera::preloadImage(path);return Foldera::preloadedImage(path).has_value();})(),5000);
        auto changed=Foldera::preloadedImage(path);QVERIFY(changed.has_value());
        QTRY_VERIFY_WITH_TIMEOUT(changed->isFinished(),5000);
        QCOMPARE(changed->result(),source);
        QCoreApplication::processEvents();
    }
    void hoverPreloadDwellAndLeave() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
        const auto path=temp.filePath("library/a.png");
        QImage image(90,60,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(path));
        Foldera::Catalog catalog(temp.filePath("data"));
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id");
        catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'a.png','a.png','png','image',1)",{root});
        catalog.commit();
        Foldera::GalleryView view(catalog);view.resize(600,400);
        view.load(QJsonObject{{"root_id",root}});view.show();
        QTest::qWait(40);
        const auto point=view.visualRect(view.model()->index(0,0)).center();
        QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(view.mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QCoreApplication::sendEvent(view.viewport(),&move);
        QVERIFY(!Foldera::preloadedImage(path).has_value());
        QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(view.viewport(),&leave);
        QTest::qWait(220);
        QVERIFY(!Foldera::preloadedImage(path).has_value());
        QCoreApplication::sendEvent(view.viewport(),&move);
        QTRY_VERIFY_WITH_TIMEOUT(Foldera::preloadedImage(path).has_value(),5000);
        auto ready=Foldera::preloadedImage(path);
        QTRY_VERIFY_WITH_TIMEOUT(ready->isFinished(),5000);
        QCOMPARE(ready->result(),image);
    }

    void nativeAvifDecodesOriginalFormat() {
        QTemporaryDir directory;QVERIFY(QFile::copy(":/test/images/sample.avif",directory.filePath("sample.avif")));
        QSize size;const auto image=Foldera::readAvifImage(directory.filePath("sample.avif"),&size);
        QImage expected(":/test/images/avif_decoded.png");QVERIFY(!image.isNull());QCOMPARE(size,expected.size());
        const auto actual=image.convertToFormat(QImage::Format_RGBA8888);expected=expected.convertToFormat(QImage::Format_RGBA8888);
        int maxError=0;for(int y=0;y<actual.height();++y) for(int x=0;x<actual.width()*4;++x) maxError=qMax(maxError,std::abs(int(actual.constScanLine(y)[x])-int(expected.constScanLine(y)[x])));
        QCOMPARE(maxError,0);
    }
    void nativeDdsMatchesOriginalDecoding() {
        for(const auto& format:QStringList{"raw","DXT1","DXT3","DXT5","BC5"}) {const auto path=":/test/images/"+format+".dds";QSize size;const auto image=Foldera::readDdsImage(path,&size);QVERIFY2(!image.isNull(),qPrintable(format));QCOMPARE(size,QSize(16,12));QImage expected(":/test/images/"+format+"_decoded.png");const auto actual=image.convertToFormat(QImage::Format_RGBA8888);expected=expected.convertToFormat(QImage::Format_RGBA8888);if(actual!=expected) {int changed=0,maxError=0;for(int y=0;y<actual.height();++y) for(int x=0;x<actual.width()*4;++x) {const auto error=std::abs(int(actual.constScanLine(y)[x])-int(expected.constScanLine(y)[x]));if(error) ++changed;maxError=qMax(maxError,error);}qDebug()<<format<<changed<<maxError;}QCOMPARE(actual,expected);}
    }
    void nativeMetadataMatchesOriginalRgbAndAlphaPalettes() {
        QFile expected(":/test/images/expected.json");QVERIFY(expected.open(QIODevice::ReadOnly));QTemporaryDir temp;
        for(const auto& value:QJsonDocument::fromJson(expected.readAll()).array()) {const auto fixture=value.toObject();const auto filename=fixture.value("file").toString();const auto path=temp.filePath(filename);QVERIFY(QFile::copy(":/test/images/"+filename,path));const auto actual=Foldera::inspectMedia(path,temp.filePath("thumb.webp"),"image");QCOMPARE(actual.value("width"),fixture.value("width"));QCOMPARE(actual.value("height"),fixture.value("height"));if(actual.value("palette")!=fixture.value("palette")) qDebug()<<filename<<actual.value("palette")<<fixture.value("palette");QCOMPARE(actual.value("palette"),fixture.value("palette"));}
    }
    void nativeQuickPreviewOverlayReleasesWithoutStealingSelection() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QImage image(90,60,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(temp.filePath("library/a.png")));Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();const auto root=session.catalog.openLibrary(temp.filePath("library")).value("id");session.catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'a.png','a.png','png','image',1)",{root});session.catalog.commit();window.activateLibrary(root.toInteger(),false);window.show();auto* gallery=window.findChild<Foldera::GalleryView*>();QVERIFY(gallery);QTRY_VERIFY(!gallery->isLoading());gallery->setCurrentIndex(gallery->model()->index(0,0));gallery->setFocus();QTest::qWait(30);const auto selected=gallery->selectedRows().first().value("id");emit gallery->quickPreviewRequested(session.catalog.asset(selected.toInteger()));auto* quick=window.findChild<Foldera::QuickImagePreview*>();QVERIFY(quick);QVERIFY(quick->isVisible());QVERIFY(quick->testAttribute(Qt::WA_TransparentForMouseEvents));QVERIFY(gallery->isVisible());QCOMPARE(gallery->selectedRows().first().value("id"),selected);QTest::keyClick(gallery,Qt::Key_Escape);QVERIFY(!quick->isVisible());emit gallery->quickPreviewRequested(session.catalog.asset(selected.toInteger()));QVERIFY(quick->isVisible());QTest::mouseRelease(gallery->viewport(),Qt::MiddleButton);QVERIFY(!quick->isVisible());window.exitFromTray();
    }
    void folderRowGapsReorderGroupsPersistAndKeepMoveTargetsDistinct() {
        QTemporaryDir temp;const auto data=temp.filePath("data"),library=temp.filePath("library");QVERIFY(QDir().mkpath(library));
        Foldera::MainWindow main(data);auto& session=main.librarySession();const auto root=session.catalog.openLibrary(library).value("id").toInteger();QVERIFY(session.catalog.managed(root));
        for(const auto& path:QStringList{"a","b","c","d","group","group/child"}) session.catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{root,path});session.catalog.commit();main.activateLibrary(root,false);main.resize(1000,800);main.show();QTest::qWait(30);
        auto* tree=main.findChild<Foldera::NavigationTree*>();QVERIFY(tree);auto find=[&](const QString& path) {QTreeWidgetItemIterator it(tree);while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value("folder").toString()==path) return *it;++it;}return static_cast<QTreeWidgetItem*>(nullptr);};
        auto siblings=[&] {QStringList result;for(const auto& path:session.catalog.folderPaths(root)) if(!path.contains('/')) result.append(path);return result;};
        auto drag=[&](const QStringList& paths,const QString& anchor,const QString& placement,bool allowed) {
            auto* item=find(anchor);QVERIFY(item);tree->scrollToItem(item);QTest::qWait(10);item=find(anchor);QVERIFY(item);const auto rect=tree->visualItemRect(item);const QPoint point(rect.center().x(),placement=="before"?rect.top()+1:placement=="after"?rect.bottom()-1:rect.center().y());
            QJsonArray folders;for(const auto& path:paths) {auto* source=find(path);QVERIFY(source);folders.append(source->data(0,Qt::UserRole).toJsonObject());}
            QMimeData mime;mime.setData("application/x-foldera-folders",QJsonDocument(folders).toJson());QDragEnterEvent enter(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&enter);QDragMoveEvent move(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&move);QVERIFY2(move.isAccepted()==allowed,qPrintable(QString("sources=%1 anchor=%2 item=%3 rect=%4,%5,%6,%7 expanded=%8").arg(paths.join(","),anchor,tree->itemAt(point)?tree->itemAt(point)->text(0):"none").arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()).arg(item->parent()?item->parent()->isExpanded():true)));
            if(allowed) {const auto picture=renderControl(tree->viewport());QVERIFY(picture.save(QDir(QCoreApplication::applicationDirPath()).filePath("folder-insertion.png")));const QColor accent(Foldera::Theme::color("accent"));const int y=placement=="before"?rect.top():placement=="after"?rect.bottom()+1:rect.center().y();if(!placement.isEmpty()) {const auto pixel=picture.pixelColor(tree->viewport()->width()-20,y);QVERIFY(qAbs(pixel.blue()-accent.blue())<5);QVERIFY(picture.pixelColor(tree->viewport()->width()-20,rect.center().y())!=accent);}
                QSignalSpy dropped(tree,&Foldera::NavigationTree::foldersDropped);QDropEvent drop(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&drop);QVERIFY(drop.isAccepted());QCOMPARE(dropped.size(),1);QCOMPARE(dropped[0][1].toJsonObject().value("placement").toString(),placement);
            } else {QDragLeaveEvent leave;QApplication::sendEvent(tree->viewport(),&leave);}
        };
        drag({"d"},"b","before",true);QCOMPARE(siblings(),QStringList({"a","d","b","c","group"}));session.undoStack()->undo();QCOMPARE(siblings(),QStringList({"a","b","c","d","group"}));session.undoStack()->redo();QCOMPARE(siblings(),QStringList({"a","d","b","c","group"}));
        drag({"c","a"},"d","before",true);QCOMPARE(siblings(),QStringList({"a","c","d","b","group"}));drag({"a"},"b","after",true);QCOMPARE(siblings(),QStringList({"c","d","b","a","group"}));
        drag({"group"},"group/child","",false);drag({"a"},"a","before",false);
        drag({"c"},"group/child","before",true);QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);QVERIFY(session.catalog.folderPaths(root).contains("group/c"));QVERIFY(session.catalog.folderPaths(root).indexOf("group/c")<session.catalog.folderPaths(root).indexOf("group/child"));
        drag({"group","group/child"},"a","before",true);QCOMPARE(siblings(),QStringList({"d","b","group","a"}));QVERIFY(session.catalog.folderPaths(root).contains("group/child"));
        {Foldera::Catalog fresh(temp.filePath("fresh"));const auto reopened=fresh.openLibrary(library).value("id").toInteger();QCOMPARE(fresh.folderPaths(reopened),session.catalog.folderPaths(root));}
        main.exitFromTray();
    }
    void folderMovePlacementUndoAndRefreshState() {
        QTemporaryDir temp;for(const auto& path:QStringList{"library/a","library/z","library/group/anchor"}) QVERIFY(QDir().mkpath(temp.filePath(path)));
        Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();const auto root=session.catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        for(const auto& path:QStringList{"a","z","group","group/anchor"}) session.catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{root,path});session.catalog.commit();window.activateLibrary(root,false);window.show();
        auto* navigation=window.findChild<Foldera::NavigationTree*>("navigation");QVERIFY(navigation);
        auto* section=navigation->topLevelItem(4);section->setExpanded(false);window.refresh();QVERIFY(!navigation->topLevelItem(4)->isExpanded());
        const auto before=session.catalog.folderOrder(root);
        const QJsonObject moving{{"type","folder"},{"root_id",root},{"folder","a"},{"path",temp.filePath("library/a")}};
        const QJsonObject target{{"type","folder"},{"root_id",root},{"folder","group/anchor"},{"path",temp.filePath("library/group/anchor")},{"placement","before"}};
        emit navigation->foldersDropped({moving},target);QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);
        QVERIFY(QFileInfo::exists(temp.filePath("library/group/a")));auto folders=session.catalog.folderPaths(root);QVERIFY(folders.indexOf("group/a")<folders.indexOf("group/anchor"));
        const auto after=session.catalog.folderOrder(root);session.undoStack()->undo();QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);QVERIFY(QFileInfo::exists(temp.filePath("library/a")));QCOMPARE(session.catalog.folderOrder(root),before);
        session.undoStack()->redo();QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);QVERIFY(QFileInfo::exists(temp.filePath("library/group/a")));QCOMPARE(session.catalog.folderOrder(root),after);window.exitFromTray();
    }
    void importedFilesRemainSelectedAfterIndexing() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QImage image(16,12,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(temp.filePath("external.png")));
        Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();const auto root=session.catalog.openLibrary(temp.filePath("library")).value("id").toInteger();window.activateLibrary(root,false);window.show();window.importPaths({temp.filePath("external.png")});
        auto* gallery=window.findChild<Foldera::GalleryView*>("gallery");QVERIFY(gallery);QTRY_COMPARE_WITH_TIMEOUT(gallery->selectedRows().size(),1,5000);QCOMPARE(gallery->selectedRows().first().value("name").toString(),QString("external.png"));QCOMPARE(session.activeLibrary(),root);QVERIFY(QFileInfo::exists(temp.filePath("external.png")));window.exitFromTray();
    }
    void folderClickImmediatelyShowsItsListWithoutRebuildingNavigation() {
        QTemporaryDir temp;
        QVERIFY(QDir().mkpath(temp.filePath("library/first")));
        QVERIFY(QDir().mkpath(temp.filePath("library/second")));
        Foldera::MainWindow window(temp.filePath("data"));
        auto& session=window.librarySession();
        const auto root=session.catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        for(const auto& folder:QStringList{"first","second"}) {
            session.catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{root,folder});
            session.catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,size,added) VALUES(?,?,?,'png','image',100,1)",{root,folder+"/image.png",folder+".png"});
        }
        session.catalog.commit();window.activateLibrary(root,false);window.show();
        auto* navigation=window.findChild<Foldera::NavigationTree*>("navigation");
        auto* gallery=window.findChild<Foldera::GalleryView*>("gallery");
        QVERIFY(navigation);QVERIFY(gallery);QTest::qWait(70);
        QSignalSpy reset(navigation->model(),&QAbstractItemModel::modelReset);
        QTreeWidgetItem* first=nullptr;QTreeWidgetItem* second=nullptr;
        QTreeWidgetItemIterator it(navigation);
        while(*it) {const auto data=(*it)->data(0,Qt::UserRole).toJsonObject();if(data.value("folder")=="first") first=*it;if(data.value("folder")=="second") second=*it;++it;}
        QVERIFY(first);QVERIFY(second);
        for(auto* folder:{first,second,first}) {
            navigation->scrollToItem(folder);const auto point=navigation->visualItemRect(folder).center();
            QTest::mouseClick(navigation->viewport(),Qt::LeftButton,Qt::NoModifier,point);
            // Scope changes synchronously; rows arrive asynchronously without another click.
            QCOMPARE(window.currentFilters().value("folder"),folder->data(0,Qt::UserRole).toJsonObject().value("folder"));
            QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),1);
            QCOMPARE(gallery->allRows().first().value("name").toString(),folder->text(0)+".png");
            QVERIFY(gallery->isVisible());QCOMPARE(reset.size(),0);
            QCOMPARE(gallery->verticalScrollBar()->value(),0);
        }
        window.exitFromTray();
    }
    void navigationSelectionHasContinuousBackgroundAcrossCountColumn() {
        Foldera::Theme::apply(false);
        Foldera::NavigationTree tree;tree.setObjectName("navigation");tree.resize(340,100);
        auto* item=new QTreeWidgetItem(&tree);item->setText(0,QStringLiteral("历史生成图"));item->setText(1,"1614");item->setTextAlignment(1,Qt::AlignRight|Qt::AlignVCenter);
        tree.fitCountColumn();tree.show();tree.setCurrentItem(item);tree.setFocus();QTest::qWait(30);
        const auto image=tree.viewport()->grab().toImage();const auto row=tree.visualItemRect(item);
        const auto expected=QColor(Foldera::Theme::color("selected"));
        const int boundary=tree.columnViewportPosition(1);
        for(int x=boundary-3;x<=boundary+6;++x) {
            QCOMPARE(image.pixelColor(x,row.top()+1),expected);
            QCOMPARE(image.pixelColor(x,row.bottom()-1),expected);
        }
        QVERIFY(tree.columnWidth(1)>=tree.fontMetrics().horizontalAdvance(item->text(1))+30);
    }
    void smartViewsKeepToolbarRatingIndependent() {
        QTemporaryDir temp;const auto data=temp.filePath("data");QVERIFY(QDir().mkpath(data));
        {QSettings settings(data+"/settings.ini",QSettings::IniFormat);settings.setValue("auto_scan",false);settings.setValue("folder_hierarchy",true);}
        Foldera::MainWindow window(data);auto& session=window.librarySession();auto& catalog=session.catalog;
        QVERIFY(QDir().mkpath(temp.filePath("library")));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QVERIFY(catalog.managed(root));
        catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,'sketches')",{root});
        catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,'sketches/deep')",{root});
        QJsonArray ids;
        for(int i=0;i<4;++i) {
            const auto name=QString("image-%1.png").arg(i);const auto path=(i==3?"sketches/deep/":"sketches/")+name;
            ids.append(catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,rating,favorite,added) VALUES(?,?,?,'png','image',?,?,?)",{root,path,name,i==0?0:i+2,i==2?1:0,QDateTime::currentSecsSinceEpoch()}).value("lastrowid"));
        }
        catalog.commit();window.activateLibrary(root,false);window.resize(1200,800);window.show();
        auto* tree=window.findChild<Foldera::NavigationTree*>();auto* gallery=window.findChild<Foldera::GalleryView*>();QVERIFY(tree&&gallery);
        QPushButton* rating=nullptr;for(auto* button:window.findChildren<QPushButton*>("filterChip")) if(button->property("filterKey")=="rating") rating=button;QVERIFY(rating);
        auto navigate=[&](const QString& key,const QString& value) {
            QTreeWidgetItem* target=nullptr;QTreeWidgetItemIterator it(tree);
            while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value(key)==value) {target=*it;break;}++it;}
            QVERIFY(target);tree->scrollToItem(target);QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,tree->visualItemRect(target).center());
            QTRY_VERIFY(!gallery->isLoading());
        };
        auto assetIds=[&] {QJsonArray result;for(const auto& row:gallery->allRows()) if(!row.value("is_folder").toBool())result.append(row.value("id"));return result;};
        navigate("folder","sketches");QCOMPARE(assetIds().size(),3);QVERIFY(assetIds().contains(ids[0]));
        for(const auto* view:{"highrating","recent","used","favorites","duplicates"}) {
            navigate("view",view);QVERIFY(!window.currentFilters().contains("rating"));QVERIFY(!rating->property("activeFilter").toBool());
            if(QString(view)=="highrating") {QCOMPARE(window.currentFilters().value("view").toString(),QString("highrating"));QCOMPARE(assetIds().size(),2);QVERIFY(assetIds().contains(ids[3]));}
            navigate("folder","sketches");QCOMPARE(assetIds().size(),3);QVERIFY(assetIds().contains(ids[0]));
        }
        navigate("view","highrating");navigate("folder","sketches");window.travel(-1);QTRY_VERIFY(!gallery->isLoading());QCOMPARE(assetIds().size(),2);QVERIFY(!rating->property("activeFilter").toBool());
        window.travel(1);QTRY_VERIFY(!gallery->isLoading());QCOMPARE(assetIds().size(),3);
        QTimer::singleShot(0,&window,[]{if(auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())) {for(auto* action:menu->actions()) if(action->data().toInt()==5) {action->trigger();break;}menu->close();}});
        rating->click();QTRY_VERIFY(!gallery->isLoading());QCOMPARE(window.currentFilters().value("rating").toInt(),5);
        navigate("view","highrating");QCOMPARE(assetIds().size(),1);QCOMPARE(window.currentFilters().value("rating").toInt(),5);QVERIFY(rating->property("activeFilter").toBool());
        navigate("folder","sketches");QCOMPARE(window.currentFilters().value("rating").toInt(),5);QCOMPARE(assetIds().size(),0);
        window.clearFilters();QTRY_VERIFY(!gallery->isLoading());QCOMPARE(assetIds().size(),3);
        navigate("view","highrating");window.clearFilters();QTRY_VERIFY(!gallery->isLoading());QCOMPARE(assetIds().size(),2);QCOMPARE(window.currentFilters().value("view").toString(),QString("highrating"));
        session.editMetadata({ids[2]},"rating",1);QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(assetIds().size(),1);QVERIFY(!assetIds().contains(ids[2]));
        session.undoStack()->undo();QTRY_VERIFY(!gallery->isLoading());QTRY_COMPARE(assetIds().size(),2);
        window.exitFromTray();
    }
    void legacyHighRatingBrowsingStateDoesNotLeak() {
        QTemporaryDir temp;const auto data=temp.filePath("data");qint64 root=0;
        {Foldera::Catalog catalog(data);QVERIFY(QDir().mkpath(temp.filePath("library")));root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
            for(int rating:{0,4,5}) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,rating,added) VALUES(?,?,?,'png','image',?,1)",{root,QString::number(rating)+".png",QString::number(rating)+".png",rating});catalog.commit();}
        {QSettings saved(data+"/settings.ini",QSettings::IniFormat);saved.setValue("auto_scan",false);saved.setValue("active_library",root);saved.setValue(QString("browsing/%1").arg(root),QJsonDocument(QJsonObject{{"filters",QJsonObject{{"view","all"},{"rating",4}}},{"key",QJsonObject{{"type","view"},{"view","highrating"}}}}).toJson());}
        {
            Foldera::MainWindow window(data);auto* gallery=window.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),2);QCOMPARE(window.currentFilters().value("view").toString(),QString("highrating"));QVERIFY(!window.currentFilters().contains("rating"));window.exitFromTray();
        }
        {
            Foldera::MainWindow window(data);window.show();auto* gallery=window.findChild<Foldera::GalleryView*>();QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),2);QVERIFY(!window.currentFilters().contains("rating"));
            auto* tree=window.findChild<Foldera::NavigationTree*>();QTreeWidgetItem* all=nullptr;QTreeWidgetItemIterator it(tree);while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value("view")=="all") {all=*it;break;}++it;}QVERIFY(all);
            QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,tree->visualItemRect(all).center());QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),3);QVERIFY(!window.currentFilters().contains("rating"));window.exitFromTray();
        }
    }
    void polishedNavigationFiltersAndCompactWindow() {
        for(const auto& name:QStringList{"msyh.ttc","segoeui.ttf"}) QFontDatabase::addApplicationFont(QDir(qEnvironmentVariable("WINDIR","C:/Windows")).filePath("Fonts/"+name));
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library/first")));QVERIFY(QDir().mkpath(temp.filePath("library/second")));
        Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();const auto root=session.catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        for(const auto& folder:QStringList{"first","second"}) {session.catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{root,folder});session.catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,size,added) VALUES(?,?,?,'png','image',100,1)",{root,folder+"/image.png",folder+".png"});}session.catalog.commit();window.activateLibrary(root,false);window.resize(1060,680);window.show();QTest::qWait(80);
        auto* navigation=window.findChild<Foldera::NavigationTree*>("navigation");auto* gallery=window.findChild<Foldera::GalleryView*>("gallery");QVERIFY(navigation);QVERIFY(gallery);
        QTreeWidgetItem* first=nullptr;QTreeWidgetItemIterator it(navigation);while(*it) {if((*it)->data(0,Qt::UserRole).toJsonObject().value("folder")=="first") first=*it;++it;}QVERIFY(first);
        navigation->setCurrentItem(first);navigation->setFocus();QTest::keyClick(navigation,Qt::Key_Return);QCOMPARE(window.currentFilters().value("folder").toString(),QString("first"));
        QTest::keyClick(navigation,Qt::Key_Down);QCOMPARE(window.currentFilters().value("folder").toString(),QString("second"));QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),1);
        QTest::keyClick(navigation,Qt::Key_Up,Qt::ShiftModifier);QCOMPARE(window.currentFilters().value("folder").toString(),QString("second"));QVERIFY(navigation->selectedItems().size()>=2);
        const auto bars=window.findChildren<QFrame*>("windowControls");QVERIFY(!bars.isEmpty());
        for(auto* controls:bars) {QCOMPARE(controls->height(),56);for(auto* button:controls->findChildren<QToolButton*>()) {QCOMPARE(button->size(),QSize(48,45));QVERIFY(button->toolTip().isEmpty());QVERIFY(!button->accessibleName().isEmpty());}}
        auto* titleBar=window.findChild<QFrame*>("titleToolbar");QVERIFY(titleBar);QCOMPARE(titleBar->height(),56);
        auto* scroll=window.findChild<QScrollArea*>("filterScroll");QVERIFY(scroll);QCOMPARE(window.width(),1060);QVERIFY(scroll->horizontalScrollBar()->maximum()>0);QVERIFY(scroll->width()<scroll->widget()->width());
        {int right=-1;auto* layout=scroll->widget()->layout();for(int i=0;i<layout->count();++i) if(auto* widget=layout->itemAt(i)->widget();widget&&widget->isVisible()) {QVERIFY(widget->geometry().left()>right);right=widget->geometry().right();}}
        auto* toggleFilters=window.findChild<QToolButton*>("toggleFilterBar");QVERIFY(toggleFilters);QVERIFY(toggleFilters->isChecked());
        const auto galleryMode=gallery->viewMode();const auto beforeFilters=window.currentFilters();
        toggleFilters->click();QVERIFY(scroll->isHidden());QVERIFY(!toggleFilters->isChecked());QCOMPARE(gallery->viewMode(),galleryMode);QCOMPARE(window.currentFilters(),beforeFilters);
        toggleFilters->click();QVERIFY(!scroll->isHidden());QVERIFY(toggleFilters->isChecked());
        QPushButton* rating=nullptr;for(auto* button:window.findChildren<QPushButton*>("filterChip")) if(button->property("filterKey")=="rating") rating=button;QVERIFY(rating);
        QTimer::singleShot(0,&window,[]{auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(menu) {menu->actions()[4]->trigger();menu->close();}});rating->click();QVERIFY(rating->property("activeFilter").toBool());QCOMPARE(window.findChild<QLabel*>("emptyTitle")->text(),QStringLiteral("没有符合筛选条件的素材"));window.clearFilters();QVERIFY(!rating->property("activeFilter").toBool());
        auto* inspector=window.findChild<Foldera::Inspector*>();QVERIFY(inspector);for(auto* button:inspector->findChildren<QAbstractButton*>()) if(button->property("requiresSelection").toBool()) QVERIFY(!button->isEnabled());
        QTRY_VERIFY(!gallery->isLoading());gallery->setCurrentIndex(gallery->model()->index(0,0));for(auto* button:inspector->findChildren<QAbstractButton*>()) if(button->property("requiresSelection").toBool()) QVERIFY(button->isEnabled());
        if(qEnvironmentVariableIsSet("FOLDERA_UI_REVIEW_DIR")) {const auto path=qEnvironmentVariable("FOLDERA_UI_REVIEW_DIR");QDir().mkpath(path);window.grab().save(path+"/compact.png");window.resize(1536,864);QTest::qWait(30);window.grab().save(path+"/wide.png");
            for(auto* controls:bars) if(controls->isVisible()) {auto* close=controls->findChild<QToolButton*>("window_close");QTest::mouseMove(close,close->rect().center());QTest::qWait(30);controls->grab().save(path+"/window-controls-hover.png");}
            Foldera::Theme::apply(true);window.refresh();QTest::qWait(30);window.grab().save(path+"/light.png");Foldera::Theme::apply(false);}
        window.exitFromTray();
    }
    void nativeMainWindowLibraryCommandsAndLifecycle() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("one/sub")));QVERIFY(QDir().mkpath(temp.filePath("two")));QVERIFY(QDir().mkpath(temp.filePath("outside")));QImage image(160,100,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(temp.filePath("one/a.png")));QVERIFY(image.save(temp.filePath("outside/b.png")));
        Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();const auto one=session.catalog.openLibrary(temp.filePath("one")).value("id").toInteger(),two=session.catalog.openLibrary(temp.filePath("two")).value("id").toInteger();session.catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,size,added) VALUES(?,'a.png','a.png','png','image',100,1)",{one});session.catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,'sub')",{one});session.catalog.commit();window.activateLibrary(one,false);window.resize(1536,864);window.show();QTest::qWait(40);
        auto* gallery=window.findChild<Foldera::GalleryView*>("gallery");auto* navigation=window.findChild<Foldera::NavigationTree*>("navigation");QVERIFY(gallery);QVERIFY(navigation);QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),1);QCOMPARE(navigation->topLevelItemCount(),6);gallery->setCurrentIndex(gallery->model()->index(0,0));gallery->setFocus();
        QAction* tags=nullptr;QAction* remove=nullptr;for(auto* action:window.actions()) {if(action->text()==QStringLiteral("编辑标签")) tags=action;if(action->text()==QStringLiteral("删除所选项")) remove=action;}QVERIFY(tags);QVERIFY(remove);window.openPreview();auto* preview=window.findChild<Foldera::PreviewPane*>();QVERIFY(preview);QVERIFY(preview->isVisible());QCOMPARE(preview->window(),static_cast<QWidget*>(&window));window.closePreview();
        const auto id=session.catalog.assets({{"root_id",one}}).first().value("id");session.editMetadata({id},"rating",4);window.activateLibrary(two,false);QCOMPARE(gallery->allRows().size(),0);session.undoStack()->undo();QCOMPARE(session.catalog.asset(id.toInteger()).value("rating").toInt(),4);window.activateLibrary(one,false);session.undoStack()->undo();QCOMPARE(session.catalog.asset(id.toInteger()).value("rating").toInt(),0);
        QJsonObject target{{"type","folder"},{"root_id",one},{"folder","sub"},{"path",temp.filePath("one/sub")}};emit gallery->assetsDropped({id},target);QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);QVERIFY(QFileInfo::exists(temp.filePath("one/sub/a.png")));QCOMPARE(session.catalog.asset(id.toInteger()).value("name").toString(),QString("a.png"));session.undoStack()->undo();QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);QVERIFY(QFileInfo::exists(temp.filePath("one/a.png")));
        window.importPaths({temp.filePath("outside/b.png")});window.activateLibrary(two,false);QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);QVERIFY(QFileInfo::exists(temp.filePath("one/b.png")));QVERIFY(QFileInfo::exists(temp.filePath("outside/b.png")));QCOMPARE(session.activeLibrary(),two);window.close();QVERIFY(!window.isVisible());window.restore();QVERIFY(window.isVisible());QSignalSpy closed(&window,&Foldera::MainWindow::closedNormally);window.exitFromTray();QTRY_COMPARE_WITH_TIMEOUT(closed.size(),1,3000);
    }
    void nativeBrowserStatusAndReceivePreserveCurrentLibrary() {
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("one/sub")));QVERIFY(QDir().mkpath(temp.filePath("two")));QImage image(80,40,QImage::Format_RGB32);image.fill(Qt::blue);QVERIFY(image.save(temp.filePath("one/sub/web.png")));QVERIFY(image.save(temp.filePath("outside.png")));
        Foldera::MainWindow window(temp.filePath("data"));auto& session=window.librarySession();const auto one=session.catalog.openLibrary(temp.filePath("one")).value("id").toInteger(),two=session.catalog.openLibrary(temp.filePath("two")).value("id").toInteger();session.catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,'sub')",{one});session.catalog.commit();window.activateLibrary(one,false);Foldera::ApplicationBridge bridge(window,temp.filePath("data"),nullptr,Foldera::instanceChannel(temp.path()+"-browser"));QVERIFY(bridge.activationListening());const auto status=bridge.handleBrowser({{"action","status"}});QCOMPARE(status.value("library").toObject().value("id").toInteger(),one);QCOMPARE(status.value("folders").toArray().size(),1);
        const QJsonArray files{QJsonObject{{"path",temp.filePath("one/sub/web.png")},{"url","https://example.com/web.png"},{"title",QStringLiteral("网页图片")}},QJsonObject{{"path",temp.filePath("outside.png")}}};QVERIFY(!bridge.handleBrowser({{"action","files-added"},{"library_id",two},{"files",files}}).value("indexed").toBool());const auto queued=bridge.handleBrowser({{"action","files-added"},{"library_id",one},{"files",files}});QVERIFY(queued.value("queued").toBool());window.activateLibrary(two,false);QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),5000);const auto rows=session.catalog.assets({{"root_id",one}});QCOMPARE(rows.size(),1);QCOMPARE(rows.first().value("source").toString(),QString("https://example.com/web.png"));QCOMPARE(rows.first().value("note").toString(),QStringLiteral("网页图片"));QCOMPARE(session.activeLibrary(),two);window.exitFromTray();
    }
    void nativeSessionKeepsUndoAndFileTasksInTheirLibrary() {
        QTemporaryDir temp;QDir().mkpath(temp.filePath("one"));QDir().mkpath(temp.filePath("two"));for(const auto& name:{"one","two"}) {QFile file(temp.filePath(QString(name)+"/asset.png"));QVERIFY(file.open(QIODevice::WriteOnly));file.write(name);}
        Foldera::LibrarySession session(temp.filePath("data"));const auto one=session.catalog.openLibrary(temp.filePath("one")).value("id").toInteger(),two=session.catalog.openLibrary(temp.filePath("two")).value("id").toInteger();
        for(const auto root:{one,two}) session.catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'asset.png','asset.png','png','image',1)",{root});session.catalog.commit();const auto first=session.catalog.assets({{"root_id",one}}).first().value("id"),second=session.catalog.assets({{"root_id",two}}).first().value("id");
        session.activateLibrary(one,false);session.editMetadata({first},"rating",4);session.activateLibrary(two,false);session.editMetadata({second},"rating",2);session.undoStack()->undo();QCOMPARE(session.catalog.asset(first.toInteger()).value("rating").toInt(),4);QCOMPARE(session.catalog.asset(second.toInteger()).value("rating").toInt(),0);session.stackFor(one)->undo();QCOMPARE(session.catalog.asset(first.toInteger()).value("rating").toInt(),0);QCOMPARE(session.activeLibrary(),two);
        QSignalSpy errors(&session,&Foldera::LibrarySession::error);QJsonArray changes;changes.append(QJsonArray{first,"renamed.png"});session.renameAssets(changes,true,one);QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),3000);QCOMPARE(errors.count(),0);QVERIFY(QFileInfo::exists(temp.filePath("one/renamed.png")));QVERIFY(QFileInfo::exists(temp.filePath("two/asset.png")));QCOMPARE(session.activeLibrary(),two);session.stackFor(one)->undo();QTRY_VERIFY_WITH_TIMEOUT(!session.busy(),3000);QVERIFY(QFileInfo::exists(temp.filePath("one/asset.png")));QCOMPARE(session.activeLibrary(),two);
    }
    void supportedMediaImportAndLegacyRecords_data() {
        QTest::addColumn<bool>("owned");QTest::newRow("owned")<<true;QTest::newRow("mapped")<<false;
    }
    void supportedMediaImportAndLegacyRecords() {try {
        QFETCH(bool,owned);QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QVERIFY(QDir().mkpath(temp.filePath("mixed/nested")));
        QImage image(24,16,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(temp.filePath("mixed/picture.png")));
        if(!owned)QVERIFY(image.save(temp.filePath("library/seed.png")));
        for(const auto& name:{"movie.mp4","sound.wav","document.pdf","font.ttf","notes.txt","model.glb","bundle.zip","layout.fig"}) {
            QFile file(temp.filePath(QString("mixed/nested/")+name));QVERIFY(file.open(QIODevice::WriteOnly));file.write("external original");
        }
        QFile gif(temp.filePath("mixed/nested/animation.gif"));QVERIFY(gif.open(QIODevice::WriteOnly));gif.write(QByteArray::fromBase64("R0lGODlhAgACAIEAAP8AAAAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQACAAAACwAAAAAAgACAAAIBgABCAQQEAAh+QQBCAABACwAAAAAAgACAIEAAP8AAAAAAAAAAAAIBgABCAQQEAA7"));gif.close();
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();QCOMPARE(catalog.managed(root),owned);
        Foldera::FileOperations operations(catalog);const auto result=operations.importFiles({temp.filePath("mixed")},temp.filePath("library"),root);QCOMPARE(result.value("count").toInt(),4);
        if(!owned) {
            const auto request=QJsonDocument(QJsonObject{{"data",temp.filePath("data")},{"roots",QJsonArray{root}},{"lazy",true}}).toJson(QJsonDocument::Compact);
            auto* scanner=foldera_scan_create();auto* raw=foldera_scan_run(scanner,request.constData(),nullptr,nullptr,nullptr);foldera_free(raw);foldera_scan_destroy(scanner);
        }
        QCOMPARE(catalog.assets().size(),owned?4:5);
        const auto before=catalog.counts(root).value("total");
        catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added,note) VALUES(?,'old.pdf','old.pdf','pdf','pdf',1,'preserved')",{root});catalog.commit();
        QCOMPARE(catalog.counts(root).value("total"),before);QCOMPARE(catalog.assets().size(),owned?4:5);
        QCOMPARE(catalog.query("SELECT note FROM assets WHERE root_id=? AND ext='pdf'",{root}).first().value("note").toString(),QString("preserved"));
        QCOMPARE(operations.importFiles({temp.filePath("mixed/nested/movie.mp4")},temp.filePath("library"),root).value("count").toInt(),1);
        QVERIFY(QFileInfo::exists(temp.filePath("mixed/nested/movie.mp4")));if(!owned)QVERIFY(QFileInfo::exists(temp.filePath("library/mixed/nested/movie.mp4")));
        for(const auto& row:catalog.assets())QVERIFY(!Foldera::mediaKind(row.value("ext").toString()).isEmpty());
    }catch(const std::exception& error){QFAIL(error.what());}}


    void movedOriginals_data() {
        QTest::addColumn<bool>("owned");QTest::addColumn<bool>("crossVolume");
        QTest::newRow("owned-same")<<true<<false;QTest::newRow("mapped-same")<<false<<false;
        QTest::newRow("owned-cross")<<true<<true;QTest::newRow("mapped-cross")<<false<<true;
    }
    void movedOriginals() {try {
        using namespace Foldera;QFETCH(bool,owned);QFETCH(bool,crossVolume);
        QDir().mkpath("build/originals-tests");QTemporaryDir local(QDir::currentPath()+"/build/originals-tests/run-XXXXXX"),external;
        QVERIFY(local.isValid()&&external.isValid());const auto source=(crossVolume?external.path():local.path())+"/source";
        QVERIFY(QDir().mkpath(source));QVERIFY(QDir().mkpath(local.filePath("library")));
        QImage image(20,12,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(source+"/one.png"));
        Catalog catalog(local.filePath("data"));const auto root=catalog.openLibrary(local.filePath("library")).value("id").toInteger();
        if(!owned){catalog.execute("UPDATE roots SET managed=0 WHERE id=?",{root});catalog.commit();}
        FileOperations files(catalog);auto result=files.importMovedFiles({source+"/one.png"},local.filePath("library"),root);
        QCOMPARE(result.value("count").toInt(),1);QVERIFY(result.value("errors").toArray().isEmpty());QVERIFY(!QFileInfo::exists(source+"/one.png"));
        const auto entry=result.value("files").toArray().first().toObject();QCOMPARE(entry.value("source_renamed").toBool(),!crossVolume);
        const auto stored=entry.value("path").toString();QCOMPARE(QImage(stored),image);
        QCOMPARE(files.undoImport(result).value("removed").toInt(),1);QCOMPARE(QImage(source+"/one.png"),image);QVERIFY(!QFileInfo::exists(stored));
        // A recreated original must never be overwritten by undo.
        result=files.importMovedFiles({source+"/one.png"},local.filePath("library"),root);QVERIFY(image.save(source+"/one.png"));
        QCOMPARE(files.undoImport(result).value("preserved").toInt(),1);QCOMPARE(catalog.assets().size(),1);
        QVERIFY(QFileInfo::exists(result.value("files").toArray().first().toObject().value("path").toString()));
        QVERIFY(QDir().mkpath(source+"/group"));QVERIFY(image.save(source+"/group/two.png"));QFile unsupported(source+"/group/readme.txt");QVERIFY(unsupported.open(QIODevice::WriteOnly));unsupported.write("keep");unsupported.close();
        result=files.importMovedFiles({source+"/group"},local.filePath("library"),root);QCOMPARE(result.value("count").toInt(),1);
        QVERIFY(QFileInfo::exists(source+"/group/readme.txt"));QVERIFY(!QFileInfo::exists(source+"/group/two.png"));
        QCOMPARE(files.undoImport(result).value("removed").toInt(),1);QVERIFY(QFileInfo::exists(source+"/group/two.png"));
        if(owned)QVERIFY(!catalog.folderPaths(root).contains("group"));else QVERIFY(!QFileInfo::exists(local.filePath("library/group")));
        const auto protectedPath=catalog.pathFor(catalog.assets().first());result=files.importMovedFiles({protectedPath},local.filePath("library"),root);
        QCOMPARE(result.value("count").toInt(),0);QCOMPARE(result.value("errors").toArray().size(),1);QVERIFY(QFileInfo::exists(protectedPath));
        bool stop=false;FileTask task;task.cancelled=[&]{return stop;};task.progress=[&](const QString&){stop=true;};
        result=files.importMovedFiles({source+"/one.png",source+"/group/two.png"},local.filePath("library"),root,task);
        QCOMPARE(result.value("count").toInt(),1);QVERIFY(QFileInfo::exists(source+"/group/two.png"));
        QCOMPARE(files.undoImport(result).value("removed").toInt(),1);
        result=files.importFiles({source+"/one.png"},local.filePath("library"),root);QCOMPARE(result.value("count").toInt(),1);QVERIFY(QFileInfo::exists(source+"/one.png"));
        const auto before=catalog.assets().size();QVERIFY(image.save(source+"/fail.png"));
        catalog.execute("CREATE TRIGGER fail_moved_import BEFORE INSERT ON assets WHEN NEW.name='fail.png' BEGIN SELECT RAISE(FAIL,'simulated indexing failure'); END");catalog.commit();
        result=files.importMovedFiles({source+"/fail.png"},local.filePath("library"),root);QCOMPARE(result.value("count").toInt(),0);QCOMPARE(result.value("errors").toArray().size(),1);QCOMPARE(QImage(source+"/fail.png"),image);QCOMPARE(catalog.assets().size(),before);
    }catch(const std::exception& e){QFAIL(e.what());}}
    void originalsDropConfirmation_data() {
        QTest::addColumn<QString>("locale");QTest::addColumn<bool>("light");
        for(const auto& locale:QStringList{"zh-Hans","de","fr","ru"})for(bool light:{false,true})QTest::newRow(qPrintable(locale+(light?"-light":"-dark")))<<locale<<light;
    }
    void originalsDropConfirmation() {try {
        using namespace Foldera;QFETCH(QString,locale);QFETCH(bool,light);const auto restore=qScopeGuard([]{initializeUiLanguage("zh-Hans");Theme::apply(false);});
        QTemporaryDir temp;QDir().mkpath(temp.filePath("library"));QDir().mkpath(temp.filePath("data"));
        QSettings config(temp.filePath("data/settings.ini"),QSettings::IniFormat);config.setValue("ui/language",locale);config.setValue("theme",light?"light":"dark");config.sync();
        MainWindow main(temp.filePath("data"));main.show();auto& session=main.librarySession();auto& catalog=session.catalog;
        const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();main.activateLibrary(root,false);
        QAction* settings=nullptr;for(auto* action:main.findChildren<QAction*>())if(action->shortcut()==QKeySequence("Ctrl+,"))settings=action;QVERIFY(settings);settings->trigger();
        auto* checkbox=main.findChild<QCheckBox*>("settingsAskDeleteOriginals");QVERIFY(checkbox);QVERIFY(!checkbox->isChecked());checkbox->setChecked(true);config.sync();QVERIFY(config.value("import/ask_delete_originals").toBool());
        main.findChild<QWidget*>("ripoSettingsWindow")->close();QTest::qWait(180);
        QImage image(20,12,QImage::Format_RGB32);image.fill(Qt::blue);const auto original=temp.filePath("original.png");QVERIFY(image.save(original));
        auto confirm=[&]{return static_cast<ConfirmationDialog*>(main.findChild<QDialog*>("importOriginalsDialog"));};
        for(int cancel=0;cancel<3;++cancel){main.dropLocalPaths({original});auto* dialog=confirm();QVERIFY(dialog&&dialog->isWindow());QVERIFY(dialog->cancelButton()->isDefault());
            if(cancel==0)QTest::keyClick(dialog,Qt::Key_Escape);else if(cancel==1)dialog->cancelButton()->click();else dialog->close();QTRY_VERIFY(!confirm());QVERIFY(!session.busy());QVERIFY(catalog.assets().isEmpty());QVERIFY(QFileInfo::exists(original));}
        main.dropLocalPaths({original});auto* dialog=confirm();QVERIFY(dialog);QTest::qWait(180);
        auto* keep=dialog->findChild<QPushButton*>("importKeepOriginals");QVERIFY(keep);
        QDir().mkpath("build/originals-ui");QVERIFY(renderControl(dialog).save("build/originals-ui/"+locale+(light?"-light.png":"-dark.png")));
        for(auto* button:{dialog->cancelButton(),keep,dialog->confirmButton()}){QVERIFY(button->width()>=button->fontMetrics().horizontalAdvance(button->text())+16);hoverControl(button,true);renderControl(button);hoverControl(button,false);button->setFocus();renderControl(button);button->setEnabled(false);renderControl(button);button->setEnabled(true);}
        keep->click();QTRY_VERIFY(!confirm());QTRY_VERIFY(!session.busy());QCOMPARE(catalog.assets().size(),1);QVERIFY(QFileInfo::exists(original));
        main.dropLocalPaths({original});dialog=confirm();QVERIFY(dialog);dialog->confirmButton()->click();QTRY_VERIFY(!confirm());QTRY_VERIFY(!session.busy());QCOMPARE(catalog.assets().size(),2);QVERIFY(!QFileInfo::exists(original));
        session.undoStack()->undo();QTRY_VERIFY(!session.hasPendingOperations());QVERIFY(QFileInfo::exists(original));QCOMPARE(catalog.assets().size(),1);
        main.importPaths({original});QVERIFY(!confirm());QTRY_VERIFY(!session.busy());QVERIFY(QFileInfo::exists(original));QCOMPARE(catalog.assets().size(),2);main.exitFromTray();
    }catch(const std::exception& e){QFAIL(e.what());}}

    void xhsSeparateAudio_data() {QTest::addColumn<bool>("owned");QTest::newRow("owned")<<true;QTest::newRow("mapped")<<false;}
    void xhsSeparateAudio() {try {
        using namespace Foldera;QFETCH(bool,owned);QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
        QVERIFY(QFile::copy(":/test/videos/playback.mp4",temp.filePath("source.mp4")));
        QProcess split;split.start(biliFfmpeg(),{"-hide_banner","-loglevel","error","-nostdin","-y","-i",temp.filePath("source.mp4"),
            "-map","0:v:0","-c:v","copy","-an",temp.filePath("video.mp4"),"-map","0:a:0","-c:a","copy","-vn",temp.filePath("audio.m4a")});
        QVERIFY(split.waitForFinished(10000));QCOMPARE(split.exitCode(),0);
        Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        if(!owned){catalog.execute("UPDATE roots SET managed=0 WHERE id=?",{root});catalog.commit();}
        QJsonObject note{{"type","video"},{"title","Split note"},{"noteId","67201234567890abcdef1234"},{"source","https://www.xiaohongshu.com/explore/67201234567890abcdef1234"},
            {"urls",QJsonArray{"https://sns-video-v6.xhscdn.com/fail.mp4","https://sns-video-v6.xhscdn.com/video.m4s"}},
            {"audioUrls",QJsonArray{"https://sns-video-v6.xhscdn.com/bad.m4a","https://sns-video-v6.xhscdn.com/audio.m4a"}}};
        int transfers=0;const XhsTransport network=[&](const QUrl& url,const QString& destination,qint64,const FileTask& task){
            task.check();++transfers;if(url.path()=="/fail.mp4")throw Error("Simulated CDN failure");QFile::remove(destination);
            if(url.path()=="/bad.m4a"){QFile invalid(destination);if(!invalid.open(QIODevice::WriteOnly))throw Error("Cannot write fixture");invalid.write("not an audio track");}
            else if(!QFile::copy(temp.filePath(url.path().endsWith(".m4a")?"audio.m4a":"video.mp4"),destination))throw Error("Cannot copy fixture");return QUrl();
        };
        QVERIFY(xhsNote(note));const auto result=downloadXiaohongshu(catalog,note,root,{}, {},network);QCOMPARE(result.value("count").toInt(),1);QCOMPARE(transfers,4);
        const auto rows=catalog.assets({{"root_id",root}});QCOMPARE(rows.size(),1);const auto stored=catalog.pathFor(rows.first());
        QMediaPlayer player;player.setSource(QUrl::fromLocalFile(stored));QTRY_VERIFY(player.duration()>0);QVERIFY(player.hasVideo());QVERIFY(player.hasAudio());QCOMPARE(player.videoTracks().size(),1);QCOMPARE(player.audioTracks().size(),1);player.setSource({});
        auto invalid=note;invalid["audioUrls"]=QJsonArray{"https://127.0.0.1/private"};QVERIFY(!xhsNote(invalid));
        invalid["audioUrls"]="not an array";QVERIFY(!xhsNote(invalid));invalid=note;invalid["type"]="image";QVERIFY(!xhsNote(invalid));
        auto failed=note;failed["audioUrls"]=QJsonArray{"https://sns-video-v6.xhscdn.com/bad.m4a"};
        QVERIFY_THROWS_EXCEPTION(Error,downloadXiaohongshu(catalog,failed,root,{}, {},network));QCOMPARE(catalog.assets().size(),1);
        bool cancelled=false;FileTask task;task.cancelled=[&]{return cancelled;};task.phase=[&](int phase){if(phase==2)cancelled=true;};
        QVERIFY_THROWS_EXCEPTION(Error,downloadXiaohongshu(catalog,note,root,{},task,network));QCOMPARE(catalog.assets().size(),1);
    }catch(const std::exception& error){QFAIL(error.what());}}

    void xhsLiveDownload() {try {
        const auto descriptor=qEnvironmentVariable("RIPO_XHS_REAL_DESCRIPTOR");if(descriptor.isEmpty())QSKIP("Requires a local, authenticated note descriptor");
        QFile input(descriptor);QVERIFY(input.open(QIODevice::ReadOnly));const auto note=QJsonDocument::fromJson(input.readAll()).object();QVERIFY(Foldera::xhsNote(note));
        QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        const auto result=Foldera::downloadXiaohongshu(catalog,note,root,{});QCOMPARE(result.value("count").toInt(),1);
        const auto assets=catalog.assets({{"root_id",root}});QCOMPARE(assets.size(),1);const auto row=assets.first();QCOMPARE(row.value("source"),note.value("source"));
        const auto stored=catalog.pathFor(row);QVERIFY(QFileInfo(stored).size()>0);
        if(note.value("type")=="image") {const QImage image(stored);QVERIFY(!image.isNull());qInfo()<<"LIVE_NOTE image dimensions"<<image.size()<<"bytes"<<QFileInfo(stored).size();}
        else {
            const auto metadata=Foldera::inspectVideo(stored,false);QVERIFY(metadata.duration>0);
            QMediaPlayer player;player.setSource(QUrl::fromLocalFile(stored));QTRY_VERIFY(player.duration()>0);QVERIFY(player.hasVideo());
            if(note.contains("audioUrls")){QVERIFY(player.hasAudio());QCOMPARE(player.audioTracks().size(),1);}
            qInfo()<<"LIVE_NOTE video dimensions"<<metadata.size<<"duration_ms"<<metadata.duration<<"audio_tracks"<<player.audioTracks().size()<<"bytes"<<QFileInfo(stored).size();player.setSource({});
        }
        const auto output=qEnvironmentVariable("RIPO_XHS_REAL_OUTPUT");if(!output.isEmpty()){QFile::remove(output);QVERIFY(QFile::copy(stored,output));}
    }catch(const std::exception& error){QFAIL(error.what());}}

    void xhsDownloadImportAndBoundaries_data() {
        QTest::addColumn<bool>("owned");QTest::newRow("owned")<<true;QTest::newRow("mapped")<<false;
    }
    void xhsDownloadImportAndBoundaries() {try {
        using namespace Foldera;QFETCH(bool,owned);QTemporaryDir temp;QDir().mkpath(temp.filePath("library"));
        Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        if(!owned){catalog.execute("UPDATE roots SET managed=0 WHERE id=?",{root});catalog.commit();}
        catalog.createFolder(root,{},"Notes");
        QJsonObject note{{"type","image"},{"title","A note"},{"noteId","67201234567890abcdef1234"},{"source","https://www.xiaohongshu.com/explore/67201234567890abcdef1234?xsec_token=access"},{"urls",QJsonArray{"https://sns-img-bd.xhscdn.com/first.jpg"}}};
        int transfers=0;bool video=false;
        const XhsTransport network=[&](const QUrl& url,const QString& dest,qint64 limit,const FileTask& task){
            ++transfers;if(!xhsMediaUrl(url))throw Error("Invalid fixture URL");Q_UNUSED(limit);
            if(video&&!url.path().endsWith("cover.jpg")){QFile::remove(dest);if(!QFile::copy(":/test/videos/playback.mp4",dest))throw Error("Fixture copy failed");}
            else {QImage image(32,24,QImage::Format_RGB32);image.fill(Qt::red);if(!image.save(dest,"JPG"))throw Error("Fixture save failed");}
            task.transfer(QFileInfo(dest).size(),QFileInfo(dest).size());return QUrl();
        };
        QVERIFY(xhsNote(note));const auto result=downloadXiaohongshu(catalog,note,root,"Notes",{},network);QCOMPARE(result.value("count").toInt(),1);QCOMPARE(transfers,1);
        auto rows=catalog.assets({{"root_id",root}});QCOMPARE(rows.size(),1);QCOMPARE(rows.first().value("kind").toString(),QString("image"));QCOMPARE(rows.first().value("rel_path").toString(),QString("Notes/A note.jpg"));QCOMPARE(rows.first().value("source"),note.value("source"));QVERIFY(QFileInfo::exists(catalog.pathFor(rows.first())));
        QCOMPARE(rows.first().value("storage_path").toString().startsWith("images/"),owned);
        note["type"]="video";note["urls"]=QJsonArray{"https://sns-video-bd.xhscdn.com/video.mp4"};note["coverUrl"]="https://sns-img-bd.xhscdn.com/cover.jpg";video=true;
        QCOMPARE(downloadXiaohongshu(catalog,note,root,"Notes",{},network).value("count").toInt(),1);rows=catalog.assets({{"kind","video"}});QCOMPARE(rows.size(),1);QVERIFY(QFileInfo::exists(catalog.pathFor(rows.first())));QVERIFY(inspectVideo(catalog.pathFor(rows.first()),false).duration>0);
        QCOMPARE(transfers,3);const auto preview=QImage(QDir(catalog.dataDirectory).filePath("thumbs/"+rows.first().value("thumb").toString()));QVERIFY(!preview.isNull());QVERIFY(preview.pixelColor(preview.rect().center()).red()>240);
        auto invalidCover=note;invalidCover["coverUrl"]="https://evil.test/cover.jpg";QVERIFY(!xhsNote(invalidCover));
        const int before=transfers;QVERIFY_THROWS_EXCEPTION(Error,downloadXiaohongshu(catalog,note,root,"Deleted",{},network));QCOMPARE(transfers,before);
        FileTask cancel;cancel.cancelled=[] {return true;};QVERIFY_THROWS_EXCEPTION(Error,downloadXiaohongshu(catalog,note,root,"Notes",cancel,network));QCOMPARE(transfers,before);
        QVERIFY_THROWS_EXCEPTION(Error,downloadXiaohongshu(catalog,note,root,"Notes",{},[](const QUrl&,const QString&,qint64,const FileTask&){return QUrl("https://evil.test/video.mp4");}));
        for(const auto& url:{"https://xhscdn.com.evil.test/v","http://sns-video-bd.xhscdn.com/v","https://user@xhscdn.com/v","https://127.0.0.1/v","https://xhscdn.com:8443/v"})QVERIFY(!xhsMediaUrl(QUrl(url)));
        note["noteId"]="ffffffffffffffffffffffff";QVERIFY(!xhsNote(note));QCOMPARE(catalog.assets().size(),2);
    }catch(const std::exception& e){QFAIL(e.what());}}
    void biliLinkBoundariesAndParts() {
        using namespace Foldera;
        QCOMPARE(biliVideoLink("https://www.bilibili.com/video/BV1xx411c7mD/?p=2&spm_id_from=abc"),QString("https://www.bilibili.com/video/BV1xx411c7mD/?p=2"));
        QCOMPARE(biliVideoLink("https://space.bilibili.com/123/lists/456?type=season"),QString("https://www.bilibili.com/lists/123?sid=456&type=season"));
        for(const auto& url:{"https://www.bilibili.com.evil.test/video/BV1xx411c7mD","https://user@www.bilibili.com/video/BV1xx411c7mD","https://www.bilibili.com/video/BV1xx411c7mD?p=0","https://www.bilibili.com/video/BV1xx411c7mD?p=9999999"})QVERIFY(biliVideoLink(url).isEmpty());
        QVERIFY(!biliTrustedUrl(QUrl("http://test.bilivideo.com/v"),true));QVERIFY(!biliTrustedUrl(QUrl("https://test.bilivideo.com.evil.test/v"),true));QVERIFY(biliTrustedUrl(QUrl("https://test.bilivideo.com/v"),true));
        QVERIFY(biliTrustedUrl(QUrl("https://account.bilibili.com/h5-app/passport/login/scan")));
        BiliFixture mock;BilibiliClient client({},mock.transport());const auto list=client.resolve("https://www.bilibili.com/video/BV1xx411c7mD");QCOMPARE(list.value("choices").toArray().size(),2);QCOMPARE(mock.calls.size(),1);
        const auto exact=client.resolve("https://b23.tv/Example");QCOMPARE(exact.value("cid").toInt(),202);QVERIFY(!exact.contains("choices"));QVERIFY_THROWS_EXCEPTION(Error,client.resolve("https://www.bilibili.com/video/BV1xx411c7mD?p=3"));
        const auto collection=client.resolve("https://space.bilibili.com/123/lists/456?type=season");QCOMPARE(collection.value("choices").toArray().size(),1);QVERIFY(collection.value("choices").toArray().first().toObject().value("link").toString().endsWith("?p=1"));
    }
    void biliCollectionClampedPagination() {
        using namespace Foldera;int requests=0;BilibiliClient client({},[&](const QUrl& url,const QByteArray&,const QString&,qint64,const FileTask&){++requests;const auto page=QUrlQuery(url).queryItemValue("page_num").toInt();const auto bvid=page==1?"BV1xx411c7mD":"BV17x411w7KC";const QJsonObject data{{"meta",QJsonObject{{"name","Collection"}}},{"archives",QJsonArray{QJsonObject{{"title",QString("Episode %1").arg(page)},{"bvid",bvid}}}},{"page",QJsonObject{{"total",2},{"size",1}}}};return BiliResponse{QJsonDocument(QJsonObject{{"code",0},{"data",data}}).toJson(),{}, {}};});const auto result=client.resolve("https://www.bilibili.com/lists/123?sid=456&type=season");QCOMPARE(requests,2);QCOMPARE(result.value("choices").toArray().size(),2);
    }
    void biliWbiSigningAndCredentials() {
        using namespace Foldera;const auto url=biliSignedUrl(QUrl("https://api.bilibili.com/test?foo=114&bar=514&baz=1919810"),"7cd084941338484aae1ad9425b84077c","4932caff0ff746eab6f01bf08b70ac45",1702204169);
        QCOMPARE(QUrlQuery(url).queryItemValue("w_rid"),QString("6149fdadf571698ca7e6a567265cd0ee"));
        QTemporaryDir temp;const QByteArray cookie="SESSDATA=test%2Cvalue; bili_jct=csrf";biliSaveLogin(temp.path(),cookie);QCOMPARE(biliReadLogin(temp.path()),cookie);QFile file(temp.filePath("bilibili-login.dat"));QVERIFY(file.open(QIODevice::ReadOnly));QVERIFY(!file.readAll().contains(cookie));file.close();biliSaveLogin(temp.path(),{});QVERIFY(!QFileInfo::exists(file.fileName()));
        const auto extracted=biliLoginCookies({{"url","https://www.bilibili.com/?SESSDATA=abc%2Cdef&bili_jct=csrf&irrelevant=secret"}},{});QVERIFY(extracted.contains("SESSDATA=abc%2Cdef"));QVERIFY(!extracted.contains("irrelevant"));
        QVERIFY_THROWS_EXCEPTION(Error,biliLoginCookies({},{}));
    }
    void biliQualityAndSubtitleValidation() {
        using namespace Foldera;BiliFixture mock;auto data=mock.play;auto dash=data.value("dash").toObject();auto videos=dash.value("video").toArray();auto higher=videos.first().toObject();higher["id"]=120;higher["codecs"]="hev1.1";videos.append(higher);dash["video"]=videos;data["dash"]=dash;QCOMPARE(BilibiliClient::selectStreams(data).value("video").toObject().value("id").toInt(),120);
        data["is_preview"]=1;QVERIFY_THROWS_EXCEPTION(Error,BilibiliClient::selectStreams(data));data.remove("is_preview");data["drm_tech_type"]=2;QVERIFY_THROWS_EXCEPTION(Error,BilibiliClient::selectStreams(data));
        QCOMPARE(biliSrt({QJsonObject{{"from",1.2},{"to",2.34},{"content","Hello <world>"}}}),QString("1\n00:00:01,200 --> 00:00:02,340\nHello &lt;world&gt;\n\n"));QVERIFY_THROWS_EXCEPTION(Error,biliSrt({QJsonObject{{"from",2},{"to",1},{"content","broken"}}}));
    }
    void biliDownloadMuxImportAndCancel() {try {
        using namespace Foldera;QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));QVERIFY(QDir().mkpath(temp.filePath("other")));Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();catalog.createFolder(root,{},"Target");const auto other=catalog.openLibrary(temp.filePath("other")).value("id").toInteger();Q_UNUSED(other);
        BiliFixture mock;mock.clip=temp.filePath("source.mp4");QVERIFY(QFile::copy(":/test/videos/playback.mp4",mock.clip));BilibiliClient client("SESSDATA=mock",mock.transport());
        mock.cover=temp.filePath("cover.jpg");QImage cover(160,90,QImage::Format_RGB32);cover.fill(Qt::green);QVERIFY(cover.save(mock.cover));mock.view["pic"]="https://i0.hdslb.com/cover.jpg";
        const auto result=client.download(catalog,"https://www.bilibili.com/video/BV1xx411c7mD?p=2",root,"Target");QCOMPARE(result.value("count").toInt(),1);QCOMPARE(mock.transfers,3);const auto rows=catalog.assets({{"root_id",root}});QCOMPARE(rows.size(),1);QCOMPARE(rows.first().value("kind").toString(),QString("video"));QVERIFY(rows.first().value("rel_path").toString().startsWith("Target/"));QVERIFY(rows.first().value("source").toString().endsWith("?p=2"));
        const auto preview=QImage(QDir(catalog.dataDirectory).filePath("thumbs/"+rows.first().value("thumb").toString()));QVERIFY(!preview.isNull());QVERIFY(preview.pixelColor(preview.rect().center()).green()>240);
        for(const auto& call:mock.calls)if(call.contains("/playurl")||call.contains("/wbi/v2"))QCOMPARE(QUrlQuery(QUrl(call)).queryItemValue("cid"),QString("202"));QCOMPARE(catalog.assets({{"root_id",other}}).size(),0);
        VideoPlayer player(temp.filePath("settings.ini"));player.resize(800,600);player.show();player.open(catalog.pathFor(rows.first()),"Downloaded video");auto* combo=player.findChild<QComboBox*>("videoSubtitles");QTRY_COMPARE_WITH_TIMEOUT(combo->count(),2,10000);QCOMPARE(player.findChild<QMediaPlayer*>()->activeSubtitleTrack(),0);combo->setCurrentIndex(0);QMetaObject::invokeMethod(combo,"activated",Q_ARG(int,0));QCOMPARE(player.findChild<QMediaPlayer*>()->activeSubtitleTrack(),-1);player.release();
        const auto transfers=mock.transfers;QVERIFY_THROWS_EXCEPTION(Error,client.download(catalog,"https://www.bilibili.com/video/BV1xx411c7mD?p=1",root,"Deleted"));QCOMPARE(mock.transfers,transfers);
        bool cancel=false;FileTask task;task.cancelled=[&]{return cancel;};mock.onTransfer=[&]{cancel=true;};QVERIFY_THROWS_EXCEPTION(Error,client.download(catalog,"https://www.bilibili.com/video/BV1xx411c7mD?p=1",root,"Target",task));QCOMPARE(catalog.assets({{"root_id",root}}).size(),1);QVERIFY(QFileInfo::exists(mock.clip));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void biliLiveQrGeneration() {
        if(!qEnvironmentVariableIsSet("RIPO_BILI_LIVE"))QSKIP("Explicit network verification only");
        using namespace Foldera;QTemporaryDir temp;std::unique_ptr<QWidget> page(createBilibiliAccount(temp.path()));page->resize(640,600);page->show();page->findChild<QPushButton*>("biliLogin")->click();auto* qr=page->findChild<QLabel*>("biliQrCode");QTRY_VERIFY2_WITH_TIMEOUT(!qr->pixmap().isNull(),qPrintable(page->findChild<QLabel*>("biliAccountStatus")->text()),10000);QVERIFY(!QFileInfo::exists(temp.filePath("bilibili-login.dat")));page->hide();QVERIFY(qr->pixmap().isNull());
    }
    void biliLivePublicDownload() {
        if(!qEnvironmentVariableIsSet("RIPO_BILI_LIVE"))QSKIP("Explicit network verification only");
        using namespace Foldera;QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();try{BilibiliClient client;const auto result=client.download(catalog,"https://www.bilibili.com/video/BV17x411w7KC?p=1",root,{});QCOMPARE(result.value("count").toInt(),1);const auto rows=catalog.assets({{"root_id",root}});QCOMPARE(rows.size(),1);const auto info=Foldera::inspectVideo(catalog.pathFor(rows.first()));QVERIFY(info.duration>0);QVERIFY(info.size.width()>0);}catch(const std::exception& error){QFAIL(error.what());}
    }
    void downloadBarHidesWhenQueueFinishes() {
        using namespace Foldera;Theme::apply(false);
        QWidget owner;auto* layout=new QHBoxLayout(&owner);auto* center=new DownloadCenter;layout->addWidget(center);owner.show();
        QVERIFY(center->isHidden());const int first=center->add("First","Library"),second=center->add("Second","Library");QVERIFY(!center->isHidden());
        center->findChild<QPushButton*>("biliDownloadsButton")->click();QCoreApplication::processEvents();
        auto* panel=owner.findChild<QWidget*>("biliDownloadsWindow");QVERIFY(panel);QVERIFY(panel->isVisible());
        auto pending=center->task(second,{});pending.phase(1);pending.transfer(100,100);
        center->finish(first);QVERIFY(!center->isHidden());
        center->finish(second);QVERIFY(center->isHidden());QVERIFY(panel->isVisible());
        // Worker callbacks already in the event queue must not bring a completed bar back.
        QCoreApplication::processEvents();QVERIFY(center->isHidden());
        const int next=center->add("Next","Library");QVERIFY(!center->isHidden());
        auto task=center->task(next,{});task.progress("Downloading");QCoreApplication::processEvents();
        center->finish(next,"Failed");QVERIFY(center->isHidden());
        const int cancelled=center->add("Cancelled","Library");QVERIFY(!center->isHidden());
        panel->findChildren<QPushButton*>("biliCancelDownload").last()->click();
        QVERIFY(center->task(cancelled,{}).cancelled());center->finish(cancelled,"Cancelled");QVERIFY(center->isHidden());
        panel->close();QTest::qWait(180);
    }
    void thumbnailSliderHasTransparentBackground() {
        using namespace Foldera;QApplication::setStyle("Fusion");
        const auto output=qEnvironmentVariable("RIPO_FOOTER_REVIEW");if(!output.isEmpty())QDir().mkpath(output);
        for(bool light:{false,true}) {
            Theme::apply(light);QWidget footer;footer.resize(200,40);auto* box=new QHBoxLayout(&footer);box->setContentsMargins(16,4,16,4);
            auto* slider=new QSlider(Qt::Horizontal);slider->setObjectName("thumbnailSize");slider->setFixedWidth(115);slider->setRange(132,340);slider->setValue(182);box->addWidget(slider);
            footer.show();QCoreApplication::processEvents();
            for(const auto state:QStringList{"normal","hover","pressed","disabled","focus"}) {
                slider->setEnabled(state!="disabled");hoverControl(slider,state=="hover");slider->clearFocus();
                if(state=="pressed")QTest::mousePress(slider,Qt::LeftButton);
                if(state=="focus")slider->setFocus(Qt::TabFocusReason);
                QCoreApplication::processEvents();const auto image=renderControl(&footer);
                for(const int y:{1,slider->height()-2})QCOMPARE(image.pixelColor(slider->mapTo(&footer,QPoint(slider->width()/2,y))),QColor(Theme::color("bg")));
                if(!output.isEmpty())QVERIFY(image.save(QDir(output).filePath(QString("footer-%1-%2.png").arg(light?"light":"dark",state))));
                if(state=="pressed")QTest::mouseRelease(slider,Qt::LeftButton);
            }
        }Theme::apply(false);
    }
    void biliPartPickerAndDownloadUi() {
        using namespace Foldera;QTemporaryDir temp;QJsonObject resolved{{"title","A collection title with a long description"},{"choices",QJsonArray{QJsonObject{{"title","First episode"},{"link","first"}},QJsonObject{{"title","Second episode"},{"link","second"}}}}};const auto output=qEnvironmentVariable("RIPO_BILI_REVIEW");if(!output.isEmpty())QDir().mkpath(output);
        for(bool light:{false,true})for(const auto& locale:QStringList{"zh-Hans","de","fr","ru","ja","ko"}) {initializeUiLanguage(locale);Theme::apply(light);QWidget parent;parent.resize(800,600);DialogWindows dialogs(&parent);QPointer<QDialog> picker=createBilibiliPartPicker(resolved,&parent);int accepted=0;dialogs.present(picker,[&]{++accepted;},{700,570});QTest::qWait(180);QVERIFY(picker->isWindow());auto* list=picker->findChild<QListWidget*>("biliPartList");auto* all=picker->findChild<QCheckBox*>("biliSelectAll");auto* accept=picker->findChild<QPushButton*>("biliDownloadSelected");QVERIFY(!accept->isEnabled());all->click();QCOMPARE(list->item(0)->checkState(),Qt::Checked);QCOMPARE(list->item(1)->checkState(),Qt::Checked);list->item(1)->setCheckState(Qt::Unchecked);QCOMPARE(all->checkState(),Qt::PartiallyChecked);QVERIFY(accept->isEnabled());if(!output.isEmpty())renderControl(picker).save(QDir(output).filePath(QString("picker-%1-%2.png").arg(light?"light":"dark",locale)));picker->reject();QTest::qWait(180);QCOMPARE(accepted,0);
            std::unique_ptr<QWidget> account(createBilibiliAccount(temp.path()));account->resize(610,520);account->show();QCoreApplication::processEvents();QVERIFY(account->findChild<QPushButton*>("biliLogin")->isEnabled());if(!output.isEmpty())renderControl(account.get()).save(QDir(output).filePath(QString("account-%1-%2.png").arg(light?"light":"dark",locale)));account->hide();
            DownloadCenter center;const auto id=center.add("A selected video · P2", "Library / Videos");center.resize(340,40);center.show();auto task=center.task(id,{});task.phase(1);task.progress(I18n::text("bili.video_transfer"));task.transfer(40LL*1024*1024,100LL*1024*1024);QCoreApplication::processEvents();center.findChild<QPushButton*>("biliDownloadsButton")->click();QCoreApplication::processEvents();auto* window=center.window()->findChild<QWidget*>("biliDownloadsWindow");QVERIFY(window);QVERIFY(window->isWindow());if(!output.isEmpty())renderControl(window).save(QDir(output).filePath(QString("downloads-%1-%2.png").arg(light?"light":"dark",locale)));window->findChild<QPushButton*>("biliCancelDownload")->click();QVERIFY(task.cancelled());center.finish(id,I18n::text("bili.cancelled"));window->close();QTest::qWait(180);
        }initializeUiLanguage("zh-Hans");Theme::apply(false);
    }

    void nativeAudioFormats_data() {
        QTest::addColumn<QString>("ext");
        for(const auto& ext:QStringList{"mp3","wav","flac","m4a","aac","ogg","oga","opus","wma","aif","aiff","alac"})
            QTest::newRow(ext.toUtf8().constData())<<ext;
    }
    void nativeAudioFormats() {
        QFETCH(QString,ext);QTemporaryDir temp;
        const auto clip=temp.filePath("sample."+ext);QVERIFY(QFile::copy(":/test/audio/sample."+ext,clip));
        QCOMPARE(Foldera::mediaKind(ext.toUpper()),QString("audio"));
        QSettings settings(temp.filePath("settings.ini"),QSettings::IniFormat);settings.setValue("video/muted",true);settings.sync();
        Foldera::VideoPlayer player(temp.filePath("settings.ini"));player.resize(800,600);player.show();player.open(clip,"sample."+ext,true);
        auto* media=player.findChild<QMediaPlayer*>();auto* play=player.findChild<QToolButton*>("videoPlay");
        QTRY_VERIFY2_WITH_TIMEOUT(play->isEnabled(),qPrintable(media->errorString()),10000);
        QVERIFY(media->hasAudio());QVERIFY(media->duration()>3500);QVERIFY(media->playbackState()!=QMediaPlayer::PlayingState);
        QCOMPARE(media->position(),0);QVERIFY(player.findChild<QSlider*>("videoTimeline")->isEnabled());
        QVERIFY(!player.findChild<QComboBox*>("videoSubtitles")->isVisible());
        QVERIFY(!player.findChild<QToolButton*>("videoCenterPlay")->isVisible());
        play->click();QTRY_COMPARE(media->playbackState(),QMediaPlayer::PlayingState);QTRY_VERIFY(media->position()>100);
        play->click();QTRY_COMPARE(media->playbackState(),QMediaPlayer::PausedState);
        player.release();QVERIFY(media->source().isEmpty());QCOMPARE(media->playbackState(),QMediaPlayer::StoppedState);
    }
    void audioImportPreviewAndLifecycle() {try {
        using namespace Foldera;QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
        QStringList sources;for(const auto& ext:{"mp3","flac"}) {const auto name=QString("sample.")+ext;const auto file=temp.filePath(name);QVERIFY(QFile::copy(":/test/audio/"+name,file));sources.append(file);}
        Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        catalog.createFolder(root,{},"Music");FileOperations files(catalog);
        QCOMPARE(files.importFiles(sources,temp.filePath("library/Music"),root).value("count").toInt(),2);
        auto rows=catalog.assets({{"root_id",root},{"folder","Music"},{"kind","audio"},{"sort","name"},{"ascending",true}});
        QCOMPARE(rows.size(),2);QCOMPARE(catalog.basicAssets({{"root_id",root},{"kind","audio"}}).size(),2);
        for(const auto& row:rows) {QCOMPARE(row.value("kind").toString(),QString("audio"));QVERIFY(row.value("storage_path").toString().startsWith("images/"));QVERIFY(QFileInfo::exists(catalog.pathFor(row)));QCOMPARE(row.value("width").toInt(),0);}
        for(const auto& source:sources)QVERIFY(QFileInfo::exists(source));
        const auto repairedId=rows.first().value("id");catalog.execute("UPDATE assets SET kind='' WHERE id=?",{repairedId});
        catalog.execute("DELETE FROM catalog_repairs WHERE name='audio-kind-20261105'");catalog.commit();
        {Catalog reopened(temp.filePath("data"));QCOMPARE(reopened.asset(repairedId.toInteger()).value("kind").toString(),QString("audio"));}
        QCOMPARE(catalog.asset(repairedId.toInteger()).value("rel_path"),rows.first().value("rel_path"));
        QSettings settings(temp.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("video/muted",true);settings.sync();
        PreviewPane pane(catalog,rows,0);pane.resize(900,650);pane.show();
        auto* embedded=pane.findChild<VideoPlayer*>();QVERIFY(embedded);QVERIFY(!embedded->isWindow());QVERIFY(embedded->isVisible());
        auto* media=embedded->findChild<QMediaPlayer*>();auto* play=embedded->findChild<QToolButton*>("videoPlay");
        QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);QVERIFY(media->playbackState()!=QMediaPlayer::PlayingState);
        auto* surface=embedded->findChild<QWidget*>("videoSurface");
        QTest::mouseClick(surface,Qt::LeftButton);QTRY_COMPARE(media->playbackState(),QMediaPlayer::PlayingState);
        QTRY_VERIFY(media->position()>100);QTest::keyClick(surface,Qt::Key_Space);QTRY_COMPARE(media->playbackState(),QMediaPlayer::PausedState);
        QTest::keyClick(surface,Qt::Key_End);QVERIFY(media->position()>=media->duration()-100);QTest::keyClick(surface,Qt::Key_Home);QCOMPARE(media->position(),0);
        auto* speed=embedded->findChild<QComboBox*>("videoSpeed");speed->setCurrentIndex(speed->findData(1.5));QCOMPARE(media->playbackRate(),1.5);
        auto* loop=embedded->findChild<QToolButton*>("videoLoop");loop->click();QCOMPARE(media->loops(),QMediaPlayer::Infinite);loop->click();QCOMPARE(media->loops(),QMediaPlayer::Once);
        embedded->togglePlayback();QTRY_COMPARE(media->playbackState(),QMediaPlayer::PlayingState);
        auto* timeline=embedded->findChild<QSlider*>("videoTimeline");
        QTest::mousePress(timeline,Qt::LeftButton,Qt::NoModifier,QPoint(timeline->width()/2,timeline->height()-12));
        QTRY_COMPARE(media->playbackState(),QMediaPlayer::PausedState);
        QTest::mouseRelease(timeline,Qt::LeftButton,Qt::NoModifier,QPoint(timeline->width()/2,timeline->height()-12));
        QTRY_COMPARE(media->playbackState(),QMediaPlayer::PlayingState);QTRY_VERIFY(media->position()>1800);
        pane.navigate(1);QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);QVERIFY(media->playbackState()!=QMediaPlayer::PlayingState);QCOMPARE(media->position(),0);
        QTRY_VERIFY(surface->accessibleDescription().contains("Nightfall"));QVERIFY(surface->accessibleDescription().contains("Ripo Ensemble"));
        auto* audio=embedded->findChild<QAudioOutput*>();QVERIFY(audio->isMuted());QTest::keyClick(surface,Qt::Key_M);QVERIFY(!audio->isMuted());QTest::keyClick(surface,Qt::Key_M);QVERIFY(audio->isMuted());
        media->setPosition(media->duration()-200);embedded->togglePlayback();QTRY_COMPARE_WITH_TIMEOUT(media->mediaStatus(),QMediaPlayer::EndOfMedia,3000);
        embedded->togglePlayback();QTRY_COMPARE(media->playbackState(),QMediaPlayer::PlayingState);QTRY_VERIFY(media->position()<1000);
        pane.hide();QTRY_COMPARE(media->playbackState(),QMediaPlayer::PausedState);pane.show();QCOMPARE(media->playbackState(),QMediaPlayer::PausedState);
        pane.release();QVERIFY(media->source().isEmpty());
        const auto video=temp.filePath("video.mp4");QVERIFY(QFile::copy(":/test/videos/playback.mp4",video));embedded->open(video,"video.mp4");
        QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);QVERIFY(media->hasVideo());
        embedded->open(sources.first(),"sample.mp3",true);QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);QVERIFY(media->playbackState()!=QMediaPlayer::PlayingState);
        QFile broken(temp.filePath("broken.mp3"));QVERIFY(broken.open(QIODevice::WriteOnly));broken.write("broken");broken.close();
        embedded->open(broken.fileName(),"broken.mp3",true);auto* retry=embedded->findChild<QPushButton*>("videoRetry");QTRY_VERIFY_WITH_TIMEOUT(retry->isVisible(),10000);
        QCOMPARE(embedded->findChild<QLabel*>("videoMessage")->text(),I18n::text("audio.error_detail"));QVERIFY(!play->isEnabled());
        QVERIFY(QFile::remove(broken.fileName()));QVERIFY(QFile::copy(sources.first(),broken.fileName()));retry->click();
        QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);QVERIFY(!embedded->findChild<QToolButton*>("videoCenterPlay")->isVisible());embedded->release();
    }catch(const std::exception& e){QFAIL(e.what());}}
    void audioPlayerArtworkAndLayout() {
        using namespace Foldera;QTemporaryDir temp;const auto output=qEnvironmentVariable("RIPO_AUDIO_REVIEW");if(!output.isEmpty())QDir().mkpath(output);
        for(const auto& ext:{"mp3","wav"})QVERIFY(QFile::copy(QString(":/test/audio/sample.")+ext,temp.filePath(QString("sample.")+ext)));
        for(bool light:{false,true})for(const auto& locale:QStringList{"zh-Hans","de","fr","ru","ja","ko"}) {
            initializeUiLanguage(locale);Theme::apply(light);VideoPlayer player(temp.filePath(locale+".ini"));player.resize(900,620);player.show();
            for(const auto& ext:{"mp3","wav"}) {
                player.open(temp.filePath(QString("sample.")+ext),QString::fromUtf8("A long music filename — 长标题与音乐.mp3"),true);
                auto* play=player.findChild<QToolButton*>("videoPlay");QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);
                auto* surface=player.findChild<QWidget*>("videoSurface");
                if(QString(ext)=="mp3") {QTRY_VERIFY(surface->accessibleDescription().contains("Nightfall"));QVERIFY(surface->accessibleDescription().contains("Quiet sessions"));QVERIFY(!player.findChild<QMediaPlayer*>()->metaData().value(QMediaMetaData::ThumbnailImage).value<QImage>().isNull()||!player.findChild<QMediaPlayer*>()->metaData().value(QMediaMetaData::CoverArtImage).value<QImage>().isNull());}
                else {QVERIFY(surface->accessibleDescription().contains(I18n::text("audio.local_track")));QVERIFY(surface->accessibleDescription().contains(QString::fromUtf8("长标题与音乐")));QVERIFY(!surface->accessibleDescription().contains("Nightfall"));}
                for(const auto size:{QSize(900,620),QSize(420,620),QSize(620,330)}) {
                    player.resize(size);QCoreApplication::processEvents();QCOMPARE(player.size(),size);
                    auto* dock=player.findChild<QFrame*>("videoControls");QVERIFY(player.rect().contains(dock->geometry()));
                    for(auto* child:dock->findChildren<QWidget*>())if(child->isVisibleTo(dock))QVERIFY2(dock->rect().contains(QRect(child->mapTo(dock,QPoint()),child->size())),qPrintable(child->objectName()));
                    QVERIFY(surface->height()>=100);const auto image=renderControl(&player);QVERIFY(!image.isNull());
                    if(!output.isEmpty())QVERIFY(image.save(QDir(output).filePath(QString("audio-%1-%2-%3-%4x%5.png").arg(light?"light":"dark",locale,ext).arg(size.width()).arg(size.height()))));
                }
            }
        }initializeUiLanguage("zh-Hans");Theme::apply(false);
    }

    void videoCoversAppearInGalleryAndRebuild() {try {
        using namespace Foldera;QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));
        Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        const auto clip=temp.filePath("opening.mp4");QProcess encode;
        encode.start(biliFfmpeg(),{"-hide_banner","-loglevel","error","-y","-f","lavfi","-i","color=c=red:s=320x180:r=10:d=0.2","-f","lavfi","-i","color=c=blue:s=320x180:r=10:d=1.8","-filter_complex","[0:v][1:v]concat=n=2:v=1:a=0","-c:v","libx264","-pix_fmt","yuv420p",clip});
        QVERIFY(encode.waitForFinished(15000));QCOMPARE(encode.exitCode(),0);
        const auto local=catalog.ownFile(root,clip,"Local.mp4");
        const auto info=QtConcurrent::run([clip]{return inspectVideo(clip);}).result();QVERIFY(!info.poster.isNull());QVERIFY(info.poster.pixelColor(info.poster.rect().center()).red()>230);
        const auto platform=catalog.ownFile(root,clip,"Platform.mp4","https://www.bilibili.com/video/BV1xx411c7mD?p=1");
        QImage cover(240,320,QImage::Format_RGB32);cover.fill(Qt::green);QVERIFY(cover.save(temp.filePath("cover.png")));QVERIFY(saveVideoCover(catalog,platform,temp.filePath("cover.png")));
        const auto saved=catalog.asset(platform.value("id").toInteger());QVERIFY(!saved.value("thumb").toString().isEmpty());
        // Simulate a lost global thumbnail cache. The platform cover stays with the library.
        QDir(QDir(catalog.dataDirectory).filePath("thumbs")).removeRecursively();QDir().mkpath(QDir(catalog.dataDirectory).filePath("thumbs"));
        for(const bool light:{false,true}) {
            Theme::apply(light);GalleryView view(catalog);view.resize(700,420);view.setPureMode(true);QSignalSpy ready(&view,&GalleryView::thumbnailReady);view.show();view.load({{"root_id",root},{"sort","name"},{"ascending",true}});
            QTRY_VERIFY_WITH_TIMEOUT(([&]{QSet<QString> names;for(const auto& event:ready)names.insert(event[0].toString());return names.size()==2;})(),15000);QTest::qWait(220);
            QSet<qint64> shown;const auto frame=renderControl(view.viewport());
            const auto output=qEnvironmentVariable("RIPO_FOOTER_REVIEW");if(!output.isEmpty()){QDir().mkpath(output);frame.save(QDir(output).filePath(light?"video-covers-light.png":"video-covers-dark.png"));}
            for(int i=0;i<view.allRows().size();++i) {
                const auto row=view.allRows()[i];const auto id=row.value("id").toInteger();shown.insert(id);
                const auto rect=view.visualRect(view.model()->index(i,0));const auto color=frame.pixelColor(rect.center());
                if(id==local.value("id").toInteger())QVERIFY2(color.red()>200&&color.blue()<60,"Local video must display its first red frame, not its later blue frames or MP4 placeholder");
                else QVERIFY2(color.green()>200&&color.red()<60,"Platform video must display its green cover, not a decoded video frame");
            }
            QCOMPARE(shown.size(),2);QVERIFY(frame.save(temp.filePath(light?"gallery-light.png":"gallery-dark.png")));
        }
        const auto destination=QDir(catalog.dataDirectory).filePath("thumbs/"+saved.value("thumb").toString());
        for(const auto& file:QDir(QFileInfo(destination).absolutePath()).entryList({QFileInfo(destination).fileName()+"*"},QDir::Files))QFile::remove(QFileInfo(destination).absolutePath()+'/'+file);
        QFile damaged(destination);QVERIFY(damaged.open(QIODevice::WriteOnly));damaged.write("broken cache");damaged.close();
        GalleryView rebuilt(catalog);rebuilt.resize(700,420);QSignalSpy ready(&rebuilt,&GalleryView::thumbnailReady);rebuilt.show();rebuilt.load({{"root_id",root}});QTRY_VERIFY_WITH_TIMEOUT(ready.size()>=2,15000);QVERIFY(!QImage(destination).isNull());
        // Restoring the same library into a fresh catalog still uses its platform cover.
        Catalog restored(temp.filePath("restored-data"));const auto restoredRoot=restored.openLibrary(temp.filePath("library")).value("id");const auto restoredRows=restored.assets({{"root_id",restoredRoot}});QCOMPARE(restoredRows.size(),2);
        const auto recovered=readThumbnailLayer(catalog.pathFor(saved),"video",160);QVERIFY(!recovered.isNull());QVERIFY(recovered.pixelColor(recovered.rect().center()).green()>240);Theme::apply(false);
    }catch(const std::exception& e){QFAIL(e.what());}}

    void videoRealMediaCoverPreview() {try {
        const auto source=qEnvironmentVariable("RIPO_REAL_VIDEO"),cover=qEnvironmentVariable("RIPO_REAL_COVER");
        if(source.isEmpty()||cover.isEmpty())QSKIP("Explicit local real-media verification only");
        using namespace Foldera;QTemporaryDir temp;QVERIFY(QDir().mkpath(temp.filePath("library")));Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        const auto local=catalog.ownFile(root,source,"Local first frame.mp4");const auto platform=catalog.ownFile(root,source,"Platform cover.mp4");QVERIFY(saveVideoCover(catalog,platform,cover));
        GalleryView view(catalog);view.resize(900,520);QSignalSpy ready(&view,&GalleryView::thumbnailReady);view.show();view.load({{"root_id",root}});
        QTRY_VERIFY_WITH_TIMEOUT(([&]{QSet<QString> names;for(const auto& event:ready)names.insert(event[0].toString());return names.size()==2;})(),15000);QTest::qWait(200);
        for(const auto& row:catalog.assets({{"root_id",root}})) {
            const QImage image(QDir(catalog.dataDirectory).filePath("thumbs/"+row.value("thumb").toString()));QVERIFY(!image.isNull());QVERIFY(row.value("width").toInt()>0);QVERIFY(row.value("height").toInt()>0);
        }
        const auto output=qEnvironmentVariable("RIPO_FOOTER_REVIEW");if(!output.isEmpty()){QDir().mkpath(output);QVERIFY(renderControl(view.viewport()).save(QDir(output).filePath("video-real-covers.png")));}
        qInfo()<<"REAL_VIDEO_COVERS"<<QFileInfo(source).size()<<"bytes, cover"<<QImage(cover).size();
    }catch(const std::exception& e){QFAIL(e.what());}}

    void nativeVideoPlaybackAndLifecycle() {try {
        QTemporaryDir temp;const auto clip=temp.filePath("sample.mp4"),silent=temp.filePath("silent.webm");
        QVERIFY(QFile::copy(":/test/videos/playback.mp4",clip));QVERIFY(QFile::copy(":/test/videos/silent.webm",silent));
        const auto metadata=QtConcurrent::run([clip]{return Foldera::inspectVideo(clip);}).result();
        QVERIFY(!metadata.poster.isNull());QCOMPARE(metadata.size,QSize(320,180));QVERIFY(metadata.duration>=3900);
        const auto poster=temp.filePath("poster.webp");const auto info=QtConcurrent::run([clip,poster]{return Foldera::inspectMedia(clip,poster,"video");}).result();
        QCOMPARE(info.value("width").toInt(),320);QVERIFY(QFileInfo::exists(poster));
        Foldera::VideoPlayer player(temp.filePath("settings.ini"));player.resize(900,640);player.show();player.open(clip,"Motion study.mp4");
        auto* media=player.findChild<QMediaPlayer*>();auto* play=player.findChild<QToolButton*>("videoPlay");auto* timeline=player.findChild<QSlider*>("videoTimeline");
        QVERIFY(media&&play&&timeline);QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);QCOMPARE(media->playbackState(),QMediaPlayer::PausedState);
        QVERIFY(media->hasVideo());QVERIFY(media->hasAudio());QVERIFY(media->duration()>=3900);QVERIFY(timeline->isEnabled());
        auto* surface=player.findChild<QWidget*>("videoSurface");QVERIFY(surface);QTest::mouseClick(surface,Qt::LeftButton);QTRY_COMPARE(media->playbackState(),QMediaPlayer::PlayingState);
        QTRY_VERIFY(media->position()>150);QTest::keyClick(surface,Qt::Key_Space);QTRY_COMPARE(media->playbackState(),QMediaPlayer::PausedState);
        const auto paused=media->position();QTest::qWait(150);QVERIFY(qAbs(media->position()-paused)<100);
        QTest::mousePress(timeline,Qt::LeftButton,Qt::NoModifier,QPoint(timeline->width()*3/4,timeline->height()-12));
        QTest::mouseRelease(timeline,Qt::LeftButton,Qt::NoModifier,QPoint(timeline->width()*3/4,timeline->height()-12));
        QTRY_VERIFY(qAbs(media->position()-3000)<300);QCOMPARE(media->playbackState(),QMediaPlayer::PausedState);
        player.togglePlayback();QTRY_COMPARE(media->playbackState(),QMediaPlayer::PlayingState);
        QTest::mousePress(timeline,Qt::LeftButton,Qt::NoModifier,QPoint(timeline->width()/4,timeline->height()-12));
        QTRY_COMPARE(media->playbackState(),QMediaPlayer::PausedState);
        QTest::mouseRelease(timeline,Qt::LeftButton,Qt::NoModifier,QPoint(timeline->width()/4,timeline->height()-12));
        QTRY_COMPARE(media->playbackState(),QMediaPlayer::PlayingState);player.togglePlayback();
        auto* audio=player.findChild<QAudioOutput*>();QVERIFY(audio);QTest::keyClick(surface,Qt::Key_M);QVERIFY(audio->isMuted());QTest::keyClick(surface,Qt::Key_M);QVERIFY(!audio->isMuted());
        auto* volume=player.findChild<QSlider*>("videoVolume");volume->setValue(30);QVERIFY(qAbs(audio->volume()-.3f)<.01);
        auto* speed=player.findChild<QComboBox*>("videoSpeed");speed->setCurrentIndex(speed->findData(1.5));QCOMPARE(media->playbackRate(),1.5);
        auto* repeat=player.findChild<QToolButton*>("videoLoop");repeat->click();QCOMPARE(media->loops(),QMediaPlayer::Infinite);repeat->click();QCOMPARE(media->loops(),QMediaPlayer::Once);
        media->setPosition(media->duration()-200);player.togglePlayback();QTRY_COMPARE_WITH_TIMEOUT(media->mediaStatus(),QMediaPlayer::EndOfMedia,3000);
        player.togglePlayback();QTRY_COMPARE(media->playbackState(),QMediaPlayer::PlayingState);QTRY_VERIFY(media->position()<1000);
        player.hide();QTRY_COMPARE(media->playbackState(),QMediaPlayer::PausedState);player.show();QCOMPARE(media->playbackState(),QMediaPlayer::PausedState);
        player.open(silent,"Silent.webm");QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);QCOMPARE(media->playbackState(),QMediaPlayer::PausedState);QVERIFY(!media->hasAudio());QVERIFY(!player.findChild<QToolButton*>("videoMute")->isEnabled());
        QFile broken(temp.filePath("broken.mp4"));QVERIFY(broken.open(QIODevice::WriteOnly));broken.write("invalid video");broken.close();
        player.open(broken.fileName(),"Broken.mp4");QTRY_VERIFY_WITH_TIMEOUT(player.findChild<QPushButton*>("videoRetry")->isVisible(),10000);QVERIFY(!play->isEnabled());QVERIFY(!timeline->isEnabled());
        if(!qEnvironmentVariable("RIPO_VIDEO_REVIEW").isEmpty())QVERIFY(renderControl(&player).save(QDir(qEnvironmentVariable("RIPO_VIDEO_REVIEW")).filePath("error-state.png")));
        // Retry really reloads the repaired source instead of leaving the failed decoder attached.
        QVERIFY(QFile::remove(broken.fileName()));QVERIFY(QFile::copy(clip,broken.fileName()));player.findChild<QPushButton*>("videoRetry")->click();QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);
        player.release();QVERIFY(media->source().isEmpty());QCOMPARE(media->playbackState(),QMediaPlayer::StoppedState);QVERIFY(!play->isEnabled());
        QVERIFY(QDir().mkpath(temp.filePath("library")));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();
        auto first=catalog.ownFile(root,clip,"Films/sample.mp4");QImage image(40,30,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(temp.filePath("photo.png")));catalog.ownFile(root,temp.filePath("photo.png"),"Photo.png");
        QCOMPARE(catalog.assets({{"kind","video"}}).size(),1);QCOMPARE(catalog.basicAssets({{"root_id",root},{"kind","video"}}).first().value("kind").toString(),QString("video"));
        auto rows=catalog.assets({{"sort","name"},{"ascending",true}});int index=0;while(rows[index].value("kind")!="video")++index;
        Foldera::PreviewPane pane(catalog,rows,index);pane.resize(900,650);pane.show();auto* embedded=pane.findChild<Foldera::VideoPlayer*>();QVERIFY(embedded);auto* decoder=embedded->findChild<QMediaPlayer*>();
        QCOMPARE(embedded->findChild<QToolButton*>("videoCenterPlay")->width(),Foldera::Theme::metric("video_center_play_size"));QCOMPARE(embedded->findChild<QToolButton*>("videoPlay")->width(),Foldera::Theme::metric("video_play_size"));
        QTRY_VERIFY_WITH_TIMEOUT(embedded->findChild<QToolButton*>("videoPlay")->isEnabled(),10000);
        if(!qEnvironmentVariable("RIPO_VIDEO_REVIEW").isEmpty())QVERIFY(renderControl(&pane).save(QDir(qEnvironmentVariable("RIPO_VIDEO_REVIEW")).filePath("embedded-preview.png")));
        pane.setFocus();QTest::keyClick(&pane,Qt::Key_Space);QTRY_COMPARE(decoder->playbackState(),QMediaPlayer::PlayingState);
        pane.navigate(index==0?1:-1);QVERIFY(decoder->source().isEmpty());QCOMPARE(decoder->playbackState(),QMediaPlayer::StoppedState);QVERIFY(!embedded->isVisible());QVERIFY(QFileInfo::exists(clip));
    }catch(const std::exception& e){QFAIL(e.what());}}
    void videoPlayerThemeAndLayout() {
        QTemporaryDir temp;const auto clip=temp.filePath("sample.mp4");QVERIFY(QFile::copy(":/test/videos/playback.mp4",clip));
        const auto output=qEnvironmentVariable("RIPO_VIDEO_REVIEW");if(!output.isEmpty())QDir().mkpath(output);
        for(bool light:{false,true}) {
            for(const auto& locale:QStringList{"zh-Hans","de","fr","ru","ja","ko"}) {
                Foldera::initializeUiLanguage(locale);Foldera::Theme::apply(light);
                Foldera::VideoPlayer player(temp.filePath(locale+".ini"));player.resize(920,620);player.show();player.open(clip,QString::fromUtf8("Motion study — 运动与色彩.mp4"));
                auto* play=player.findChild<QToolButton*>("videoPlay");QTRY_VERIFY_WITH_TIMEOUT(play->isEnabled(),10000);
                for(const int width:{920,420}) {
                    player.resize(width,620);QCoreApplication::processEvents();QCOMPARE(player.width(),width);
                    auto* dock=player.findChild<QFrame*>("videoControls");QVERIFY(dock);QVERIFY(player.rect().contains(dock->geometry()));
                    for(auto* child:dock->findChildren<QWidget*>())if(child->isVisibleTo(dock)) {const QRect rect(child->mapTo(dock,QPoint()),child->size());QVERIFY2(dock->rect().contains(rect),qPrintable(child->objectName()));}
                    player.findChild<QWidget*>("videoSurface")->setFocus();Foldera::Theme::state(play,"keyboardFocus",false);QCoreApplication::processEvents();
                    const auto normal=renderControl(play);hoverControl(play,true);QTest::qWait(170);const auto hover=renderControl(play);QVERIFY(normal!=hover);hoverControl(play,false);QTest::qWait(170);
                    QTest::mousePress(play,Qt::LeftButton);const auto pressed=renderControl(play);QVERIFY(pressed!=normal);QTest::mouseRelease(play,Qt::LeftButton);player.togglePlayback();
                    play->setEnabled(false);const auto disabled=renderControl(play);QVERIFY(disabled!=normal);play->setEnabled(true);
                    QFocusEvent focusEvent(QEvent::FocusIn,Qt::TabFocusReason);QApplication::sendEvent(play,&focusEvent);QCoreApplication::processEvents();const auto focus=renderControl(play);QVERIFY(focus!=normal);play->clearFocus();
                    const auto review=renderControl(&player);QVERIFY(!review.isNull());
                    if(!output.isEmpty())QVERIFY(review.save(QDir(output).filePath(QString("%1-%2-%3.png").arg(light?"light":"dark",locale).arg(width))));
                }
            }
        }
        Foldera::initializeUiLanguage("zh-Hans");Foldera::Theme::apply(false);
    }
    void nativeAnimatedGifAndSvgPreview() {
        QTemporaryDir temp;QDir().mkpath(temp.filePath("library"));auto write=[&](const QString& name,const QByteArray& bytes){QFile file(temp.filePath("library/"+name));QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(bytes),bytes.size());};
        write("animation.gif",QByteArray::fromBase64("R0lGODlhAgACAIEAAP8AAAAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQACAAAACwAAAAAAgACAAAIBgABCAQQEAAh+QQBCAABACwAAAAAAgACAIEAAP8AAAAAAAAAAAAIBgABCAQQEAA7"));
        write("vector.svg","<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100\" height=\"50\"><rect width=\"100\" height=\"50\" fill=\"red\"/></svg>");
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id");
        for(const auto& name:{"animation.gif","vector.svg"}) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,?,?,1)",{root,name,name,QFileInfo(name).suffix(),Foldera::mediaKind(QFileInfo(name).suffix())});catalog.commit();
        auto rows=catalog.assets({{"sort","name"},{"ascending",true}});QCOMPARE(rows.size(),2);
        Foldera::PreviewPane pane(catalog,rows);pane.resize(800,600);pane.show();
        auto* stack=pane.findChild<QStackedWidget*>();QVERIFY(stack);auto* canvas=qobject_cast<QGraphicsView*>(stack->currentWidget());QVERIFY(canvas);
        QTRY_VERIFY_WITH_TIMEOUT(foldera_canvas_movie(canvas)!=nullptr,3000);
        auto* movie=static_cast<QMovie*>(foldera_canvas_movie(canvas));QCOMPARE(movie->state(),QMovie::Running);
        QSignalSpy frames(movie,&QMovie::frameChanged);QTRY_VERIFY_WITH_TIMEOUT(frames.count()>=3,2000);
        QPointer<QMovie> oldMovie=movie;pane.navigate(1);QVERIFY(foldera_canvas_movie(canvas)==nullptr);QTRY_VERIFY(oldMovie.isNull());
        QTRY_VERIFY_WITH_TIMEOUT(!static_cast<QGraphicsPixmapItem*>(canvas->scene()->items().first())->pixmap().isNull(),3000);
        pane.navigate(-1);QTRY_VERIFY_WITH_TIMEOUT(foldera_canvas_movie(canvas)!=nullptr,3000);
        pane.release();QVERIFY(foldera_canvas_movie(canvas)==nullptr);
    }
    void nativePreviewImageAndMetadata() {
        QTemporaryDir temp;QDir().mkpath(temp.filePath("library"));QImage image(200,100,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(temp.filePath("library/image.png")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id");catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'image.png','image.png','png','image',1)",{root});catalog.commit();auto rows=catalog.assets();
        Foldera::PreviewPane pane(catalog,rows);pane.resize(900,600);pane.show();auto* stack=pane.findChild<QStackedWidget*>();QVERIFY(stack);QCOMPARE(QString(stack->currentWidget()->metaObject()->className()),QString("ImageCanvas"));auto* canvas=qobject_cast<QGraphicsView*>(stack->currentWidget());QVERIFY(canvas);QTRY_VERIFY_WITH_TIMEOUT(!static_cast<QGraphicsPixmapItem*>(canvas->scene()->items().first())->pixmap().isNull(),3000);QVERIFY(!pane.findChild<QWidget*>("previewToolbar"));QSignalSpy transform(&pane,&Foldera::PreviewPane::transformRequested);int op=0;for(const auto name:{"previewRotate","previewFlipVertical","previewFlipHorizontal"}) {auto* button=pane.findChild<QToolButton*>(name);QVERIFY(button);QTest::mouseClick(button,Qt::LeftButton);QCOMPARE(transform.last()[0].toLongLong(),pane.currentId());QCOMPARE(transform.last()[1].toInt(),op++);}for(auto* button:pane.findChildren<QPushButton*>()) QVERIFY(button->text()!="1:1");QSignalSpy back(&pane,&Foldera::PreviewPane::exitRequested);QTest::mouseClick(canvas->viewport(),Qt::LeftButton);QCOMPARE(back.count(),0);QTest::mouseClick(canvas->viewport(),Qt::RightButton);QContextMenuEvent context(QContextMenuEvent::Mouse,canvas->viewport()->rect().center(),canvas->viewport()->mapToGlobal(canvas->viewport()->rect().center()));QApplication::sendEvent(canvas->viewport(),&context);QVERIFY(context.isAccepted());QTRY_COMPARE(back.count(),1);QTest::keyClick(&pane,Qt::Key_Escape);QCOMPARE(back.count(),2);pane.release();
    }
    void nativeClipboardPixelsAndWebLinks() {
        QMimeData mime;mime.setHtml("<img src='https://example.com/a.png?x=1&amp;y=2'>");mime.setText("https://example.com/a.png?x=1&y=2 https://example.com/b.png。");const auto links=Foldera::ClipboardImages::links(mime);QCOMPARE(links.join('\n'),QStringList({"https://example.com/a.png?x=1&y=2","https://example.com/b.png"}).join('\n'));
        QTemporaryDir temp;QDir().mkpath(temp.filePath("library"));Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();Foldera::ClipboardImage pixels;pixels.name=QStringLiteral("剪贴板图片");pixels.image=QImage(20,30,QImage::Format_RGB32);pixels.image.fill(Qt::blue);const auto imported=Foldera::ClipboardImages::importImages(catalog,{pixels},temp.filePath("library"),root);QCOMPARE(imported.value("count").toInt(),1);QCOMPARE(catalog.assets().size(),1);QCOMPARE(catalog.assets().first().value("width").toInt(),20);
        QByteArray encoded;QBuffer buffer(&encoded);buffer.open(QIODevice::WriteOnly);pixels.image.save(&buffer,"PNG");QTcpServer server;QVERIFY(server.listen(QHostAddress::LocalHost,0));connect(&server,&QTcpServer::newConnection,&server,[&]{while(server.hasPendingConnections()) {auto* socket=server.nextPendingConnection();connect(socket,&QTcpSocket::readyRead,socket,[socket,encoded]{auto request=socket->readAll();const auto body=request.startsWith("GET /bad")?QByteArray("not an image"):encoded;socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: "+QByteArray::number(body.size())+"\r\nConnection: close\r\n\r\n"+body);socket->disconnectFromHost();});connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);}});
        const auto url=QString("http://127.0.0.1:%1/").arg(server.serverPort());Foldera::ClipboardImage good{url+"good.png","",{}},bad{url+"bad","",{}};const auto result=Foldera::ClipboardImages::importImages(catalog,{good,bad},temp.filePath("library"),root);QCOMPARE(result.value("count").toInt(),1);QCOMPARE(result.value("errors").toArray().size(),1);auto web=catalog.assets({{"query","good"}});QCOMPARE(web.size(),1);QCOMPARE(web.first().value("source").toString(),url+"good.png");Foldera::FileOperations(catalog).undoImport(result);QCOMPARE(catalog.assets().size(),1);
    }
    void standaloneScanWithoutPythonCallbacks() {
        QTemporaryDir temp;QDir().mkpath(temp.filePath("library/sub"));QImage image(320,180,QImage::Format_RGB32);image.fill(QColor("#d03d3d"));QVERIFY(image.save(temp.filePath("library/sub/red.png")));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id");const QJsonObject request{{"data",temp.filePath("data")},{"roots",QJsonArray{root}},{"lazy",false}};const auto encoded=QJsonDocument(request).toJson(QJsonDocument::Compact);auto* scan=foldera_scan_create();auto* raw=foldera_scan_run(scan,encoded.constData(),nullptr,nullptr,nullptr);const auto result=QJsonDocument::fromJson(static_cast<char*>(raw)).object();foldera_free(raw);foldera_scan_destroy(scan);QVERIFY2(result.value("errors").toArray().isEmpty(),QJsonDocument(result).toJson().constData());QCOMPARE(result.value("updated").toInt(),1);const auto rows=catalog.assets();QCOMPARE(rows.size(),1);QCOMPARE(rows.first().value("width").toInt(),320);QCOMPARE(rows.first().value("height").toInt(),180);QVERIFY(!rows.first().value("thumb").toString().isEmpty());QCOMPARE(rows.first().value("palette").toArray().first().toString(),QString("#d03d3d"));QVERIFY(catalog.folderPaths(root.toInteger()).contains("sub"));
    }
    void nativeInlineEditorAndNoteTarget() {
        QWidget parent;parent.resize(500,300);parent.show();auto* editor=new Foldera::InlineNameEditor(&parent,"old",[]{return QRect(10,20,250,26);},[](const QString& value){if(value.isEmpty()) throw Foldera::Error("Name required");});QSignalSpy accepted(editor,&Foldera::InlineNameEditor::accepted),invalid(editor,&Foldera::InlineNameEditor::invalid);editor->clear();QTest::keyClick(editor,Qt::Key_Return);QCOMPARE(invalid.count(),1);QCOMPARE(accepted.count(),0);editor->setText(QStringLiteral("新名称"));QTest::keyClick(editor,Qt::Key_Return);QCOMPARE(accepted.count(),1);QCOMPARE(accepted.first().first().toString(),QStringLiteral("新名称"));
        QTemporaryDir temp;Foldera::Catalog catalog(temp.filePath("data"));Foldera::Inspector inspector(catalog);QSignalSpy edits(&inspector,&Foldera::Inspector::editRequested);QJsonObject first{{"id",1},{"name","first.png"},{"rating",0},{"tags",QJsonArray()},{"palette",QJsonArray()},{"note",""}};QJsonObject second=first;second["id"]=2;second["name"]="second.png";inspector.setRows({first});auto* note=inspector.findChild<QPlainTextEdit*>();QVERIFY(note);note->setPlainText("pending for first");inspector.setRows({second});QCoreApplication::processEvents();QCOMPARE(edits.count(),1);QCOMPARE(edits.first()[0].value<QJsonArray>().first().toInt(),1);QCOMPARE(edits.first()[2].value<QJsonValue>().toString(),QString("pending for first"));inspector.flush();QCOMPARE(edits.count(),1);
    }
    void searchIncludesDescendantsRegardlessOfFolderDisplayOptions() {
        QTemporaryDir temp;const auto path=temp.filePath("library");QVERIFY(QDir().mkpath(path));Foldera::MainWindow main(temp.filePath("data"));auto& catalog=main.librarySession().catalog;const auto root=catalog.openLibrary(path).value("id").toInteger();
        for(const auto& folder:QStringList{"Parent","Parent/Child","Outside"}) catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{root,folder});
        for(const auto& relative:QStringList{"Parent/direct.png","Parent/Child/needle.png","Outside/needle.png"}) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,?,'png','image',1)",{root,relative,QFileInfo(relative).fileName()});catalog.commit();
        for(bool basic:{false,true}) for(bool hide:{false,true}) {
            QJsonObject filter{{"root_id",root},{"folder","Parent"},{"direct_children",true},{"hide_subfolders",hide},{"_basic",basic},{"query","needle"}};const auto rows=catalog.displayRows(filter,Foldera::Theme::color("muted"));QCOMPARE(rows.size(),1);QCOMPARE(catalog.asset(rows.first().value("id").toInteger()).value("rel_path").toString(),QString("Parent/Child/needle.png"));QVERIFY(!rows.first().value("is_folder").toBool());
            filter.remove("folder");QCOMPARE(catalog.displayRows(filter,Foldera::Theme::color("muted")).size(),2);
        }
        main.activateLibrary(root,false);main.show();auto* hierarchy=main.findChild<QCheckBox*>("hierarchy");auto* hide=main.findChild<QCheckBox*>("hideSubfolders");auto* pure=main.findChild<QCheckBox*>("pureMode");auto* search=main.findChild<QLineEdit*>("search");auto* gallery=main.findChild<Foldera::GalleryView*>();QVERIFY(hierarchy&&hide&&pure&&search&&gallery);hierarchy->setChecked(true);hide->setChecked(true);pure->setChecked(true);search->setText("needle");
        QTRY_COMPARE(main.currentFilters().value("query").toString(),QString("needle"));QTRY_VERIFY(!gallery->isLoading());QCOMPARE(gallery->allRows().size(),2);QVERIFY(!main.currentFilters().value("direct_children").toBool());QVERIFY(hierarchy->isChecked());QVERIFY(hide->isChecked());QVERIFY(pure->isChecked());
        search->clear();QTRY_VERIFY(main.currentFilters().value("query").toString().isEmpty());QTRY_VERIFY(!gallery->isLoading());QVERIFY(main.currentFilters().value("direct_children").toBool());QVERIFY(main.currentFilters().value("hide_subfolders").toBool());QCOMPARE(gallery->allRows().size(),0);
    }
    void eagleConversionPreservesMetadataAndRollsBackFailures() {
        QTemporaryDir temp;const auto source=temp.filePath("Eagle.library"),target=temp.filePath("Ripo");QVERIFY(QDir().mkpath(source+"/images/A.info"));
        auto json=[](const QString& path,const QJsonObject& object) {QFile file(path);if(!file.open(QIODevice::WriteOnly)) return false;return file.write(QJsonDocument(object).toJson())>0;};
        QVERIFY(json(source+"/metadata.json",{{"folders",QJsonArray{QJsonObject{{"id","F"},{"name","绘画"},{"children",QJsonArray{QJsonObject{{"id","C"},{"name","收藏"}}}}}}}}));
        QImage image(80,40,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(source+"/images/A.info/art.png"));
        const QJsonObject item{{"name","art"},{"ext","png"},{"folders",QJsonArray{"F","C"}},{"tags",QJsonArray{"灵感","配色"}},{"star",4},{"url","https://example.com/art"},{"annotation","笔记"},{"width",80},{"height",40},{"btime",1700000000000.0},{"isDeleted",true}};QVERIFY(json(source+"/images/A.info/metadata.json",item));
        const auto originalMetadata=QFileInfo(source+"/images/A.info/metadata.json").size();auto result=Foldera::FileOperations::convertEagle(source,target);QCOMPARE(result.value("count").toInt(),2);QCOMPARE(result.value("originals").toInt(),1);QCOMPARE(QDir(target+"/images").entryList(QDir::Files).size(),2);QCOMPARE(QFileInfo(source+"/images/A.info/metadata.json").size(),originalMetadata);QVERIFY(QFileInfo::exists(source+"/images/A.info/art.png"));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(target).value("id").toInteger();QVERIFY(catalog.managed(root));QCOMPARE(catalog.folderPaths(root),QStringList({QStringLiteral("绘画"),QStringLiteral("绘画/收藏")}));const auto rows=catalog.assets({{"root_id",root},{"view","removed"}});QCOMPARE(rows.size(),2);for(const auto& row:rows) {QCOMPARE(row.value("rating").toInt(),4);QCOMPARE(row.value("tags").toArray().size(),2);QCOMPARE(row.value("source").toString(),QString("https://example.com/art"));QCOMPARE(row.value("note").toString(),QStringLiteral("笔记"));QCOMPARE(row.value("width").toInt(),80);QCOMPARE(row.value("added").toDouble(),1700000000.0);QFile copy(catalog.pathFor(row)),original(source+"/images/A.info/art.png");QVERIFY(copy.open(QIODevice::ReadOnly)&&original.open(QIODevice::ReadOnly));QCOMPARE(copy.readAll(),original.readAll());}
        QVERIFY(QFileInfo::exists(target+"/.cache/layout.bin"));QVERIFY_THROWS_EXCEPTION(Foldera::Error,Foldera::FileOperations::convertEagle(source,target));QVERIFY_THROWS_EXCEPTION(Foldera::Error,Foldera::FileOperations::convertEagle(source,source+"/nested"));
        const auto cancelled=temp.filePath("cancelled");QVERIFY(QDir().mkpath(cancelled));int checks=0;Foldera::FileTask task;task.cancelled=[&] {return ++checks>=5;};QVERIFY_THROWS_EXCEPTION(Foldera::Error,Foldera::FileOperations::convertEagle(source,cancelled,task));QVERIFY(QDir(cancelled).isEmpty());
        {
            Foldera::MainWindow main(temp.filePath("ui-data"));main.show();auto* button=main.findChild<QToolButton*>("libraryMenuButton");QVERIFY(button);QTimer::singleShot(0,&main,[&] {auto* menu=main.findChild<QMenu*>("librarySwitchMenu");if(menu) for(auto* action:menu->actions()) if(action->objectName()=="importEagleLibrary") {action->trigger();menu->close();break;}});QTest::mouseClick(button,Qt::LeftButton);
            auto* dialogs=main.findChild<Foldera::DialogWindows*>();QVERIFY(dialogs);auto* first=qobject_cast<QFileDialog*>(dialogs->currentDialog());QVERIFY(first);first->setDirectory(source);QVERIFY(QMetaObject::invokeMethod(first,"accept",Qt::DirectConnection));QTRY_VERIFY(dialogs->currentDialog()&&dialogs->currentDialog()!=first);auto* second=qobject_cast<QFileDialog*>(dialogs->currentDialog());QVERIFY(second);QVERIFY(second->windowTitle().contains(QStringLiteral("空文件夹")));const auto uiTarget=temp.filePath("ui-import");QVERIFY(QDir().mkpath(uiTarget));second->setDirectory(uiTarget);QVERIFY(QMetaObject::invokeMethod(second,"accept",Qt::DirectConnection));QTRY_VERIFY_WITH_TIMEOUT(main.librarySession().activeLibrary()>0&&!main.librarySession().busy(),5000);QVERIFY(main.librarySession().activeLibrary()>0);QVERIFY(main.librarySession().catalog.managed(main.librarySession().activeLibrary()));QCOMPARE(main.librarySession().catalog.assets({{"view","removed"}}).size(),2);
        }
        QVERIFY(QFile::remove(source+"/images/A.info/art.png"));const auto broken=temp.filePath("broken");QVERIFY_THROWS_EXCEPTION(Foldera::Error,Foldera::FileOperations::convertEagle(source,broken));QVERIFY(!QFileInfo::exists(broken));QVERIFY(QDir(temp.path()).entryList({".ripo-eagle-*"},QDir::Dirs|QDir::Hidden|QDir::NoDotAndDotDot).isEmpty());
    }
    void nativeGalleryAndUnicodeFolders() {
        QTemporaryDir temp;QDir().mkpath(temp.filePath("library/目录😀/child"));Foldera::Catalog catalog(temp.filePath("data"));auto root=catalog.openLibrary(temp.filePath("library")).value("id");
        catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{root,QStringLiteral("目录😀")});catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{root,QStringLiteral("目录😀/child")});
        catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,'direct.png','png','image',1)",{root,QStringLiteral("目录😀/direct.png")});catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,?,'deep.png','png','image',2)",{root,QStringLiteral("目录😀/child/deep.png")});catalog.commit();
        QJsonObject filters{{"root_id",root},{"folder",QStringLiteral("目录😀")},{"direct_children",true}};auto rows=catalog.assets(filters);QCOMPARE(rows.size(),1);QCOMPARE(rows.first().value("name").toString(),QString("direct.png"));
        auto displayed=catalog.displayRows(filters,"#a1a3a5");QCOMPARE(displayed.size(),2);QVERIFY(displayed.first().value("is_folder").toBool());
        Foldera::Theme::apply(false);QVERIFY(!Foldera::Theme::icon("folder").isNull());Foldera::GalleryView view(catalog);view.resize(900,600);view.load(filters);view.show();QTRY_VERIFY(!view.isLoading());QCOMPARE(view.model()->rowCount(),2);QVERIFY(view.visualRect(view.model()->index(0,0)).isValid());
        view.setCurrentIndex(view.model()->index(1,0));QCOMPARE(view.selectedRows().size(),1);view.load(filters);QCOMPARE(view.selectedRows().size(),1);view.setPureMode(false);QCOMPARE(view.viewMode(),QListView::IconMode);QVERIFY(view.isWrapping());
        QSignalSpy preview(&view,&Foldera::GalleryView::previewRequested);QTest::keyClick(&view,Qt::Key_Space);QCOMPARE(preview.count(),1);
    }
    void nativeFilesystemRollbackOnCatalogFailure() {
        QTemporaryDir temp;QDir().mkpath(temp.filePath("library/target"));QFile file(temp.filePath("library/a.png"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("original");file.close();
        Foldera::Catalog catalog(temp.filePath("data"));auto root=catalog.openLibrary(temp.filePath("library")).value("id");catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,added) VALUES(?,'a.png','a.png','png','image',1)",{root});catalog.commit();const auto id=catalog.assets().first().value("id");
        catalog.execute("CREATE TRIGGER reject_asset_update BEFORE UPDATE ON assets BEGIN SELECT RAISE(ABORT,'injected catalog failure'); END");Foldera::FileOperations ops(catalog);
        QJsonArray changes;changes.append(QJsonArray{id,"renamed.png"});QVERIFY_THROWS_EXCEPTION(Foldera::Error,ops.renameMany(changes));QVERIFY(QFileInfo::exists(temp.filePath("library/a.png")));QVERIFY(!QFileInfo::exists(temp.filePath("library/renamed.png")));QCOMPARE(catalog.asset(id.toInteger()).value("name").toString(),QString("a.png"));
        changes={};changes.append(QJsonArray{id,temp.filePath("library/target/a.png")});QVERIFY_THROWS_EXCEPTION(Foldera::Error,ops.moveMany(changes));QVERIFY(QFileInfo::exists(temp.filePath("library/a.png")));QVERIFY(!QFileInfo::exists(temp.filePath("library/target/a.png")));QVERIFY(!catalog.query("SELECT * FROM assets").isEmpty());
    }
    void standaloneCatalogAndFiles() {
        try {
        QTemporaryDir temp;QVERIFY(temp.isValid());QDir().mkpath(temp.filePath("library/sub"));
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id");
        auto create=[&](const QString& name,const QByteArray& content) {QFile file(temp.filePath("library/"+name));QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(content),content.size());};
        create("a.png","A");create("b.png","B");
        for(const auto& name:{"a.png","b.png"}) catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,size,mtime_ns,added) VALUES(?,?,?,'png','image',1,1793212345678901200,1700000000)",{root,name,name});catalog.commit();
        auto rows=catalog.assets();QCOMPARE(rows.size(),2);const auto a=rows[1].value("id"),b=rows[0].value("id");
        catalog.setTags(QJsonArray{a},{"100%","中文","UI","ui"});catalog.update({a},{{"rating",4},{"favorite",1},{"note","quiet design"}});
        QCOMPARE(catalog.assets({{"query","100% quiet"},{"rating",4}}).size(),1);QCOMPARE(catalog.assets({{"query","100_"}}).size(),0);QCOMPARE(catalog.asset(a.toInteger()).value("tags").toArray().size(),3);
        QCOMPARE(catalog.asset(a.toInteger()).value("mtime_ns").toInteger(),1793212345678901200LL);
        Foldera::FileOperations operations(catalog);QCOMPARE(operations.renameMany({QJsonArray{a,"b.png"},QJsonArray{b,"a.png"}}),2);
        QFile swapped(temp.filePath("library/a.png"));QVERIFY(swapped.open(QIODevice::ReadOnly));QCOMPARE(swapped.readAll(),QByteArray("B"));swapped.close();
        const auto moved=operations.moveMany(QJsonArray{QJsonValue(QJsonArray{a,temp.filePath("library/sub/b.png")})});QCOMPARE(moved.value("count").toInt(),1);QCOMPARE(catalog.asset(a.toInteger()).value("rating").toInt(),4);
        operations.moveMany(moved.value("undo").toArray(),false);QCOMPARE(catalog.asset(a.toInteger()).value("rel_path").toString(),QString("b.png"));
        operations.exportMetadata(catalog.assets(),temp.filePath("metadata.json"));catalog.setTags(QJsonArray{a},{"changed"});QCOMPARE(operations.importMetadata(temp.filePath("metadata.json")).value("imported").toInt(),2);QVERIFY(catalog.asset(a.toInteger()).value("tags").toArray().contains("100%"));
        catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,'sub')",{root});catalog.execute("INSERT INTO folder_settings(root_id,rel_path,color) VALUES(?,'sub','#ff0000')",{root});catalog.commit();
        operations.renameDirectory(root.toInteger(),"sub",QStringLiteral("子目录"));QVERIFY(QDir(temp.filePath("library/子目录")).exists());QCOMPARE(catalog.query("SELECT color FROM folder_settings WHERE root_id=? AND rel_path=?",{root,QStringLiteral("子目录")}).first().value("color").toString(),QString("#ff0000"));
        catalog.backup(temp.filePath("backup.sqlite3"));QVERIFY(QFileInfo::exists(temp.filePath("backup.sqlite3")));
        } catch(const std::exception& e) {QFAIL(e.what());}
    }
    void nativeImportRollbackAndPreservation() {
        QTemporaryDir temp;QDir().mkpath(temp.filePath("library"));QDir().mkpath(temp.filePath("outside/nested"));
        auto write=[&](const QString& path,const QByteArray& bytes) {QFile f(temp.filePath(path));QVERIFY(f.open(QIODevice::WriteOnly));f.write(bytes);};
        write("outside/nested/keep.png","original");write("outside/one.png","one");
        Foldera::Catalog catalog(temp.filePath("data"));const auto root=catalog.openLibrary(temp.filePath("library")).value("id").toInteger();Foldera::FileOperations ops(catalog);
        const auto result=ops.importFiles({temp.filePath("outside")},temp.filePath("library"),root);QCOMPARE(result.value("count").toInt(),2);QVERIFY(QFileInfo::exists(temp.filePath("outside/nested/keep.png")));
        const auto kept=catalog.assets({{"root_id",root},{"query","keep.png"}}).first();const auto keptPath=catalog.pathFor(kept);{QFile changed(keptPath);QVERIFY(changed.open(QIODevice::WriteOnly));changed.write("edited copy");}
        const auto undone=ops.undoImport(result);QCOMPARE(undone.value("removed").toInt(),1);QCOMPARE(undone.value("preserved").toInt(),1);QVERIFY(QFileInfo::exists(keptPath));
        Foldera::FileTask task;int checks=0;task.cancelled=[&]{return ++checks>3;};QVERIFY_THROWS_EXCEPTION(Foldera::Error,ops.importFiles({temp.filePath("outside")},temp.filePath("library"),root,task));QVERIFY(!QFileInfo::exists(temp.filePath("library/outside (2)")));
        QCOMPARE(Foldera::FileOperations::topFolders({"a/b","a","c"}),QStringList({"a","c"}));
    }
    void abi() {QCOMPARE(foldera_abi_version(),1);QCOMPARE(QString::fromUtf8(foldera_qt_version()),QString::fromUtf8(qVersion()));}
    void model() {
        auto* model=static_cast<QAbstractItemModel*>(foldera_model_create());
        QVERIFY(foldera_model_set(model,R"([{"id":1,"name":"原图.png","size":34,"width":120,"height":80,"mtime_ns":1793212345678901200,"root_path":"D:/素材","rel_path":"原图.png","tags":["中文"]}])"));
        QCOMPARE(model->rowCount(),1);QCOMPARE(model->data(model->index(0,0),Qt::DisplayRole).toString(),QStringLiteral("原图.png"));
        const auto row=model->data(model->index(0,0),Qt::UserRole+1).toMap();QCOMPARE(row.value("mtime_ns").toLongLong(),1793212345678901200LL);
        auto mime=std::unique_ptr<QMimeData>(model->mimeData({model->index(0,0)}));QVERIFY(mime->hasUrls());
        foldera_model_destroy(model);
    }
    void layout() {
        auto* gallery=foldera_gallery_create();
        QVERIFY(foldera_gallery_configure(gallery,R"({"rows":[{"width":1920,"height":1080},{"width":1000,"height":1600},{"width":1600,"height":1200}]})"));
        int sizes[6]={};QCOMPARE(foldera_gallery_layout(gallery,860,184,0,sizes,6),3);
        for(int i=0;i<3;++i) {QVERIFY(sizes[i*2]>0);QVERIFY(sizes[i*2+1]>62);}
        QCOMPARE(foldera_gallery_layout(gallery,860,184,0,sizes,2),-1);foldera_gallery_destroy(gallery);
    }
    void decode() {
        QTemporaryDir temp;QImage image(400,200,QImage::Format_RGB32);image.fill(Qt::red);const auto path=temp.filePath(QStringLiteral("中文.png"));QVERIFY(image.save(path));
        auto* decoded=static_cast<QImage*>(foldera_read_image(path.toUtf8().constData(),100,100,1));QCOMPARE(decoded->size(),QSize(100,50));foldera_image_destroy(decoded);
        decoded=static_cast<QImage*>(foldera_read_image(path.toUtf8().constData(),14000,14000,1));QCOMPARE(decoded->size(),QSize(400,200));foldera_image_destroy(decoded);
    }
    void readonlyQuery() {
        QTemporaryDir temp;const auto path=temp.filePath("catalog.sqlite3");
        {auto db=QSqlDatabase::addDatabase("QSQLITE","fixture");db.setDatabaseName(path);QVERIFY(db.open());QSqlQuery query(db);QVERIFY(query.exec("CREATE TABLE assets (id INTEGER PRIMARY KEY,mtime_ns INTEGER,name TEXT)"));QVERIFY(query.exec("INSERT INTO assets VALUES(1,1793212345678901200,'中文')"));}
        QSqlDatabase::removeDatabase("fixture");
        auto* data=foldera_query(path.toUtf8().constData(),"SELECT * FROM assets WHERE id=?","[1]");QVERIFY(data);
        const auto result=QJsonDocument::fromJson(static_cast<const char*>(data)).object();foldera_free(data);
        QVERIFY(result.value("ok").toBool());QCOMPARE(result.value("rows").toArray()[0].toObject().value("mtime_ns").toInteger(),1793212345678901200LL);
        data=foldera_query(path.toUtf8().constData(),"DELETE FROM assets","[]");const auto denied=QJsonDocument::fromJson(static_cast<const char*>(data)).object();foldera_free(data);QVERIFY(!denied.value("ok").toBool());
    }
};
namespace {
void prepareShutdownProbe() {
    QTimer::singleShot(0, qApp, [] {
        Foldera::MainWindow* main = nullptr;
        for (auto* widget : QApplication::topLevelWidgets())
            if ((main = qobject_cast<Foldera::MainWindow*>(widget))) break;
        if (!main) { QCoreApplication::exit(2); return; }
        for(auto* action:main->findChildren<QAction*>()) if(action->text()==QStringLiteral("设置")) {action->trigger();break;}
        auto* panel = main->findChild<QWidget*>("ripoSettingsWindow");
        if (!panel || !panel->isVisible()) { QCoreApplication::exit(3); return; }
        auto* dialogs = new Foldera::DialogWindows(panel);
        auto* form = new Foldera::OperationDialog(panel);
        form->setWindowTitle(QStringLiteral("关闭回归验证"));
        new QVBoxLayout(form);
        dialogs->present(form);
        QTimer::singleShot(200, main, &Foldera::MainWindow::exitFromTray);
    });
}
}
int main(int argc, char** argv) {
    if(Foldera::GalleryReader::isWorker(argc,argv))return Foldera::GalleryReader::runWorker(argc,argv);
    if (argc == 3 && QByteArray(argv[1]) == "--shutdown-probe") {
        qAddPreRoutine(prepareShutdownProbe);
        char option[] = "--data-dir";
        char* arguments[] = {argv[0], option, argv[2], nullptr};
        return Foldera::runApplication(3, arguments);
    }
    QApplication app(argc, argv);
    NativeTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "test_core.moc"
