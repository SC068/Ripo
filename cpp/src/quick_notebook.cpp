#include "quick_notebook.h"
#include "main_window.h"
#include "ui_theme.h"
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>
#include <QtCore/QMimeData>
#include <QtCore/QSignalBlocker>
#include <QtCore/QUuid>
#include <QtGui/QCloseEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QTextDocumentFragment>
#include <QtWidgets/QColorDialog>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QSplitter>

namespace Foldera {
namespace {
// Pasting keeps text only; formatting is limited to the three notebook controls.
class NoteEditor final : public QTextEdit {
public:
    using QTextEdit::QTextEdit;
protected:
    void insertFromMimeData(const QMimeData* source) override {insertPlainText(source->text());}
    void keyPressEvent(QKeyEvent* event) override {
        if(event->modifiers()==Qt::ControlModifier&&(event->key()==Qt::Key_I||event->key()==Qt::Key_U)){event->accept();return;}
        QTextEdit::keyPressEvent(event);
    }
};
}
QuickNotebook::QuickNotebook(const QString& libraryPath,PanelWindow* window):QWidget(window),
    path(QDir(libraryPath).filePath(".ripo-notes.json")) {
    setObjectName("quickNotebookContent");
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,12);
    layout->addWidget(new WindowHeader(I18n::text("notes.title"),window));
    auto* tools=new QHBoxLayout;tools->setContentsMargins(12,0,12,0);
    auto* add=Theme::button(I18n::text("notes.new"));add->setObjectName("newQuickNote");
    auto* remove=Theme::button(I18n::text("notes.delete"));remove->setObjectName("deleteQuickNote");
    auto* sizeLabel=new QLabel(I18n::text("notes.size"));Theme::style(sizeLabel,Theme::Role::Body);
    auto* size=new QSpinBox;size->setObjectName("quickNoteFontSize");size->setRange(8,72);size->setValue(Theme::font(Theme::Font::Body).pixelSize());size->setAccessibleName(I18n::text("notes.size"));
    auto* bold=Theme::button(I18n::text("notes.bold"));bold->setObjectName("quickNoteBold");bold->setCheckable(true);
    auto* color=Theme::button(I18n::text("notes.color"));color->setObjectName("quickNoteColor");
    tools->addWidget(sizeLabel);tools->addWidget(size);tools->addWidget(bold);tools->addWidget(color);tools->addStretch();layout->addLayout(tools);
    auto* split=new QSplitter;split->setObjectName("quickNotebookSplitter");
    entries=new QListWidget;entries->setObjectName("quickNoteEntries");entries->setMinimumWidth(120);entries->setWordWrap(true);entries->setEditTriggers(QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed);entries->setAccessibleName(I18n::text("notes.entries"));
    editor=new NoteEditor;editor->setObjectName("quickNoteEditor");editor->setAcceptRichText(false);auto contentFont=Theme::font(Theme::Font::Body);contentFont.setPointSize(size->value());editor->setFont(contentFont);editor->setPlaceholderText(I18n::text("notes.placeholder"));editor->setAccessibleName(I18n::text("notes.content"));
    auto* sidebar=new QWidget;auto* sideLayout=new QVBoxLayout(sidebar);sideLayout->setContentsMargins(0,0,0,0);sideLayout->addWidget(entries,1);sideLayout->addWidget(add);sideLayout->addWidget(remove);
    split->addWidget(sidebar);split->addWidget(editor);split->setStretchFactor(1,1);split->setSizes({170,530});layout->addWidget(split,1);
    status=new QLabel;status->setObjectName("quickNoteSaveStatus");status->setWordWrap(true);Theme::style(status,Theme::Role::CaptionMuted);layout->addWidget(status);
    auto* dialogs=new DialogWindows(window);
    saveTimer.setSingleShot(true);saveTimer.setInterval(350);
    connect(&saveTimer,&QTimer::timeout,this,[this]{flush();});
    connect(add,&QPushButton::clicked,this,[this]{addNote();});
    connect(remove,&QPushButton::clicked,this,[this]{removeNote();});
    connect(entries,&QListWidget::currentRowChanged,this,[this](int row){select(row);});
    connect(entries,&QListWidget::currentRowChanged,this,[this,size,bold,color,remove](int row){const bool enabled=ready&&row>=0;size->setEnabled(enabled);bold->setEnabled(enabled);color->setEnabled(enabled);remove->setEnabled(enabled);});
    connect(entries,&QListWidget::itemChanged,this,[this](QListWidgetItem* item){
        if(loading||!ready)return;
        const int row=entries->row(item);auto note=notes[row].toObject();const auto title=item->text().trimmed();
        note["title"]=title.isEmpty()?I18n::text("notes.untitled"):title;notes[row]=note;
        dirty=true;saveTimer.start();
    });
    connect(editor,&QTextEdit::textChanged,this,[this]{if(!loading&&ready){capture();dirty=true;status->setText(I18n::text("notes.saving"));saveTimer.start();}});
    connect(size,&QSpinBox::valueChanged,this,[this](int value){if(!loading&&current>=0){QTextCharFormat format;format.setFontPointSize(value);editor->mergeCurrentCharFormat(format);editor->setFocus();}});
    connect(bold,&QPushButton::clicked,this,[this](bool checked){QTextCharFormat format;format.setFontWeight(checked?QFont::Bold:QFont::Normal);editor->mergeCurrentCharFormat(format);editor->setFocus();});
    connect(color,&QPushButton::clicked,this,[this,dialogs,window]{
        const auto cursor=editor->textCursor();auto* picker=new ColorPickerDialog(editor->textColor(),window);picker->setOption(QColorDialog::DontUseNativeDialog);picker->setWindowTitle(I18n::text("notes.color"));
        dialogs->present(picker,[this,picker,cursor]{editor->setTextCursor(cursor);QTextCharFormat format;format.setForeground(picker->selectedColor());editor->mergeCurrentCharFormat(format);editor->setFocus();});
    });
    connect(editor,&QTextEdit::currentCharFormatChanged,this,[size,bold](const QTextCharFormat& format){QSignalBlocker a(size),b(bold);const auto points=format.fontPointSize();size->setValue(points>0?qRound(points):Theme::font(Theme::Font::Body).pixelSize());bold->setChecked(format.fontWeight()>=QFont::Bold);});
    window->installEventFilter(this);
    lock=std::make_unique<QLockFile>(path+".lock");lock->setStaleLockTime(0);
    QString problem;
    if(!QFileInfo(libraryPath).isDir()||!lock->tryLock())problem=I18n::text("notes.locked");
    else if(QFile::exists(path)) {
        QFile file(path);QJsonParseError error;
        if(!file.open(QIODevice::ReadOnly))problem=I18n::text("notes.load_failed");
        else {
            const auto document=QJsonDocument::fromJson(file.readAll(),&error);const auto data=document.object();
            if(error.error!=QJsonParseError::NoError||data.value("version").toInt()!=1||!data.value("notes").isArray())problem=I18n::text("notes.load_failed");
            else {notes=data.value("notes").toArray();QSet<QString> ids;for(const auto& value:notes){const auto note=value.toObject();const auto id=note.value("id").toString();if(id.isEmpty()||ids.contains(id)||!note.value("title").isString()||!note.value("html").isString()){problem=I18n::text("notes.load_failed");break;}ids.insert(id);}}
        }
    }
    ready=problem.isEmpty();
    if(!ready){Theme::style(status,Theme::Role::Error);status->setText(problem);add->setEnabled(false);remove->setEnabled(false);size->setEnabled(false);bold->setEnabled(false);color->setEnabled(false);editor->setEnabled(false);return;}
    loading=true;
    for(const auto& value:notes){auto* item=new QListWidgetItem(value.toObject().value("title").toString(),entries);item->setFlags(item->flags()|Qt::ItemIsEditable);}
    loading=false;
    if(notes.isEmpty())addNote();else entries->setCurrentRow(0);
    if(!dirty)status->setText(I18n::text("notes.saved"));
}
void QuickNotebook::capture() {
    if(current<0||current>=notes.size())return;
    auto note=notes[current].toObject();note["html"]=editor->toHtml();notes[current]=note;
}
void QuickNotebook::select(int index) {
    if(loading||!ready)return;
    capture();current=index;loading=true;
    editor->setHtml(index>=0?notes[index].toObject().value("html").toString():QString());editor->setEnabled(index>=0);loading=false;
}
void QuickNotebook::addNote() {
    if(!ready)return;
    capture();const auto title=I18n::text("notes.untitled");
    notes.append(QJsonObject{{"id",QUuid::createUuid().toString(QUuid::WithoutBraces)},{"title",title},{"html",QString()}});
    loading=true;auto* item=new QListWidgetItem(title,entries);item->setFlags(item->flags()|Qt::ItemIsEditable);loading=false;
    entries->setCurrentRow(notes.size()-1);dirty=true;flush();editor->setFocus();
}
void QuickNotebook::removeNote() {
    if(current<0||!ready)return;
    const int row=current;loading=true;current=-1;notes.removeAt(row);delete entries->takeItem(row);loading=false;
    const int next=qMin(row,int(notes.size())-1);entries->setCurrentRow(next);select(next);dirty=true;flush();
}
bool QuickNotebook::flush() {
    saveTimer.stop();if(!dirty)return true;
    capture();QSaveFile file(path);const auto bytes=QJsonDocument(QJsonObject{{"version",1},{"notes",notes}}).toJson();
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit()) {Theme::style(status,Theme::Role::Error);status->setText(I18n::text("notes.save_failed"));return false;}
    dirty=false;Theme::style(status,Theme::Role::CaptionMuted);status->setText(I18n::text("notes.saved"));return true;
}
bool QuickNotebook::eventFilter(QObject* object,QEvent* event) {
    if(event->type()==QEvent::Close&&!flush()){static_cast<QCloseEvent*>(event)->ignore();return true;}
    if(event->type()==QEvent::WindowDeactivate)flush();
    return QWidget::eventFilter(object,event);
}
void QuickNotebook::focusEditor(){editor->setFocus();}
void MainWindow::showQuickNotebook() {
    if(exiting||closed)return;
    if(notebookWindow){notebookWindow->showNormal();notebookWindow->raise();notebookWindow->activateWindow();notebook->focusEditor();return;}
    const auto library=currentLibrary();
    if(library.isEmpty()){restore();notice->display(I18n::text("notes.no_library"),true);return;}
    auto* window=new PanelWindow(I18n::text("notes.title"),this);window->setObjectName("quickNotebookWindow");window->setMinimumSize(540,320);window->resize(740,460);
    notebookWindow=window;notebook=new QuickNotebook(library.value("path").toString(),window);window->setCentralWidget(notebook);
    window->show();window->raise();window->activateWindow();notebook->focusEditor();
}
}
