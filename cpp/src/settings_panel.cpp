#include "deployment.h"
#include <QtCore/QProcess>
#include <QtCore/QDir>
#include "ui_language.h"
#include "main_window.h"
#include "ui_theme.h"
#include <QtGui/QScreen>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QListWidget>
namespace Foldera {

void MainWindow::preferences() { showSettingsPage(0); }
void MainWindow::showSettingsPage(int page) {
    if(settingsWindow) {settingsWindow->findChild<QListWidget*>("settingsCategories")->setCurrentRow(page);settingsWindow->showNormal();settingsWindow->raise();settingsWindow->activateWindow();return;}
    auto* window=new PanelWindow(Foldera::I18n::text("ui.bab66c6a94e2"),this);settingsWindow=window;window->setObjectName("ripoSettingsWindow");window->setMinimumSize(760,540);
    auto* dialog=new QWidget;dialog->setObjectName("ripoSettings");window->setCentralWidget(dialog);
    auto* host=new QVBoxLayout(dialog);host->setContentsMargins(0,0,0,0);host->setSpacing(0);
    auto* panels=new QHBoxLayout;panels->setContentsMargins(0,0,0,0);panels->setSpacing(0);host->addLayout(panels,1);
    auto* categories=new QListWidget;categories->setObjectName("settingsCategories");categories->setAccessibleName(Foldera::I18n::text("ui.dfb699c54378"));categories->setMinimumWidth(176);categories->setMaximumWidth(260);
    for(const auto& entry:QList<QPair<QString,QString>>{{Foldera::I18n::text("ui.40fae00b7c6d"),"settings"},{Foldera::I18n::text("ui.e831b64fabc4"),"browser"},{Foldera::I18n::text("ui.fe19ae54d626"),"ai_detect"},{Foldera::I18n::text("ui.dd657e9eb3cc"),"tag"},{Foldera::I18n::text("ui.a57cfcb8428d"),"info"}}) {auto* item=new QListWidgetItem(Theme::icon(entry.second),entry.first,categories);item->setData(Qt::UserRole,entry.second);item->setToolTip(entry.first);}
    categories->ensurePolished();int categoryWidth=176;for(int i=0;i<categories->count();++i)categoryWidth=qMax(categoryWidth,categories->fontMetrics().horizontalAdvance(categories->item(i)->text())+96);categories->setFixedWidth(qMin(categoryWidth,300));categories->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panels->addWidget(categories);
    auto* divider=new QFrame;divider->setFixedWidth(1);Theme::style(divider,Theme::Role::Divider);panels->addWidget(divider);
    auto* pages=new QStackedWidget;pages->setObjectName("settingsPages");panels->addWidget(pages,1);
    auto* content=new QWidget;content->setObjectName("generalSettingsPage");auto* generalScroll=new QScrollArea;generalScroll->setWidgetResizable(true);generalScroll->setFrameShape(QFrame::NoFrame);generalScroll->setWidget(content);pages->addWidget(generalScroll);
    auto* layout=new QVBoxLayout(content);layout->setContentsMargins(24,8,24,24);layout->setSpacing(14);
    auto* header=new WindowHeader(Foldera::I18n::text("ui.df3d58c7d84b"),window);header->findChild<QToolButton*>("window_close")->setAccessibleName(Foldera::I18n::text("ui.77b17fc4a52a"));host->insertWidget(0,header);
    auto section=[&](const QString& title) {auto* label=new QLabel(title);Theme::style(label,Theme::Role::SectionTitle);layout->addWidget(label);};
    auto shortcutSetting=[&](const QString& title,const QString& key,const QString& captureName,const QString& clearName,const QString& errorName,GlobalShortcut* shortcut,QString* savedError) {
        section(title);
        auto* row=new QHBoxLayout;auto* capture=new ShortcutCaptureButton;capture->setObjectName(captureName);capture->setShortcut(QKeySequence::fromString(settings.value(key).toString(),QKeySequence::PortableText));capture->setMinimumWidth(220);capture->setFixedHeight(Theme::metric("button_height"));
        auto* clear=Theme::button(I18n::text("ui.bce2377283c2"));clear->setObjectName(clearName);clear->setFixedHeight(Theme::metric("button_height"));row->addWidget(capture);row->addWidget(clear);row->addStretch();layout->addLayout(row);
        auto* error=new QLabel(*savedError);error->setObjectName(errorName);Theme::style(error,Theme::Role::Warning);error->setWordWrap(true);error->setVisible(!savedError->isEmpty());layout->addWidget(error);
        capture->recordingChanged=[this,savedError,error,clear](bool recording) {
            clear->setEnabled(!recording);
            if(recording) {for(auto* item:{summonShortcut,screenshotShortcut,notebookShortcut})item->suspend();error->hide();}
            else {for(auto* item:{summonShortcut,screenshotShortcut,notebookShortcut}) {QString problem;if(!item->resume(&problem)){*savedError=problem;error->setText(problem);error->show();}}}
        };
        capture->save=[this,shortcut,savedError,error,key](const QKeySequence& sequence) {
            QString problem;
            for(auto* other:{summonShortcut,screenshotShortcut,notebookShortcut})if(other!=shortcut&&!sequence.isEmpty()&&sequence==other->shortcut())problem=I18n::text("screenshot.shortcut_conflict");
            if(problem.isEmpty()&&shortcut->setShortcut(sequence,&problem)) {settings.setValue(key,sequence.toString(QKeySequence::PortableText));settings.sync();savedError->clear();error->hide();return true;}
            error->setText(problem);error->show();return false;
        };
        connect(clear,&QPushButton::clicked,dialog,[this,shortcut,savedError,key,capture,error] {shortcut->setShortcut({});settings.setValue(key,QString());settings.sync();savedError->clear();capture->setShortcut({});error->hide();});
    };
    shortcutSetting(I18n::text("ui.d4d8007b9c47"),"summon_shortcut","summonShortcutCapture","clearSummonShortcut","shortcutConfigurationError",summonShortcut,&shortcutError);
    shortcutSetting(I18n::text("screenshot.shortcut"),"screenshot_shortcut","screenshotShortcutCapture","clearScreenshotShortcut","screenshotShortcutConfigurationError",screenshotShortcut,&screenshotShortcutError);
    shortcutSetting(I18n::text("notes.shortcut"),"notebook_shortcut","notebookShortcutCapture","clearNotebookShortcut","notebookShortcutConfigurationError",notebookShortcut,&notebookShortcutError);
    auto* screenshotHelp=new QLabel(I18n::text("screenshot.help"));screenshotHelp->setWordWrap(true);Theme::style(screenshotHelp,Theme::Role::CaptionMuted);layout->addWidget(screenshotHelp);
    auto* line=new QFrame;line->setFrameShape(QFrame::HLine);line->setFixedHeight(1);Theme::style(line,Theme::Role::Divider);layout->addWidget(line);
    auto* form=new QFormLayout;form->setSpacing(12);auto* theme=new QComboBox;theme->setObjectName("settingsTheme");theme->addItem(Foldera::I18n::text("ui.a6b75d068032"),"dark");theme->addItem(Foldera::I18n::text("ui.aa0819dfc4d8"),"light");theme->setCurrentIndex(settings.value("theme","dark")=="light"?1:0);form->addRow(Foldera::I18n::text("ui.86a63f23a076"),theme);
    auto* language=new QComboBox;language->setObjectName("settingsLanguage");
    for(const auto& code:I18n::supportedLocales())language->addItem(I18n::languageName(code),code);
    language->setCurrentIndex(language->findData(I18n::resolveLocale(settings.value("ui/language",I18n::locale()).toString())));
    form->addRow(I18n::text("settings.language"),language);
    auto* languageStatus=new QLabel;languageStatus->setObjectName("languageRestartStatus");languageStatus->setWordWrap(true);Theme::style(languageStatus,Theme::Role::CaptionMuted);
    auto* restart=Theme::button(I18n::text("settings.restart_now"));restart->setObjectName("restartForLanguage");
    auto* languageActions=new QHBoxLayout;languageActions->addWidget(languageStatus,1);languageActions->addWidget(restart);
    auto refreshLanguage=[this,language,languageStatus,restart]{const bool changed=language->currentData().toString()!=I18n::locale();languageStatus->setText(changed?I18n::text("settings.language_saved"):QString());restart->setVisible(changed);restart->setEnabled(!session.busy()&&!session.hasPendingOperations());};
    connect(language,&QComboBox::currentIndexChanged,dialog,[this,language,refreshLanguage]{settings.setValue("ui/language",language->currentData());settings.sync();refreshLanguage();});
    connect(&session,&LibrarySession::busyChanged,dialog,[refreshLanguage]{refreshLanguage();});refreshLanguage();
    connect(restart,&QPushButton::clicked,dialog,[this,languageStatus]{inspector->flush();if(session.busy()||session.hasPendingOperations())return;settings.sync();const auto base=Deployment::root();const QStringList arguments{"--restart","--data-dir",QFileInfo(settings.fileName()).absolutePath()};const bool started=QProcess::startDetached(base+"/.venv/Scripts/pythonw.exe",QStringList{base+"/launch.py"}+arguments,base);if(!started){Theme::style(languageStatus,Theme::Role::Error);languageStatus->setText(I18n::text("settings.restart_failed"));}});
    layout->addLayout(form);layout->addLayout(languageActions);
    auto* askOriginals=new QCheckBox(I18n::text("import.ask_delete_originals"));askOriginals->setObjectName("settingsAskDeleteOriginals");
    askOriginals->setChecked(settings.value("import/ask_delete_originals",false).toBool());layout->addWidget(askOriginals);
    auto* originalHelp=new QLabel(I18n::text("import.ask_delete_help"));originalHelp->setWordWrap(true);Theme::style(originalHelp,Theme::Role::CaptionMuted);layout->addWidget(originalHelp);
    connect(askOriginals,&QCheckBox::toggled,dialog,[this](bool enabled){settings.setValue("import/ask_delete_originals",enabled);settings.sync();});
    layout->addStretch();
    pages->addWidget(createBrowserSettingsPage(window));
    pages->addWidget(createAiSettingsPage(window));
    pages->addWidget(createAiTagSettingsPage(window));
    auto* help=new QWidget;auto* helpLayout=new QVBoxLayout(help);for(auto* group:menuBar()->actions())if(group->menu()&&group->menu()->objectName()=="menuHelp")for(auto* action:group->menu()->actions()){auto* button=Theme::button(action->text());connect(button,&QPushButton::clicked,action,&QAction::trigger);helpLayout->addWidget(button);}helpLayout->addStretch();pages->addWidget(help);
    connect(categories,&QListWidget::currentRowChanged,pages,&QStackedWidget::setCurrentIndex);
    categories->setCurrentRow(page);
    connect(theme,&QComboBox::currentIndexChanged,dialog,[this,theme,categories] {settings.setValue("theme",theme->currentData());Theme::apply(theme->currentData()=="light");for(int i=0;i<categories->count();++i) {auto* item=categories->item(i);item->setIcon(Theme::icon(item->data(Qt::UserRole).toString()));}settings.sync();});
    connect(dialog,&QObject::destroyed,this,[this] {if(!exiting) {summonShortcut->resume();screenshotShortcut->resume();notebookShortcut->resume();}});
    const auto available=screen()->availableGeometry();window->resize(qMin(1120,available.width()-48),qMin(780,available.height()-48));const auto center=frameGeometry().center();const QPoint desired=center-QPoint(window->width()/2,window->height()/2);window->move(qBound(available.left(),desired.x(),qMax(available.left(),available.right()-window->width()+1)),qBound(available.top(),desired.y(),qMax(available.top(),available.bottom()-window->height()+1)));window->show();window->raise();window->activateWindow();
}
}
