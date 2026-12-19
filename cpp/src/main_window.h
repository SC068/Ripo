#include "ui_language.h"
#pragma once
#include "asset_view.h"
#include "global_shortcut.h"
#include "inspector.h"
#include "library_session.h"
#include "navigation_tree.h"
#include "preview_pane.h"
#include "quick_preview.h"
#include "workspace_widgets.h"
#include <QtCore/QFileSystemWatcher>
#include <QtCore/QSettings>
#include <QtCore/QUrl>
namespace Foldera {
class AnnouncementClient;
class DownloadCenter;
class QuickNotebook;
class FOLDERA_API MainWindow final : public FramelessWindow {
    Q_OBJECT
    LibrarySession session;
    QSettings settings;
    QFutureWatcher<QJsonObject> libraryOpenWatcher;
    bool openingLibrary=false;
    GlobalShortcut* summonShortcut=nullptr;
    GlobalShortcut* screenshotShortcut=nullptr;
    GlobalShortcut* notebookShortcut=nullptr;
    QString notebookShortcutError;
    QPointer<PanelWindow> notebookWindow;
    QPointer<QuickNotebook> notebook;
    void showQuickNotebook();
    QString screenshotShortcutError;
    bool screenshotPending=false;
    QPointer<QWidget> screenshotFeedback;
    void takeScreenshot();
    QString shortcutError;
    QJsonObject filters, navKey;
    QString scopeTitle = Foldera::I18n::text("ui.7970c42596b5");
    struct History {
        QJsonObject filters, key;
        QString title;
    };
    QList<History> history;
    int historyIndex = -1;
    bool restoringBrowsing = false;
    bool refreshPending=false;
    bool refreshing = false, exiting = false, closed = false;
    QSplitter *splitter;
    BrandHeader *brand;
    NavigationTree *navigation;
    GalleryView *gallery;
    Inspector *inspector;
    DialogWindows *dialogs;
    Notice *notice;
    DownloadCenter* downloads=nullptr;
    QStackedWidget *center;
    QFrame *toolbar;
    QWidget *empty;
    QWidget *workspace,*welcome;
    QWidget *heading;
    QLabel *countLabel, *emptyTitle, *emptyDescription;
    QPushButton *openButton, *resetButton, *demoButton, *stopButton, *clearButton;
    QLineEdit *search;
    QCheckBox *hierarchy, *pure, *hideSubfolders;
    QSlider *zoom;
    QToolButton *back, *forward, *filterButton, *inspectorButton, *timeSortButton;
    QScrollArea *filterScroll;
    WindowControls *controls;
    QProgressBar *progress;
    QTimer refreshTimer, searchTimer, watchTimer, pollTimer;
    QFileSystemWatcher watcher;
    QPointer<PreviewPane> preview;
    QPointer<QuickImagePreview> quickPreview;
    QPointer<FramelessWindow> settingsWindow;
    QPointer<PanelWindow> aboutWindow;
    AnnouncementClient* announcementClient=nullptr;
    QJsonArray previewSelection;
    QSet<QString> pendingSelection;
    qint64 previewCurrent = 0;
    int previewScroll = 0;
    quint64 taskNoticeRevision=0;
    void closeQuickPreview();
    void updateHeading();
    void returnFromPreview();
    void openBreadcrumbFolder(const QString& folder);
    QPointer<InlineNameEditor> nameEditor;
    QSystemTrayIcon *tray = nullptr;
    void buildUi();
    void buildMenus();
    void rebuildNavigation();
    void refreshTagNavigation();
    void syncFolderNavigation();
    void syncCollectionNavigation();
    void selectNavigationScope();
    void updateWatcher();
    void applySettings();
    void syncControls();
    void selectionChanged();
    void updateEmptyState();
    QJsonObject emptyStateLibrary;
    void recordHistory();
    void navigate(const QJsonObject &data, const QString &title);
    void startNameEdit(QWidget *parent, const QString &text, const std::function<QRect()> &anchor,
                       const std::function<void(const QString &)> &validate,
                       const std::function<void(const QString &)> &apply);
    void editNavigationName(const QJsonObject &data, const std::function<void(const QString &)> &validate,
                            const std::function<void(const QString &)> &apply);
    void assetMenu(const QPoint &point);
    void navigationMenu(const QPoint &point);
    void folderMenu(QMenu &menu, const Rows &rows, bool grid);
    void pick(const QString &title, const std::function<void(const QString &)> &done, bool directory = true,
              bool save = false, const QString &filename = {}, const QString &filter = {}, bool withinLibrary = false,
              const Rows &moveFolders = {}, const Rows &moveAssets = {});
    void textDialog(const QString &title, const QString &description,
                   const std::function<void(const QString &)> &done, const QString &initial = {});
    void info(const QString &title, const QString &text);
    void presetMenu(const QString &key, const QList<QPair<QString, QJsonValue>> &values, QWidget *anchor);
    void tagFilterMenu(QWidget *anchor = nullptr);
    void colorMenu(QWidget *anchor);
    void sortMenu();
    void advancedFilters();
    void preferences();
    void showSettingsPage(int page);
    QWidget* createBrowserSettingsPage(QWidget* window);
    QWidget* createAiSettingsPage(QWidget* window);
    QWidget* createAiTagSettingsPage(QWidget* window);
    void createLibrary();
    void importEagleLibrary();
    void importMaterials();
    void saveCollection();
    void renameSelection();
    void renameFolder(const QJsonObject &data, bool grid = false);
    void renameTag(const QJsonObject &data);
    void deleteTag(const QJsonObject &data);
    void deleteTags(const QJsonArray& tagIds,const QJsonObject& references={});
    QPointer<ConfirmationDialog> tagDeleteDialog;
    bool tagDeletePending=false;
    void mergeTagsWithAi(const QJsonArray& tagIds);
    QPointer<FramelessWindow> tagMergeWindow;
    bool tagMergePending=false;
    void deleteCollection(qint64 id);
    void createFolder(const QJsonObject &parent = {});
    void moveSelection();
    void moveRows(const Rows &folders, const Rows &assets);
    void moveFolders(const Rows &rows, const QString &target, const QString &anchor = {}, bool after = false);
    void dropFolders(const QJsonArray &rows, const QJsonObject &target);
    void dropAssets(const QJsonArray &ids, const QJsonObject &target);
    void deleteFolders(const Rows &rows);
    void removeSelection();
    void deleteRemovedSelection();
    void detectSelectedImages();
    void tagSelectedImages();
    void resumePendingAiTags();
    void retryAiTagResults(qint64 root,const QJsonArray& items,const QString& pending);
    void configureAiDetection();
    void editTags();
    void favoriteSelection();
    void copy(bool paths = false);
    void paste();
    void revealSelection();
    void openExternal();
    void exportMetadata(bool wholeLibrary = false);
    void importMetadata();
    void exportCopies();
    void loadDemo();
    void seedDemoMetadata();
    Rows selectedFolders() const;
    QJsonArray selectedIds() const;
    QString targetDirectory(const QJsonObject &target = {}) const;
    void guard(const std::function<void()> &operation);
    void saveState();
    void saveBrowsingState();
    void setInspectorVisible(bool visible);

  public:
    explicit MainWindow(const QString &directory, QWidget *parent = nullptr);
    ~MainWindow() override;
    LibrarySession &librarySession() { return session; }
    QJsonObject currentLibrary() const;
    const QJsonObject &currentFilters() const { return filters; }
    void reportError(const QString& message,const QString& summary={});
    void refresh(bool rebuild = true,bool reload = true);
    void activateLibrary(qint64 root, bool scan = true);
    void openLibrary(const QString &path,qint64 expectedRoot=0);
    void libraryMenu();
    void showAbout(bool refresh=true);
    void startAnnouncementCheck(const QUrl& endpoint=QUrl(QStringLiteral("https://43.103.46.215/api/announcement")),int timeoutMs=10000);
    void importPaths(const QStringList &paths, const QJsonObject &target = {});
    void dropLocalPaths(const QStringList& paths,const QJsonObject& target={});
    void downloadXiaohongshu(const QJsonObject& note,qint64 root,const QString& folder,const std::function<void(const QJsonObject&)>& completion={});
    void downloadBilibili(const QString& link,qint64 root,const QString& folder,const std::function<void(const QJsonObject&)>& completion={});
    void clearFilters();
    void travel(int step);
    void openPreview();
    void closePreview();
    void toggleInspector();
    void enableTray();
    void restore();
    void exitFromTray();
    void showDemo() { loadDemo(); }
  signals:
    void closedNormally();

  protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void hideEvent(QHideEvent *event) override;
};
} // namespace Foldera
