#include "ui_language.h"
#include <QtCore/QStandardPaths>
#include <QtWidgets/QListView>
#include "workspace_widgets.h"
#include <QtCore/QStringListModel>
#include "ui_theme.h"
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QWindow>
#include <QtGui/QScreen>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace Foldera {
namespace {
// Rounded painting must not shrink the clickable rectangle at the screen corner.
class CaptionButton final : public QToolButton {
public:
    using QToolButton::QToolButton;
protected:
    bool hitButton(const QPoint& point) const override { return rect().contains(point); }
    void paintEvent(QPaintEvent*) override {
        QStylePainter painter(this);QStyleOptionToolButton option;initStyleOption(&option);
        if(underMouse()&&isEnabled()) option.icon=Theme::icon(property("uiIconName").toString(),Theme::color(objectName()=="window_close"?"on_accent":"text"),16);
        painter.drawComplexControl(QStyle::CC_ToolButton,option);
    }
};
class Outline final : public QFrame {
  public:
    using QFrame::QFrame;

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor(Theme::color("line")), 1));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), Theme::metric("panel_radius")-.5,Theme::metric("panel_radius")-.5);
    }
};
class ResizeGrip final : public QFrame {
    Qt::Edges edges;
    QPoint origin;
    QRect original;
    bool dragging = false;

  public:
    ResizeGrip(QWidget *parent, Qt::Edges value, Qt::CursorShape cursor) : QFrame(parent), edges(value) {
        setObjectName("resizeEdge");
        setCursor(cursor);
        Theme::style(this,Theme::Role::Transparent);
        setMouseTracking(true);
    }

  protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton || window()->isMaximized() || window()->isFullScreen())
            return;
        origin = event->globalPosition().toPoint();
        original = window()->geometry();
        dragging = true;
        if (window()->windowHandle() && window()->windowHandle()->startSystemResize(edges))
            dragging = false;
        event->accept();
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (!dragging)
            return;
        const auto delta = event->globalPosition().toPoint() - origin;
        auto rect = original;
        auto *owner = window();
        if (edges & Qt::LeftEdge)
            rect.setLeft(qMin(rect.right() - owner->minimumWidth() + 1, rect.left() + delta.x()));
        if (edges & Qt::RightEdge)
            rect.setRight(qMax(rect.left() + owner->minimumWidth() - 1, rect.right() + delta.x()));
        if (edges & Qt::TopEdge)
            rect.setTop(qMin(rect.bottom() - owner->minimumHeight() + 1, rect.top() + delta.y()));
        if (edges & Qt::BottomEdge)
            rect.setBottom(qMax(rect.top() + owner->minimumHeight() - 1, rect.bottom() + delta.y()));
        owner->setGeometry(rect);
        event->accept();
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        dragging = false;
        event->accept();
    }
};
} // namespace
FlowLayout::FlowLayout(QWidget *parent) : QLayout(parent) {
    setContentsMargins(0, 0, 0, 0);
    setSpacing(5);
}
FlowLayout::~FlowLayout() {
    while (auto *item = takeAt(0))
        delete item;
}
void FlowLayout::addItem(QLayoutItem *item) { items.append(item); }
int FlowLayout::count() const { return int(items.size()); }
QLayoutItem *FlowLayout::itemAt(int index) const {
    return index >= 0 && index < items.size() ? items[index] : nullptr;
}
QLayoutItem *FlowLayout::takeAt(int index) {
    return index >= 0 && index < items.size() ? items.takeAt(index) : nullptr;
}
int FlowLayout::arrange(const QRect &rect, bool test) const {
    int x = rect.x(), y = rect.y(), line = 0;
    for (auto *item : items) {
        const auto size = item->sizeHint();
        if (x + size.width() > rect.right() + 1 && line) {
            x = rect.x();
            y += line + spacing();
            line = 0;
        }
        if (!test)
            item->setGeometry(QRect(QPoint(x, y), size));
        x += size.width() + spacing();
        line = qMax(line, size.height());
    }
    return y + line - rect.y();
}
int FlowLayout::heightForWidth(int width) const { return arrange(QRect(0, 0, width, 0), true); }
void FlowLayout::setGeometry(const QRect &rect) {
    QLayout::setGeometry(rect);
    arrange(rect, false);
}
QSize FlowLayout::minimumSize() const {
    QSize size;
    for (auto *item : items)
        size = size.expandedTo(item->minimumSize());
    return size;
}
void DragBar::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && window()->windowHandle()) {
        window()->windowHandle()->startSystemMove();
        event->accept();
    }
}
void DragBar::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        if (window()->isMaximized())
            window()->showNormal();
        else
            window()->showMaximized();
        event->accept();
    }
}
WindowControls::WindowControls(QWidget *parent,bool closeOnly) : DragBar(parent) {
    setObjectName("windowControls");
    setFixedHeight(Theme::metric("header_height"));
    if(closeOnly) setFixedWidth(Theme::metric("caption_width"));
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addStretch();
    for (const auto &item : QList<QPair<QString, QString>>{{"minimize", Foldera::I18n::text("ui.ac29e57a46f4")},
                                                           {"maximize", Foldera::I18n::text("ui.9949b1fb5f67")},
                                                           {"close", Foldera::I18n::text("ui.4ddb1a2e0183")}}) {
        if(closeOnly&&item.first!="close") continue;
        auto *button = new CaptionButton(this);
        button->setObjectName("window_" + item.first);
        Theme::setIcon(button,item.first,"muted",16);
        button->setIconSize(QSize(16, 16));
        button->setFixedSize(Theme::metric("caption_width"),Theme::metric("caption_height"));
        button->setAccessibleName(closeOnly?Foldera::I18n::text("ui.3fd47edce45b"):item.second);
        button->setFocusPolicy(Qt::StrongFocus);
        connect(button, &QToolButton::clicked, this, [this, name = item.first] {
            if (name == "minimize")
                window()->showMinimized();
            else if (name == "close")
                window()->close();
            else if (window()->isMaximized())
                window()->showNormal();
            else
                window()->showMaximized();
        });
        row->addWidget(button, 0, Qt::AlignTop);
    }
}

WindowHeader::WindowHeader(const QString& title,QWidget* owner,const QString& subtitle):DragBar(owner) {
    Theme::style(this,Theme::Role::Transparent);
    setFixedHeight(subtitle.isEmpty()?Theme::metric("header_height"):Theme::metric("header_subtitle_height"));
    auto* row=new QHBoxLayout(this);row->setContentsMargins(Theme::metric("content_margin"),0,0,0);row->setSpacing(Theme::metric("spacing"));
    auto* titles=new QVBoxLayout;titles->setContentsMargins(0,subtitle.isEmpty()?0:16,0,subtitle.isEmpty()?0:12);titles->setSpacing(4);
    auto* heading=new QLabel(title);Theme::style(heading,Theme::Role::WindowTitle);titles->addWidget(heading);
    if(!subtitle.isEmpty()) {auto* hint=new QLabel(subtitle);Theme::style(hint,Theme::Role::CaptionMuted);titles->addWidget(hint);}
    row->addLayout(titles,1);row->addWidget(new WindowControls(owner,true),0,Qt::AlignTop);
}
ConfirmationDialog::ConfirmationDialog(const QString& title,const QString& message,QWidget* parent):QDialog(parent,Qt::Tool|Qt::FramelessWindowHint) {
    setWindowTitle(title);setAttribute(Qt::WA_DeleteOnClose);setAttribute(Qt::WA_TranslucentBackground);setWindowModality(Qt::WindowModal);setFixedWidth(420);Theme::style(this,Theme::Role::Popup);
    auto* outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);auto* card=new QFrame;Theme::style(card,Theme::Role::Panel);outer->addWidget(card);
    const auto margin=Theme::metric("content_margin");auto* content=new QVBoxLayout(card);content->setContentsMargins(0,0,0,margin);content->setSpacing(16);content->addWidget(new WindowHeader(title,this));
    description=new QLabel(message);description->setWordWrap(true);Theme::style(description,Theme::Role::Body);auto* text=new QVBoxLayout;text->setContentsMargins(margin,0,margin,0);text->addWidget(description);content->addLayout(text);
    actions=new QHBoxLayout;actions->setContentsMargins(margin,4,margin,0);actions->setSpacing(12);actions->addStretch();cancelAction=Theme::button(Foldera::I18n::text("ui.2cd0f3be8738"));confirmAction=Theme::button(Foldera::I18n::text("ui.7c9691192f1b"),nullptr,Theme::Role::Primary);
    cancelAction->setDefault(true);confirmAction->setAutoDefault(false);actions->addWidget(cancelAction);actions->addWidget(confirmAction);content->addLayout(actions);
    connect(cancelAction,&QPushButton::clicked,this,&QDialog::reject);connect(confirmAction,&QPushButton::clicked,this,&QDialog::accept);
}
QPushButton* ConfirmationDialog::addSecondaryAction(const QString& text) {
    auto* button=Theme::button(text,this);button->setAutoDefault(false);actions->insertWidget(actions->count()-1,button);
    setMaximumWidth(QWIDGETSIZE_MAX);setMinimumWidth(qMax(420,minimumSizeHint().width()));return button;
}
void ConfirmationDialog::setContentWidget(QWidget* widget) {
    auto* content=static_cast<QVBoxLayout*>(layout()->itemAt(0)->widget()->layout());
    content->insertWidget(content->count()-1,widget,1);
}

namespace {
class LibraryNameLabel final:public QLabel {
public:using QLabel::QLabel;
protected:
    void paintEvent(QPaintEvent*) override {QPainter painter(this);painter.setFont(font());painter.setPen(palette().color(QPalette::WindowText));painter.drawText(contentsRect(),Qt::AlignRight|Qt::AlignVCenter,fontMetrics().elidedText(text(),Qt::ElideRight,contentsRect().width()));}
};
}
BrandHeader::BrandHeader(QWidget *parent) : DragBar(parent) {
    setFixedHeight(56);
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(8, 0, 8, 0);
    row->setSpacing(8);
    brand = Theme::button(QStringLiteral("Ripo"));
    brand->setIcon(Theme::icon("brand", {}, 28));
    brand->setIconSize(QSize(28, 28));
    Theme::style(brand,Theme::Role::Brand);
    connect(brand, &QPushButton::clicked, this, &BrandHeader::clicked);
    row->addWidget(brand);
    libraryName=new LibraryNameLabel;libraryName->setObjectName("currentLibraryName");libraryName->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);libraryName->setMinimumWidth(30);Theme::style(libraryName,Theme::Role::Caption);row->addWidget(libraryName,1);
    auto *menu = new QToolButton;libraryButton=menu;menu->setObjectName("libraryMenuButton");
    menu->setIcon(Theme::icon("menu"));
    menu->setAccessibleName(Foldera::I18n::text("ui.596e7634fb4f"));
    menu->setFixedSize(32, 32);
    menu->setIconSize(QSize(16, 16));
    connect(menu, &QToolButton::clicked, this, &BrandHeader::menuRequested);
    row->addWidget(menu);
}
QRect BrandHeader::libraryMenuButtonRect() const {return QRect(libraryButton->mapToGlobal(QPoint(0,0)),libraryButton->size());}
void BrandHeader::setLibrary(const QJsonObject &library) {
    libraryName->setText(library.value("name").toString());libraryName->setAccessibleName(libraryName->text());
    brand->setAccessibleDescription(library.isEmpty() ? Foldera::I18n::text("ui.7c8a29747ac3")
                                        : Foldera::I18n::text("ui.d67c6dda0295") + library.value("name").toString() +
                                              Foldera::I18n::text("ui.92992cd4353c"));
}
namespace {
class FilePickerDelegate final:public QStyledItemDelegate {
    int editorHeight;
public:
    explicit FilePickerDelegate(QWidget* parent):QStyledItemDelegate(parent) {
        QLineEdit editor(parent);
        Theme::style(&editor,Theme::Role::InlineEditor);
        editor.ensurePolished();
        editorHeight=editor.sizeHint().expandedTo(editor.minimumSizeHint()).height();
    }
    QSize sizeHint(const QStyleOptionViewItem& option,const QModelIndex& index) const override {
        auto size=QStyledItemDelegate::sizeHint(option,index);
        size.setHeight(qMax(size.height(),editorHeight));
        return size;
    }
    QWidget* createEditor(QWidget* parent,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
        auto* editor=QStyledItemDelegate::createEditor(parent,option,index);
        if(!editor) return nullptr;
        Theme::style(editor,Theme::Role::InlineEditor);
        // Qt starts editing immediately after mkdir, before the view finishes layout.
        // Scroll after that layout so the whole rename row fits inside the viewport.
        QPointer<QAbstractItemView> view=qobject_cast<QAbstractItemView*>(parent->parentWidget());
        QTimer::singleShot(0,editor,[view,index=QPersistentModelIndex(index)] {
            if(view&&index.isValid()) view->scrollTo(index,QAbstractItemView::EnsureVisible);
        });
        return editor;
    }
};
}
FilePickerDialog::FilePickerDialog(QWidget* parent,const QString& caption,const QString& directory,const QString& filter)
    :AnimatedDialog<QFileDialog>(parent,caption,directory,filter) {
    initializeUiLanguage();
    setOption(QFileDialog::DontUseNativeDialog);
    setItemDelegate(new FilePickerDelegate(this));
    if(auto* sidebar=findChild<QListView*>("sidebar")) {
        sidebar->setMinimumWidth(sidebar->fontMetrics().horizontalAdvance(Foldera::I18n::text("ui.03885c3a02cd"))+qMax(sidebar->iconSize().width(),sidebar->style()->pixelMetric(QStyle::PM_LargeIconSize))+2*Theme::metric("content_margin"));
        auto* model=sidebar->model();
        connect(model,&QAbstractItemModel::dataChanged,this,[this]{localizeLocations();});
        connect(model,&QAbstractItemModel::rowsInserted,this,[this]{localizeLocations();});
        connect(model,&QAbstractItemModel::modelReset,this,[this]{localizeLocations();});
        localizeLocations();
    }
}
void FilePickerDialog::showEvent(QShowEvent* event) {
    setLabelText(QFileDialog::Accept,acceptMode()==QFileDialog::AcceptSave?Foldera::I18n::text("ui.a3030bf8f16d"):
        fileMode()==QFileDialog::Directory?Foldera::I18n::text("ui.c11330b85234"):Foldera::I18n::text("ui.c771248e511f"));
    setLabelText(QFileDialog::Reject,Foldera::I18n::text("ui.2cd0f3be8738"));
    AnimatedDialog<QFileDialog>::showEvent(event);
}
void FilePickerDialog::localizeLocations() {
    if(updatingLocations) return;
    auto* sidebar=findChild<QListView*>("sidebar");if(!sidebar) return;
    updatingLocations=true;
    const QList<QPair<QStandardPaths::StandardLocation,QString>> locations{
        {QStandardPaths::HomeLocation,Foldera::I18n::text("ui.03885c3a02cd")},
        {QStandardPaths::DesktopLocation,Foldera::I18n::text("ui.f48d334495f6")},
        {QStandardPaths::DownloadLocation,Foldera::I18n::text("ui.4673a2306165")},
        {QStandardPaths::DocumentsLocation,Foldera::I18n::text("ui.2687ccdbb1d2")},
        {QStandardPaths::PicturesLocation,Foldera::I18n::text("ui.d24c10d37db0")},
        {QStandardPaths::MusicLocation,Foldera::I18n::text("ui.db9514212493")},
        {QStandardPaths::MoviesLocation,Foldera::I18n::text("ui.c20f7618d330")}};
    auto* model=sidebar->model();
    for(int row=0;row<model->rowCount();++row) {
        const auto index=model->index(row,0);const auto url=index.data(Qt::UserRole+1).toUrl();
        QString label;
        if(url==QUrl("file:")) label=Foldera::I18n::text("ui.7580b1501edb");
        else if(url.isLocalFile()) for(const auto& location:locations) {
            const auto path=QStandardPaths::writableLocation(location.first);
            if(!path.isEmpty()&&QDir::cleanPath(url.toLocalFile()).compare(QDir::cleanPath(path),Qt::CaseInsensitive)==0) {label=location.second;break;}
        }
        if(!label.isEmpty()&&index.data().toString()!=label) model->setData(index,label,Qt::DisplayRole);
    }
    updatingLocations=false;
}
DialogWindows::DialogWindows(QWidget *parent) : QObject(parent),owner(parent) {initializeUiLanguage();}
void DialogWindows::present(QDialog *value, const std::function<void()> &accepted,const QSize& preferredSize) {
    dismiss();
    dialog = value;
    value->setParent(owner,Qt::Tool|Qt::FramelessWindowHint);
    value->setAttribute(Qt::WA_DeleteOnClose);
    value->setAttribute(Qt::WA_TranslucentBackground);
    value->setWindowModality(Qt::WindowModal);
    Theme::style(value,Theme::Role::Popup);
    WindowHeader* header=nullptr;for(auto* widget:value->findChildren<QWidget*>())if(auto* existing=dynamic_cast<WindowHeader*>(widget)){header=existing;break;}
    if(!header) {
        // Ordinary forms receive the shared frame; confirmation windows already own it.
        auto* body=new QWidget;Theme::style(body,Theme::Role::Transparent);
        if(value->layout())body->setLayout(value->layout());
        auto* outer=new QVBoxLayout(value);outer->setContentsMargins(0,0,0,0);
        auto* card=new QFrame;Theme::style(card,Theme::Role::Panel);outer->addWidget(card);
        auto* content=new QVBoxLayout(card);content->setContentsMargins(0,0,0,0);content->setSpacing(0);
        header=new WindowHeader(value->windowTitle(),value);content->addWidget(header);content->addWidget(body,1);
    }
    header->setObjectName("dialogWindowHeader");
    for(auto* grip:value->findChildren<QSizeGrip*>()) Theme::style(grip,Theme::Role::Transparent);
    for(auto* box:value->findChildren<QDialogButtonBox*>()) for(auto* button:box->buttons()) {
        button->setText(button->text().remove(QRegularExpression(QStringLiteral("\\(&[A-Za-z]\\)"))));
        const auto role=box->buttonRole(button);
        Theme::style(button,role==QDialogButtonBox::AcceptRole||role==QDialogButtonBox::ApplyRole?Theme::Role::Primary:Theme::Role::Secondary);
    }
    connect(value, &QDialog::finished, this, [this,value,accepted](int result) {
        if(dialog==value) dialog=nullptr;
        value->deleteLater();
        if(result==QDialog::Accepted&&accepted)
            accepted();
    });
    const auto available=(owner?owner->screen():QGuiApplication::primaryScreen())->availableGeometry().adjusted(16,16,-16,-16);
    const bool chooser=qobject_cast<QFileDialog*>(value)||qobject_cast<QColorDialog*>(value);
    const auto preferred=value->sizeHint().expandedTo(preferredSize.isValid()?preferredSize:(chooser?QSize(760,520):QSize(480,300)));
    value->resize(preferred.boundedTo(available.size()));
    const auto desired=(owner?owner->frameGeometry().center():available.center())-QPoint(value->width()/2,value->height()/2);
    value->move(qBound(available.left(),desired.x(),qMax(available.left(),available.right()-value->width()+1)),qBound(available.top(),desired.y(),qMax(available.top(),available.bottom()-value->height()+1)));
    value->open();
    value->raise();value->activateWindow();
    if (auto *input = value->findChild<QLineEdit *>()) {
        input->setFocus();
        input->selectAll();
    }
}
void DialogWindows::dismiss() {
    if (dialog) {
        auto *old = dialog.data();
        dialog = nullptr;
        old->reject();
    }
}
QPair<int,int> tagToken(const QLineEdit* input) {
    const auto value=input->text();const int cursor=input->cursorPosition();int first=cursor,last=cursor;
    auto separator=[](QChar c) {return c==','||c==QChar(0xff0c);};
    while(first>0&&!separator(value[first-1])) --first;
    while(last<value.size()&&!separator(value[last])) ++last;
    return {first,last};
}
TagCompleter::TagCompleter(QLineEdit* input):QCompleter(input),input(input) {
        setModel(new QStringListModel(this));setCaseSensitivity(Qt::CaseInsensitive);setFilterMode(Qt::MatchContains);setMaxVisibleItems(8);setWrapAround(false);
    }
QStringList TagCompleter::splitPath(const QString&) const {
        const auto token=tagToken(input);return {input->text().mid(token.first,input->cursorPosition()-token.first).trimmed()};
    }
QString TagCompleter::pathFromIndex(const QModelIndex& index) const {
        const auto token=tagToken(input);return input->text().left(token.first)+index.data(completionRole()).toString()+input->text().mid(token.second);
    }
RatingControl::RatingControl(QWidget* parent):QWidget(parent) {
    auto* outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);outer->setSpacing(0);auto* layout=new QHBoxLayout;layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);outer->addLayout(layout);
    for(int n=1;n<=5;++n) {auto* button=new QToolButton(this);button->setObjectName("ratingStar"+QString::number(n));button->setFixedSize(22,28);button->setIconSize({20,20});button->setFocusPolicy(Qt::StrongFocus);button->setAccessibleName(Foldera::I18n::text("ui.bda6b0e7a95f").arg(n));button->setProperty("ratingValue",n);Theme::style(button,Theme::Role::CompactIcon);button->installEventFilter(this);connect(button,&QToolButton::clicked,this,[this,n]{setRating(n);emit ratingChosen(n);});layout->addWidget(button);stars.append(button);}
    auto* clear=new QToolButton;clear->setAccessibleName(Foldera::I18n::text("ui.382cb5df5b92"));Theme::style(clear,Theme::Role::CompactIcon);Theme::setIcon(clear,"close","text",14);clear->setFixedSize(22,28);clear->setObjectName("clearRating");clear->setProperty("ratingValue",0);clear->setFocusPolicy(Qt::StrongFocus);clear->installEventFilter(this);connect(clear,&QToolButton::clicked,this,[this]{setRating(0);emit ratingChosen(0);});layout->addWidget(clear);state=new QLabel;state->setObjectName("muted");outer->addWidget(state);refreshStars();
}
void RatingControl::setRating(int rating) {value=qBound(-1,rating,5);refreshStars();}
void RatingControl::refreshStars() {const int lit=hovered<0?value:hovered;for(int i=0;i<stars.size();++i) Theme::setIcon(stars[i],i<lit?"star-filled":"star","rating",20);state->setText(value<0?Foldera::I18n::text("ui.9ccb58c2462b"):QString());state->setVisible(value<0);setAccessibleDescription(value<0?Foldera::I18n::text("ui.9ccb58c2462b"):Foldera::I18n::text("ui.bda6b0e7a95f").arg(value));}
bool RatingControl::eventFilter(QObject* watched,QEvent* event) {if(event->type()==QEvent::ShortcutOverride){const auto key=static_cast<QKeyEvent*>(event)->key();if(key==Qt::Key_Return||key==Qt::Key_Enter||key==Qt::Key_Space){event->accept();return true;}}if(event->type()==QEvent::KeyPress){const auto key=static_cast<QKeyEvent*>(event)->key();if(key==Qt::Key_Return||key==Qt::Key_Enter){static_cast<QToolButton*>(watched)->click();event->accept();return true;}}if(event->type()==QEvent::Enter||event->type()==QEvent::FocusIn) {hovered=watched->property("ratingValue").toInt();refreshStars();}else if(event->type()==QEvent::Leave||event->type()==QEvent::FocusOut) {hovered=-1;refreshStars();}return QWidget::eventFilter(watched,event);}
InlineNameEditor::InlineNameEditor(QWidget *parent, const QString &text, const std::function<QRect()> &at,
                                   const std::function<void(const QString &)> &validate)
    : QLineEdit(parent), anchor(at), validator(validate) {
    setObjectName("inlineNameEditor");
    errorLabel=new QLabel(parent);errorLabel->setObjectName("inlineNameError");Theme::style(errorLabel,Theme::Role::Error);errorLabel->setWordWrap(true);errorLabel->hide();connect(this,&QObject::destroyed,errorLabel,&QObject::deleteLater);
    setText(text);
    applyStyle();
    parent->installEventFilter(this);
    installEventFilter(this);
    connect(this, &QLineEdit::textEdited, this, [this] {
        setAccessibleDescription({});errorLabel->hide();
        applyStyle();
    });
    reposition();
    show();
    setFocus(Qt::OtherFocusReason);
    selectAll();
    // QMenu restores its previous focus after the action callback returns.
    // Keep the editor alive through that handoff, then give typing focus to it.
    QTimer::singleShot(0,this,[this]{activating=false;if(!finished&&isVisible()){window()->activateWindow();setFocus(Qt::OtherFocusReason);selectAll();}});
}
void InlineNameEditor::applyStyle(bool error) {
    Theme::style(this,Theme::Role::InlineEditor);
    Theme::state(this,"uiInvalid",error);
}
void InlineNameEditor::reposition() {
    if (!finished)
        {setGeometry(anchor());const int errorWidth=qMin(qMax(260,width()),parentWidget()->width()-x());const int below=y()+height()+3;errorLabel->setGeometry(x(),below+52<=parentWidget()->height()?below:qMax(0,y()-55),errorWidth,52);errorLabel->raise();}
}
void InlineNameEditor::finish(bool commit) {
    if (finished)
        return;
    const auto value = text();
    if (commit) {
        try {
            validator(value);
        } catch (const std::exception &e) {
            const auto message = QString::fromUtf8(e.what());
            applyStyle(true);
            setAccessibleDescription(message);
            errorLabel->setText(message);errorLabel->show();errorLabel->raise();
            emit invalid(message);
            return;
        }
    }
    finished = true;
    errorLabel->hide();hide();
    if (commit)
        emit accepted(value);
    else
        emit cancelled();
    deleteLater();
}
void InlineNameEditor::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        finish(true);
        event->accept();
    } else if (event->key() == Qt::Key_Escape) {
        finish(false);
        event->accept();
    } else
        QLineEdit::keyPressEvent(event);
}
void InlineNameEditor::focusOutEvent(QFocusEvent *event) {
    if (event->reason() != Qt::PopupFocusReason && !finished && !activating) {
        finish(true);
        if (!finished) QTimer::singleShot(0,this,[this]{setFocus();});
    }
    QLineEdit::focusOutEvent(event);
}
bool InlineNameEditor::eventFilter(QObject *object, QEvent *event) {
    if (object == parentWidget() && (event->type() == QEvent::Resize || event->type() == QEvent::Move))
        reposition();
    if (object == this && event->type() == QEvent::ShortcutOverride) {
        const auto key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter) {
            event->accept();
            return true;
        }
    }
    return QLineEdit::eventFilter(object, event);
}
Notice::Notice(QWidget *parent) : QFrame(parent) {
    setObjectName("notice");
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(16,8,8,8);
    symbol = new QLabel;
    layout->addWidget(symbol);
    message = new QLabel;
    message->setWordWrap(true);
    layout->addWidget(message, 1);
    action = Theme::button();
    layout->addWidget(action);
    layout->addWidget(Theme::tool("close", {}, this, [this] { hide(); }));
    connect(action, &QPushButton::clicked, this, [this] {
        auto fn = callback;
        hide();
        if (fn)
            fn();
    });
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, this, &QWidget::hide);
    hide();
}
void Notice::display(const QString &value, bool error, const QString &actionText,
                     const std::function<void()> &fn) {
    ++serial;message->setText(value);
    symbol->setPixmap(Theme::icon(error ? "warning" : "check", Theme::color(error ? "warning" : "accent"), 18)
                          .pixmap(18, 18));
    action->setText(actionText);
    action->setVisible(!actionText.isEmpty());
    callback = fn;
    setFixedWidth(qMin(650, qMax(340, parentWidget()->width() - 80)));
    adjustSize();
    reposition();
    show();
    raise();
    timer.stop();if(!error) timer.start(3800);
}
void Notice::warning(const QString& value) {
    display(value,true);
    symbol->setPixmap(Theme::icon("warning",Theme::color("danger"),18).pixmap(18,18));
}
void Notice::reposition() {
    move(qMax(12, parentWidget()->width() - width() - 22),
         qMax(15, parentWidget()->height() - height() - 46));
}
FramelessWindow::FramelessWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowMinMaxButtonsHint);
    for (const auto &pair :
         QList<QPair<Qt::Edges, Qt::CursorShape>>{{Qt::LeftEdge, Qt::SizeHorCursor},
                                                  {Qt::RightEdge, Qt::SizeHorCursor},
                                                  {Qt::TopEdge, Qt::SizeVerCursor},
                                                  {Qt::BottomEdge, Qt::SizeVerCursor},
                                                  {Qt::LeftEdge | Qt::TopEdge, Qt::SizeFDiagCursor},
                                                  {Qt::RightEdge | Qt::TopEdge, Qt::SizeBDiagCursor},
                                                  {Qt::LeftEdge | Qt::BottomEdge, Qt::SizeBDiagCursor},
                                                  {Qt::RightEdge | Qt::BottomEdge, Qt::SizeFDiagCursor}})
        resizeEdges.append(new ResizeGrip(this, pair.first, pair.second));
    outline = new Outline(this);
    outline->setObjectName("windowOutline");
    outline->setAttribute(Qt::WA_TransparentForMouseEvents);
    outline->setFocusPolicy(Qt::NoFocus);
    Theme::style(outline,Theme::Role::Transparent);
}
void FramelessWindow::toggleMaximized() {
    if (isMaximized())
        showNormal();
    else
        showMaximized();
}
void FramelessWindow::updateShape() {
    if (isFullScreen() || isMaximized())
        clearMask();
    else {
        QPainterPath shape;
        shape.addRoundedRect(QRectF(rect()),Theme::metric("panel_radius"),Theme::metric("panel_radius"));
        setMask(QRegion(shape.toFillPolygon().toPolygon()));
    }
    const int w = width(), h = height(), e = 6, c = 12;
    const QList<QRect> bounds{{0, c, e, qMax(0, h - 2 * c)},
                              {w - e, c, e, qMax(0, h - 2 * c)},
                              {c, 0, qMax(0, w - 2 * c), e},
                              {c, h - e, qMax(0, w - 2 * c), e},
                              {0, 0, c, c},
                              {w - c, 0, c, c},
                              {0, h - c, c, c},
                              {w - c, h - c, c, c}};
    for (int i = 0; i < resizeEdges.size(); ++i) {
        resizeEdges[i]->setGeometry(bounds[i]);
        resizeEdges[i]->setVisible(!isMaximized() && !isFullScreen());
        resizeEdges[i]->raise();
    }
    outline->setGeometry(rect());
    outline->setVisible(!isFullScreen() && !isMaximized());
    outline->raise();
}
void FramelessWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    updateShape();
}
void FramelessWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange)
        updateShape();
}
void FramelessWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
#ifdef Q_OS_WIN
    const auto hwnd = reinterpret_cast<HWND>(winId());
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE),
               resizable = style | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    if (style != resizable) {
        SetWindowLongPtrW(hwnd, GWL_STYLE, resizable);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
#endif
    updateShape();
}
void FramelessWindow::paintEvent(QPaintEvent *event) { QMainWindow::paintEvent(event); }
bool FramelessWindow::nativeEvent(const QByteArray &type, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    const auto *msg = static_cast<MSG *>(message);
    if (msg->message == WM_NCCALCSIZE) {
        *result = 0;
        return true;
    }
    if (msg->message == WM_NCHITTEST && !isMaximized() && !isFullScreen()) {
        const int x = short(LOWORD(msg->lParam)), y = short(HIWORD(msg->lParam));
        RECT r{};
        if (GetWindowRect(reinterpret_cast<HWND>(winId()), &r)) {
            const auto edge = qMax(6, qRound(6 * devicePixelRatioF())),
                       corner = qMax(12, qRound(12 * devicePixelRatioF()));
            const bool left = x - r.left >= 0 && x - r.left < edge,
                       right = r.right - x >= 0 && r.right - x <= edge,
                       top = y - r.top >= 0 && y - r.top < edge,
                       bottom = r.bottom - y >= 0 && r.bottom - y <= edge, nearLeft = x < r.left + corner,
                       nearRight = x >= r.right - corner, nearTop = y < r.top + corner,
                       nearBottom = y >= r.bottom - corner;
            const auto hit = (left && nearTop) || (top && nearLeft)           ? HTTOPLEFT
                             : (right && nearTop) || (top && nearRight)       ? HTTOPRIGHT
                             : (left && nearBottom) || (bottom && nearLeft)   ? HTBOTTOMLEFT
                             : (right && nearBottom) || (bottom && nearRight) ? HTBOTTOMRIGHT
                             : left                                           ? HTLEFT
                             : right                                          ? HTRIGHT
                             : top                                            ? HTTOP
                             : bottom                                         ? HTBOTTOM
                                                                              : 0;
            if (hit) {
                *result = hit;
                return true;
            }
        }
    }
#endif
    return QMainWindow::nativeEvent(type, message, result);
}
PanelWindow::PanelWindow(const QString& title,QWidget* parent):FramelessWindow(parent) {
    setWindowTitle(title);setWindowFlags(Qt::Tool|Qt::FramelessWindowHint);setAttribute(Qt::WA_DeleteOnClose);
}
bool PanelWindow::event(QEvent* event) {
    if(event->type()==QEvent::ShortcutOverride&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape) {event->accept();return true;}
    return FramelessWindow::event(event);
}
void PanelWindow::keyPressEvent(QKeyEvent* event) {
    if(event->key()==Qt::Key_Escape) {close();event->accept();return;}
    FramelessWindow::keyPressEvent(event);
}

} // namespace Foldera
