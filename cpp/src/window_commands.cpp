#include "ui_language.h"
#include "bilibili.h"
#include "animated_menu.h"
#include <algorithm>
#include "clipboard_images.h"
#include "main_window.h"
#include "ai_detection.h"
#include "ui_theme.h"
#include <QtCore/QDateTime>
#include <QtCore/QStringListModel>
#include <QtCore/QFile>
#include <QtCore/QTimer>
#include <QtCore/QDirIterator>
#include <QtCore/QJsonDocument>
#include <QtCore/QMimeData>
#include <QtCore/QProcess>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGui/QClipboard>
#include <QtGui/QCursor>
#include <QtGui/QDesktopServices>
#include <QtGui/QShortcut>
#include <QtWidgets/QListWidget>
namespace Foldera {
namespace {
bool typing() {
    auto *w = QApplication::focusWidget();
    return qobject_cast<QLineEdit *>(w) || qobject_cast<QTextEdit *>(w) ||
           qobject_cast<QPlainTextEdit *>(w) || qobject_cast<QAbstractSpinBox *>(w);
}
QJsonArray idsOf(const Rows &rows) {
    QJsonArray ids;
    for (const auto &row : rows)
        ids.append(row.value("id"));
    return ids;
}
QJsonObject dataOf(QTreeWidgetItem *item) {
    return item ? item->data(0, Qt::UserRole).toJsonObject() : QJsonObject{};
}
class RecordedAction : public QUndoCommand {
    bool first = true;
    std::function<void()> reverse, forward;

  public:
    RecordedAction(const QString &name, std::function<void()> undo, std::function<void()> redo)
        : QUndoCommand(name), reverse(std::move(undo)), forward(std::move(redo)) {}
    void undo() override { reverse(); }
    void redo() override {
        if (first)
            first = false;
        else
            forward();
    }
};
} // namespace
void MainWindow::buildMenus() {
    auto add = [this](QMenu *menu, const QString &title, const std::function<void()> &callback,
                      const QString &key = QString(), const QString &icon = QString()) {
        auto *action = menu->addAction(icon.isEmpty() ? QIcon() : Theme::icon(icon), title);
        connect(action, &QAction::triggered, this, [this, callback] { guard(callback); });
        if (!key.isEmpty())
            action->setShortcut(QKeySequence(key));
        addAction(action);
        return action;
    };
    auto management=[](QAction* action){action->setProperty("libraryManagement",true);return action;};
    auto *file = addAnimatedMenu(menuBar(),Foldera::I18n::text("ui.39932f24fe11"));
    auto *open = add(
        file, Foldera::I18n::text("ui.8477b6950442"),
        [this] { pick(Foldera::I18n::text("ui.7c8a29747ac3"), [this](const QString &path) { openLibrary(path); }); },
        "Ctrl+O", "folder");
    open->setShortcuts({QKeySequence("Ctrl+O"), QKeySequence("Ctrl+Shift+O")});
    add(file, Foldera::I18n::text("ui.5fdfb364722b"), [this] { libraryMenu(); });
    management(add(file, Foldera::I18n::text("ui.90126dd6508f"), [this] {
        if (!currentLibrary().isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(currentLibrary().value("path").toString()));
    }));
    management(add(file, Foldera::I18n::text("ui.d2e1178f7a3d"), [this] { activateLibrary(0); }));
    file->addSeparator();
    add(file, Foldera::I18n::text("ui.a16e62700f89"), [this] { exportCopies(); }, "Ctrl+Shift+E", "export");
    add(file,I18n::text("screenshot.name"),[this]{takeScreenshot();},{},"screenshot")->setObjectName("takeScreenshot");
    add(file,I18n::text("notes.title"),[this]{showQuickNotebook();})->setObjectName("showQuickNotebook");
    management(add(file, Foldera::I18n::text("ui.24f7eaa4cd84"), [this] { exportMetadata(true); }));
    management(add(file, Foldera::I18n::text("ui.1b87e341c6a8"), [this] { exportMetadata(); }));
    management(add(file, Foldera::I18n::text("ui.add0b764d629"), [this] { importMetadata(); }));
    file->addSeparator();
    add(file, Foldera::I18n::text("ui.df3d58c7d84b"), [this] { preferences(); }, "Ctrl+,", "settings");
    add(file, Foldera::I18n::text("ui.dbfd0764e83a"), [this] { close(); }, "Ctrl+W");
    auto *edit = addAnimatedMenu(menuBar(),Foldera::I18n::text("ui.051836569928"));
    add(
        edit, Foldera::I18n::text("ui.926a50b98ece"),
        [this] {
            inspector->flush();
            if (typing())
                QMetaObject::invokeMethod(QApplication::focusWidget(), "undo");
            else if(session.isEditingFavorites()) {
                const auto root=session.activeLibrary();auto waiting=std::make_shared<QMetaObject::Connection>();auto succeeded=std::make_shared<bool>(false);
                connect(&session,&LibrarySession::favoritesSettled,this,[succeeded](bool success){*succeeded=success;},Qt::SingleShotConnection);
                *waiting=connect(&session,&LibrarySession::busyChanged,this,[this,root,waiting,succeeded](bool) {if(session.hasPendingOperations()) return;disconnect(*waiting);if(*succeeded) session.stackFor(root)->undo();});
            } else if(session.isEditingTags()) {
                const auto root=session.activeLibrary();
                connect(&session,&LibrarySession::tagEditsSettled,this,[this,root](bool success){if(success) session.stackFor(root)->undo();},Qt::SingleShotConnection);
            } else if(session.isRemovingAssets()) {
                const auto root=session.activeLibrary();
                connect(&session,&LibrarySession::removalsSettled,this,[this,root](bool success){if(success) session.stackFor(root)->undo();},Qt::SingleShotConnection);
            } else if(gallery->isSavingOrder()) {
                const auto root=session.activeLibrary();
                connect(gallery,&GalleryView::orderSaveSettled,this,[this,root](bool success){if(success) session.stackFor(root)->undo();},Qt::SingleShotConnection);
            } else session.undoStack()->undo();
        },
        "Ctrl+Z");
    add(
        edit, Foldera::I18n::text("ui.03717b6f1070"),
        [this] {
            if (typing())
                QMetaObject::invokeMethod(QApplication::focusWidget(), "redo");
            else if(session.isEditingFavorites()) {
                const auto root=session.activeLibrary();auto waiting=std::make_shared<QMetaObject::Connection>();auto succeeded=std::make_shared<bool>(false);
                connect(&session,&LibrarySession::favoritesSettled,this,[succeeded](bool success){*succeeded=success;},Qt::SingleShotConnection);
                *waiting=connect(&session,&LibrarySession::busyChanged,this,[this,root,waiting,succeeded](bool) {if(session.hasPendingOperations()) return;disconnect(*waiting);if(*succeeded) session.stackFor(root)->redo();});
            } else if(session.isEditingTags()) {
                const auto root=session.activeLibrary();
                connect(&session,&LibrarySession::tagEditsSettled,this,[this,root](bool success){if(success) session.stackFor(root)->redo();},Qt::SingleShotConnection);
            } else if(session.isRemovingAssets()) {
                const auto root=session.activeLibrary();
                connect(&session,&LibrarySession::removalsSettled,this,[this,root](bool success){if(success) session.stackFor(root)->redo();},Qt::SingleShotConnection);
            } else if(gallery->isSavingOrder()) {
                const auto root=session.activeLibrary();
                connect(gallery,&GalleryView::orderSaveSettled,this,[this,root](bool success){if(success) session.stackFor(root)->redo();},Qt::SingleShotConnection);
            } else session.undoStack()->redo();
        },
        "Ctrl+Y");
    edit->addSeparator();
    add(
        edit, Foldera::I18n::text("ui.3a5040b68abf"),
        [this] {
            if (typing())
                QMetaObject::invokeMethod(QApplication::focusWidget(), "selectAll");
            else {
                gallery->setFocus();
                gallery->selectAll();
            }
        },
        "Ctrl+A");
    add(edit, Foldera::I18n::text("ui.0b28fc7ccbd4"), [this] { copy(); }, "Ctrl+C");
    add(edit, Foldera::I18n::text("ui.335179267471"), [this] { paste(); }, "Ctrl+V");
    add(edit, Foldera::I18n::text("ui.3e11925eb6cf"), [this] { copy(true); }, "Ctrl+Shift+C");
    edit->addSeparator();
    add(edit, Foldera::I18n::text("ui.fe19ae54d626"), [this] {detectSelectedImages();}, "", "ai_detect")->setObjectName("detectAiImages");
    add(edit, Foldera::I18n::text("ui.cdcd9666ff73"), [this] { editTags(); }, "Ctrl+T", "tag");
    add(edit, Foldera::I18n::text("ui.0d0cbac2eee5"), [this] { renameSelection(); }, "F2");
    add(edit, Foldera::I18n::text("ui.bfd3f6070f7d"), [this] { moveSelection(); });
    auto *remove =
        add(edit, Foldera::I18n::text("ui.76f9f0c02532"), [this] { removeSelection(); }, "Delete", "trash");
    connect(qApp, &QApplication::focusChanged, remove,
            [remove](QWidget *, QWidget *) { remove->setEnabled(!typing()); });
    auto *view = addAnimatedMenu(menuBar(),Foldera::I18n::text("ui.1c5c06713870"));
    add(
        view, Foldera::I18n::text("ui.a0a3a81af84c"),
        [this] {
            closePreview();
            search->setFocus();
            search->selectAll();
        },
        "Ctrl+F", "search");
    add(view, Foldera::I18n::text("ui.de9fdddf948d"), [this] { toggleInspector(); }, {}, "info");
    add(view, Foldera::I18n::text("ui.657d9cbf45ec"), [this] { clearFilters(); }, "Ctrl+L");
    auto *library = addAnimatedMenu(menuBar(),Foldera::I18n::text("ui.89e906481e9f"));
    management(add(
        library, Foldera::I18n::text("ui.daf5103f90cc"),
        [this] {
            if (session.busy())
                session.cancel();
            else
                session.requestScan();
        },
        "F5", "sync"));
    management(add(
        library, Foldera::I18n::text("ui.13654f529463"),
        [this] {
            session.requestScan(true);
            navigate({{"type", "view"}, {"view", "duplicates"}}, Foldera::I18n::text("ui.3b0db02d8063"));
        },
        {}, "duplicate"));
    add(library, Foldera::I18n::text("ui.c7e58f26af6c"), [this] { saveCollection(); }, {}, "pin");
    library->addSeparator();
    management(add(library, Foldera::I18n::text("ui.a369949c8b98"), [this] {
        const auto row = currentLibrary();
        if (row.isEmpty())
            return;
        const auto root = row.value("id").toInteger();
        startNameEdit(
            brand, row.value("name").toString(),
            [this] { return QRect(12, 12, qMax(80, brand->width() - 30), 30); },
            [](const QString &name) {
                if (name.trimmed().isEmpty())
                    throw Error(Foldera::I18n::text("ui.46f955f299a8"));
            },
            [this, root](const QString &name) {
                session.catalog.dispatch({{"method", "rename_library"}, {"root_id", root}, {"name", name}});
                refresh(false,false);
            });
    }));
    management(add(library, Foldera::I18n::text("ui.f7d5d6b1de53"), [this] {
        const auto root = session.activeLibrary();
        if (root)
            pick(Foldera::I18n::text("ui.6edc209ab261"), [this, root](const QString &path) {
                session.enqueue(
                    [root, path](Catalog &catalog, const FileTask &) {
                        catalog.relinkRoot(root, path);
                        return QJsonObject{};
                    },
                    {}, Foldera::I18n::text("ui.02426406663b"), root);
            });
    }));
    management(add(library, Foldera::I18n::text("ui.d08c60827947"), [this] {
        const auto root = session.activeLibrary();
        if (!root)
            return;
        session.catalog.dispatch({{"method", "archive_library"}, {"root_id", root}});
        const auto roots = session.catalog.roots();
        activateLibrary(roots.isEmpty() ? 0 : roots.first().value("id").toInteger());
        notice->display(Foldera::I18n::text("ui.fa78dada04bf"), false,
                        Foldera::I18n::text("ui.926a50b98ece"), [this, root] {
                            session.catalog.dispatch(
                                {{"method", "archive_library"}, {"root_id", root}, {"archived", false}});
                            activateLibrary(root);
                        });
    }));
    management(add(library, Foldera::I18n::text("ui.ae54444218f2"), [this] {
        const auto errors = QJsonDocument::fromJson(settings.value("last_scan_errors").toByteArray()).array();
        QStringList text;
        for (const auto &value : errors)
            text.append(value.isString() ? value.toString()
                                         : QString::fromUtf8(QJsonDocument(value.toObject()).toJson()));
        info(Foldera::I18n::text("ui.783a9e3ae470"), text.isEmpty() ? Foldera::I18n::text("ui.0af79a9f926a")
                                                        : text.mid(0, 200).join("\n\n"));
    }));
    auto *help = addAnimatedMenu(menuBar(),Foldera::I18n::text("ui.a57cfcb8428d"));help->setObjectName("menuHelp");
    add(help, Foldera::I18n::text("ui.6da0c434e651"), [this] {
        info(Foldera::I18n::text("ui.6da0c434e651"),
             Foldera::I18n::text("ui.5edd18451e37"));
    });
    add(help, Foldera::I18n::text("ui.f68dc06905f0"), [this] { loadDemo(); });
    add(help, I18n::text("ui.a2a6b3f0ef9d"), [this] {showAbout();});
    menuBar()->hide();
    auto bind = [this](const QString &key, const std::function<void()> &callback, bool protect = true) {
        auto *shortcut = new QShortcut(QKeySequence(key), this);
        connect(shortcut, &QShortcut::activated, this, [this, callback, protect] {
            if (!protect || !typing())
                guard(callback);
        });
        if (protect) {
            connect(qApp, &QApplication::focusChanged, shortcut,
                    [shortcut](QWidget *, QWidget *) { shortcut->setEnabled(!typing()); });
        }
    };
    bind("Alt+Left", [this] { travel(-1); }, false);
    bind("Alt+Right", [this] { travel(1); }, false);
    bind("Return", [this] {
        if (navigation->hasFocus()) {
            if (auto *item = navigation->currentItem())
                navigate(dataOf(item), item->text(0));
        } else
            openExternal();
    });
    bind("F", [this] { favoriteSelection(); });
    for (int n = 0; n <= 5; ++n)
        bind(QString::number(n), [this, n] {session.editMetadata(preview?QJsonArray{preview->currentId()}:selectedIds(), "rating", n); });
    bind("Tab", [this] {
        if (gallery->hasFocus())
            toggleInspector();
        else
            focusNextChild();
    });
    bind("Esc", [this] {
        if (quickPreview && quickPreview->isVisible())
            closeQuickPreview();
        else if (preview)
            returnFromPreview();
        else if (dialogs->isVisible()) {
            dialogs->dismiss();
            gallery->setFocus();
        } else if (search->hasFocus() && !search->text().isEmpty())
            search->clear();
        else {
            gallery->clearSelection();
            gallery->setFocus();
        }
    });
}
void MainWindow::pick(const QString &title, const std::function<void(const QString &)> &done, bool directory,
                      bool save, const QString &filename, const QString &filter, bool withinLibrary,
                      const Rows &chosenFolders, const Rows &chosenAssets) {
    if(directory && withinLibrary) {
        auto* dialog=new OperationDialog(this);dialog->setObjectName("moveTargetDialog");dialog->setWindowTitle(title);
        auto* layout=new QVBoxLayout(dialog);auto* folders=new FolderTree;
        auto* top=new QTreeWidgetItem(folders,QStringList{currentLibrary().value("name").toString()});
        FolderTree::setFolderIcon(top);
        QHash<QString,QString> colors,folderIcons;
        for(const auto& row:session.catalog.query("SELECT rel_path,color,icon FROM folder_settings WHERE root_id=?",{session.activeLibrary()}))
            {colors[row.value("rel_path").toString()]=row.value("color").toString();folderIcons[row.value("rel_path").toString()]=row.value("icon").toString();}
        top->setData(0,Qt::UserRole,QString());QHash<QString,QTreeWidgetItem*> nodes;nodes[""]=top;
        for(const auto& path:session.catalog.folderPaths(session.activeLibrary())) {auto parent=QFileInfo(path).path();if(parent==".") parent.clear();
            auto* item=new QTreeWidgetItem(nodes.value(parent,top),QStringList{QFileInfo(path).fileName()});item->setData(0,Qt::UserRole,path);FolderTree::setFolderIcon(item,colors.value(path),folderIcons.value(path));nodes[path]=item;
        }
        const int count=chosenFolders.size()+chosenAssets.size();dialog->setWindowTitle(Foldera::I18n::text("ui.322c03d00541").arg(count));
        auto* reason=new QLabel;reason->setWordWrap(true);reason->setObjectName("muted");layout->addWidget(reason);
        QString current=filters.value("folder").toString();if(!chosenAssets.isEmpty()) {current=QFileInfo(chosenAssets.first().value("rel_path").toString()).path();if(current==".") current.clear();}else if(!chosenFolders.isEmpty()){current=QFileInfo(chosenFolders.first().value("folder").toString()).path();if(current==".")current.clear();}
        const auto allPaths=session.catalog.folderPaths(session.activeLibrary());QStringList sources;for(const auto& folder:chosenFolders) sources.append(folder.value("folder").toString());sources=FileOperations::topFolders(sources);
        auto* scope=new QLabel;scope->setWordWrap(true);QStringList locations;
        for(const auto& asset:chosenAssets){auto parent=QFileInfo(asset.value("rel_path").toString()).path();if(parent==".")parent.clear();const auto label=parent.isEmpty()?Foldera::I18n::text("ui.42ee2863b6d7"):parent;if(!locations.contains(label))locations.append(label);}
        if(locations.isEmpty())locations.append(current.isEmpty()?Foldera::I18n::text("ui.42ee2863b6d7"):current);scope->setText(Foldera::I18n::text("ui.4af28f729d6b")+locations.join(Foldera::I18n::text("ui.c4a40ea8fe35")));layout->insertWidget(0,scope);
        for(auto it=nodes.begin();it!=nodes.end();++it) {
            QString why;bool available=true;
            for(const auto& source:sources) {
                const auto destination=(it.key().isEmpty()?QString():it.key()+'/')+QFileInfo(source).fileName();
                if(it.key()==source||it.key().startsWith(source+'/')) why=Foldera::I18n::text("ui.fd1fdf8448cd");
                else if(destination==source&&chosenAssets.isEmpty()) why=Foldera::I18n::text("ui.cfed907ec0a9");
                else if(destination!=source) for(const auto& path:allPaths)if(path.compare(destination,Qt::CaseInsensitive)==0)why=Foldera::I18n::text("ui.49050e3651ef");
            }
            for(const auto& asset:chosenAssets){auto parent=QFileInfo(asset.value("rel_path").toString()).path();if(parent==".")parent.clear();if(chosenFolders.isEmpty()&&parent==it.key())why=Foldera::I18n::text("ui.5273573f76b1");}
            if(!why.isEmpty())available=false;
            if(available&&!chosenAssets.isEmpty())why=Foldera::I18n::text("ui.c7db4b0e1703");
            it.value()->setData(0,Qt::UserRole+1,why);
            it.value()->setData(0,Qt::UserRole+2,available);if(!available){it.value()->setText(0,it.value()->text(0)+QStringLiteral(" · ")+why);it.value()->setFlags(it.value()->flags()&~Qt::ItemIsSelectable);it.value()->setForeground(0,QColor(Theme::color("muted")));}
        }
        top->setExpanded(true);auto* initial=nodes.value(current,top);folders->setCurrentItem(initial);for(auto* parent=initial->parent();parent;parent=parent->parent())parent->setExpanded(true);layout->addWidget(folders);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);buttons->button(QDialogButtonBox::Cancel)->setText(Foldera::I18n::text("ui.2cd0f3be8738"));buttons->button(QDialogButtonBox::Ok)->setText(Foldera::I18n::text("ui.2ddcb0158c8a"));layout->addWidget(buttons);auto update=[folders,buttons,reason]{const auto* item=folders->currentItem();const bool enabled=item&&item->data(0,Qt::UserRole+2).toBool();buttons->button(QDialogButtonBox::Ok)->setEnabled(enabled);reason->setText(item?item->data(0,Qt::UserRole+1).toString():Foldera::I18n::text("ui.7383d2b307f9"));};connect(folders,&QTreeWidget::currentItemChanged,dialog,[update]{update();});update();
        connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
        const auto base=currentLibrary().value("path").toString();
        dialogs->present(dialog,[this,folders,done,base] {if(auto* item=folders->currentItem();item&&item->data(0,Qt::UserRole+2).toBool()) guard([&]{done(QDir(base).filePath(item->data(0,Qt::UserRole).toString()));});});
        return;
    }
    auto *dialog = new FilePickerDialog(this, title,
                                   directory ? currentLibrary().value("path").toString() : filename, filter);
    dialog->setOption(QFileDialog::DontUseNativeDialog);
    dialog->setFileMode(directory ? QFileDialog::Directory
                        : save    ? QFileDialog::AnyFile
                                  : QFileDialog::ExistingFile);
    dialog->setAcceptMode(save ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
    dialogs->present(dialog, [this, dialog, done] {
        const auto files = dialog->selectedFiles();
        if (!files.isEmpty())
            guard([&] { done(files.first()); });
    });
}
void MainWindow::textDialog(const QString &title, const QString &description,
                           const std::function<void(const QString &)> &done, const QString &initial) {
    auto *dialog = new OperationDialog(this);
    dialog->setWindowTitle(title);
    auto *layout = new QVBoxLayout(dialog);
    auto *label = new QLabel(description);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto *input = new QLineEdit(initial);
    layout->addWidget(input);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    dialogs->present(dialog, [this, input, done] { guard([&] { done(input->text().trimmed()); }); });
    input->setFocus();
    input->selectAll();
}
void MainWindow::info(const QString &title, const QString &text) {
    auto *dialog = new OperationDialog(this);
    dialog->setWindowTitle(title);
    auto *layout = new QVBoxLayout(dialog);
    auto *content = new QPlainTextEdit;
    content->setReadOnly(true);
    content->setPlainText(text);
    content->setFixedHeight(230);
    layout->addWidget(content);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->button(QDialogButtonBox::Close)->setText(Foldera::I18n::text("ui.3fd47edce45b"));
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialogs->present(dialog);
}

void MainWindow::createLibrary() {
    const auto current=currentLibrary().value("path").toString();
    auto* dialog=new FilePickerDialog(this,Foldera::I18n::text("ui.cf74210bf641"),current.isEmpty()?QDir::homePath():QFileInfo(current).absolutePath());
    dialog->setObjectName("createLibraryDialog");dialog->setOption(QFileDialog::DontUseNativeDialog);dialog->setOption(QFileDialog::DontConfirmOverwrite);dialog->setFileMode(QFileDialog::AnyFile);dialog->setAcceptMode(QFileDialog::AcceptSave);dialog->setFilter(QDir::Dirs|QDir::Drives|QDir::NoDotAndDotDot);dialog->setLabelText(QFileDialog::FileName,Foldera::I18n::text("ui.19b92340f2c0"));dialog->setLabelText(QFileDialog::Accept,Foldera::I18n::text("ui.50ef2f4cf6a4"));dialog->selectFile(Foldera::I18n::text("ui.645c2f969779"));
    dialogs->present(dialog,[this,dialog] {const auto files=dialog->selectedFiles();if(files.isEmpty()) return;guard([&] {const auto path=files.first();QFileInfo info(path);if(info.exists()&&(!info.isDir()||!QDir(path).entryList(QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::Hidden).isEmpty())) throw Error(Foldera::I18n::text("ui.660c0cfdcd69"));if(!QDir().mkpath(path)) throw Error(Foldera::I18n::text("ui.98e60c1a52b5"));openLibrary(path);});});
}
void MainWindow::importEagleLibrary() {
    pick(Foldera::I18n::text("ui.74ba312c5701"),[this](const QString& source) {
        bool valid=false;guard([&] {QFile metadata(source+"/metadata.json");if(!metadata.open(QIODevice::ReadOnly)||!QJsonDocument::fromJson(metadata.readAll()).object().value("folders").isArray()||!QFileInfo(source+"/images").isDir()) throw Error(Foldera::I18n::text("ui.7e006e073db4"));valid=true;});if(!valid) return;
        QTimer::singleShot(0,this,[this,source] {pick(Foldera::I18n::text("ui.6131e63ae808"),[this,source](const QString& destination) {
            session.enqueue([source,destination](Catalog& catalog,const FileTask& task) {for(const auto& library:catalog.roots(true)) {const auto path=library.value("path").toString();if(within(destination,path)||within(path,destination)) throw Error(Foldera::I18n::text("ui.ab3a9ed960a2"));}auto result=FileOperations::convertEagle(source,destination,task);result["root_id"]=catalog.openLibrary(result.value("path").toString()).value("id");return result;},[this](const QJsonObject& result) {activateLibrary(result.value("root_id").toInteger(),false);},Foldera::I18n::text("ui.7fef6d72420a"),0,false,true);
        });});
    });
}
void MainWindow::libraryMenu() {
    AnimatedMenu menu(this);menu.setObjectName("librarySwitchMenu");menu.setFixedWidth(236);
    menu.addAction(Theme::icon("plus"),Foldera::I18n::text("ui.cf74210bf641"),this,&MainWindow::createLibrary);
    menu.addAction(Theme::icon("folder"),Foldera::I18n::text("ui.37aa814842aa"),this,[this] {pick(Foldera::I18n::text("ui.37aa814842aa"),[this](const QString& path){openLibrary(path);});});
    auto* importEagle=menu.addAction(Theme::icon("image"),Foldera::I18n::text("ui.7fef6d72420a"),this,&MainWindow::importEagleLibrary);importEagle->setObjectName("importEagleLibrary");
    const auto roots=session.catalog.roots();int count=0;
    for(const auto& id:settings.value("recent_libraries").toStringList()) {
        for(const auto& row:roots) if(row.value("id").toInteger()==id.toLongLong()) {
            if(count==0) menu.addSection(Foldera::I18n::text("ui.b6d7cbc94dba"));
            auto* action=menu.addAction(menu.fontMetrics().elidedText(row.value("name").toString(),Qt::ElideRight,136));action->setData(row.value("id").toVariant());action->setCheckable(true);action->setChecked(row.value("id").toInteger()==session.activeLibrary());
            connect(action,&QAction::triggered,this,[this,row] {openLibrary(row.value("path").toString());});++count;break;
        }
        if(count==3) break;
    }
    if(session.activeLibrary()){auto* manage=addAnimatedSubmenu(menu,Foldera::I18n::text("ui.721c8f791e1c"));for(auto* group:menuBar()->actions())if(group->menu())for(auto* action:group->menu()->actions())if(action->property("libraryManagement").toBool())manage->addAction(action); }
    menu.addSeparator();
    auto* settingsAction=menu.addAction(Theme::icon("settings"),Foldera::I18n::text("ui.df3d58c7d84b"),this,&MainWindow::preferences);settingsAction->setObjectName("openSettings");
    auto* aboutAction=menu.addAction(Theme::icon("info"),I18n::text("about.action"),this,[this]{showAbout();});aboutAction->setObjectName("openAbout");
    menu.exec(QCursor::pos());
}
void MainWindow::presetMenu(const QString &key, const QList<QPair<QString, QJsonValue>> &values,
                            QWidget *anchor) {
    AnimatedMenu menu(this);
    for (const auto &value : values) {
        auto *action = menu.addAction(value.first);
        action->setCheckable(true);
        action->setChecked(key=="kind" ? filters.value(key).toString()==value.second.toString() : filters.value(key).toDouble()==value.second.toDouble());
        action->setData(value.second.toVariant());
        connect(action, &QAction::triggered, this, [this, key, value] {
            if(filters.value(key)==value.second)return;
            filters[key] = value.second;
            refresh(false);
        });
    }
    menu.execAt(anchor);
}
void MainWindow::tagFilterMenu(QWidget*) {
    auto* dialog=new OperationDialog(this);dialog->setWindowTitle(Foldera::I18n::text("ui.0d9504be7567"));auto* layout=new QVBoxLayout(dialog);auto* search=new QLineEdit;search->setPlaceholderText(Foldera::I18n::text("ui.4ce456272d25"));layout->addWidget(search);auto* list=new QListWidget;list->setSelectionMode(QAbstractItemView::SingleSelection);layout->addWidget(list);auto* all=new QListWidgetItem(Foldera::I18n::text("ui.b709cb12f0ab"),list);all->setData(Qt::UserRole,QString());for(const auto& row:session.catalog.tags(session.activeLibrary())) {auto* item=new QListWidgetItem(row.value("name").toString()+Foldera::I18n::text("ui.788f8da11e5c").arg(row.value("count").toInt()),list);item->setData(Qt::UserRole,row.value("name").toString());if(filters.value("tags").toArray().contains(row.value("name"))) list->setCurrentItem(item);}
    connect(search,&QLineEdit::textChanged,dialog,[list](const QString& value){for(int i=0;i<list->count();++i) list->item(i)->setHidden(i>0&&!list->item(i)->text().contains(value,Qt::CaseInsensitive));});auto apply=[this,dialog,list]{if(auto* item=list->currentItem()) {const auto name=item->data(Qt::UserRole).toString();filters["tags"]=name.isEmpty()?QJsonArray():QJsonArray{name};dialog->accept();refresh(false);}};connect(list,&QListWidget::itemClicked,dialog,[apply]{apply();});connect(list,&QListWidget::itemActivated,dialog,[apply]{apply();});dialogs->present(dialog);search->setFocus();
}
void MainWindow::colorMenu(QWidget *anchor) {
    AnimatedMenu menu(this);
    menu.addAction(Foldera::I18n::text("ui.85111a4afcaa"), this, [this] {
        filters["color"] = "";
        refresh(false);
    });
    for (const auto &pair : Theme::colorPresets("filter")) {
        QPixmap pix(16, 16);
        pix.fill(QColor(pair.second));
        menu.addAction(QIcon(pix), pair.first, this, [this, pair] {
            filters["color"] = pair.second;
            refresh(false);
        });
    }
    menu.execAt(anchor);
}
void MainWindow::sortMenu() {
    AnimatedMenu menu(this);
    menu.addSection(timeSortButton->isChecked()?Foldera::I18n::text("ui.791cd21aacaa"):filters.value("sort")=="used"?Foldera::I18n::text("ui.b44ae4f7caad"):Foldera::I18n::text("ui.a96c9a854190"));
    for (const auto &pair : QList<QPair<QString, QString>>{{Foldera::I18n::text("ui.0f59d3742e06"), "manual"},
                                                           {Foldera::I18n::text("ui.f9294e9ea241"), "added"},
                                                           {Foldera::I18n::text("ui.273c65ddc3f1"), "name"},
                                                           {Foldera::I18n::text("ui.257bbcc44c83"), "modified"},
                                                           {Foldera::I18n::text("ui.b9bf6916437a"), "size"},
                                                           {Foldera::I18n::text("ui.96fff2e26c8d"), "rating"},
                                                           {Foldera::I18n::text("ui.9a8457b3dc84"), "type"},
                                                           {Foldera::I18n::text("ui.604821e717f4"), "dimensions"},
                                                           {Foldera::I18n::text("ui.1c75508642bc"), "random"}}) {
        const bool asc=filters.value("ascending").toBool();const auto label=QMap<QString,QString>{{"added",asc?Foldera::I18n::text("ui.8c7b417de5c5"):Foldera::I18n::text("ui.84c6414fa6ba")},{"modified",asc?Foldera::I18n::text("ui.f963a1a9ce46"):Foldera::I18n::text("ui.70b568393ae5")},{"name",asc?Foldera::I18n::text("ui.4860c5c16154"):Foldera::I18n::text("ui.280c1518844b")},{"size",asc?Foldera::I18n::text("ui.c5255e18cd95"):Foldera::I18n::text("ui.1d4e0bcfcec4")},{"rating",asc?Foldera::I18n::text("ui.11dc50218bfa"):Foldera::I18n::text("ui.3a14813af506")},{"type",asc?Foldera::I18n::text("ui.b57f1866fe78"):Foldera::I18n::text("ui.a29ad9117a50")},{"dimensions",asc?Foldera::I18n::text("ui.314fc08127cd"):Foldera::I18n::text("ui.86a8df37be9f")}}.value(pair.second,pair.first);
        auto *action = menu.addAction(label);
        action->setCheckable(true);
        action->setChecked(!timeSortButton->isChecked()&&filters.value("sort") == pair.second);
        connect(action, &QAction::triggered, this, [this, pair] {
            timeSortButton->setChecked(false);filters["sort"] = pair.second;
            settings.setValue("sort", pair.second);
            refresh(false);
        });
    }
    menu.addSeparator();
    if(filters.value("sort")!="manual"&&filters.value("sort")!="used"&&filters.value("sort")!="random"){
        const auto sort=filters.value("sort").toString();const auto labels=QMap<QString,QStringList>{{"added",{Foldera::I18n::text("ui.c2fb4c34d471"),Foldera::I18n::text("ui.c7a4163933cf")}},{"modified",{Foldera::I18n::text("ui.c2fb4c34d471"),Foldera::I18n::text("ui.c7a4163933cf")}},{"name",{Foldera::I18n::text("ui.280c1518844b"),Foldera::I18n::text("ui.4860c5c16154")}},{"type",{Foldera::I18n::text("ui.a29ad9117a50"),Foldera::I18n::text("ui.b57f1866fe78")}},{"size",{Foldera::I18n::text("ui.1d4e0bcfcec4"),Foldera::I18n::text("ui.c5255e18cd95")}},{"rating",{Foldera::I18n::text("ui.3a14813af506"),Foldera::I18n::text("ui.11dc50218bfa")}},{"dimensions",{Foldera::I18n::text("ui.86a8df37be9f"),Foldera::I18n::text("ui.314fc08127cd")}}}.value(sort,{Foldera::I18n::text("ui.c2fb4c34d471"),Foldera::I18n::text("ui.c7a4163933cf")});for(int i=0;i<2;++i){auto* action=menu.addAction(labels[i]);action->setCheckable(true);action->setChecked(!timeSortButton->isChecked()&&filters.value("ascending").toBool()==bool(i));connect(action,&QAction::triggered,this,[this,i]{timeSortButton->setChecked(false);filters["ascending"]=bool(i);settings.setValue("ascending",bool(i));refresh(false);});}
    }
    menu.addAction(Foldera::I18n::text("ui.1dcd0ac9c1ff"), this, &MainWindow::advancedFilters);
    menu.addAction(Foldera::I18n::text("ui.534f96dc4b7f"), this, &MainWindow::saveCollection);
    menu.exec(QCursor::pos());
}
void MainWindow::advancedFilters() {
    auto *dialog = new OperationDialog(this);
    dialog->setWindowTitle(Foldera::I18n::text("ui.dbdccc3594d6"));
    auto *form = new QFormLayout(dialog);
    auto *ext = new QLineEdit(filters.value("extension").toString());
    ext->setPlaceholderText(Foldera::I18n::text("ui.1d88411790a4"));
    auto *width = new QSpinBox;
    width->setRange(0, 100000);width->setSpecialValueText(Foldera::I18n::text("ui.f203d577d142"));
    width->setSuffix(" px");
    width->setValue(filters.value("min_width").toInt());
    form->addRow(Foldera::I18n::text("ui.8068350f3f79"), ext);
    form->addRow(Foldera::I18n::text("ui.e57c5798603a"), width);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    dialogs->present(dialog, [this, ext, width] {
        auto extension = ext->text().trimmed().toLower();
        while (extension.startsWith('.'))
            extension.remove(0, 1);
        filters["extension"] = extension;
        filters["min_width"] = width->value();
        refresh(false);
    });
}

void MainWindow::saveCollection() {
    const auto root = session.activeLibrary();
    if (!root)
        return;
    const auto state = filters;
    textDialog(Foldera::I18n::text("ui.5d1c3d1e2443"), Foldera::I18n::text("ui.3c4b8df0f7a4"),
              [this, root, state](const QString &name) {
                  if (name.isEmpty())
                      throw Error(Foldera::I18n::text("ui.ccdcd6b3f900"));
                  session.catalog.saveCollection(name, state, root);
                  refresh();
              });
}
void MainWindow::startNameEdit(QWidget *parent, const QString &text, const std::function<QRect()> &anchor,
                               const std::function<void(const QString &)> &validate,
                               const std::function<void(const QString &)> &apply) {
    if (nameEditor)
        nameEditor->finish(false);
    auto *editor = new InlineNameEditor(parent, text, anchor, validate);
    nameEditor = editor;

    connect(editor, &InlineNameEditor::accepted, this, [this, editor, text, apply](const QString &value) {
        if (nameEditor == editor)
            nameEditor = nullptr;
        if (value != text)
            guard([&] { apply(value); });
        if(refreshPending)refreshTimer.start(0);
    });
    connect(editor, &InlineNameEditor::cancelled, this, [this, editor] {
        if (nameEditor == editor)
            nameEditor = nullptr;
        if(refreshPending)refreshTimer.start(0);
    });
}
void MainWindow::editNavigationName(const QJsonObject &data,
                                    const std::function<void(const QString &)> &validate,
                                    const std::function<void(const QString &)> &apply) {
    QTreeWidgetItemIterator iterator(navigation);
    while (*iterator) {
        auto *item = *iterator;
        const auto row = dataOf(item);
        const auto type = data.value("type");
        if (row.value("type") == type && ((type == "folder" && row.value("folder") == data.value("folder")) ||
                                          (type == "tag" && row.value("id") == data.value("id")))) {
            for (auto *parent = item->parent(); parent; parent = parent->parent())
                parent->setExpanded(true);
            navigation->setCurrentItem(item);
            navigation->doItemsLayout();
            navigation->scrollToItem(item);
            startNameEdit(
                navigation->viewport(), item->text(0),
                [this, item] {
                    const auto rect = navigation->visualItemRect(item);
                    return QRect(rect.x() + 24, rect.y() + 2, qMax(60, rect.width() - 90), rect.height() - 4);
                },
                validate, apply);
            if(nameEditor){connect(navigation->verticalScrollBar(),&QScrollBar::valueChanged,nameEditor,&InlineNameEditor::reposition);connect(navigation->horizontalScrollBar(),&QScrollBar::valueChanged,nameEditor,&InlineNameEditor::reposition);}
            return;
        }
        ++iterator;
    }
}
void MainWindow::renameFolder(const QJsonObject &data, bool grid) {
    if(data.contains("trash_group"))return;
    const auto path = data.value("path").toString();
    auto validate = [this,path,data](const QString &name) {
        if (name.trimmed().isEmpty() || name.contains(QRegularExpression("[\\\\/:*?\"<>|]")) ||
            name.endsWith('.') || name.endsWith(' '))
            throw Error(Foldera::I18n::text("ui.c85a99fa4564"));
        const auto destination = QDir(QFileInfo(path).path()).filePath(name);
        if(session.catalog.managed(data.value("root_id").toInteger())){auto parent=QFileInfo(data.value("folder").toString()).path();if(parent==".")parent.clear();const auto target=(parent.isEmpty()?QString():parent+'/')+name;for(const auto& existing:session.catalog.folderPaths(data.value("root_id").toInteger()))if(existing.compare(target,Qt::CaseInsensitive)==0&&existing.compare(data.value("folder").toString(),Qt::CaseInsensitive)!=0)throw Error(Foldera::I18n::text("ui.c516677b560d"));}
        if (QFileInfo::exists(destination) &&
            QString::compare(QDir::cleanPath(destination), QDir::cleanPath(path), Qt::CaseInsensitive) != 0)
            throw Error(Foldera::I18n::text("ui.c516677b560d"));
    };
    auto apply = [this, data](const QString &name) {
        session.renameFolder(data.value("root_id").toInteger(), data.value("folder").toString(), name);
    };
    if (grid) {
        const auto &rows = gallery->allRows();
        for (int i = 0; i < rows.size(); ++i)
            if (rows[i].value("is_folder").toBool() && rows[i].value("folder") == data.value("folder")) {
                const auto index = QPersistentModelIndex(gallery->model()->index(i, 0));
                startNameEdit(
                    gallery->viewport(), QFileInfo(path).fileName(),
                    [this, index] { return gallery->titleRect(index); }, validate, apply);
                return;
            }
    } else
        editNavigationName(data, validate, apply);
}
void MainWindow::renameSelection() {
    if (typing())
        return;
    closePreview();
    if (navigation->hasFocus()) {
        if(navigation->selectedItems().size()!=1) {notice->display(Foldera::I18n::text("ui.df21e999333d"));return;}
        const auto data = dataOf(navigation->currentItem());
        if (data.value("type") == "folder")
            renameFolder(data);
        else if (data.value("type") == "tag")
            renameTag(data);
        return;
    }
    const auto folders = gallery->selectedRows(true), rows = gallery->selectedRows();
    if (folders.size() == 1 && rows.isEmpty()) {
        renameFolder(folders.first(), true);
        return;
    }
    if (rows.size()!=1||!folders.isEmpty())return;
    auto index = gallery->currentIndex();
    auto row = QJsonObject::fromVariantMap(index.data(AssetRole).toMap());
    if (!index.isValid() || row.value("is_folder").toBool()) {
        row = rows.first();
        for (int i = 0; i < gallery->allRows().size(); ++i)
            if (gallery->allRows()[i].value("id") == row.value("id"))
                index = gallery->model()->index(i, 0);
    }
    gallery->scrollTo(index);
    const auto stable = QPersistentModelIndex(index);
    const auto suffix = QFileInfo(row.value("name").toString()).suffix();
    const auto extension = suffix.isEmpty() ? QString() : '.' + suffix;
    const auto path = session.catalog.pathFor(row);
    startNameEdit(
        gallery->viewport(), QFileInfo(row.value("name").toString()).completeBaseName(),
        [this, stable] {
            auto rect = gallery->titleRect(stable);
            rect.adjust(0, -2, 0, 4);
            return rect;
        },
        [this,path,extension,row](const QString &stem) {
            if(stem.trimmed().isEmpty())throw Error(Foldera::I18n::text("ui.ccdcd6b3f900"));validateFilename(stem + extension);
            if(session.catalog.managed(row.value("root_id").toInteger())){auto parent=QFileInfo(row.value("rel_path").toString()).path();if(parent==".")parent.clear();const auto relative=(parent.isEmpty()?QString():parent+'/')+stem+extension;if(!session.catalog.query("SELECT id FROM assets WHERE root_id=? AND rel_path=? COLLATE NOCASE AND id<>?",{row.value("root_id"),relative,row.value("id")}).isEmpty())throw Error(Foldera::I18n::text("ui.c5f2173c2e0e"));}
            const auto target = QDir(QFileInfo(path).path()).filePath(stem + extension);
            if (QFileInfo::exists(target) && canonical(target) != canonical(path))
                throw Error(Foldera::I18n::text("ui.b61c24a51f54"));
        },
        [this, row, extension](const QString &stem) {
            session.renameAssets({QJsonArray{row.value("id"), stem + extension}}, true,
                                 row.value("root_id").toInteger());
        });
}

void MainWindow::createFolder(const QJsonObject &parent) {
    const auto root = session.activeLibrary();
    if (!root)
        return;
    const auto base = targetDirectory(parent), libraryPath = currentLibrary().value("path").toString();
    if(auto* popup=QApplication::activePopupWidget())popup->close();
    const LibrarySession::Operation create=[root, base, libraryPath](Catalog &catalog, const FileTask &) {
            const bool managed=catalog.managed(root);auto parent=QDir(libraryPath).relativeFilePath(base);if(parent==".")parent.clear();
            QSet<QString> existing;for(const auto& path:catalog.folderPaths(root))existing.insert(path.toCaseFolded());
            QString relative,path;
            for(int n=1;;++n){
                const auto name=Foldera::I18n::text("ui.84244abc71de")+(n>1?QString(" (%1)").arg(n):QString());
                relative=(parent.isEmpty()?QString():parent+'/')+name;path=QDir(base).filePath(name);
                if(existing.contains(relative.toCaseFolded())||(!managed&&QFileInfo::exists(path)))continue;
                catalog.createFolder(root,parent,name);break;
            }
            return QJsonObject{{"type", "folder"}, {"root_id", root}, {"folder", relative}, {"path", path}};
        };
    const LibrarySession::Completion show=[this, root](const QJsonObject &row) {
            if (root != session.activeLibrary())
                return;
            syncFolderNavigation();gallery->refreshFolders();refresh(false,false);renameFolder(row);
        };
    // An idle catalogue already has an initialized connection. A new category is
    // persisted before its editor opens, without starting a progress task.
    if(!session.hasPendingOperations())guard([&]{show(create(session.catalog,FileTask{}));const auto warning=session.catalog.takeWarnings();if(!warning.isEmpty())reportError(warning);});
    else session.enqueue(create,show,Foldera::I18n::text("ui.84244abc71de"),root,false,false,{},false,false);
}
void MainWindow::moveSelection() {
    if(navigation->hasFocus()) {
        const auto folders=selectedFolders();
        if(folders.size()!=navigation->selectedItems().size()){notice->display(Foldera::I18n::text("ui.869e87667b92"));return;}
        moveRows(folders,{});
    } else if(filters.value("view")!="removed")moveRows(gallery->selectedRows(true),gallery->selectedRows());
}
void MainWindow::moveRows(const Rows &folders, const Rows &assets) {
    if(folders.isEmpty()&&assets.isEmpty())return;
    const auto root=session.activeLibrary();
    for(const auto& row:folders)if(row.value("root_id").toInteger()!=root||row.contains("trash_group"))return;
    for(const auto& row:assets)if(row.value("root_id").toInteger()!=root||row.value("hidden").toInt())return;
    pick(Foldera::I18n::text("ui.0d6a847af868"),[this,folders,assets,root](const QString& path){
        if(assets.isEmpty()){moveFolders(folders,path);return;}
        QStringList paths;for(const auto& row:folders)paths.append(row.value("folder").toString());
        QJsonArray changes;
        for(const auto& row:assets){
            bool contained=false;for(const auto& folder:paths)if(row.value("rel_path").toString().startsWith(folder+'/')){contained=true;break;}
            if(!contained)changes.append(QJsonArray{row.value("id"),QDir(path).filePath(row.value("name").toString()),row.value("instance_id")});
        }
        if(folders.isEmpty())session.moveAssets(changes,true,root);
        else session.moveItems(root,paths,path,changes);
    },true,false,{},{},true,folders,assets);
}
void MainWindow::moveFolders(const Rows &rows, const QString &target, const QString &anchor, bool after) {
    if (rows.isEmpty())
        return;
    const auto root = rows.first().value("root_id").toInteger();
    QStringList paths;
    for (const auto &row : rows) {
        if(row.contains("trash_group"))return;
        if (row.value("root_id").toInteger() != root)
            return;
        paths.append(row.value("folder").toString());
    }
    session.enqueue(
        [root, paths, target, anchor, after](Catalog &catalog, const FileTask &) {
            const auto beforeOrder = catalog.folderOrder(root);
            auto result = FileOperations(catalog).moveFolders(root, paths, target);
            if (!anchor.isEmpty()) {
                QStringList moved;
                for (const auto &pair : result.value("pairs").toArray())
                    moved.append(pair.toArray()[1].toString());
                catalog.placeFolders(root, moved, anchor, after);
            }
            result["before_order"] = beforeOrder;
            result["after_order"] = catalog.folderOrder(root);
            return result;
        },
        [this, root](const QJsonObject &result) {
            const auto pairs = result.value("pairs").toArray();
            if (pairs.isEmpty())
                return;
            QJsonArray reverse;
            for (const auto &pair : pairs) {
                const auto values = pair.toArray();
                reverse.append(QJsonArray{values[1], values[0]});
            }
            const auto beforeOrder = result.value("before_order").toObject(),
                       afterOrder = result.value("after_order").toObject();
            auto apply = [this, root](const QJsonArray &mappings, const QJsonObject &order) {
                session.enqueue(
                    [root, mappings, order](Catalog &catalog, const FileTask &) {
                        auto result = FileOperations(catalog).moveFolders(root, {}, QString(), mappings);
                        catalog.setFolderOrder(root, order);
                        return result;
                    },
                    {}, Foldera::I18n::text("ui.60187b35040b"), root);
            };
            session.stackFor(root)->push(new RecordedAction(
                Foldera::I18n::text("ui.60187b35040b"), [apply, reverse, beforeOrder] { apply(reverse, beforeOrder); },
                [apply, pairs, afterOrder] { apply(pairs, afterOrder); }));
        },
        Foldera::I18n::text("ui.60187b35040b"), root);
}
void MainWindow::dropFolders(const QJsonArray &values, const QJsonObject &target) {
    if(target.contains("trash_group"))return;for(const auto& value:values)if(value.toObject().contains("trash_group"))return;
    Rows rows;
    QStringList paths;
    for (const auto &value : values) {
        const auto row = value.toObject();
        if (row.value("root_id").toInteger() != session.activeLibrary())
            return;
        rows.append(row);
        paths.append(row.value("folder").toString());
    }
    paths=FileOperations::topFolders(paths);
    rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const QJsonObject& row) {return !paths.contains(row.value("folder").toString());}),rows.end());
    if(rows.isEmpty()) return;
    const auto placement = target.value("placement").toString();
    if (!placement.isEmpty()) {
        const auto anchor = target.value("folder").toString();
        if (FileOperations::topFolders(paths).contains(anchor))
            return;
        const auto parent = QFileInfo(anchor).path();
        bool siblings = true;
        for (const auto &path : paths)
            if (QFileInfo(path).path() != parent)
                siblings = false;
        if (siblings) {
            const auto root = session.activeLibrary();
            const auto before = session.catalog.folderOrder(root);
            session.catalog.placeFolders(root, paths, anchor, placement == "after");
            const auto after = session.catalog.folderOrder(root);
            auto apply = [this, root](const QJsonObject &order) {
                session.catalog.setFolderOrder(root, order);
                syncFolderNavigation();gallery->refreshFolders();
            };
            if (before != after)
                session.stackFor(root)->push(new RecordedAction(
                    Foldera::I18n::text("ui.42f902d1c064"), [apply, before] { apply(before); },
                    [apply, after] { apply(after); }));
            syncFolderNavigation();gallery->refreshFolders();
            return;
        }
        moveFolders(
            rows,
            QDir(currentLibrary().value("path").toString()).filePath(parent == "." ? QString() : parent),
            anchor, placement == "after");
        return;
    }
    moveFolders(rows, targetDirectory(target));
}
void MainWindow::dropAssets(const QJsonArray &ids, const QJsonObject &target) {
    if(filters.value("view")=="removed"||target.contains("trash_group"))return;
    if (target.value("type") == "tag") {
        session.editMetadata(ids, "tags_add", QJsonArray{target.value("name")});
        return;
    }
    QJsonArray changes;
    const auto path = targetDirectory(target);
    for (const auto &id : ids)
        changes.append(QJsonArray{
            id, QDir(path).filePath(session.catalog.asset(id.toInteger()).value("name").toString())});
    session.moveAssets(changes);
}
void MainWindow::deleteFolders(const Rows &rows) {
    if (rows.isEmpty())
        return;
    QStringList paths;
    for (const auto &row : rows)
        paths.append(row.value("folder").toString());
    paths = FileOperations::topFolders(paths);
    const auto root = rows.first().value("root_id").toInteger();
    const bool managed=session.catalog.managed(root);
    if(managed) {
        session.enqueue([root,paths](Catalog& catalog,const FileTask&){return FileOperations(catalog).deleteFolders(root,paths);},[this,root](const QJsonObject& result){
            notice->display(Foldera::I18n::text("ui.f6c9f58eabc7"));if(root!=session.activeLibrary())return;
            const auto scope=filters.value("folder").toString();for(const auto& value:result.value("paths").toArray()){const auto path=value.toString();if(scope==path||scope.startsWith(path+'/')){filters.remove("folder");navKey={{"type","view"},{"view","all"}};scopeTitle=Foldera::I18n::text("ui.7970c42596b5");break;}}
        },Foldera::I18n::text("ui.361bdf3f36e3"),root,false);return;
    }
    int assets=0;for(const auto& row:session.catalog.query("SELECT rel_path FROM assets WHERE root_id=?",{root}))for(const auto& path:paths)if(row.value("rel_path").toString().startsWith(path+'/')){++assets;break;}
    const auto message=Foldera::I18n::text("ui.8dd606e3950a").arg(paths.size()).arg(assets);
    auto* dialog=new ConfirmationDialog(Foldera::I18n::text("ui.780dfc4c1142"),message,this);dialog->setObjectName("deleteFoldersConfirmation");dialog->confirmButton()->setText(Foldera::I18n::text("ui.8cc65b9b8ad0"));
    connect(dialog, &QDialog::finished, this, [this, root, paths](int result) {
        if (result != QDialog::Accepted)
            return;
        session.enqueue(
            [root, paths](Catalog &catalog, const FileTask &) {
                return FileOperations(catalog).deleteFolders(root, paths);
            },
            [this, root, paths](const QJsonObject &result) {
                const auto removed=result.value("paths").toArray();const auto failed=result.value("failed").toArray();QStringList failures;for(const auto& item:failed)failures.append(item.toString());notice->display(Foldera::I18n::text("ui.15e4d722896a").arg(result.value("count").toInt())+(result.contains("assets")?Foldera::I18n::text("ui.490c499c19af").arg(result.value("assets").toInt()):QString())+(failed.isEmpty()?QString():Foldera::I18n::text("ui.e1b3d3024f0f").arg(failed.size())+failures.mid(0,5).join(Foldera::I18n::text("ui.c4a40ea8fe35"))),!failed.isEmpty()||removed.isEmpty());
                if (root != session.activeLibrary())
                    return;
                const auto scope = filters.value("folder").toString();
                for (const auto &item : removed) {const auto path=item.toString();
                    if (scope == path || scope.startsWith(path + "/")) {
                        filters.remove("folder");
                        navKey = {{"type", "view"}, {"view", "all"}};
                        scopeTitle = Foldera::I18n::text("ui.7970c42596b5");
                        break;
                    }}
            },
            Foldera::I18n::text("ui.780dfc4c1142"), root);
    });
    dialog->open();
}
void MainWindow::detectSelectedImages() {
    if(auto* pending=findChild<QDialog*>("aiDetectionConfirmation");pending&&pending->isVisible()) {pending->raise();pending->activateWindow();return;}
    if(session.busy()) {countLabel->setText(Foldera::I18n::text("ui.59695e9d62f3"));return;}
    const auto credentials=sightengineCredentials(settings);
    if(!gallery->selectedRows(true).isEmpty()){notice->display(Foldera::I18n::text("ui.59fa62005698"));return;}
    const auto idsSelected=selectedIds();QJsonArray ids=idsSelected;
    if(ids.isEmpty()) {countLabel->setText(Foldera::I18n::text("ui.63142194466b"));return;}
    if(credentials.isEmpty()) {configureAiDetection();return;}
    QJsonArray eligible;QMap<QString,int> reasons;for(const auto& id:ids){const auto row=session.catalog.asset(id.toInteger());const auto reason=aiDetectionSkipReason(row,session.catalog.pathFor(row));if(reason.isEmpty())eligible.append(id);else ++reasons[reason];}const int skipped=ids.size()-eligible.size();QStringList skippedReasons;for(auto it=reasons.begin();it!=reasons.end();++it)skippedReasons.append(it.key()+Foldera::I18n::text("ui.b1a4d6c48dae").arg(it.value()));if(eligible.isEmpty()){notice->display(Foldera::I18n::text("ui.a32188a50e3c")+skippedReasons.join(Foldera::I18n::text("ui.ad9464da161a")),true);return;}ids=eligible;
    const auto root=session.activeLibrary();const auto epoch=gallery->aiResultEpoch();const auto approved=session.catalog.snapshot(ids);
    auto* dialog=new ConfirmationDialog(Foldera::I18n::text("ui.fe19ae54d626"),Foldera::I18n::text("ui.e6ce8190405a").arg(ids.size()).arg(skipped).arg(skippedReasons.join(Foldera::I18n::text("ui.ad9464da161a"))),this);
    dialog->setObjectName("aiDetectionConfirmation");dialog->messageLabel()->setObjectName("aiDetectionQuotaMessage");
    auto* cancel=dialog->cancelButton();cancel->setObjectName("cancelAiDetection");auto* confirm=dialog->confirmButton();confirm->setText(Foldera::I18n::text("ui.aab6c5f64108"));confirm->setObjectName("confirmAiDetection");
    connect(dialog,&QDialog::finished,this,[this,root,epoch,ids,credentials,skipped,approved](int result) {
        if(result!=QDialog::Accepted||session.activeLibrary()!=root||gallery->aiResultEpoch()!=epoch) return;
        if(session.busy()) {countLabel->setText(Foldera::I18n::text("ui.59695e9d62f3"));return;}
        QPointer<MainWindow> safe(this);gallery->clearSelection();
    session.enqueue([safe,root,ids,credentials,epoch,approved](Catalog& catalog,const FileTask& task) {
        for(const auto& value:approved){const auto row=value.toObject(),current=catalog.asset(row.value("id").toInteger());if(current.value("root_id").toInteger()!=root||current.value("instance_id")!=row.value("instance_id"))throw Error(Foldera::I18n::text("ui.165fbf83c47a"));}
        auto scored=[safe,root,epoch,approved](qint64 id,double score) {if(safe) QMetaObject::invokeMethod(safe,[safe,root,id,score,epoch,approved] {if(safe&&safe->session.activeLibrary()==root&&safe->gallery->aiResultEpoch()==epoch){for(const auto& value:approved){const auto row=value.toObject();if(row.value("id").toInteger()==id&&safe->session.catalog.asset(id).value("instance_id")==row.value("instance_id"))safe->gallery->applyAiResult(id,score);}}},Qt::QueuedConnection);};
        return detectSightengineImages(catalog,ids,credentials,task,scored);
    },[this,root,skipped](const QJsonObject& result) {if(session.activeLibrary()==root) {gallery->setFocus();const auto count=result.value("count").toInt();const auto message=(result.value("cancelled").toBool()?Foldera::I18n::text("ui.cada50959f54"):count?Foldera::I18n::text("ui.e74c2cf614f7"):Foldera::I18n::text("ui.da7920e6855a"))+Foldera::I18n::text("ui.3d18d166ccf5").arg(count).arg(skipped+result.value("failed").toInt()).arg(result.value("unprocessed").toInt());countLabel->setText(message);if(result.value("error").toString().isEmpty())notice->display(message,count==0);else reportError(result.value("error").toString(),message+Foldera::I18n::text("ui.722140d8a0f4"));}},Foldera::I18n::text("ui.fe19ae54d626"),root,false,true);
    });
    dialog->adjustSize();dialog->move(mapToGlobal(rect().center())-QPoint(dialog->width()/2,dialog->height()/2));dialog->open();cancel->setFocus();
}
void MainWindow::removeSelection() {
    if (typing())
        return;
    if(auto* focus=QApplication::focusWidget();focus&&inspector->isAncestorOf(focus)) {
        if(auto* button=qobject_cast<QToolButton*>(focus);button&&button->objectName()=="inspectorRemoveTag") button->click();
        return;
    }
    if(navigation->hasFocus()) {
        QJsonArray tags;bool other=false;
        for(auto* item:navigation->selectedItems()) {const auto data=dataOf(item);if(data.value("type")=="tag") tags.append(data.value("id"));else other=true;}
        if(!tags.isEmpty()) {if(other) notice->display(Foldera::I18n::text("ui.2c670537a632"));else deleteTags(tags);return;}
        if(selectedFolders().isEmpty()) return;
    }
    if(filters.value("view")=="removed") {deleteRemovedSelection();return;}
    const auto folders = selectedFolders();
    if (!folders.isEmpty()) {
        if (!gallery->selectedRows().isEmpty() && !navigation->hasFocus())
            notice->display(Foldera::I18n::text("ui.e434b8ca7867"));
        else
            deleteFolders(folders);
        return;
    }
    QJsonArray ids;
    for(const auto& index:gallery->selectionModel()->selectedIndexes()) {
        const auto row=index.data(AssetRole).toMap();
        if(!row.value("is_folder").toBool()) ids.append(QJsonValue::fromVariant(row.value("id")));
    }
    if(ids.isEmpty()) return;
    gallery->removeImmediately(ids);
    session.removeAssets(ids);
}
void MainWindow::deleteRemovedSelection() {
    if(filters.value("view")!="removed") return;
    if(auto* pending=findChild<QDialog*>("permanentDeleteConfirmation");pending&&pending->isVisible()) {pending->raise();pending->activateWindow();return;}
    const auto ids=idsOf(gallery->selectedRows());const auto root=session.activeLibrary();QStringList groups;
    for(const auto& row:gallery->selectedRows(true))if(!row.value("trash_group").toString().isEmpty())groups.append(row.value("trash_group").toString());
    if((ids.isEmpty()&&groups.isEmpty())||!root)return;
    auto expanded=ids;for(const auto& group:groups)for(const auto& row:session.catalog.query("SELECT id FROM assets WHERE root_id=? AND hidden=1 AND trash_group=?",{root,group}))if(!expanded.contains(row.value("id")))expanded.append(row.value("id"));
    auto* dialog=new ConfirmationDialog(Foldera::I18n::text("ui.30f442a75361"),Foldera::I18n::text("ui.ebb4f99e7357").arg(groups.size()).arg(expanded.size()),this);
    dialog->setObjectName("permanentDeleteConfirmation");dialog->confirmButton()->setText(Foldera::I18n::text("ui.7aa6d0ef5feb"));
    const auto approved=session.catalog.snapshot(expanded);
    connect(dialog,&QDialog::finished,this,[this,root,ids,groups,approved](int result) {
        if(result!=QDialog::Accepted)return;
        closePreview();inspector->setRows({});
        session.enqueue([root,ids,groups,approved](Catalog& catalog,const FileTask&) {
            auto expanded=ids;for(const auto& group:groups){if(catalog.query("SELECT 1 FROM folder_trash WHERE root_id=? AND id=?",{root,group}).isEmpty())throw Error(Foldera::I18n::text("ui.046335d5457a"));for(const auto& row:catalog.query("SELECT id FROM assets WHERE root_id=? AND hidden=1 AND trash_group=?",{root,group}))if(!expanded.contains(row.value("id")))expanded.append(row.value("id"));}
            if(expanded.size()!=approved.size())throw Error(Foldera::I18n::text("ui.d0e8fb7595f9"));
            for(const auto& value:approved){const auto row=value.toObject(),current=catalog.asset(row.value("id").toInteger());if(!expanded.contains(row.value("id"))||current.value("root_id").toInteger()!=root||current.value("hidden").toInt()!=1||current.value("trash_group")!=row.value("trash_group")||current.value("instance_id")!=row.value("instance_id"))throw Error(Foldera::I18n::text("ui.d0e8fb7595f9"));}
            return FileOperations(catalog).deleteRemovedItems(root,ids,groups);
        },[this,root](const QJsonObject& result){const int count=result.value("count").toInt(),folders=result.value("folders").toInt(),failed=result.value("failed").toArray().size();if(count||folders)session.stackFor(root)->clear();notice->display(Foldera::I18n::text("ui.a777be3c246c").arg(folders).arg(count)+(failed?Foldera::I18n::text("ui.5cf2ae36b6ae").arg(failed):QString()),failed>0);},Foldera::I18n::text("ui.7aa6d0ef5feb"),root,false);
    },Qt::SingleShotConnection);
    dialog->adjustSize();dialog->move(mapToGlobal(rect().center())-QPoint(dialog->width()/2,dialog->height()/2));dialog->open();dialog->cancelButton()->setFocus();
}
void MainWindow::editTags() {
    const auto ids = selectedIds();
    const auto root=session.activeLibrary();
    if (ids.isEmpty())
        return;
    auto *dialog = new OperationDialog(this);
    dialog->setWindowTitle(Foldera::I18n::text("ui.d8699e47ba0b"));
    dialog->setMinimumWidth(440);
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(Foldera::I18n::text("ui.7ec945aac426").arg(ids.size())));
    auto *mode = new QComboBox;
    mode->addItem(Foldera::I18n::text("ui.c06e1f391a98"), "add");
    mode->addItem(Foldera::I18n::text("ui.6a343060c4b8"), "remove");
    mode->addItem(Foldera::I18n::text("ui.f5395abe93f6"), "replace");
    layout->addWidget(mode);
    auto *input = new QLineEdit;
    input->setPlaceholderText(Foldera::I18n::text("ui.c68c53bde9b0"));
    QStringList names;
    for (const auto &row : session.catalog.tags(session.activeLibrary()))
        names.append(row.value("name").toString());
    auto *completer = new TagCompleter(input);static_cast<QStringListModel*>(completer->model())->setStringList(names);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    input->setCompleter(completer);
    layout->addWidget(input);
    auto *hint = new QLabel(Foldera::I18n::text("ui.766aa1849601"));hint->setWordWrap(true);
    hint->setObjectName("muted");
    layout->addWidget(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(Foldera::I18n::text("ui.63c73c4730f4"));
    buttons->button(QDialogButtonBox::Cancel)->setText(Foldera::I18n::text("ui.2cd0f3be8738"));
    layout->addWidget(buttons);
    auto update=[input,mode,hint,buttons] {
        const bool replace=mode->currentData()=="replace";buttons->button(QDialogButtonBox::Ok)->setEnabled(replace||!input->text().trimmed().isEmpty());
        hint->setText(replace?Foldera::I18n::text("ui.63a8472bf485"):Foldera::I18n::text("ui.766aa1849601"));
    };connect(input,&QLineEdit::textChanged,dialog,update);connect(mode,&QComboBox::currentIndexChanged,dialog,update);update();
    connect(&session,&LibrarySession::libraryChanged,dialog,[dialog,root](qint64 current){if(current!=root) dialog->reject();});
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    dialogs->present(dialog, [this, root, ids, input, mode] {
        if(root!=session.activeLibrary()) return;
        QJsonArray tags;
        auto text = input->text();
        text.replace(QStringLiteral("，"), ",");
        for (const auto &name : text.split(','))
            if (!name.trimmed().isEmpty() && !tags.contains(name.trimmed()))
                tags.append(name.trimmed());
        session.editTags(root,ids,tags,mode->currentData().toString());
    });
}

void MainWindow::favoriteSelection() {
    if (typing()||!gallery->selectedRows(true).isEmpty())return;
    session.toggleFavorites(preview?QJsonArray{preview->currentId()}:selectedIds());
}
void MainWindow::copy(bool paths) {
    if(!typing()&&!gallery->selectedRows(true).isEmpty()&&!gallery->selectedRows().isEmpty()){notice->display(Foldera::I18n::text("ui.72c56dad23f5"));return;}
    if (typing()) {
        if (!paths)
            QMetaObject::invokeMethod(QApplication::focusWidget(), "copy");
        return;
    }
    const auto rows = gallery->selectedRows();
    if (rows.isEmpty())
        return;
    auto *mime = new QMimeData;
    QList<QUrl> urls;
    QStringList text;
    for (const auto &row : rows) {
        const auto path = session.catalog.pathFor(row);
        urls.append(QUrl::fromLocalFile(path));
        text.append(QDir::toNativeSeparators(path));
    }
    if (!paths)
        mime->setUrls(urls);
    mime->setText(text.join('\n'));
    QApplication::clipboard()->setMimeData(mime);
}
void MainWindow::paste() {
    if (typing()) {
        QMetaObject::invokeMethod(QApplication::focusWidget(), "paste");
        return;
    }
    if (currentLibrary().isEmpty())
        return;
    const auto *mime = QApplication::clipboard()->mimeData();
    QStringList paths;
    for (const auto &url : mime->urls())
        if (url.isLocalFile())
            paths.append(url.toLocalFile());
    if (!paths.isEmpty())
        importPaths(paths);
    QList<ClipboardImage> images;
    auto links = ClipboardImages::links(*mime);
    QStringList bili;for(auto it=links.begin();it!=links.end();) {const auto video=biliVideoLink(*it);if(!video.isEmpty()){if(!bili.contains(video))bili.append(video);it=links.erase(it);}else ++it;}
    if(bili.isEmpty()){const auto video=biliVideoLink(mime->text());if(!video.isEmpty())bili.append(video);}
    if(!bili.isEmpty()){const auto root=session.activeLibrary();const auto folder=currentFilters().value("folder").toString();for(const auto& url:bili)downloadBilibili(url,root,folder);return;}
    if (paths.isEmpty() && mime->hasImage() && links.size() <= 1) {
        const auto image = QApplication::clipboard()->image().copy();
        if (!image.isNull())
            images.append(
                {links.isEmpty() ? QString() : links.first(),
                 Foldera::I18n::text("ui.b303896ed4ee") + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"),
                 image});
    }
    if (images.isEmpty())
        for (const auto &url : links)
            images.append({url, {}, {}});
    if (images.isEmpty())
        return;
    const auto target = targetDirectory();
    const auto root = session.activeLibrary();
    auto state = std::make_shared<QJsonObject>();
    auto operation = [images, target, root](Catalog &catalog, const FileTask &task) {
        return ClipboardImages::importImages(catalog, images, target, root, task);
    };
    session.enqueue(
        operation,
        [this, root, state, operation](const QJsonObject &result) {
            *state = result;
            if (result.value("count").toInt())
                session.stackFor(root)->push(new RecordedAction(
                    Foldera::I18n::text("ui.8f7681048732"),
                    [this, root, state] {
                        session.enqueue(
                            [state](Catalog &catalog, const FileTask &) {
                                return FileOperations(catalog).undoImport(*state);
                            },
                            {}, Foldera::I18n::text("ui.03fdd245b1a2"), root);
                    },
                    [this, root, state, operation] {
                        session.enqueue(
                            operation, [state](const QJsonObject &result) { *state = result; },
                            Foldera::I18n::text("ui.8f7681048732"), root, true, true);
                    }));
            const auto errors = result.value("errors").toArray();
            const auto message=Foldera::I18n::text("ui.cf1e5e9462cd").arg(result.value("count").toInt()).arg(errors.size());if(errors.isEmpty())notice->display(message,result.value("count").toInt()==0);else{QStringList details;for(const auto& value:errors){const auto item=value.toObject();details.append(item.value("url").toString()+"\n"+item.value("error").toString());}reportError(details.join("\n\n"),message+Foldera::I18n::text("ui.80b55d623065"));}
        },
        Foldera::I18n::text("ui.8f7681048732"), root, true, true);
}

void MainWindow::revealSelection() {
    if(!gallery->selectedRows(true).isEmpty())return;
    const auto rows = gallery->selectedRows();
    if (rows.isEmpty())
        return;
    QProcess::startDetached("explorer.exe",
                            {"/select,", QDir::toNativeSeparators(session.catalog.pathFor(rows.first()))});
}
void MainWindow::openExternal() {
    if(!gallery->selectedRows(true).isEmpty()&&!gallery->selectedRows().isEmpty()){notice->display(Foldera::I18n::text("ui.a46f1f742a01"));return;}
    if (typing())
        return;
    if (!selectedFolders().isEmpty()) {
        openPreview();
        return;
    }
    for (const auto &row : gallery->selectedRows())
        QDesktopServices::openUrl(QUrl::fromLocalFile(session.catalog.pathFor(row)));
}
void MainWindow::exportMetadata(bool wholeLibrary) {
    if(!wholeLibrary&&!gallery->selectedRows(true).isEmpty()){notice->display(Foldera::I18n::text("ui.6ea8a6770966"));return;}
    const auto root = session.activeLibrary();
    if (!root)
        return;
    auto rows = gallery->selectedRows();
    if (wholeLibrary) {
        rows = session.catalog.assets({{"root_id", root}});
        rows.append(session.catalog.assets({{"root_id", root}, {"view", "removed"}}));
    } else if (rows.isEmpty())
        for (const auto &row : gallery->allRows())
            if (!row.value("is_folder").toBool())
                rows.append(row.value("_basic").toBool()?session.catalog.asset(row.value("id").toInteger()):row);
    if (rows.isEmpty())
        return;
    const auto ids = idsOf(rows);
    const bool selected=!gallery->selectedRows().isEmpty();
    pick(
        wholeLibrary ? Foldera::I18n::text("ui.6e6050f098f3").arg(ids.size()) : selected?Foldera::I18n::text("ui.6edbb1e35bcd").arg(ids.size()):Foldera::I18n::text("ui.912b2f216ec1").arg(ids.size()),
        [this, root, ids](const QString &path) {
            session.enqueue(
                [ids, path](Catalog &catalog, const FileTask &) {
                    Rows rows;
                    for (const auto &id : ids)
                        rows.append(catalog.asset(id.toInteger()));
                    FileOperations(catalog).exportMetadata(rows, path);
                    return QJsonObject{{"count", rows.size()}};
                },
                [this,path](const QJsonObject& result){notice->display(Foldera::I18n::text("ui.38f767098913").arg(result.value("count").toInt()),false,Foldera::I18n::text("ui.d8df668097e9"),[path]{QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));});}, Foldera::I18n::text("ui.78eb57fbcd6c"), root, false,false,{},false,false);
        },
        false, true,
        wholeLibrary ? currentLibrary().value("name").toString() + Foldera::I18n::text("ui.0d7e69d48157")
                     : Foldera::I18n::text("ui.37380cad9051"),
        Foldera::I18n::text("ui.fb36f6a8600c"));
}
void MainWindow::importMetadata() {
    const auto root = session.activeLibrary();
    if (!root)
        return;
    pick(
        Foldera::I18n::text("ui.475d8eef9eec"),
        [this, root](const QString &path) {
            session.enqueue(
                [root, path](Catalog &catalog, const FileTask &) {
                    auto rows = catalog.assets({{"root_id", root}});
                    rows.append(catalog.assets({{"root_id", root}, {"view", "removed"}}));
                    const auto ids = idsOf(rows), before = catalog.snapshot(ids);
                    auto result = FileOperations(catalog).importMetadata(path, root);
                    result["before"] = before;
                    result["after"] = catalog.snapshot(ids);
                    return result;
                },
                [this, root](const QJsonObject &result) {
                    const auto before = result.value("before").toArray(),
                               after = result.value("after").toArray();
                    const int updated=result.value("imported").toInt(),skipped=result.value("skipped").toInt();const auto message=Foldera::I18n::text("ui.468a4df23843").arg(updated).arg(skipped);
                    if (before == after){notice->display(message,updated==0);return;}
                    auto apply = [this](const QJsonArray &state) {
                        session.catalog.restore(state);
                        refresh();
                    };
                    session.stackFor(root)->push(new RecordedAction(
                        Foldera::I18n::text("ui.475d8eef9eec"), [apply, before] { apply(before); },
                        [apply, after] { apply(after); }));
                    auto* stack=session.stackFor(root);const auto index=stack->index();const auto* command=stack->command(index-1);notice->display(message,updated==0,Foldera::I18n::text("ui.926a50b98ece"),[this,root,index,command]{auto* history=session.stackFor(root);if(history->index()==index&&history->command(index-1)==command)history->undo();else notice->display(Foldera::I18n::text("ui.fb71e069517e"));});
                },
                Foldera::I18n::text("ui.475d8eef9eec"), root, false);
        },
        false, false, {}, Foldera::I18n::text("ui.5c991a2e95d2"));
}
void MainWindow::exportCopies() {
    if(!gallery->selectedRows(true).isEmpty()){notice->display(Foldera::I18n::text("ui.5e83540cf729"));return;}
    const auto rows = gallery->selectedRows();
    if (rows.isEmpty())
        return;
    const auto root = session.activeLibrary();
    pick(Foldera::I18n::text("ui.d88632e6a753").arg(rows.size()), [this, root, rows](const QString &target) {
        session.enqueue(
            [rows, target](Catalog &catalog, const FileTask &task) {
                return FileOperations(catalog).exportCopies(rows, target, task);
            },
            [this,target](const QJsonObject &result) {
                notice->display(
                    (result.value("cancelled").toBool()?Foldera::I18n::text("ui.13d55db05908"):result.value("count").toInt()?Foldera::I18n::text("ui.cd8da5aa3891"):Foldera::I18n::text("ui.8ed5042bd941")).arg(result.value("count").toInt())+Foldera::I18n::text("ui.f85ff6a48fa8").arg(result.value("failed").toArray().size()).arg(result.value("skipped").toInt()).arg(result.value("unprocessed").toInt()),result.value("count").toInt()==0||!result.value("failed").toArray().isEmpty(),Foldera::I18n::text("ui.d8df668097e9"),[target]{QDesktopServices::openUrl(QUrl::fromLocalFile(target));});
            },
            Foldera::I18n::text("ui.5a295f8780e6"), root, false, true,{},false,false);
    });
}

void MainWindow::importMaterials() {
    if(!session.activeLibrary()) return;
    auto* dialog=new FilePickerDialog(this,Foldera::I18n::text("ui.31e6150da2b3"));dialog->setOption(QFileDialog::DontUseNativeDialog);dialog->setFileMode(QFileDialog::ExistingFiles);const auto target=gallery->dropTarget;dialogs->present(dialog,[this,dialog,target]{importPaths(dialog->selectedFiles(),target);});
}
void MainWindow::assetMenu(const QPoint& point) {
    const auto index=gallery->indexAt(point);if(index.isValid()&&!gallery->selectionModel()->isSelected(index)) gallery->setCurrentIndex(index);
    const auto rows=gallery->selectedRows(),folders=gallery->selectedRows(true);AnimatedMenu menu(this);menu.setObjectName("assetContextMenu");
    if(!rows.isEmpty()&&!folders.isEmpty()) {if(filters.value("view")!="removed")menu.addAction(Foldera::I18n::text("ui.fc6bb436b8ca"),this,[this,folders,rows]{moveRows(folders,rows);})->setObjectName("moveSelection");menu.addAction(Foldera::I18n::text("ui.5288519d856d"),gallery,&QAbstractItemView::clearSelection);}
    else if(!folders.isEmpty()) folderMenu(menu,folders,true);
    else if(!rows.isEmpty()) {
        auto add=[&](const QString& text,auto fn,const QString& key=QString()) {auto* action=menu.addAction(text,this,fn);if(!key.isEmpty()) action->setShortcut(QKeySequence(key));return action;};
        add(Foldera::I18n::text("ui.13d61fea9f17"),&MainWindow::openPreview,"Space");add(Foldera::I18n::text("ui.e8a6c6f7dcb3"),&MainWindow::openExternal,"Enter");add(Foldera::I18n::text("ui.037c31ec9ecf"),&MainWindow::revealSelection);menu.addSeparator();
        bool all=true,any=false;for(const auto& row:rows){all &= row.value("favorite").toInt()!=0;any |= row.value("favorite").toInt()!=0;}const auto ids=idsOf(rows);
        add(all?Foldera::I18n::text("ui.dca60869e7d2"):any?Foldera::I18n::text("ui.b36c92af6f54"):Foldera::I18n::text("ui.60a53514eb92"),&MainWindow::favoriteSelection,"F");
        add(Foldera::I18n::text("ui.a349b2ae883a"),&MainWindow::editTags,"Ctrl+T");auto* rename=add(Foldera::I18n::text("ui.0d0cbac2eee5"),&MainWindow::renameSelection,"F2");rename->setEnabled(rows.size()==1);
        if(filters.value("view")!="removed")add(Foldera::I18n::text("ui.fc6bb436b8ca"),[this,rows]{moveRows({},rows);})->setObjectName("moveSelection");
        bool image=false;for(const auto& row:rows) image|=row.value("kind")=="image"&&!row.value("hidden").toInt();auto* tag=add(Foldera::I18n::text("ui.dd657e9eb3cc"),&MainWindow::tagSelectedImages);tag->setObjectName("aiTagImages");tag->setEnabled(image&&!session.busy());auto* detect=add(Foldera::I18n::text("ui.33d0c997d4da"),&MainWindow::detectSelectedImages);detect->setEnabled(image&&!session.busy());menu.addSeparator();
        add(Foldera::I18n::text("ui.0b28fc7ccbd4"),[this]{copy();},"Ctrl+C");add(Foldera::I18n::text("ui.b97c49acb930"),[this]{copy(true);},"Ctrl+Shift+C");add(Foldera::I18n::text("ui.643e7408e6a7"),&MainWindow::exportCopies);menu.addSeparator();
        if(filters.value("view")=="removed") {add(Foldera::I18n::text("ui.e0534b8a4e46"),[this,ids]{session.editMetadata(ids,"hidden",0);});auto* remove=add(Foldera::I18n::text("ui.7aa6d0ef5feb"),&MainWindow::deleteRemovedSelection);remove->setObjectName("permanentlyDeleteAssets");}else add(Foldera::I18n::text("ui.361bdf3f36e3"),&MainWindow::removeSelection);
    } else {menu.addAction(Foldera::I18n::text("ui.cde81be48e9a"),this,&MainWindow::importMaterials)->setEnabled(session.activeLibrary()!=0);menu.addAction(Foldera::I18n::text("ui.84244abc71de"),this,[this]{createFolder();})->setObjectName("newFolder");menu.addAction(Foldera::I18n::text("ui.daf5103f90cc"),&session,[this]{session.requestScan();});menu.addAction(Foldera::I18n::text("ui.2c3eaadbf5d4"),this,&MainWindow::clearFilters);}
    menu.exec(gallery->viewport()->mapToGlobal(point));
}
void MainWindow::folderMenu(QMenu &menu, const Rows &rows, bool grid) {
    if (rows.isEmpty())
        return;
    const auto data = rows.first();
    if(data.contains("trash_group")) {
        QStringList groups;for(const auto& row:rows)groups.append(row.value("trash_group").toString());const auto root=data.value("root_id").toInteger();
        if(rows.size()==1)menu.addAction(Foldera::I18n::text("ui.c771248e511f"),this,[this,data]{navigate(data,data.value("name").toString());});
        menu.addAction(Foldera::I18n::text("ui.e0534b8a4e46"),this,[this,root,groups]{session.enqueue([root,groups](Catalog& catalog,const FileTask&){return FileOperations(catalog).restoreFolders(root,groups);},{},Foldera::I18n::text("ui.16956c48e825"),root,false);});
        auto* remove=menu.addAction(Foldera::I18n::text("ui.7aa6d0ef5feb"),this,&MainWindow::deleteRemovedSelection);remove->setObjectName("permanentlyDeleteAssets");return;
    }
    if (rows.size() == 1) {
        if (grid)
            menu.addAction(Foldera::I18n::text("ui.fcf8b4bff0df"), this, [this, data] {
                auto row = data;
                row["type"] = "folder";
                navigate(row, QFileInfo(row.value("path").toString()).fileName());
            });
        if(!session.catalog.managed(data.value("root_id").toInteger()))
            menu.addAction(Foldera::I18n::text("ui.3e612179b140"), this, [data] {
                QDesktopServices::openUrl(QUrl::fromLocalFile(data.value("path").toString()));
            });
        menu.addAction(Foldera::I18n::text("ui.b719a1912da4"), this, [this, data] { createFolder(data); })->setObjectName("newSubfolder");
        menu.addAction(Foldera::I18n::text("ui.2a819dba6113"), this, [this, data, grid] { renameFolder(data, grid); });
    }
    menu.addAction(Foldera::I18n::text("ui.fc6bb436b8ca"), this, [this, rows] {moveRows(rows,{});})->setObjectName("moveSelection");
    for (const auto direction : {-1, 1})
        menu.addAction(
            direction < 0 ? Foldera::I18n::text("ui.f853a70b1204") : Foldera::I18n::text("ui.e75e8b4e5c97"), this, [this, rows, direction] {
                QStringList paths;
                for (const auto &row : rows)
                    paths.append(row.value("folder").toString());
                paths = FileOperations::topFolders(paths);
                if (paths.isEmpty())
                    return;
                QStringList siblings;
                for (const auto &path : session.catalog.folderPaths(session.activeLibrary()))
                    if (QFileInfo(path).path() == QFileInfo(paths.first()).path())
                        siblings.append(path);
                QStringList ordered;
                for (const auto &path : siblings)
                    if (paths.contains(path))
                        ordered.append(path);
                if (ordered.isEmpty())
                    return;
                const int edge =
                    siblings.indexOf(direction < 0 ? ordered.first() : ordered.last()) + direction;
                if (edge < 0 || edge >= siblings.size())
                    return;
                QJsonArray values;
                for (const auto &row : rows)
                    values.append(row);
                dropFolders(values,
                            {{"folder", siblings[edge]}, {"placement", direction > 0 ? "after" : "before"}});
            });
    auto setAppearance = [this, rows](const QString& field,const QString& value) {
        guard([&] {
            if(field!="color"&&field!="icon")return;
            const auto root=rows.first().value("root_id").toInteger();QStringList paths;for(const auto& row:rows)if(row.value("root_id").toInteger()==root)paths.append(row.value("folder").toString());
            session.enqueue([root,paths,field,value](Catalog& worker,const FileTask&){
                const auto live=worker.folderPaths(root);worker.transaction([&]{for(const auto& path:paths){
                    if(!live.contains(path))throw Error(Foldera::I18n::text("ui.d81a0bc3d2b2"));
                    worker.execute("INSERT INTO folder_settings(root_id,rel_path,"+field+") VALUES(?,?,?) ON CONFLICT(root_id,rel_path) DO UPDATE SET "+field+"=excluded."+field,{root,path,value});
                    worker.execute("DELETE FROM folder_settings WHERE root_id=? AND rel_path=? AND color='' AND icon=''",{root,path});
                }});return QJsonObject{{"silent_completion",true}};
            },[this,root,paths,field,value](const QJsonObject&){
                if(root!=session.activeLibrary())return;
                gallery->updateFolderAppearance(root,paths,field,value);
                QTreeWidgetItemIterator it(navigation);while(*it){const auto data=dataOf(*it);if(data.value("type")=="folder"&&paths.contains(data.value("folder").toString())) {
                    const auto settings=session.catalog.query("SELECT color,icon FROM folder_settings WHERE root_id=? AND rel_path=?",{root,data.value("folder")});
                    const auto appearance=settings.isEmpty()?QJsonObject():settings.first();FolderTree::setFolderIcon(*it,appearance.value("color").toString(),appearance.value("icon").toString());
                }++it;}
            },Foldera::I18n::text("ui.970bced3c542"),root,false,false,{},false,false);
        });
    };
    auto setColor=[setAppearance](const QString& value){setAppearance("color",value);};
    auto *colors = addAnimatedSubmenu(menu,Foldera::I18n::text("ui.970bced3c542"));colors->setObjectName("folderColorMenu");
    for (const auto &pair : Theme::colorPresets("folder"))
        colors->addAction(Theme::icon("folder", pair.second.isEmpty() ? Theme::color("muted") : pair.second),
                          pair.first, this, [setColor, pair] { setColor(pair.second); })->setProperty("folderColor",pair.second);
    colors->addSeparator();
    colors->addAction(Foldera::I18n::text("ui.3b6008a0b767"), this, [this, setColor] {
        auto *dialog = new ColorPickerDialog(this);
        dialog->setWindowTitle(Foldera::I18n::text("ui.970bced3c542"));
        dialog->setOption(QColorDialog::DontUseNativeDialog);
        connect(dialog, &QColorDialog::colorSelected, this,
                [setColor](const QColor &color) { setColor(color.name()); });
        dialogs->present(dialog);
    });
    menu.addAction(Foldera::I18n::text("folder.icons.title"),this,[this,rows,setAppearance]{
        auto* dialog=new OperationDialog(this);dialog->setObjectName("folderIconDialog");dialog->setWindowTitle(Foldera::I18n::text("folder.icons.title"));
        auto* layout=new QVBoxLayout(dialog);auto* grid=new QListWidget;grid->setObjectName("folderIconGrid");Theme::style(grid,Theme::Role::IconGrid);
        grid->setViewMode(QListView::IconMode);grid->setMovement(QListView::Static);grid->setResizeMode(QListView::Adjust);grid->setSelectionMode(QAbstractItemView::SingleSelection);grid->setEditTriggers(QAbstractItemView::NoEditTriggers);grid->setDragDropMode(QAbstractItemView::NoDragDrop);grid->setMouseTracking(true);
        const int cell=Theme::metric("folder_icon_cell"),extent=Theme::metric("folder_icon_size");grid->setGridSize({cell,cell});grid->setIconSize({extent,extent});grid->setMinimumSize(cell*6,cell*5);grid->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        const auto root=rows.first().value("root_id").toInteger();QString common;bool first=true,mixed=false;QString ink;
        for(const auto& row:rows){const auto settings=session.catalog.query("SELECT color,icon FROM folder_settings WHERE root_id=? AND rel_path=?",{root,row.value("folder")});const auto current=settings.isEmpty()?QJsonObject():settings.first();if(first){common=current.value("icon").toString();ink=current.value("color").toString();first=false;}else mixed|=common!=current.value("icon").toString();}
        for(const auto& id:Theme::folderIconIds()){
            const auto labelId=QStringLiteral("folder.icon.")+id;const auto name=Foldera::I18n::text(labelId.toUtf8().constData());auto* item=new QListWidgetItem(Theme::folderIcon(id,ink,extent),QString(),grid);item->setData(Qt::UserRole,id);item->setData(Qt::AccessibleTextRole,name);item->setToolTip(name);item->setSizeHint({cell,cell});
            if(!mixed&&id==common)grid->setCurrentItem(item);
        }
        layout->addWidget(grid,1);auto* buttons=new QHBoxLayout;auto* reset=Theme::button(Foldera::I18n::text("folder.icons.reset"));reset->setObjectName("resetFolderIcon");auto* cancel=Theme::button(Foldera::I18n::text("ui.2cd0f3be8738"));buttons->addWidget(reset);buttons->addStretch();buttons->addWidget(cancel);layout->addLayout(buttons);
        auto choose=[dialog](QListWidgetItem* item){dialog->setProperty("chosenFolderIcon",item->data(Qt::UserRole));dialog->accept();};connect(grid,&QListWidget::itemClicked,dialog,choose);connect(grid,&QListWidget::itemActivated,dialog,choose);
        connect(reset,&QPushButton::clicked,dialog,[dialog]{dialog->setProperty("chosenFolderIcon",QString());dialog->accept();});connect(cancel,&QPushButton::clicked,dialog,&QDialog::reject);
        dialogs->present(dialog,[dialog,setAppearance]{setAppearance("icon",dialog->property("chosenFolderIcon").toString());},{cell*10+60,cell*10+130});grid->setFocus(Qt::TabFocusReason);
    })->setObjectName("chooseFolderIcon");
    menu.addSeparator();
    menu.addAction(Foldera::I18n::text("ui.2f9daa828907"), this,
                   [this, rows] { deleteFolders(rows); });
}
void MainWindow::navigationMenu(const QPoint &point) {
    auto *item = navigation->itemAt(point);
    const auto data = dataOf(item);
    AnimatedMenu menu(this);menu.setObjectName("navigationContextMenu");
    if(item&&item->isSelected()){QSet<QString> types;for(auto* selected:navigation->selectedItems())types.insert(dataOf(selected).value("type").toString());if(types.size()>1){menu.addAction(Foldera::I18n::text("ui.4e6c9f2205f1"))->setEnabled(false);menu.addAction(Foldera::I18n::text("ui.5288519d856d"),navigation,&QTreeWidget::clearSelection);menu.exec(navigation->viewport()->mapToGlobal(point));return;}}
    if (data.value("type") == "folder") {
        if (!item->isSelected()) {
            navigation->clearSelection();
            item->setSelected(true);
        }
        Rows rows;
        for (auto *selected : navigation->selectedItems())
            if (dataOf(selected).value("type") == "folder")
                rows.append(dataOf(selected));
        folderMenu(menu, rows, false);
    } else if (data.value("type") == "tag") {
        if(!item->isSelected()) {navigation->clearSelection();item->setSelected(true);}
        QJsonArray tags;bool other=false;
        for(auto* selected:navigation->selectedItems()) {const auto row=dataOf(selected);if(row.value("type")=="tag") tags.append(row.value("id"));else other=true;}
        menu.setObjectName("tagContextMenu");
        if(tags.size()==1&&!other) menu.addAction(Foldera::I18n::text("ui.b9372eebc734"), this, [this, data] { renameTag(data); });
        auto* merge=menu.addAction(Foldera::I18n::text("ui.1eef3179208f"),this,[this,tags] {guard([this,tags]{mergeTagsWithAi(tags);});});merge->setObjectName("aiMergeSelectedTags");merge->setEnabled(tags.size()>=2&&!other&&!tagMergePending);
        auto* remove=menu.addAction(tags.size()>1?Foldera::I18n::text("ui.ded8af647154").arg(tags.size()):Foldera::I18n::text("ui.7cc6f12ca30c"),this,[this,tags] {deleteTags(tags);});remove->setObjectName("deleteSelectedTags");remove->setEnabled(!other&&!tagDeletePending);
    } else if (data.value("type") == "collection")
        menu.addAction(Foldera::I18n::text("ui.beb17ebe4770"), this,
                       [this, data] { deleteCollection(data.value("id").toInteger()); });
    else {
        menu.addAction(Foldera::I18n::text("ui.84244abc71de"), this, [this] { createFolder({{"key", "folders"}}); })->setObjectName("newFolder");
        menu.addAction(Foldera::I18n::text("ui.5d1c3d1e2443"), this, &MainWindow::saveCollection);
        menu.addAction(Foldera::I18n::text("ui.0d54184beef2"), this, [this] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(currentLibrary().value("path").toString()));
        });
    }
    menu.exec(navigation->viewport()->mapToGlobal(point));
}
void MainWindow::loadDemo() {
    guard([this] {
        const auto destination = session.catalog.dataDirectory + Foldera::I18n::text("ui.add6917c1111");
        if (!QFileInfo::exists(destination + "/.demo-created")) {
            QDirIterator files(":/foldera/demo", QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
            while (files.hasNext()) {
                const auto source = files.next();
                const auto relative = source.mid(QString(":/foldera/demo/").size());
                const auto target = QDir(destination).filePath(relative);
                if (!QDir().mkpath(QFileInfo(target).path()))
                    throw Error(Foldera::I18n::text("ui.9201c9b77c84"));
                if (!QFileInfo::exists(target) && !QFile::copy(source, target))
                    throw Error(Foldera::I18n::text("ui.f620edad33aa") + target);
                QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                  QFileDevice::ReadGroup | QFileDevice::ReadOther);
            }
            QFile marker(destination + "/.demo-created");
            if (marker.open(QIODevice::WriteOnly))
                marker.write("1");
            settings.setValue("demo_seed_pending", destination);
        }
        openLibrary(destination);
        filters["sort"] = "name";
        filters["ascending"] = true;
        syncControls();
        refresh(false);
    });
}
void MainWindow::renameTag(const QJsonObject &data) {
    const auto root = session.activeLibrary();
    auto validate = [this, data, root](const QString &name) {
        if (name.trimmed().isEmpty()||name.trimmed().size()>80)
            throw Error(Foldera::I18n::text("ui.b5ec54fcd414"));
        for (const auto &tag : session.catalog.tags(root))
            if (tag.value("id") != data.value("id") &&
                tag.value("name").toString().toCaseFolded() == name.trimmed().toCaseFolded())
                throw Error(Foldera::I18n::text("ui.7af2ef3c7991"));
    };
    editNavigationName(data, validate, [this, data, root](const QString &name) {
        session.tagOperation(root,[root,data,name](Catalog& worker,const FileTask&) {return worker.renameLibraryTag(root,data.value("id").toInteger(),name);},Foldera::I18n::text("ui.89f853cdb528"),[this,root,data](const QJsonObject& result) {
            if(root!=session.activeLibrary()||!result.contains("tag")) return;
            const auto tag=result.value("tag").toObject();auto selected=filters.value("tags").toArray();
            for(int i=0;i<selected.size();++i) if(selected[i].toString().compare(data.value("name").toString(),Qt::CaseInsensitive)==0) selected[i]=tag.value("name");
            filters["tags"]=selected;
            if(navKey.value("type")=="tag"&&navKey.value("id")==data.value("id")) {navKey={{"type","tag"},{"id",tag.value("id")}};scopeTitle=tag.value("name").toString();}
        });
    });
}
void MainWindow::deleteTag(const QJsonObject &data) {
    deleteTags(QJsonArray{data.value("id")});
}
void MainWindow::deleteTags(const QJsonArray& tagIds,const QJsonObject& references) {
    if(tagDeleteDialog) {tagDeleteDialog->raise();tagDeleteDialog->activateWindow();return;}
    const auto root=session.activeLibrary();if(!root||tagIds.isEmpty()||tagDeletePending) return;
    auto* dialog=new ConfirmationDialog(Foldera::I18n::text("ui.d180b16fff63"),Foldera::I18n::text("ui.ba0dca21619b"),this);
    tagDeleteDialog=dialog;dialog->setObjectName("tagDeleteConfirmation");dialog->confirmButton()->setText(Foldera::I18n::text("ui.2be218c1ebac"));dialog->confirmButton()->setEnabled(false);
    auto approved=std::make_shared<QJsonObject>();auto authorized=std::make_shared<std::atomic_bool>(true);
    connect(&session,&LibrarySession::libraryChanged,dialog,[dialog,authorized,root](qint64 current) {if(current!=root) {authorized->store(false);dialog->reject();}});
    auto showReferences=[this,dialog,approved](const QJsonObject& value,bool changed) {
        *approved=value;
        if(value.contains("error")) {dialog->messageLabel()->setText(Foldera::I18n::text("ui.f930dad50b45"));reportError(value.value("error").toString(),Foldera::I18n::text("ui.b4ad31dc2484"));return;}
        QStringList names;for(const auto& tag:value.value("tags").toArray()) names.append(tag.toObject().value("name").toString());
        auto text=changed?Foldera::I18n::text("ui.13e1d0e8a580"):QString();
        text+=Foldera::I18n::text("ui.a93d1e9d5863").arg(names.size()).arg(names.mid(0,6).join(Foldera::I18n::text("ui.c4a40ea8fe35"))+(names.size()>6?Foldera::I18n::text("ui.8ab274ae26fa"):QString())).arg(value.value("images").toInt());
        if(value.value("others").toInt()) text+=Foldera::I18n::text("ui.94c1d2c0a7a6").arg(value.value("others").toInt());
        text+=Foldera::I18n::text("ui.535f97029e86").arg(value.value("removed").toInt());
        if(!value.value("links").toInt()) text=Foldera::I18n::text("ui.e6909055065d");
        dialog->messageLabel()->setText(text);dialog->confirmButton()->setEnabled(value.value("links").toInt()>0);dialog->adjustSize();
    };
    if(!references.isEmpty()) showReferences(references,true);
    else {
        auto* watcher=new QFutureWatcher<QJsonObject>(dialog);const auto directory=session.catalog.dataDirectory;
        connect(watcher,&QFutureWatcher<QJsonObject>::finished,dialog,[watcher,showReferences] {showReferences(watcher->result(),false);watcher->deleteLater();});
        watcher->setFuture(QtConcurrent::run([directory,root,tagIds] {try {Catalog worker(directory);return worker.tagReferences(root,tagIds);}catch(const std::exception& e) {return QJsonObject{{"error",QString::fromUtf8(e.what())}};}}));
    }
    connect(dialog,&QDialog::finished,this,[this,dialog](int) {if(tagDeleteDialog==dialog) tagDeleteDialog=nullptr;});
    connect(dialog,&QDialog::accepted,this,[this,root,tagIds,approved,authorized] {
        if(!authorized->load()||root!=session.activeLibrary()||approved->value("fingerprint").toString().isEmpty()||!approved->value("links").toInt()) return;
        tagDeletePending=true;
        const auto cancellation=connect(&session,&LibrarySession::libraryChanged,this,[root,authorized](qint64 current) {if(current!=root) authorized->store(false);});
        session.tagOperation(root,[root,tagIds,approved,authorized](Catalog& worker,const FileTask&) {
            if(!authorized->load()) return QJsonObject();
            return worker.deleteLibraryTags(root,tagIds,approved->value("fingerprint").toString());
        },Foldera::I18n::text("ui.2be218c1ebac"),[this,root,tagIds,approved,cancellation](const QJsonObject& result) {
            disconnect(cancellation);tagDeletePending=false;if(root!=session.activeLibrary()) return;
            if(result.contains("referencesChanged")) {const auto current=result.value("referencesChanged").toObject();QTimer::singleShot(0,this,[this,tagIds,current]{deleteTags(tagIds,current);});return;}
            if(result.value("removed").toArray().isEmpty()) return;
            QSet<QString> deleted;for(const auto& value:approved->value("tags").toArray()) deleted.insert(value.toObject().value("name").toString().toCaseFolded());
            auto tags=filters.value("tags").toArray();for(int i=tags.size()-1;i>=0;--i) if(deleted.contains(tags[i].toString().toCaseFolded())) tags.removeAt(i);filters["tags"]=tags;
            if(navKey.value("type")=="tag"&&tagIds.contains(navKey.value("id"))) {navKey={{"type","view"},{"view","all"}};scopeTitle=Foldera::I18n::text("ui.7970c42596b5");}
            notice->display(Foldera::I18n::text("ui.d7c203fd70da").arg(approved->value("tags").toArray().size()));
        });
    });
    dialog->adjustSize();dialog->move(mapToGlobal(rect().center())-QPoint(dialog->width()/2,dialog->height()/2));dialog->open();dialog->cancelButton()->setFocus();
}
void MainWindow::deleteCollection(qint64 id) {
    const auto rows = session.catalog.query("SELECT * FROM collections WHERE id=?", {id});
    if (rows.isEmpty())
        return;
    const auto row = rows.first();
    const auto root = session.activeLibrary();
    session.catalog.dispatch({{"method", "delete_collection"}, {"id", id}});
    auto restore = [this, row,root] {
        session.catalog.execute(
            "INSERT OR REPLACE INTO collections(id,name,filters,library_id) VALUES(?,?,?,?)",
            {row.value("id"), row.value("name"), row.value("filters"), row.value("library_id")});
        session.catalog.commit();
        if(root==session.activeLibrary())syncCollectionNavigation();
    };
    auto remove = [this, id,root] {
        session.catalog.dispatch({{"method", "delete_collection"}, {"id", id}});
        if(root==session.activeLibrary())syncCollectionNavigation();
    };
    session.stackFor(root)->push(new RecordedAction(Foldera::I18n::text("ui.beb17ebe4770"), restore, remove));
    syncCollectionNavigation();
    notice->display(Foldera::I18n::text("ui.a34cdcc552cc"), false, Foldera::I18n::text("ui.926a50b98ece"),
                    [this, root] { session.stackFor(root)->undo(); });
}
void MainWindow::seedDemoMetadata() {
    const auto pending = settings.value("demo_seed_pending").toString();
    if (pending.isEmpty())
        return;
    qint64 root = 0;
    for (const auto &row : session.catalog.roots())
        if (canonical(row.value("path").toString()) == canonical(pending))
            root = row.value("id").toInteger();
    if (!root)
        return;
    const auto rows = session.catalog.assets({{"root_id", root}, {"sort", "name"}, {"ascending", true}});
    if (rows.isEmpty())
        return;
    int i = 0;
    for (const auto &row : rows) {
        const auto folder = row.value("rel_path").toString().section('/', 0, 0);
        const auto category = QMap<QString, QString>{{"01_Posters", Foldera::I18n::text("ui.25178bd047d5")},
                                                     {"02_Branding", Foldera::I18n::text("ui.079219e3a567")},
                                                     {"03_Materials", Foldera::I18n::text("ui.104abbb9bbf5")},
                                                     {"04_Visual_Studies", Foldera::I18n::text("ui.2d1cf741da0b")}}
                                  .value(folder, Foldera::I18n::text("ui.736c9e1ad5fc"));
        if (row.value("tags").toArray().isEmpty())
            session.catalog.setTags(QJsonArray{row.value("id")},
                                    QJsonArray{category, Foldera::I18n::text("ui.3fae659511f5")});
        if (i % 4 == 0 && !row.value("rating").toInt())
            session.catalog.update({row.value("id")}, {{"rating", 4}, {"favorite", 1}});
        ++i;
    }
    session.catalog.saveCollection(Foldera::I18n::text("ui.3662a2857ad2"),
                                   {{"view", "all"}, {"rating", 4}, {"sort", "rating"}}, root);
    session.catalog.saveCollection(Foldera::I18n::text("ui.0d13da54182c"),
                                   {{"view", "all"},
                                    {"tags", QJsonArray{Foldera::I18n::text("ui.25178bd047d5")}},
                                    {"sort", "name"},
                                    {"ascending", true}},
                                   root);
    settings.remove("demo_seed_pending");
}
} // namespace Foldera
