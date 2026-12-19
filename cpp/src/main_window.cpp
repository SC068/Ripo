#include "ui_language.h"
#include "download_center.h"
#include "animated_menu.h"
#include "main_window.h"
#include "clipboard_images.h"
#include "ai_detection.h"
#include "ui_theme.h"
#include <QtCore/QJsonDocument>
#include <QtCore/QMimeData>
#include <QtGui/QClipboard>
#include <QtGui/QDesktopServices>
#include <QtGui/QShortcut>
#include "quick_notebook.h"
#include <QtGui/QPainter>
#include <QtConcurrent/QtConcurrentRun>
namespace Foldera {
namespace {
class BreadcrumbCurrent final:public QLabel {
public:using QLabel::QLabel;
    QSize sizeHint() const override {ensurePolished();return QSize(fontMetrics().horizontalAdvance(text())+18,28);}
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);painter.setPen(Qt::NoPen);painter.setBrush(QColor(Theme::color("hover")));painter.drawRoundedRect(rect().adjusted(0,0,-1,-1),5,5);
        painter.setPen(QColor(Theme::color("text")));painter.drawText(rect().adjusted(9,0,-9,0),Qt::AlignVCenter|Qt::AlignLeft,fontMetrics().elidedText(text(),Qt::ElideMiddle,qMax(0,width()-18)));
    }
};
QJsonObject itemData(QTreeWidgetItem *item) {
    return item ? item->data(0, Qt::UserRole).toJsonObject() : QJsonObject{};
}
QJsonObject keyFor(const QJsonObject &data) {
    const auto type = data.value("type").toString();
    if (type == "folder")
        return {{"type", type}, {"root_id", data.value("root_id")}, {"folder", data.value("folder")}};
    if (type == "tag" || type == "collection")
        return {{"type", type}, {"id", data.value("id")}};
    return {{"type", type}, {type == "view" ? "view" : "key", data.value(type == "view" ? "view" : "key")}};
}
bool textFocus() {
    auto *focus = QApplication::focusWidget();
    return qobject_cast<QLineEdit *>(focus) || qobject_cast<QTextEdit *>(focus) ||
           qobject_cast<QPlainTextEdit *>(focus) || qobject_cast<QAbstractSpinBox *>(focus);
}
QJsonArray rowIds(const Rows &rows) {
    QJsonArray result;
    for (const auto &row : rows)
        result.append(row.value("id"));
    return result;
}
QString parentPath(const QString &value) {
    const auto parent = QFileInfo(value).path();
    return parent == "." ? QString() : parent;
}
QString jsonKey(const QJsonObject &value) {
    return QString::fromUtf8(QJsonDocument(keyFor(value)).toJson(QJsonDocument::Compact));
}
class ActionCommand : public QUndoCommand {
    std::function<void()> reverse, forward;
    bool initial = true;

  public:
    ActionCommand(const QString &title, std::function<void()> undo, std::function<void()> redo)
        : QUndoCommand(title), reverse(std::move(undo)), forward(std::move(redo)) {}
    void undo() override { reverse(); }
    void redo() override {
        if (initial)
            initial = false;
        else
            forward();
    }
};
} // namespace
MainWindow::MainWindow(const QString &directory, QWidget *parent)
    : FramelessWindow(parent), session(directory, this),
      settings(directory + "/settings.ini", QSettings::IniFormat) {
    initializeUiLanguage(settings.value("ui/language","zh-Hans").toString());
    settings.remove("appearance/font_sizes");
    Theme::apply(settings.value("theme", "dark") == "light");
    setAcceptDrops(true);
    setWindowTitle(QStringLiteral("Ripo"));
    setWindowIcon(QIcon(":/foldera/app-icon.png"));
    resize(1536, 864);
    setMinimumSize(1060, 680);
    filters = {{"root_id", -1},
               {"view", "all"},
               {"sort", settings.value("sort", "added").toString()},
               {"ascending", settings.value("ascending", false).toBool()}};
    navKey = {{"type", "view"}, {"view", "all"}};
    refreshTimer.setSingleShot(true);
    refreshTimer.setInterval(60);
    searchTimer.setSingleShot(true);
    searchTimer.setInterval(180);
    watchTimer.setSingleShot(true);
    watchTimer.setInterval(1600);
    connect(&refreshTimer, &QTimer::timeout, this, [this] {
        if(gallery->isAnimatingRows()) {refreshTimer.start(16);return;}
        refreshTimer.setInterval(60);refresh();
    });
    connect(&searchTimer, &QTimer::timeout, this, [this] {
        filters["query"] = search->text().trimmed();
        refresh(false);
    });
    connect(&watcher, &QFileSystemWatcher::directoryChanged, this, [this] { watchTimer.start(); });
    auto autoScan = [this] {
        if(session.activeLibrary()&&!QFileInfo(currentLibrary().value("path").toString()).isDir()) {
            activateLibrary(0,false);notice->display(I18n::text("error.library_unavailable"),true);return;
        }
        if (settings.value("auto_scan", true).toBool() && !session.busy() && !session.catalog.managed(session.activeLibrary()))
            session.requestScan();
    };
    connect(&watchTimer, &QTimer::timeout, this, autoScan);
    connect(&pollTimer, &QTimer::timeout, this, autoScan);
    buildUi();
    notice = new Notice(centralWidget());
    connect(&libraryOpenWatcher,&QFutureWatcher<QJsonObject>::finished,this,[this] {
        const auto outcome=libraryOpenWatcher.result();
        openingLibrary=false;progress->setVisible(session.busy());openButton->setEnabled(true);selectionChanged();
        if(closed)return;
        if(exiting){QTimer::singleShot(0,this,&QWidget::close);return;}
        if(!outcome.value("ok").toBool()) {
            reportError(outcome.value("error").toString());info(I18n::text("ui.7c8a29747ac3"),outcome.value("error").toString());return;
        }
        guard([&] {
            const auto root=outcome.value("library").toObject().value("id").toInteger();
            activateLibrary(root);
            if(session.activeLibrary()==root)notice->display(I18n::text("task.completed").arg(I18n::text("ui.bf311829258b")));
            // Reconnect first; durable edits left over from an offline rename
            // are retried by the serialized worker without holding up the UI.
            if(!session.catalog.query("SELECT 1 FROM owned_dirty WHERE root_id=? UNION ALL SELECT 1 FROM owned_tombstones WHERE root_id=? UNION ALL SELECT 1 FROM owned_library_dirty WHERE root_id=? LIMIT 1",{root,root,root}).isEmpty())
                session.enqueue([](Catalog& worker,const FileTask&){worker.syncOwned();return QJsonObject{{"silent_completion",true}};},{},I18n::text("ui.ebcd3c3be67f"),root,false,false,{},true,false);
        });
    });
    QTimer::singleShot(0,this,&MainWindow::resumePendingAiTags);
    summonShortcut=new GlobalShortcut(this,[this] {restore();});
    summonShortcut->setShortcut(QKeySequence::fromString(settings.value("summon_shortcut").toString(),QKeySequence::PortableText),&shortcutError);
    screenshotShortcut=new GlobalShortcut(this,[this] {takeScreenshot();});
    screenshotShortcut->setShortcut(QKeySequence::fromString(settings.value("screenshot_shortcut").toString(),QKeySequence::PortableText),&screenshotShortcutError);
    notebookShortcut=new GlobalShortcut(this,[this] {showQuickNotebook();});
    notebookShortcut->setShortcut(QKeySequence::fromString(settings.value("notebook_shortcut").toString(),QKeySequence::PortableText),&notebookShortcutError);
    buildMenus();
    applySettings();
    connect(&session, &LibrarySession::refreshed, this, [this] { refreshPending=true;refreshTimer.start(0); });
    connect(&session,&LibrarySession::metadataChanged,this,[this](qint64 root,const QJsonArray& ids,const QString& field){
        if(root!=session.activeLibrary())return;
        guard([&]{
            const bool affectsQuery=!filters.value("query").toString().trimmed().isEmpty();
            const bool affectsRating=field=="rating"&&(filters.value("view")=="highrating"||filters.value("rating").toInt()>0||(!timeSortButton->isChecked()&&filters.value("sort")=="rating"));
            const bool affectsTags=field=="tags"&&(!filters.value("tags").toArray().isEmpty()||filters.value("view")=="untagged");
            if(affectsQuery||affectsRating||affectsTags||gallery->isLoading())refresh(false);
            else {gallery->updateMetadata(root,ids);selectionChanged();if(preview)preview->refreshMetadata();}
        });
    });
    connect(&session,&LibrarySession::favoritesChanged,gallery,&GalleryView::applyFavorites);
    connect(&session,&LibrarySession::favoritesSettled,this,[this](bool) {guard([this] {
        const auto root=session.activeLibrary();if(!root) return;
        const auto count=session.catalog.query("SELECT COUNT(*) n FROM assets WHERE root_id=? AND hidden=0 AND favorite<>0",{root}).first().value("n").toInteger();
        QTreeWidgetItemIterator it(navigation);while(*it) {if(itemData(*it).value("view")=="favorites") {(*it)->setText(1,QString::number(count));break;}++it;}navigation->fitCountColumn();
        if(filters.value("view")=="favorites") refresh(false);else selectionChanged();
    });});
    connect(&session,&LibrarySession::tagsChanged,this,[this](qint64 root) {
        if(root!=session.activeLibrary()) return;
        guard([this] {refreshTagNavigation();Rows current;for(const auto& row:gallery->selectedRows()) {const auto fresh=session.catalog.asset(row.value("id").toInteger());if(!fresh.isEmpty()) current.append(fresh);}inspector->setRows(current);});
    });
    connect(&session,&LibrarySession::assetsRemovalSettled,gallery,&GalleryView::finishRemoval);
    connect(&session, &LibrarySession::error, this,
            [this](const QString &error) { reportError(error); });
    connect(&session, &LibrarySession::progress, this,
            [this](const QString &message) { if(!openingLibrary)countLabel->setText(session.cancelling()?Foldera::I18n::text("ui.e8e08b0f61dd"):message); });
    connect(&session, &LibrarySession::busyChanged, this, [this](bool busy) {
        progress->setVisible(busy||openingLibrary);
        if(preview) preview->setTransformBusy(busy);
        stopButton->setVisible(busy&&(session.cancellable()||session.cancelling()));stopButton->setEnabled(!session.cancelling());stopButton->setText(session.cancelling()?Foldera::I18n::text("ui.e8e08b0f61dd"):Foldera::I18n::text("ui.ca4d973c0b00"));if(busy)taskNoticeRevision=notice->revision();
        if (exiting && !busy)
            QTimer::singleShot(0, this, &QWidget::close);
    });
    connect(&session, &LibrarySession::scanCompleted, this, [this](qint64 root, const QJsonObject &result) {
        if (root == session.activeLibrary())
            updateWatcher();
        settings.setValue("last_scan_errors",
                          QJsonDocument(result.value("errors").toArray()).toJson(QJsonDocument::Compact));
        guard([this] { seedDemoMetadata(); });
        const auto errors=result.value("errors").toArray();const auto summary=(result.value("cancelled").toBool()?Foldera::I18n::text("ui.0e17a03e2816"):Foldera::I18n::text("ui.ca743e8ced8b"))+Foldera::I18n::text("ui.320d29eca144").arg(result.value("files").toInt()).arg(result.value("updated").toInt()).arg(errors.size());
        if(!errors.isEmpty()){QStringList details;for(const auto& error:errors)details.append(error.isString()?error.toString():QString::fromUtf8(QJsonDocument(error.toObject()).toJson()));reportError(details.join("\n\n"),summary);}else if(result.value("cancelled").toBool()||!notice->isVisible())notice->display(summary);
    });
    connect(&session, &LibrarySession::taskCompleted, this,
            [this](qint64 root, const QString &label, const QJsonObject &result) {
                if (root == session.activeLibrary()) {
                    auto pairs = result.value("pairs").toArray();
                    if (result.contains("old") && result.contains("new"))
                        pairs.append(QJsonArray{result.value("old"), result.value("new")});
                    const auto scope = filters.value("folder").toString();
                    for (const auto &pair : pairs) {
                        const auto values = pair.toArray();
                        if (values.size() != 2)
                            continue;
                        const auto old = values[0].toString(), next = values[1].toString();
                        if (scope == old || scope.startsWith(old + "/")) {
                            filters["folder"] = next + scope.mid(old.size());
                            scopeTitle = QFileInfo(filters.value("folder").toString()).fileName();
                            navKey = {
                                {"type", "folder"}, {"root_id", root}, {"folder", filters.value("folder")}};
                            break;
                        }
                    }
                    if (result.contains("files") && !result.value("undo_operation").toBool()) {
                        pendingSelection.clear();
                        for (const auto &value : result.value("files").toArray()) {
                            pendingSelection.insert(canonical(value.toObject().value("path").toString()));
                            if(value.toObject().value("id").toInteger()) pendingSelection.insert("id:"+QString::number(value.toObject().value("id").toInteger()));
                        }
                    }
                }
                if(preview&&result.value("id").toInteger()==preview->currentId()&&result.contains("backup")) {preview->reloadImage();inspector->setRows({session.catalog.asset(preview->currentId())});}
                if(!result.value("silent_completion").toBool()&&notice->revision()==taskNoticeRevision) {const int count=result.value("count").toInt(-1);const int failed=result.contains("failed")?(result.value("failed").isArray()?result.value("failed").toArray().size():result.value("failed").toInt()):result.value("errors").toArray().size();const int skipped=result.value("skipped").toInt();const bool cancelled=result.value("cancelled").toBool();notice->display(cancelled?Foldera::I18n::text("ui.1c0b096ce783").arg(qMax(0,count)):count==0?I18n::text("task.zero_result").arg(label):count>0?I18n::text("task.result").arg(label).arg(count).arg(failed).arg(skipped):I18n::text("task.completed").arg(label),failed>0||count==0);}
            });
    if (settings.contains("geometry"))
        restoreGeometry(settings.value("geometry").toByteArray());
    if (settings.value("ui_layout_version", 0).toInt() == 4 && settings.contains("splitter"))
        splitter->restoreState(settings.value("splitter").toByteArray());
    else {
        splitter->setSizes({265, 949, 322});
        settings.setValue("ui_layout_version", 4);
    }
    setInspectorVisible(settings.value("inspector_visible", true).toBool());
    const auto roots = session.catalog.roots();
    qint64 active = 0;
    if (settings.contains("active_library")) {
        const auto stored = settings.value("active_library").toLongLong();
        for (const auto &row : roots)
            if (row.value("id").toInteger() == stored)
                active = stored;
    } else if (!roots.isEmpty())
        active = roots.first().value("id").toInteger();
    if(active&&!session.catalog.managed(active))
        for(const auto& row:roots) if(row.value("id").toInteger()==active&&QFileInfo::exists(QDir(row.value("path").toString()).filePath("library.json"))) {
            const auto path=row.value("path").toString();active=0;
            QTimer::singleShot(0,this,[this,path]{openLibrary(path);});break;
        }
    activateLibrary(active, false);
    if (session.activeLibrary())
        QTimer::singleShot(300, &session, autoScan);
}
MainWindow::~MainWindow() {
    inspector->flush();
    if (preview) {
        preview->release();
        delete preview.data();
    }
    if (quickPreview) {
        quickPreview->release();
        delete quickPreview.data();
    }
    delete inspector;
    delete gallery;
}
void MainWindow::reportError(const QString& detail,const QString& summary) {
    const bool technical=detail.size()>180||detail.contains(QRegularExpression("[A-Za-z]:[\\\\/]|SQL|Traceback|sqlite|Exception"))||!detail.contains(QRegularExpression("[\\x{4e00}-\\x{9fff}]"));
    notice->display(!summary.isEmpty()?summary:technical?Foldera::I18n::text("ui.30449b04e7cf"):detail,true,Foldera::I18n::text("ui.a748cc074f78"),[this,detail]{info(Foldera::I18n::text("ui.8b8bcb0829a1"),detail);});
}
void MainWindow::guard(const std::function<void()> &operation) {
    try {
        operation();
    } catch (const std::exception &error) {
        reportError(QString::fromUtf8(error.what()));
    }
}
QJsonObject MainWindow::currentLibrary() const {
    for (const auto &row : session.catalog.roots())
        if (row.value("id").toInteger() == session.activeLibrary())
            return row;
    return {};
}
void MainWindow::buildUi() {
    auto *central = new QWidget;
    setCentralWidget(central);
    auto* host=new QVBoxLayout(central);host->setContentsMargins(0,0,0,0);host->setSpacing(0);
    workspace=new QWidget;workspace->setObjectName("libraryWorkspace");host->addWidget(workspace,1);
    auto *outer = new QVBoxLayout(workspace);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    splitter = new QSplitter(Qt::Horizontal);
    splitter->setHandleWidth(1);
    splitter->setChildrenCollapsible(false);
    outer->addWidget(splitter, 1);
    auto *sidebar = new QFrame;
    sidebar->setObjectName("sidebar");
    sidebar->setMinimumWidth(210);
    sidebar->setMaximumWidth(360);
    auto *side = new QVBoxLayout(sidebar);
    side->setContentsMargins(8, 0, 8, 0);
    side->setSpacing(0);
    brand = new BrandHeader;
    side->addWidget(brand);
    connect(brand, &BrandHeader::clicked, this, &MainWindow::libraryMenu);
    connect(brand, &BrandHeader::menuRequested, this, &MainWindow::libraryMenu);
    navigation = new NavigationTree;
    navigation->setObjectName("navigation");
    side->addWidget(navigation, 1);
    splitter->addWidget(sidebar);
    connect(navigation, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item, int) {
        const auto data = itemData(item);
        if ((data.value("type") == "folder" || data.value("type") == "tag") &&
            (QApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier)))
            return;
        navigate(data, item->text(0));
    });
    connect(navigation, &NavigationTree::keyboardNavigationRequested, this, &MainWindow::navigate);
    connect(navigation, &QWidget::customContextMenuRequested, this, &MainWindow::navigationMenu);
    auto saveExpansion = [this](QTreeWidgetItem *item) {
        const auto data = itemData(item);
        if (data.value("type") == "section") {
            settings.setValue(QString("navigation/%1/sections/%2").arg(session.activeLibrary()).arg(data.value("key").toString()), item->isExpanded());
            return;
        }
        if (data.value("type") != "folder")
            return;
        const auto key = QString("folder_tree/%1/collapsed").arg(session.activeLibrary());
        auto values = settings.value(key).toStringList();
        values.removeAll(data.value("folder").toString());
        if (!item->isExpanded())
            values.append(data.value("folder").toString());
        settings.setValue(key, values);
    };
    connect(navigation, &QTreeWidget::itemExpanded, this, saveExpansion);
    connect(navigation, &QTreeWidget::itemCollapsed, this, saveExpansion);
    auto *middle = new QWidget;
    auto *main = new QVBoxLayout(middle);
    main->setContentsMargins(0, 0, 0, 0);
    main->setSpacing(0);
    toolbar = new DragBar;
    toolbar->setObjectName("toolbar");
    auto *bar = new QVBoxLayout(toolbar);
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(0);
    auto *topFrame = new DragBar;
    topFrame->setObjectName("titleToolbar");
    topFrame->setFixedHeight(56);
    auto *top = new QHBoxLayout(topFrame);
    top->setContentsMargins(16, 0, 16, 0);
    top->setSpacing(4);
    back = Theme::tool("back", Foldera::I18n::text("ui.0e66ab1331a9"), this, [this] { travel(-1); });
    forward = Theme::tool("chevron", Foldera::I18n::text("ui.949e1acb627a"), this, [this] { travel(1); });
    top->addWidget(back);
    top->addWidget(forward);
    auto *folderIcon = new QLabel;
    folderIcon->setPixmap(Theme::icon("folder", {}, 18).pixmap(18, 18));
    top->addWidget(folderIcon);
    heading = new QWidget;
    heading->setObjectName("breadcrumb");
    auto* crumbs=new QHBoxLayout(heading);crumbs->setContentsMargins(0,0,0,0);crumbs->setSpacing(2);
    heading->setMinimumWidth(40);
    heading->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    top->addWidget(heading, 1);
    auto* screenshotButton=Theme::tool("screenshot",I18n::text("screenshot.name"),this,[this]{takeScreenshot();});
    screenshotButton->setObjectName("takeScreenshotButton");top->addWidget(screenshotButton);
    timeSortButton=Theme::tool("clock",Foldera::I18n::text("ui.51173c93c6e7"),this,[this] {
        closePreview();refresh(false);
    });
    timeSortButton->setObjectName("temporaryTimeSort");timeSortButton->setCheckable(true);top->addWidget(timeSortButton);
    filterButton = Theme::tool("list", Foldera::I18n::text("ui.107affd86c18"), this, [this] {
        const bool visible=filterButton->isChecked();
        filterScroll->setVisible(visible&&!preview);
        settings.setValue("filter_bar_visible",visible);
    });
    filterButton->setObjectName("toggleFilterBar");

    filterButton->setCheckable(true);
    top->addWidget(filterButton);
    inspectorButton =
        Theme::tool("info", Foldera::I18n::text("ui.e9ca5394b5e5"), this, [this] { toggleInspector(); });
    inspectorButton->setObjectName("toggleInspector");
    inspectorButton->setCheckable(true);
    inspectorButton->setChecked(true);

    top->addWidget(inspectorButton);
    search = new QLineEdit;
    search->setObjectName("search");
    search->setFixedSize(188, 32);
    search->setPlaceholderText(Foldera::I18n::text("ui.3380f0685510"));
    search->setAccessibleName(Foldera::I18n::text("ui.fa13d4efaf42"));
    search->setAccessibleDescription(Foldera::I18n::text("ui.440511c32e9c"));
    search->addAction(Theme::icon("search"), QLineEdit::LeadingPosition);
    search->setClearButtonEnabled(true);
    top->addWidget(search);
    connect(search, &QLineEdit::textChanged, this, [this] {
        if (!refreshing)
            searchTimer.start();
    });
    controls = new WindowControls;
    controls->hide();
    top->addWidget(controls);
    bar->addWidget(topFrame);
    auto *filterFrame = new QWidget;
    filterFrame->setFixedHeight(56);
    auto *filterBar = new QHBoxLayout(filterFrame);
    filterBar->setContentsMargins(16, 12, 16, 12);
    filterBar->setSpacing(8);
    auto chip = [this, filterBar](const QString &key, const QString &text,
                                  const std::function<void(QPushButton *)> &callback) {
        auto *button = Theme::button(text);
        button->setIcon(Theme::icon("down", {}, 12));
        button->setIconSize({12, 12});
        button->setLayoutDirection(Qt::RightToLeft);
        button->setObjectName("filterChip");
        button->setFixedHeight(32);
        button->setProperty("filterKey", key);
        button->setProperty("baseText", text);
        button->setAccessibleName(text + Foldera::I18n::text("ui.b5f15473fdc0"));
        filterBar->addWidget(button);
        auto* clear=new QToolButton;clear->setObjectName("clearFilterCondition");clear->setProperty("filterKey",key);clear->setAccessibleName(Foldera::I18n::text("ui.bce2377283c2")+text+Foldera::I18n::text("ui.b5f15473fdc0"));Theme::style(clear,Theme::Role::CompactIcon);Theme::setIcon(clear,"close","text",14);clear->setFixedSize(24,28);filterBar->addWidget(clear);clear->hide();connect(clear,&QToolButton::clicked,this,[this,key]{filters.remove(key);refresh(false);});
        connect(button, &QPushButton::clicked, this, [button, callback] { callback(button); });
        return button;
    };
    chip("kind", Foldera::I18n::text("ui.ba40014ff496"), [this](QPushButton *button) {
        QList<QPair<QString,QJsonValue>> values{{Foldera::I18n::text("ui.267c4a7a86dd"),""}};
        const auto kinds=Theme::data().value("kind_names").toObject();
        for(const auto& key:QStringList{"image","vector","design","video","audio"}) values.append({key=="audio"?I18n::text("audio.kind"):key=="video"?I18n::text("video.kind"):kinds.value(key).toString(),key});
        presetMenu("kind",values,button);
    });
    chip("tags", Foldera::I18n::text("ui.1d0fd5f9336d"), [this](QPushButton *button) { tagFilterMenu(button); });
    chip("color", Foldera::I18n::text("ui.070a8016fcc3"), [this](QPushButton *button) { colorMenu(button); });
    chip("min_width", Foldera::I18n::text("ui.3b730da0ad1a"), [this](QPushButton *button) {
        presetMenu("min_width",
                   {{Foldera::I18n::text("ui.f203d577d142"), 0},
                    {Foldera::I18n::text("ui.9bc2df46fc49"), 1000},
                    {Foldera::I18n::text("ui.85421723bd99"), 2000},
                    {Foldera::I18n::text("ui.798eb8d829f1"), 4000}},
                   button);
    });
    chip("rating", Foldera::I18n::text("ui.96fff2e26c8d"), [this](QPushButton *button) {
        QList<QPair<QString,QJsonValue>> values{{Foldera::I18n::text("ui.7435c96c289f"),0}};
        for(int n=1;n<=5;++n) values.append({Foldera::I18n::text("ui.eb3dd74fe389").arg(n),n});
        presetMenu("rating",values,button);
    });
    chip("min_size", Foldera::I18n::text("ui.b9bf6916437a"), [this](QPushButton *button) {
        presetMenu("min_size",
                   {{Foldera::I18n::text("ui.f203d577d142"), 0},
                    {QStringLiteral("≥ 1 MB"), 1048576},
                    {QStringLiteral("≥ 10 MB"), 10485760},
                    {QStringLiteral("≥ 100 MB"), 104857600}},
                   button);
    });
    chip("added_after", Foldera::I18n::text("ui.fb431287fce5"), [this](QPushButton *button) {
        const auto now = QDateTime::currentSecsSinceEpoch();
        presetMenu("added_after",
                   {{Foldera::I18n::text("ui.f203d577d142"), 0},
                    {Foldera::I18n::text("ui.2b39b90c0558"), now - 7 * 86400},
                    {Foldera::I18n::text("ui.c5f1c28c0d5f"), now - 30 * 86400},
                    {Foldera::I18n::text("ui.80c3d880f104"), now - 365 * 86400}},
                   button);
    });
    hierarchy = new QCheckBox(Foldera::I18n::text("ui.2b0b0e0779c4"));
    hierarchy->setObjectName("hierarchy");
    hierarchy->setChecked(settings.value("folder_hierarchy", false).toBool());
    hierarchy->setAccessibleDescription(Foldera::I18n::text("ui.394302f6304b"));
    pure = new QCheckBox(Foldera::I18n::text("ui.71f72f5b2cf4"));
    pure->setObjectName("pureMode");
    pure->setChecked(settings.value("pure_mode", false).toBool());
    hideSubfolders = new QCheckBox(Foldera::I18n::text("ui.9f7f8d01b11a"));
    hideSubfolders->setObjectName("hideSubfolders");
    hideSubfolders->setChecked(settings.value("hide_subfolders", false).toBool());
    for(auto* check:{hierarchy,pure,hideSubfolders}) {check->setParent(filterFrame);check->hide();}
    auto* displayOptions=Theme::button(Foldera::I18n::text("ui.4ef86fabfb03"));
    displayOptions->setObjectName("filterChip");displayOptions->setProperty("displayOptions",true);displayOptions->setFixedHeight(32);
    displayOptions->setIcon(Theme::icon("down",{},12));displayOptions->setIconSize(QSize(12,12));displayOptions->setLayoutDirection(Qt::RightToLeft);
    filterBar->addWidget(displayOptions);
    connect(displayOptions,&QPushButton::clicked,this,[this,displayOptions] {
        AnimatedMenu menu(this);menu.setObjectName("displayOptionsMenu");for(auto* check:{hierarchy,pure,hideSubfolders}) {auto* action=menu.addAction(check->text());action->setCheckable(true);action->setChecked(check->isChecked());action->setEnabled(check->isEnabled());connect(action,&QAction::toggled,check,&QCheckBox::setChecked);}
        menu.execAt(displayOptions);
    });
    clearButton = Theme::button(Foldera::I18n::text("ui.cb5d682bac3d"));
    filterBar->addWidget(clearButton);
    connect(clearButton, &QPushButton::clicked, this, &MainWindow::clearFilters);
    filterBar->addStretch();
    filterBar->addWidget(Theme::tool("more", Foldera::I18n::text("ui.57cfd888c172"), this, [this] { sortMenu(); }));
    filterScroll = new QScrollArea;
    filterScroll->setObjectName("filterScroll");
    filterScroll->setWidgetResizable(true);
    filterScroll->setFrameShape(QFrame::NoFrame);
    filterScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    filterScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    filterScroll->setFixedHeight(64);
    filterScroll->setMinimumWidth(0);
    filterScroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    filterScroll->setWidget(filterFrame);
    bar->addWidget(filterScroll);
    const bool filtersVisible=settings.value("filter_bar_visible",true).toBool();
    filterScroll->setVisible(filtersVisible);filterButton->setChecked(filtersVisible);
    main->addWidget(toolbar);
    dialogs = new DialogWindows(this);
    center = new QStackedWidget;
    gallery = new GalleryView(session.catalog);
    gallery->setObjectName("gallery");
    center->addWidget(gallery);
    empty = new QWidget;
    auto *emptyLayout = new QVBoxLayout(empty);
    emptyLayout->setContentsMargins(32, 32, 32, 24);
    emptyLayout->addStretch();
    auto *symbol = new QLabel;
    symbol->setPixmap(Theme::icon("folder", Theme::color("accent"), 76).pixmap(76, 76));
    symbol->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(symbol);
    emptyLayout->addSpacing(18);
    emptyTitle = new QLabel;
    Theme::style(emptyTitle,Theme::Role::PageTitle);
    emptyTitle->setAlignment(Qt::AlignCenter);
    emptyTitle->setWordWrap(true);
    emptyTitle->setObjectName("emptyTitle");
    emptyLayout->addWidget(emptyTitle);
    emptyDescription = new QLabel;
    emptyDescription->setObjectName("muted");
    emptyDescription->setWordWrap(true);
    emptyDescription->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(emptyDescription);
    emptyLayout->addSpacing(18);
    openButton = Theme::button(Foldera::I18n::text("ui.7c8a29747ac3"));
    openButton->setObjectName("primary");
    resetButton = Theme::button(Foldera::I18n::text("ui.2c3eaadbf5d4"));
    resetButton->setObjectName("emptyStateAction");
    demoButton = Theme::button(Foldera::I18n::text("ui.4c228e1f33bc"));
    for (auto *button : {openButton, resetButton, demoButton})
        emptyLayout->addWidget(button, 0, Qt::AlignHCenter);
    emptyLayout->addStretch();
    auto *slogan =
        new QLabel(Foldera::I18n::text("ui.2389441cab14"));
    slogan->setObjectName("muted");
    slogan->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(slogan);
    emptyLayout->addSpacing(25);
    center->addWidget(empty);
    main->addWidget(center, 1);
    splitter->addWidget(middle);
    inspector = new Inspector(session.catalog);
    splitter->addWidget(inspector);
    splitter->setSizes({265, 949, 322});
    splitter->setStretchFactor(1, 1);
    auto *bottom = new QFrame;
    bottom->setObjectName("bottom");
    bottom->setFixedHeight(40);
    auto *foot = new QHBoxLayout(bottom);
    foot->setContentsMargins(282, 4, 16, 4);
    connect(splitter, &QSplitter::splitterMoved, this,
            [foot, sidebar](int, int) { foot->setContentsMargins(sidebar->width() + 16, 4, 16, 4); });
    progress = new QProgressBar;
    progress->setTextVisible(false);
    progress->setRange(0, 0);
    progress->setFixedSize(90, 3);
    progress->hide();
    foot->addWidget(progress);
    stopButton = Theme::button(Foldera::I18n::text("ui.ca4d973c0b00"), nullptr, Theme::Role::CompactSecondary);
    stopButton->hide();
    foot->addWidget(stopButton, 0, Qt::AlignVCenter);
    connect(stopButton, &QPushButton::clicked, &session, &LibrarySession::cancel);
    countLabel = new QLabel;
    countLabel->setObjectName("muted");
    foot->addWidget(countLabel, 1);
    downloads=new DownloadCenter;foot->addWidget(downloads);
    foot->addSpacing(16);
    auto *small = new QLabel;
    small->setPixmap(Theme::icon("image", {}, 14).pixmap(14, 14));
    foot->addWidget(small);
    zoom = new QSlider(Qt::Horizontal);
    zoom->setFixedWidth(115);
    zoom->setRange(132, 340);
    zoom->setObjectName("thumbnailSize");
    zoom->setValue(settings.value("card_width", 182).toInt());
    foot->addWidget(zoom);
    foot->addWidget(
        Theme::tool("zoom", Foldera::I18n::text("ui.ef790499363d"), this, [this] { openPreview(); }));
    foot->addWidget(
        Theme::tool("maximize", Foldera::I18n::text("ui.9949b1fb5f67"), this, [this] { toggleMaximized(); }));
    outer->addWidget(bottom);
    welcome=new QWidget;welcome->setObjectName("libraryWelcome");auto* welcomeLayout=new QVBoxLayout(welcome);welcomeLayout->setContentsMargins(0,0,0,0);welcomeLayout->setSpacing(0);
    auto* welcomeBar=new DragBar;welcomeBar->setFixedHeight(56);auto* welcomeBarLayout=new QHBoxLayout(welcomeBar);welcomeBarLayout->setContentsMargins(0,0,0,0);welcomeBarLayout->addStretch();welcomeBarLayout->addWidget(new WindowControls(welcomeBar));welcomeLayout->addWidget(welcomeBar);
    auto* welcomeCenter=new QWidget;auto* welcomeCenterLayout=new QVBoxLayout(welcomeCenter);welcomeCenterLayout->setSpacing(0);welcomeCenterLayout->addStretch();
    auto* welcomeLogo=new QLabel;welcomeLogo->setObjectName("welcomeLogo");welcomeLogo->setPixmap(QPixmap(":/foldera/app-icon.png").scaled(112,112,Qt::KeepAspectRatio,Qt::SmoothTransformation));welcomeLogo->setAlignment(Qt::AlignCenter);welcomeCenterLayout->addWidget(welcomeLogo);welcomeCenterLayout->addSpacing(32);
    auto* welcomeActions=new QHBoxLayout;welcomeActions->setSpacing(12);welcomeActions->addStretch();auto* create=Theme::button(Foldera::I18n::text("ui.cf74210bf641"));create->setObjectName("welcomeCreateLibrary");create->setFixedSize(140,40);Theme::style(create,Theme::Role::Primary);auto* open=Theme::button(Foldera::I18n::text("ui.bf311829258b"));open->setObjectName("welcomeOpenLibrary");open->setFixedSize(140,40);Theme::style(open,Theme::Role::Secondary);welcomeActions->addWidget(create);welcomeActions->addWidget(open);welcomeActions->addStretch();welcomeCenterLayout->addLayout(welcomeActions);welcomeCenterLayout->addStretch();welcomeCenterLayout->addSpacing(48);welcomeLayout->addWidget(welcomeCenter,1);
    connect(create,&QPushButton::clicked,this,&MainWindow::createLibrary);connect(open,&QPushButton::clicked,this,[this]{pick(Foldera::I18n::text("ui.bf311829258b"),[this](const QString& path){openLibrary(path);});});host->addWidget(welcome,1);welcome->hide();
    connect(zoom, &QSlider::valueChanged, this, [this](int value) {
        gallery->setCardWidth(value);
        settings.setValue("card_width", value);
    });
    gallery->setCardWidth(zoom->value());
    connect(hierarchy, &QCheckBox::toggled, this, [this](bool value) {
        settings.setValue("folder_hierarchy", value);
        closePreview();
        gallery->clearSelection();
        refresh(false);
    });
    connect(pure, &QCheckBox::toggled, this, [this](bool value) {
        settings.setValue("pure_mode", value);
        gallery->setPureMode(pure->isChecked());
    });
    connect(hideSubfolders, &QCheckBox::toggled, this, [this](bool value) {
        settings.setValue("hide_subfolders", value);
        refresh(false);
    });
    connect(gallery->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] { selectionChanged(); });
    connect(gallery, &QListView::doubleClicked, this, &MainWindow::openPreview);
    connect(gallery, &GalleryView::previewRequested, this, &MainWindow::openPreview);
    connect(gallery, &GalleryView::favoriteClicked, this, [this](qint64 id) {
        session.toggleFavorites({id});
    });
    connect(gallery, &QWidget::customContextMenuRequested, this, &MainWindow::assetMenu);
    connect(gallery,&GalleryView::customOrderChanged,this,[this] {
        timeSortButton->setChecked(false);
        filters["sort"]="manual";filters["ascending"]=true;settings.setValue("sort","manual");settings.setValue("ascending",true);saveBrowsingState();
    });
    connect(gallery,&GalleryView::assetOrderSaved,&session,&LibrarySession::recordAssetOrder);
    connect(gallery,&GalleryView::dragOrderBlocked,this,[this](const QString& message) {notice->warning(message);});
    connect(gallery,&GalleryView::orderSaveFailed,this,[this](const QString& message,const QJsonObject& previous) {
        if(previous.value("root_id")==filters.value("root_id")&&Catalog::assetOrderScope(previous)==Catalog::assetOrderScope(filters)) {filters["sort"]=previous.value("sort");filters["ascending"]=previous.value("ascending");settings.setValue("sort",filters.value("sort").toString());settings.setValue("ascending",filters.value("ascending").toBool());saveBrowsingState();}reportError(message,Foldera::I18n::text("ui.4cb6d1fe84d7"));
    });
    connect(gallery, &GalleryView::zoomRequested, this,
            [this](int value) { zoom->setValue(zoom->value() + value); });
    connect(gallery, &GalleryView::quickPreviewRequested, this, [this](const QJsonObject &candidate) {
        const auto row=candidate.value("_basic").toBool()?session.catalog.asset(candidate.value("id").toInteger()):candidate;
        if (preview)
            return;
        if (!quickPreview)
            quickPreview = new QuickImagePreview(centralWidget());
        quickPreview->showImage(
            session.catalog.pathFor(row),
            row.value("thumb").toString().isEmpty()
                ? QString()
                : QDir(session.catalog.dataDirectory).filePath("thumbs/" + row.value("thumb").toString()));
        qApp->installEventFilter(this);
    });
    connect(gallery, &GalleryView::layoutReady,this,[this] {
        updateEmptyState();
        if(!pendingSelection.isEmpty()) {
            QModelIndex first;
            for(int i=0;i<gallery->allRows().size();++i) {const auto& row=gallery->allRows()[i];
                if(pendingSelection.contains("id:"+QString::number(row.value("id").toInteger()))) {
                    const auto index=gallery->model()->index(i,0);if(!first.isValid()) {first=index;gallery->clearSelection();}
                    gallery->selectionModel()->select(index,QItemSelectionModel::Select);
                }
            }
            if(first.isValid()) {gallery->selectionModel()->setCurrentIndex(first,QItemSelectionModel::NoUpdate);gallery->scrollTo(first);pendingSelection.clear();}
        }
        selectionChanged();
    });
    connect(gallery,&GalleryView::loadFailed,this,[this](const QString& error) {notice->display(error,true);});
    connect(gallery, &GalleryView::quickPreviewFinished, this, &MainWindow::closeQuickPreview);
    connect(inspector, &Inspector::editRequested, this, [this](const QJsonArray& ids,const QString& field,const QJsonValue& value) {if(field=="favorite") session.toggleFavorites(ids);else session.editMetadata(ids,field,value);});
    connect(inspector,&Inspector::tagEditRequested,this,[this](quint64 token,const QJsonArray& ids,const QString& mode,const QJsonArray& names) {
        session.editTags(session.activeLibrary(),ids,names,mode,[this,token](const QJsonObject&) {guard([this,token]{inspector->finishTagEdit(token);});});
    });
    connect(inspector, &Inspector::previewRequested, this, &MainWindow::openPreview);
    connect(inspector, &Inspector::renameRequested, this, &MainWindow::renameSelection);
    connect(inspector, &Inspector::revealRequested, this, &MainWindow::revealSelection);
    connect(inspector, &Inspector::exportRequested, this, &MainWindow::exportCopies);
    connect(gallery, &GalleryView::externalDropped, this, &MainWindow::dropLocalPaths);
    connect(navigation, &NavigationTree::externalDropped, this, &MainWindow::dropLocalPaths);
    connect(gallery, &GalleryView::assetsDropped, this, &MainWindow::dropAssets);
    connect(navigation, &NavigationTree::assetsDropped, this, &MainWindow::dropAssets);
    connect(gallery, &GalleryView::foldersDropped, this, &MainWindow::dropFolders);
    connect(navigation, &NavigationTree::foldersDropped, this, &MainWindow::dropFolders);
    connect(openButton, &QPushButton::clicked, this, [this] {
        if(session.activeLibrary()&&!QFileInfo(currentLibrary().value("path").toString()).isDir()){const auto root=session.activeLibrary();pick(Foldera::I18n::text("ui.5edd2a3d3122"),[this,root](const QString& path){openLibrary(path,root);});return;}
        if(navKey.value("view")=="duplicates"){session.requestScan(true);return;}
        pick(Foldera::I18n::text("ui.7c8a29747ac3"), [this](const QString &path) { openLibrary(path); });
    });
    connect(resetButton,&QPushButton::clicked,this,[this] {if(!gallery->lastLoadError().isEmpty())refresh(false);else clearFilters();});
    connect(demoButton, &QPushButton::clicked, this, &MainWindow::loadDemo);
    gallery->setPureMode(pure->isChecked());
}
void MainWindow::applySettings() {
    pollTimer.setInterval(settings.value("scan_interval", 60).toInt() * 1000);
    if (settings.value("auto_scan", true).toBool())
        pollTimer.start();
    else
        pollTimer.stop();
    gallery->setPureMode(pure->isChecked());
}
void MainWindow::toggleInspector() {
    setInspectorVisible(inspector->isHidden());
}
void MainWindow::setInspectorVisible(bool visible) {
    inspector->setVisible(visible);
    controls->setVisible(!visible);
    controls->parentWidget()->layout()->setContentsMargins(16, 0, visible ? 16 : 0, 0);
    inspectorButton->setChecked(visible);
    settings.setValue("inspector_visible", visible);
    toolbar->show();
}
void MainWindow::syncControls() {
    refreshing = true;
    search->setText(filters.value("query").toString());
    refreshing = false;
    searchTimer.stop();
}
void MainWindow::refresh(bool rebuild,bool reload) {
    if(closed)return;
    if(session.activeLibrary()&&!QFileInfo(currentLibrary().value("path").toString()).isDir()) {
        activateLibrary(0,false);notice->display(I18n::text("error.library_unavailable"),true);return;
    }
    if(nameEditor){refreshPending|=reload;return;}
    if(reload){rebuild|=refreshPending;refreshTimer.stop();refreshPending=false;}
    guard([this, rebuild, reload] {
        filters["root_id"] = session.activeLibrary() ? session.activeLibrary() : -1;
        const bool eligible = filters.value("view").toString("all") == "all" &&
                              filters.value("tags").toArray().isEmpty() &&
                              (navKey.value("type") == "view" || navKey.value("type") == "folder");
        hierarchy->setEnabled(eligible);
        filters["direct_children"] = eligible && hierarchy->isChecked() && filters.value("query").toString().trimmed().isEmpty();
        hideSubfolders->setEnabled(filters.value("direct_children").toBool());
        filters["hide_subfolders"] = filters.value("direct_children").toBool() && hideSubfolders->isChecked();
        refreshing = true;
        auto displayFilters=filters;
        displayFilters["_order_context"]=navKey.value("type")=="folder"?"folder":"results";
        displayFilters["_temporary_time_sort"]=timeSortButton->isChecked();
        if(timeSortButton->isChecked()) {displayFilters["sort"]="added";displayFilters["ascending"]=false;}
        if(reload)gallery->load(displayFilters);
        if (!pendingSelection.isEmpty()) {
            QModelIndex first;
            for (int i = 0; i < gallery->allRows().size(); ++i) {
                const auto &row = gallery->allRows()[i];
                if (row.value("kind") != "folder" &&
                    (pendingSelection.contains("id:"+QString::number(row.value("id").toInteger())) || (!row.value("_basic").toBool()&&pendingSelection.contains(canonical(session.catalog.pathFor(row)))))) {
                    const auto index = gallery->model()->index(i, 0);
                    if (!first.isValid()) {
                        first = index;
                        gallery->clearSelection();
                    }
                    gallery->selectionModel()->select(index, QItemSelectionModel::Select);
                }
            }
            if (first.isValid()) {
                gallery->selectionModel()->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
                gallery->scrollTo(first);
                pendingSelection.clear();
            }
        }
        if (rebuild)
            rebuildNavigation();
        else selectNavigationScope();
        refreshing = false;
        const auto library = currentLibrary();emptyStateLibrary=library;
        const bool hasLibrary=!library.isEmpty();
        workspace->setVisible(hasLibrary);welcome->setVisible(!hasLibrary);
        brand->setLibrary(library);
        setWindowTitle(
            (library.isEmpty() ? QString() : library.value("name").toString() + QStringLiteral(" · ")) +
            QStringLiteral("Ripo"));
        updateHeading();
        gallery->dropTarget = filters.value("folder").toString().isEmpty()
                                  ? QJsonObject{{"type", "section"}, {"key", "folders"}}
                                  : QJsonObject{{"type", "folder"},
                                                {"root_id", session.activeLibrary()},
                                                {"folder", filters.value("folder")},
                                                {"path", targetDirectory()}};
        bool filtered = false;
        for (const auto &key : {"query", "kind", "rating", "color", "extension", "min_width", "tags",
                                "min_size", "added_after"}) {
            const auto value = filters.value(key);
            if ((value.isString() && !value.toString().isEmpty()) ||
                (value.isArray() && !value.toArray().isEmpty()) ||
                (value.isDouble() && value.toDouble() != 0))
                filtered = true;
        }
        clearButton->setVisible(filtered);
        for (auto *button : toolbar->findChildren<QPushButton *>("filterChip")) {
            const auto key = button->property("filterKey").toString();
            if(key.isEmpty()) continue;
            const auto value = filters.value(key);
            const bool active = value.isArray()    ? !value.toArray().isEmpty()
                                : value.isString() ? !value.toString().isEmpty()
                                                   : value.toDouble() > 0;
            auto label = button->property("baseText").toString();
            if (active) {
                if (key == "kind")
                    label=value.toString()=="audio"?I18n::text("audio.kind"):value.toString()=="video"?I18n::text("video.kind"):Theme::data().value("kind_names").toObject().value(value.toString()).toString();
                else if (key == "rating")
                    label=Foldera::I18n::text("ui.eb3dd74fe389").arg(value.toInt());
                else if (key == "tags")
                    {QStringList names;for(const auto& tag:value.toArray()) names.append(tag.toString());label=names.join(Foldera::I18n::text("ui.c4a40ea8fe35"));}
                else if (key == "min_width")
                    label = QStringLiteral("≥ %1 px").arg(value.toInt());
                else if (key == "min_size")
                    label = "≥ " + Theme::humanSize(value.toInteger());
                else if (key == "added_after")
                    label = Foldera::I18n::text("ui.7c6024e432c5").arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(value.toInteger()).date(),QLocale::ShortFormat));
                else if (key == "color")
                    label = value.toString().toUpper();
            }
            button->setText(label);if(key=="color"&&active) {QPixmap swatch(16,16);swatch.fill(QColor(value.toString()));button->setIcon(QIcon(swatch));}else button->setIcon(Theme::icon("down",{},12));
            for(auto* clear:toolbar->findChildren<QToolButton*>("clearFilterCondition")) if(clear->property("filterKey")==key) clear->setVisible(active);
            if (button->property("activeFilter").toBool() != active) {
                button->setProperty("activeFilter", active);
                button->style()->unpolish(button);
                button->style()->polish(button);
            }
        }
        if(auto* strip=toolbar->findChild<QScrollArea*>("filterScroll"))
            strip->widget()->setMinimumWidth(strip->widget()->layout()->sizeHint().width());
        if(preview)preview->refreshMetadata();
        updateEmptyState();
        selectionChanged();
        saveBrowsingState();
    });
    refreshing = false;
}
void MainWindow::updateEmptyState() {
    const auto& library=emptyStateLibrary;const bool hasLibrary=!library.isEmpty();
    bool filtered = false;
    for (const auto &key : {"query", "kind", "rating", "color", "extension", "min_width", "tags",
                            "min_size", "added_after"}) {
        const auto value = filters.value(key);
        if ((value.isString() && !value.toString().isEmpty()) ||
            (value.isArray() && !value.toArray().isEmpty()) ||
            (value.isDouble() && value.toDouble() != 0))
            filtered = true;
    }
    const bool noRows = gallery->allRows().isEmpty()&&!gallery->isLoading()&&!gallery->hasRemovalAnimation();
    if (!preview)
        center->setCurrentWidget(noRows ? empty : gallery);
    const bool offline=hasLibrary&&!QFileInfo(library.value("path").toString()).isDir();
    openButton->setVisible(library.isEmpty()||offline||navKey.value("view")=="duplicates");openButton->setText(offline?Foldera::I18n::text("ui.92ba986d3125"):navKey.value("view")=="duplicates"?Foldera::I18n::text("ui.5906572bf0ab"):Foldera::I18n::text("ui.7c8a29747ac3"));
    demoButton->setVisible(library.isEmpty());
    resetButton->setText(I18n::text(gallery->lastLoadError().isEmpty()?"ui.2c3eaadbf5d4":"gallery.retry"));
    resetButton->setVisible(!library.isEmpty() && (filtered||!gallery->lastLoadError().isEmpty()) && !session.busy() &&
                            QFileInfo(library.value("path").toString()).isDir());
    if (library.isEmpty()) {
        emptyTitle->setText(Foldera::I18n::text("ui.a2d26192ea27"));
        emptyDescription->setText(Foldera::I18n::text("ui.db33548d08c7"));
    } else if (!QFileInfo(library.value("path").toString()).isDir()) {
        emptyTitle->setText(Foldera::I18n::text("ui.e3bad95bcb6f"));
        emptyDescription->setText(
            Foldera::I18n::text("ui.4766a0c6b120"));
    } else if (!gallery->lastLoadError().isEmpty()) {
        emptyTitle->setText(I18n::text("gallery.load_failed"));
        emptyDescription->setText(gallery->lastLoadError());
    } else if (filters.value("view") == "removed") {
        emptyTitle->setText(Foldera::I18n::text("ui.351cbe0862c6"));
        emptyDescription->setText(
            Foldera::I18n::text("ui.820575c764ed"));
    } else if (!filtered&&navKey.value("view")=="screenshots") {
        emptyTitle->setText(I18n::text("screenshot.empty"));emptyDescription->setText(I18n::text("screenshot.empty_help"));
    } else if (!filtered&&QStringList{"favorites","used","untagged","duplicates","highrating"}.contains(navKey.value("view").toString())) {
        const auto view=navKey.value("view").toString();emptyTitle->setText(QMap<QString,QString>{{"favorites",Foldera::I18n::text("ui.12bd8b3b5bd5")},{"used",Foldera::I18n::text("ui.30c415d194d7")},{"untagged",Foldera::I18n::text("ui.b181c5ff0575")},{"duplicates",Foldera::I18n::text("ui.6b35d23c2ea3")},{"highrating",Foldera::I18n::text("ui.3a6c54891dd8")}}.value(view));emptyDescription->setText(QMap<QString,QString>{{"favorites",Foldera::I18n::text("ui.019b854d6f88")},{"used",Foldera::I18n::text("ui.e1a7cad02f4a")},{"untagged",Foldera::I18n::text("ui.06783cb84721")},{"duplicates",Foldera::I18n::text("ui.9cfc99a2266a")},{"highrating",Foldera::I18n::text("ui.ad6f6f93ff38")}}.value(view));
    } else if (filtered && !session.busy()) {
        emptyTitle->setText(Foldera::I18n::text("ui.ba411edf421c"));
        emptyDescription->setText(Foldera::I18n::text("ui.a507f05f81bf"));
    } else {
        emptyTitle->setText(session.busy() ? Foldera::I18n::text("ui.74a70b72a1d4")
                                           : Foldera::I18n::text("ui.9af0a02a24ef"));
        emptyDescription->setText(Foldera::I18n::text("ui.c16eab36464c"));
    }
}
void MainWindow::selectionChanged() {
    if (refreshing)
        return;
    const auto rows = gallery->selectedRows();
    const auto folders = gallery->selectedRows(true);
    inspector->setRows(folders.isEmpty()?rows:Rows{});
    if(openingLibrary){countLabel->setText(I18n::text("task.running").arg(I18n::text("ui.bf311829258b")));return;}
    if (!folders.isEmpty())
        countLabel->setText(Foldera::I18n::text("ui.3881e7cd3aa4").arg(folders.size()) +
                            (rows.isEmpty() ? QString() : Foldera::I18n::text("ui.5c677880b89e").arg(rows.size())));
    else if (!rows.isEmpty()) {
        qint64 size = 0;
        for (const auto &row : rows)
            size += row.value("size").toInteger();
        countLabel->setText(
            Foldera::I18n::text("ui.212e0553fb76").arg(rows.size()).arg(Theme::humanSize(size)));
    } else {
        int folderCount = 0;
        for (const auto &row : gallery->allRows())
            if (row.value("is_folder").toBool())
                ++folderCount;
        countLabel->setText(folderCount ? Foldera::I18n::text("ui.8d97e526441a")
                                              .arg(gallery->allRows().size() - folderCount)
                                              .arg(folderCount)
                                        : Foldera::I18n::text("ui.e3de1b49b619").arg(gallery->allRows().size()));
    }
}
void MainWindow::rebuildNavigation() {
    const int scroll = navigation->verticalScrollBar()->value();
    QSet<QString> selected, expanded, seen;
    const auto previous = navigation->property("scope").toString();
    const auto scope = QString::number(session.activeLibrary()) + jsonKey(navKey);
    const bool changed = previous != scope;
    const bool sameLibrary = navigation->property("libraryId").toLongLong() == session.activeLibrary();
    const bool preserveSelection=sameLibrary&&navigation->hasFocus();
    QTreeWidgetItemIterator before(navigation);
    while (*before) {
        auto *item = *before;
        if (item->isSelected() && (!changed||preserveSelection))
            selected.insert(jsonKey(itemData(item)));
        seen.insert(jsonKey(itemData(item)));
        if (item->isExpanded())
            expanded.insert(jsonKey(itemData(item)));
        ++before;
    }
    const QSignalBlocker blocker(navigation);
    navigation->clear();
    if (!session.activeLibrary())
        return;
    const auto counts = session.catalog.counts(session.activeLibrary());
    QTreeWidgetItem *target = nullptr;
    QHash<QString, QString> colors,folderIcons;
    for (const auto &row : session.catalog.query("SELECT rel_path,color,icon FROM folder_settings WHERE root_id=?",
                                                 {session.activeLibrary()}))
        {colors[row.value("rel_path").toString()] = row.value("color").toString();folderIcons[row.value("rel_path").toString()] = row.value("icon").toString();}
    auto make = [&](QTreeWidgetItem *parent, const QString &title, const QString &icon,
                    const QJsonObject &data, const QJsonValue &count = QJsonValue()) {
        auto *item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(navigation);
        item->setText(0, title);
        item->setText(1, count.isDouble() ? QString::number(count.toInteger()) : QString());
        item->setData(0, Qt::UserRole, data);
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setForeground(1, QColor(Theme::color("muted")));
        if(data.value("type")=="folder")
            FolderTree::setFolderIcon(item,colors.value(data.value("folder").toString()),folderIcons.value(data.value("folder").toString()));
        else
            item->setIcon(0,Theme::icon(icon,data.value("type")=="tag"?Theme::color("accent"):Theme::color("muted")));
        if (keyFor(data) == navKey)
            target = item;
        item->setSelected(selected.contains(jsonKey(data)));
        item->setExpanded(expanded.contains(jsonKey(data)));
        return item;
    };
    for (const auto &row : QList<QStringList>{{"all", Foldera::I18n::text("ui.7970c42596b5"), "image"},
                                              {"untagged", Foldera::I18n::text("ui.d88f0aeb56de"), "folder"},
                                              {"removed", Foldera::I18n::text("ui.ba35dc23b245"), "trash"}})
        make(nullptr, row[1], row[2], {{"type", "view"}, {"view", row[0]}},
             row[0] == "tagmanager" ? QJsonValue(session.catalog.tags(session.activeLibrary()).size())
                                    : counts.value(row[0]));
    auto section = [&](const QString &title, const QString &key) {
        auto *item = make(nullptr, title, {}, {{"type", "section"}, {"key", key}});
        item->setFlags(Qt::ItemIsEnabled);
        item->setForeground(0, QColor(Theme::color("muted")));
        auto font = Theme::font(Theme::Font::Small);
        font.setBold(true);
        item->setFont(0, font);
        item->setSizeHint(0, {0, 56});
        const auto identity = jsonKey(itemData(item));
        item->setExpanded(sameLibrary && seen.contains(identity) ? expanded.contains(identity) :
            settings.value(QString("navigation/%1/sections/%2").arg(session.activeLibrary()).arg(key),true).toBool());
        return item;
    };
    auto *collections = section(Foldera::I18n::text("ui.66b31d98fdd4"), "collections");
    for (const auto &row : QList<QStringList>{{"recent", Foldera::I18n::text("ui.520f886ac6a2"), "clock"},
                                              {"used", Foldera::I18n::text("ui.39a9046f9c8c"), "clock"},
                                              {"highrating", Foldera::I18n::text("ui.07e19dc4ecc2"), "star"},
                                              {"favorites", Foldera::I18n::text("ui.9385bfefca58"), "heart"},
                                              {"duplicates", Foldera::I18n::text("ui.3b0db02d8063"), "duplicate"},
                                              {"screenshots", I18n::text("screenshot.name"), "screenshot"}})
        make(collections, row[1], row[2], {{"type", "view"}, {"view", row[0]}}, counts.value(row[0]));
    for (auto row : session.catalog.collections(session.activeLibrary())) {
        row["type"] = "collection";
        make(collections, row.value("name").toString(), "pin", row);
    }
    auto *folders = section(Foldera::I18n::text("ui.7c7802d8adae"), "folders");
    QHash<QString, QTreeWidgetItem *> nodes;
    nodes[""] = folders;
    QHash<QString, int> folderCounts;
    for(const auto& row:session.catalog.query("SELECT directory,COUNT(*) n FROM assets WHERE root_id=? AND hidden=0 AND missing=0 GROUP BY directory",{session.activeLibrary()})) {
        auto parent=row.value("directory").toString();const int count=row.value("n").toInt();
        while(!parent.isEmpty()) {folderCounts[parent]+=count;parent=parentPath(parent);}
    }
    const auto collapsed =
        settings.value(QString("folder_tree/%1/collapsed").arg(session.activeLibrary())).toStringList();
    const auto library = currentLibrary();
    for (const auto &path : session.catalog.folderPaths(session.activeLibrary())) {
        auto *item = make(nodes.value(parentPath(path), folders), QFileInfo(path).fileName(), "folder",
                          {{"type", "folder"},
                           {"root_id", session.activeLibrary()},
                           {"folder", path},
                           {"path", QDir(library.value("path").toString()).filePath(path)}},
                          folderCounts.value(path));
        nodes[path] = item;
        item->setExpanded(!collapsed.contains(path));
    }
    auto *tags = section(Foldera::I18n::text("ui.1d0fd5f9336d"), "tags");
    for (auto row : session.catalog.tags(session.activeLibrary())) {
        row["type"] = "tag";
        make(tags, row.value("name").toString(), "tag", row, row.value("count"));
    }
    if (target) {
        if (!restoringBrowsing)
            navigation->setCurrentItem(target, 0, QItemSelectionModel::NoUpdate);
        if (changed&&!preserveSelection) {
            target->setSelected(true);
            if (!restoringBrowsing)
                for (auto *parent = target->parent(); parent; parent = parent->parent())
                    parent->setExpanded(true);
        }
    }
    navigation->fitCountColumn();
    if (changed && target && !restoringBrowsing)
        navigation->scrollToItem(target);
    else
        navigation->verticalScrollBar()->setValue(scroll);
    navigation->setProperty("scope", scope);
    navigation->setProperty("libraryId", session.activeLibrary());
}
void MainWindow::selectNavigationScope() {
    const auto scope=QString::number(session.activeLibrary())+jsonKey(navKey);
    if(navigation->property("scope").toString()==scope)return;
    QTreeWidgetItemIterator it(navigation);while(*it){auto* item=*it;if(keyFor(itemData(item))==navKey){
        const QSignalBlocker blocker(navigation);
        if(!navigation->hasFocus()){navigation->clearSelection();item->setSelected(true);}
        if(!restoringBrowsing){navigation->setCurrentItem(item,0,QItemSelectionModel::NoUpdate);for(auto* parent=item->parent();parent;parent=parent->parent())parent->setExpanded(true);navigation->scrollToItem(item);}
        break;
    }++it;}
    navigation->setProperty("scope",scope);
}
void MainWindow::syncCollectionNavigation() {
    const auto root=session.activeLibrary();if(!root)return;
    QTreeWidgetItem* section=nullptr;QTreeWidgetItemIterator it(navigation);while(*it){const auto data=itemData(*it);if(data.value("type")=="section"&&data.value("key")=="collections"){section=*it;break;}++it;}
    if(!section){rebuildNavigation();return;}
    const QSignalBlocker blocker(navigation);QHash<qint64,QTreeWidgetItem*> existing;int position=0;
    for(int i=0;i<section->childCount();++i){auto* item=section->child(i);const auto data=itemData(item);if(data.value("type")=="collection")existing.insert(data.value("id").toInteger(),item);else ++position;}
    for(auto row:session.catalog.collections(root)){
        auto* item=existing.take(row.value("id").toInteger());if(!item){item=new QTreeWidgetItem;item->setIcon(0,Theme::icon("pin",Theme::color("muted")));section->insertChild(position,item);}
        row["type"]="collection";item->setData(0,Qt::UserRole,row);item->setText(0,row.value("name").toString());++position;
    }
    for(auto* item:existing)delete item;
}
void MainWindow::syncFolderNavigation() {
    const auto root=session.activeLibrary();if(!root)return;
    QTreeWidgetItem* section=nullptr;QHash<QString,QTreeWidgetItem*> existing,nodes;
    QTreeWidgetItemIterator it(navigation);while(*it){const auto data=itemData(*it);if(data.value("type")=="section"&&data.value("key")=="folders")section=*it;
        if(data.value("type")=="folder"&&!data.contains("trash_group"))existing.insert(data.value("folder").toString(),*it);++it;}
    if(!section){rebuildNavigation();return;}
    const QSignalBlocker blocker(navigation);const auto scroll=navigation->verticalScrollBar()->value();
    const auto library=currentLibrary();nodes.insert("",section);QHash<QTreeWidgetItem*,int> positions;
    for(const auto& path:session.catalog.folderPaths(root)) {
        auto* parent=nodes.value(parentPath(path),section);auto* item=existing.take(path);const int position=positions[parent]++;
        if(!item){item=new QTreeWidgetItem(parent);item->setText(0,QFileInfo(path).fileName());item->setText(1,"0");
            item->setData(0,Qt::UserRole,QJsonObject{{"type","folder"},{"root_id",root},{"folder",path},{"path",QDir(library.value("path").toString()).filePath(path)}});
            item->setTextAlignment(1,Qt::AlignRight|Qt::AlignVCenter);item->setForeground(1,QColor(Theme::color("muted")));FolderTree::setFolderIcon(item);item->setExpanded(true);}
        if(item->parent()!=parent||parent->indexOfChild(item)!=position){const bool selected=item->isSelected(),expanded=item->isExpanded(),current=navigation->currentItem()==item;
            if(item->parent())item->parent()->takeChild(item->parent()->indexOfChild(item));parent->insertChild(position,item);
            item->setExpanded(expanded);item->setSelected(selected);if(current)navigation->setCurrentItem(item,0,QItemSelectionModel::NoUpdate);}
        nodes.insert(path,item);
    }
    // Delete deepest nodes first: removing a parent also owns its children.
    auto obsolete=existing.keys();std::sort(obsolete.begin(),obsolete.end(),[](const QString& a,const QString& b){return a.count('/')>b.count('/');});
    for(const auto& path:obsolete)delete existing.value(path);
    navigation->fitCountColumn();navigation->verticalScrollBar()->setValue(scroll);
}
void MainWindow::refreshTagNavigation() {
    const auto root=session.activeLibrary();if(!root) return;
    QTreeWidgetItem* section=nullptr;QTreeWidgetItem* untagged=nullptr;QTreeWidgetItem* manager=nullptr;
    QTreeWidgetItemIterator it(navigation);while(*it) {auto* item=*it;const auto data=itemData(item);if(data.value("type")=="section"&&data.value("key")=="tags") section=item;if(data.value("view")=="untagged") untagged=item;if(data.value("view")=="tagmanager") manager=item;++it;}
    if(!section) {rebuildNavigation();return;}
    const QSignalBlocker blocker(navigation);const auto scroll=navigation->verticalScrollBar()->value();
    QHash<qint64,QTreeWidgetItem*> existing;for(int i=0;i<section->childCount();++i) {auto* item=section->child(i);existing.insert(itemData(item).value("id").toInteger(),item);}
    const auto tags=session.catalog.tags(root);int position=0;
    for(auto row:tags) {
        const auto id=row.value("id").toInteger();auto* item=existing.take(id);row["type"]="tag";
        if(!item) {item=new QTreeWidgetItem;item->setIcon(0,Theme::icon("tag",Theme::color("accent")));item->setTextAlignment(1,Qt::AlignRight|Qt::AlignVCenter);item->setForeground(1,QColor(Theme::color("muted")));section->insertChild(position,item);}
        else if(section->indexOfChild(item)!=position) {const bool selected=item->isSelected();const bool current=navigation->currentItem()==item;section->takeChild(section->indexOfChild(item));section->insertChild(position,item);item->setSelected(selected);if(current) navigation->setCurrentItem(item,0,QItemSelectionModel::NoUpdate);}
        item->setText(0,row.value("name").toString());item->setText(1,QString::number(row.value("count").toInteger()));item->setData(0,Qt::UserRole,row);++position;
    }
    for(auto* item:existing) delete item;
    if(manager) manager->setText(1,QString::number(tags.size()));
    if(untagged) untagged->setText(1,QString::number(session.catalog.query("SELECT COUNT(*) n FROM assets a WHERE root_id=? AND hidden=0 AND NOT EXISTS(SELECT 1 FROM asset_tags WHERE asset_id=a.id)",{root}).first().value("n").toInteger()));
    navigation->fitCountColumn();navigation->verticalScrollBar()->setValue(scroll);
}
void MainWindow::navigate(const QJsonObject &data, const QString &title) {
    const auto type = data.value("type").toString();
    if (type.isEmpty() || type == "section")
        return;
    if (data.value("view") == "tagmanager") {
        tagFilterMenu();
        return;
    }
    closePreview();
    QJsonObject base;
    for (const auto &key : {"query", "kind", "rating", "sort", "ascending", "color", "extension", "min_width",
                            "min_size", "added_after"})
        if (filters.contains(key))
            base[key] = filters.value(key);
    if (type == "folder") {
        base["view"] = data.contains("trash_group")?"removed":"all";
        base["folder"] = data.value("folder");
        if(data.contains("trash_group"))base["trash_group"]=data.value("trash_group");
    } else if (type == "tag") {
        base["view"] = "all";
        base["tags"] = QJsonArray{data.value("name")};
    } else if (type == "collection")
        base = data.value("filters").toObject();
    else if (data.value("view") == "used") {
        base["view"] = "all";
        base["ids"] = QJsonArray::fromVariantList(settings.value("recent_assets").toList());base["sort"]="used";base["ascending"]=true;timeSortButton->setChecked(false);
    } else if (data.value("view") == "random") {
        base["view"] = "all";
        base["sort"] = "random";
    } else
        base["view"] = data.value("view");
    if(data.value("view")!="used"&&base.value("sort")=="used"){base["sort"]=settings.value("sort","added").toString();base["ascending"]=settings.value("ascending",false).toBool();}
    filters = base;
    navKey = keyFor(data);
    scopeTitle = title;
    syncControls();
    gallery->clearSelection();
    // The tree already contains this scope. Rebuilding it here deletes the
    // clicked item and recounts the entire library before the list can paint.
    refresh(false);
    gallery->verticalScrollBar()->setValue(0);
    gallery->viewport()->update();
    recordHistory();
    if (type == "folder" || type == "tag")
        navigation->setFocus();
    else
        gallery->setFocus();
}
void MainWindow::recordHistory() {
    if (historyIndex >= 0 && history[historyIndex].filters == filters &&
        history[historyIndex].key == navKey && history[historyIndex].title == scopeTitle)
        return;
    history = history.mid(0, historyIndex + 1);
    history.append({filters, navKey, scopeTitle});
    historyIndex = history.size() - 1;
    back->setEnabled(historyIndex > 0);
    forward->setEnabled(false);
}
void MainWindow::travel(int step) {
    if(preview && step<0) {returnFromPreview();return;}
    const int next = historyIndex + step;
    if (next < 0 || next >= history.size())
        return;
    historyIndex = next;
    filters = history[next].filters;
    navKey = history[next].key;
    scopeTitle = history[next].title;
    closePreview();
    syncControls();
    refresh(false);
    back->setEnabled(next > 0);
    forward->setEnabled(next < history.size() - 1);
}
void MainWindow::activateLibrary(qint64 root, bool scan) {
    if(root!=session.activeLibrary()&&notebookWindow) {
        if(!notebook->flush()) {notebookWindow->show();notebookWindow->raise();return;}
        notebookWindow->close();notebookWindow=nullptr;notebook=nullptr;
    }
    if(root) {
        try {
            const auto rows=session.catalog.query("SELECT path FROM roots WHERE id=?",{root});
            if(rows.isEmpty()||!QFileInfo(rows.first().value("path").toString()).isDir())throw Error(I18n::text("error.library_unavailable"));
            if(session.catalog.managed(root))session.catalog.verifyOwned(root);
        }catch(const std::exception& error) {
            root=0;scan=false;notice->display(QString::fromUtf8(error.what()),true);
        }
    }
    if (root != session.activeLibrary())
        pendingSelection.clear();
    inspector->flush();
    saveBrowsingState();
    closePreview();
    session.activateLibrary(root, scan);
    settings.setValue("active_library", root);
    if(root) {auto recent=settings.value("recent_libraries").toStringList();recent.removeAll(QString::number(root));recent.prepend(QString::number(root));while(recent.size()>3) recent.removeLast();settings.setValue("recent_libraries",recent);}
    filters = {{"root_id", root ? root : -1},
               {"view", "all"},
               {"sort", settings.value("sort", "added").toString()},
               {"ascending", settings.value("ascending", false).toBool()}};
    navKey = {{"type", "view"}, {"view", "all"}};
    scopeTitle = Foldera::I18n::text("ui.7970c42596b5");
    const auto stored = QJsonDocument::fromJson(settings.value(QString("browsing/%1").arg(root)).toByteArray()).object();
    const auto key = stored.value("key").toObject();
    const auto type = key.value("type").toString();
    bool valid = type == "view" && QStringList{"all","untagged","removed","recent","used","highrating","favorites","duplicates","screenshots"}.contains(key.value("view").toString());
    if(type == "folder") valid = session.catalog.folderPaths(root).contains(key.value("folder").toString());
    if(type == "tag" || type == "collection") {
        const auto rows = type == "tag" ? session.catalog.tags(root) : session.catalog.collections(root);
        for(const auto& row : rows) if(row.value("id") == key.value("id")) valid = true;
    }
    restoringBrowsing = root && valid;
    if(restoringBrowsing) {
        filters = stored.value("filters").toObject();filters["root_id"] = root;
        navKey = key;scopeTitle = stored.value("title").toString(scopeTitle);
        if(navKey.value("type")=="view") {const QHash<QString,const char*> titles{{"all","ui.7970c42596b5"},{"untagged","ui.d88f0aeb56de"},{"removed","ui.ba35dc23b245"},{"recent","ui.520f886ac6a2"},{"used","ui.39a9046f9c8c"},{"highrating","ui.07e19dc4ecc2"},{"favorites","ui.9385bfefca58"},{"duplicates","ui.3b0db02d8063"},{"screenshots","screenshot.name"}};scopeTitle=I18n::text(titles.value(navKey.value("view").toString(),"ui.7970c42596b5"));}
        // Older versions stored the built-in scope as a toolbar rating filter.
        // Only normalize that legacy shape; new explicit user filters stay intact.
        if(navKey.value("view")=="highrating" && filters.value("view")=="all") {
            filters["view"]="highrating";
            if(filters.value("rating").toInt()==4) filters.remove("rating");
        }
        if(navKey.value("view") == "used") filters["ids"] = QJsonArray::fromVariantList(settings.value("recent_assets").toList());
    }
    history.clear();
    historyIndex = -1;
    syncControls();
    gallery->clearSelection();
    refresh();
    restoringBrowsing = false;
    recordHistory();
    updateWatcher();
}
void MainWindow::openLibrary(const QString &path,qint64 expectedRoot) {
    if(openingLibrary)return;
    openingLibrary=true;progress->show();openButton->setEnabled(false);
    countLabel->setText(I18n::text("task.running").arg(I18n::text("ui.bf311829258b")));
    notice->display(I18n::text("task.running").arg(I18n::text("ui.bf311829258b")));
    notice->hold();
    const auto directory=session.catalog.dataDirectory;
    libraryOpenWatcher.setFuture(QtConcurrent::run([directory,path,expectedRoot] {
        try {
            Catalog worker(directory);QJsonObject library;
            if(expectedRoot){worker.relinkRoot(expectedRoot,path,false);library={{"id",expectedRoot}};}
            else library=worker.openLibrary(path);
            return QJsonObject{{"ok",true},{"library",library}};
        }
        catch(const std::exception& error){return QJsonObject{{"ok",false},{"error",QString::fromUtf8(error.what())}};}
    }));
}
void MainWindow::updateWatcher() {
    if (!watcher.directories().isEmpty())
        watcher.removePaths(watcher.directories());
    if (!settings.value("auto_scan", true).toBool())
        return;
    const auto library = currentLibrary();
    if (library.isEmpty())
        return;
    if(session.catalog.managed(session.activeLibrary())) return;
    QStringList paths{library.value("path").toString()};
    for (const auto &relative : session.catalog.folderPaths(session.activeLibrary())) {
        if (paths.size() >= 1800)
            break;
        const auto path = QDir(paths.first()).filePath(relative);
        if (QFileInfo(path).isDir())
            paths.append(path);
    }
    if (QFileInfo(paths.first()).isDir())
        watcher.addPaths(paths);
}
void MainWindow::clearFilters() {
    for (const auto &key :
         {"query", "kind", "rating", "color", "extension", "min_width", "tags", "min_size", "added_after"})
        filters.remove(key);
    syncControls();
    refresh(false);
}
QJsonArray MainWindow::selectedIds() const {if(!gallery->selectedRows(true).isEmpty())return {};return rowIds(gallery->selectedRows());}
Rows MainWindow::selectedFolders() const {
    if (navigation->hasFocus()) {
        Rows rows;
        for (auto *item : navigation->selectedItems()) {
            const auto data = itemData(item);
            if (data.value("type") == "folder")
                rows.append(data);
        }
        return rows;
    }
    return gallery->selectedRows(true);
}
QString MainWindow::targetDirectory(const QJsonObject &target) const {
    const auto library = currentLibrary();
    if (library.isEmpty())
        return {};
    if (target.value("type") == "folder")
        return target.value("path").toString();
    return QDir(library.value("path").toString())
        .filePath(target.isEmpty() ? filters.value("folder").toString() : QString());
}
void MainWindow::dropLocalPaths(const QStringList& paths,const QJsonObject& target) {
    if(!settings.value("import/ask_delete_originals",false).toBool()){importPaths(paths,target);return;}
    if(paths.isEmpty())return;
    if(currentLibrary().isEmpty()){notice->display(I18n::text("ui.ecf558b91861"));return;}
    const auto destination=targetDirectory(target);const auto root=session.activeLibrary();
    auto* dialog=new ConfirmationDialog(I18n::text("import.ask_delete_originals"),I18n::text("import.move_question"),this);
    dialog->setObjectName("importOriginalsDialog");
    dialog->confirmButton()->setText(I18n::text("import.move_action"));dialog->confirmButton()->setObjectName("importMoveOriginals");
    auto* keep=dialog->addSecondaryAction(I18n::text("import.keep_action"));keep->setObjectName("importKeepOriginals");
    auto moving=std::make_shared<bool>(true);
    connect(keep,&QPushButton::clicked,dialog,[dialog,moving]{*moving=false;dialog->accept();});
    dialogs->present(dialog,[this,paths,destination,root,moving]{session.importFiles(paths,destination,root,true,*moving);},{820,360});
}
void MainWindow::importPaths(const QStringList &paths, const QJsonObject &target) {
    if (paths.isEmpty())
        return;
    if (currentLibrary().isEmpty()) {
        notice->display(Foldera::I18n::text("ui.ecf558b91861"));
        return;
    }
    session.importFiles(paths, targetDirectory(target), session.activeLibrary());
}
void MainWindow::openPreview() {
    if(!gallery->selectedRows(true).isEmpty()&&(!gallery->selectedRows().isEmpty()||gallery->selectedRows(true).size()>1)){notice->display(Foldera::I18n::text("ui.365a6f05c738"));return;}
    closeQuickPreview();
    if (preview) {
        closePreview();
        return;
    }
    if (gallery->allRows().isEmpty())
        return;
    auto currentIndex = gallery->currentIndex();
    if (!currentIndex.isValid()) {
        currentIndex = gallery->model()->index(0, 0);
        gallery->setCurrentIndex(currentIndex);
    }
    const auto currentRow = QJsonObject::fromVariantMap(currentIndex.data(AssetRole).toMap());
    if (currentRow.value("is_folder").toBool()) {
        auto data = currentRow;
        data["type"] = "folder";
        navigate(data, data.value("name").toString());
        return;
    }
    previewSelection = selectedIds();
    previewCurrent = currentRow.value("id").toInteger();
    previewScroll = gallery->verticalScrollBar()->value();
    Rows rows;
    int current = 0;
    for (const auto &row : gallery->allRows())
        if (!row.value("is_folder").toBool()) {
            if (row.value("id") == currentRow.value("id"))
                current = rows.size();
            rows.append(row);
        }
    preview = new PreviewPane(session.catalog, rows, current, center);
    center->addWidget(preview);
    center->setCurrentWidget(preview);
    filterScroll->hide();
    dialogs->dismiss();
    toolbar->show();
    connect(preview, &PreviewPane::exitRequested, this, &MainWindow::returnFromPreview);
    connect(preview, &PreviewPane::metadataRequested, this, [this](qint64 id) {
        session.toggleFavorites({id});
    });
    auto select = [this](qint64 id) {
        updateHeading();
        auto recent = settings.value("recent_assets").toList();
        recent.removeAll(id);
        recent.prepend(id);
        settings.setValue("recent_assets", recent.mid(0, 200));
        const auto &rows = gallery->allRows();
        for (int i = 0; i < rows.size(); ++i)
            if (rows[i].value("id").toInteger() == id)
                gallery->setCurrentIndex(gallery->model()->index(i, 0));
    };
    connect(preview, &PreviewPane::currentChanged, this, select);
    connect(preview,&PreviewPane::transformRequested,this,[this](qint64 id,int operation) {
        if(session.busy()) return;
        preview->setTransformBusy(true);session.transformImage(id,operation);
    });
    connect(preview,&PreviewPane::relinkRequested,this,[this]{const auto root=session.activeLibrary();pick(Foldera::I18n::text("ui.5edd2a3d3122"),[this,root](const QString& path){openLibrary(path,root);});});
    preview->setTransformBusy(session.busy());
    select(previewCurrent);
    preview->setFocus();
}
void MainWindow::closePreview() {
    if (!preview)
        return;
    const auto current = preview->currentId();
    preview->release();
    center->removeWidget(preview);
    preview->hide();
    preview->deleteLater();
    preview = nullptr;
    filterScroll->setVisible(filterButton->isChecked());
    toolbar->show();
    center->setCurrentWidget(gallery->allRows().isEmpty() ? empty : gallery);
    const auto keep = previewSelection.size() > 1 ? previewSelection : QJsonArray{current};
    gallery->clearSelection();
    for (int i = 0; i < gallery->allRows().size(); ++i) {
        const auto &row = gallery->allRows()[i];
        const auto index = gallery->model()->index(i, 0);
        if (keep.contains(row.value("id")))
            gallery->selectionModel()->select(index, QItemSelectionModel::Select);
        if (row.value("id").toInteger() == current)
            gallery->selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
    }
    if (current == previewCurrent)
        gallery->verticalScrollBar()->setValue(previewScroll);
    else
        gallery->scrollTo(gallery->currentIndex());
    gallery->setFocus();
    selectionChanged();
    updateHeading();
}
void MainWindow::updateHeading() {
    const auto library=currentLibrary();
    QList<QPair<QString,QString>> locations;
    if(!library.isEmpty()) locations.append({library.value("name").toString(),{}});
    QString folder=filters.value("folder").toString(),name;
    if(preview) {const auto row=session.catalog.asset(preview->currentId());folder=QFileInfo(row.value("rel_path").toString()).path();if(folder==".") folder.clear();name=row.value("name").toString();}
    QString path;
    for(const auto& segment:folder.split('/',Qt::SkipEmptyParts)) {path=path.isEmpty()?segment:path+"/"+segment;locations.append({segment,path});}
    const auto key=QString::number(session.activeLibrary())+"|"+folder+"|"+name+"|"+scopeTitle;
    if(heading->property("locationKey").toString()!=key) {
        heading->setProperty("locationKey",key);
        auto* layout=static_cast<QHBoxLayout*>(heading->layout());
        while(auto* item=layout->takeAt(0)) {if(auto* widget=item->widget()) {widget->hide();widget->setObjectName({});widget->deleteLater();}delete item;}
        auto separator=[&] {auto* arrow=new QLabel;arrow->setPixmap(Theme::icon("chevron",Theme::color("muted"),12).pixmap(12,12));arrow->setFixedSize(14,28);arrow->setAlignment(Qt::AlignCenter);layout->addWidget(arrow);};
        for(int i=0;i<locations.size();++i) {
            if(i) separator();
            const auto location=locations[i];auto* button=Theme::button(location.first,heading,Theme::Role::Breadcrumb);button->setObjectName("breadcrumbSegment");button->setProperty("folder",location.second);button->setProperty("current",!preview&&i==locations.size()-1&&navKey.value("type")=="folder");
            button->setAccessibleName(location.first);button->setCursor(Qt::PointingHandCursor);button->setFixedHeight(28);button->setMinimumWidth(32);button->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
            connect(button,&QPushButton::clicked,this,[this,folder=location.second] {openBreadcrumbFolder(folder);});layout->addWidget(button);
        }
        const auto current=preview?name:folder.isEmpty()&&navKey.value("type")!="folder"?scopeTitle:QString();
        if(!current.isEmpty()) {separator();auto* label=new BreadcrumbCurrent(current);label->setFixedHeight(28);label->setObjectName("breadcrumbCurrent");label->setAccessibleName(current);label->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);label->setMinimumWidth(48);layout->addWidget(label);layout->addStretch(1);}
        else layout->addStretch();
    }
    back->setEnabled(preview||historyIndex>0);
    forward->setEnabled(!preview&&historyIndex<history.size()-1);
}
void MainWindow::openBreadcrumbFolder(const QString& folder) {
    const auto id=preview?preview->currentId():0;
    closePreview();
    // A breadcrumb names a location, so stale search/tag filters must not hide it.
    filters={{"root_id",session.activeLibrary()},{"view","all"},{"sort",filters.value("sort")},{"ascending",filters.value("ascending")}};
    if(id) pendingSelection.insert("id:"+QString::number(id));
    navigate({{"type","folder"},{"root_id",session.activeLibrary()},{"folder",folder}},folder.isEmpty()?currentLibrary().value("name").toString():QFileInfo(folder).fileName());
}
void MainWindow::returnFromPreview() {
    // Preview does not change the browsing scope; only a breadcrumb navigates to a folder.
    closePreview();
}
void MainWindow::closeQuickPreview() {
    qApp->removeEventFilter(this);
    if (quickPreview)
        quickPreview->release();
}
void MainWindow::hideEvent(QHideEvent *event) {
    closeQuickPreview();
    FramelessWindow::hideEvent(event);
}
bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (quickPreview && quickPreview->isVisible()) {
        const auto type = event->type();
        if (type == QEvent::MouseButtonRelease &&
            static_cast<QMouseEvent *>(event)->button() == Qt::MiddleButton)
            closeQuickPreview();
        else if (type == QEvent::ApplicationDeactivate ||
                 (type == QEvent::WindowDeactivate && watched == this))
            closeQuickPreview();
        else if (type == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            closeQuickPreview();
            return true;
        } else if (type == QEvent::Resize && watched == centralWidget())
            quickPreview->reposition();
    }
    return FramelessWindow::eventFilter(watched, event);
}
void MainWindow::enableTray() {
    if (tray)
        return;
    qApp->setQuitOnLastWindowClosed(false);
    tray = new QSystemTrayIcon(windowIcon(), this);
    auto *menu = new AnimatedMenu(this);
    menu->addAction(Foldera::I18n::text("ui.91a1d31663b9"), this, &MainWindow::restore);
    menu->addAction(I18n::text("screenshot.name"),this,&MainWindow::takeScreenshot)->setObjectName("takeScreenshot");
    menu->addSeparator();
    menu->addAction(Foldera::I18n::text("ui.498e1d59b4d7"), this, &MainWindow::exitFromTray);
    tray->setContextMenu(menu);
    connect(tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            restore();
    });
    tray->show();
}
void MainWindow::restore() {
    if (exiting || closed)
        return;
    if (isMinimized())
        showNormal();
    else
        show();
    raise();
    activateWindow();
}
void MainWindow::exitFromTray() {
    if (closed)
        return;
    if(notebook&&!notebook->flush()){notebookWindow->show();notebookWindow->raise();return;}
    exiting = true;
    summonShortcut->suspend();
    screenshotShortcut->suspend();
    notebookShortcut->suspend();
    session.cancel();
    close();
}
void MainWindow::saveBrowsingState() {
    if (!session.activeLibrary()) return;
    auto saved = filters;
    saved["query"] = search->text().trimmed();
    settings.setValue(QString("browsing/%1").arg(session.activeLibrary()),
        QJsonDocument(QJsonObject{{"filters",saved},{"key",navKey},{"title",scopeTitle}}).toJson(QJsonDocument::Compact));
}
void MainWindow::saveState() {
    saveBrowsingState();
    settings.setValue("geometry", saveGeometry());
    settings.setValue("splitter", splitter->saveState());
    settings.sync();
}
void MainWindow::closeEvent(QCloseEvent *event) {
    if (closed) {
        event->accept();
        return;
    }
    if (nameEditor)
        nameEditor->finish(false);
    inspector->flush();
    saveState();
    if (!exiting) {
        hide();
        event->ignore();
        return;
    }
    if (session.busy()||openingLibrary) {
        hide();
        event->ignore();
        return;
    }
    pollTimer.stop();
    watchTimer.stop();
    refreshTimer.stop();
    searchTimer.stop();
    closePreview();
    if (tray)
        tray->hide();
    closed = true;
    event->accept();
    emit closedNormally();
}
void MainWindow::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls() && !event->mimeData()->hasFormat("application/x-foldera-assets"))
        event->acceptProposedAction();
}
void MainWindow::dropEvent(QDropEvent *event) {
    QStringList paths;
    for (const auto &url : event->mimeData()->urls())
        if (url.isLocalFile())
            paths.append(url.toLocalFile());
    if (!paths.isEmpty()) {
        dropLocalPaths(paths);
        event->acceptProposedAction();
    }
}
} // namespace Foldera
