#include "ui_language.h"
#include "inspector.h"
#include "ui_theme.h"
#include <QtCore/QDateTime>
#include <QtCore/QJsonDocument>
#include <QtCore/QStringListModel>
#include <QtGui/QDesktopServices>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QShortcut>
namespace Foldera {
namespace {
class PreviewLabel : public QLabel {
  public:
    std::function<void()> activate;

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);QPainterPath clip;clip.addRoundedRect(QRectF(rect()),7,7);painter.setClipPath(clip);painter.fillRect(rect(),QColor(Theme::color("card")));
        const auto image=pixmap();if(image.isNull()) return;const auto size=image.size().scaled(this->size(),Qt::KeepAspectRatio);const QRect target(QPoint((width()-size.width())/2,(height()-size.height())/2),size);painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.drawPixmap(target,image);
    }
    void mouseDoubleClickEvent(QMouseEvent *) override {
        if (activate)
            activate();
    }
};
void clearLayout(QLayout *layout) {
    while (auto *item = layout->takeAt(0)) {
        if (item->widget()) {item->widget()->hide();item->widget()->setObjectName({});item->widget()->deleteLater();}
        delete item;
    }
}
} // namespace
Inspector::Inspector(Catalog &value, QWidget *parent) : QFrame(parent), catalog(value), settings(value.dataDirectory + "/settings.ini",QSettings::IniFormat) {
    setObjectName("inspector");
    setMinimumWidth(290);
    setMaximumWidth(430);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(new WindowControls);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(scroll, 1);
    auto *content = new QWidget;
    scroll->setWidget(content);
    form = new QVBoxLayout(content);
    form->setContentsMargins(16, 16, 16, 16);
    form->setSpacing(12);
    content->setObjectName("inspectorContent");

    auto *picture = new PreviewLabel;
    picture->activate = [this] { emit previewRequested(); };
    preview = picture;
    preview->setAlignment(Qt::AlignCenter);
    preview->setFixedHeight(200);
    preview->setObjectName("inspectorPreview");
    form->addWidget(preview);
    form->addSpacing(8);
    name = new QLabel(Foldera::I18n::text("ui.1ec8b306f4c8"));
    name->setObjectName("inspectorName");

    name->setWordWrap(true);
    name->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addWidget(name);
    note = new QPlainTextEdit;
    note->setObjectName("inspectorNote");
    note->setPlaceholderText(Foldera::I18n::text("ui.fb80cf85fac7"));
    note->setFixedHeight(65);
    form->addWidget(note);
    editScope=new QLabel;editScope->setObjectName("muted");editScope->setWordWrap(true);form->addWidget(editScope);
    tagScope=new QLabel;tagScope->setObjectName("muted");form->addWidget(tagScope);
    noteTimer.setSingleShot(true);
    noteTimer.setInterval(700);
    connect(note, &QPlainTextEdit::textChanged, this, [this] {
        if (!building && !rows.isEmpty()) {
            pendingIds = ids();
            pendingNote = note->toPlainText();
            pending = true;
            noteTimer.start();
        }
    });
    connect(&noteTimer, &QTimer::timeout, this, [this] { flush(); });
    auto *tagsWidget = new QWidget;tagsWidget->setObjectName("inspectorTags");
    tagsLayout = new FlowLayout(tagsWidget);tagsLayout->setSpacing(6);
    form->addWidget(tagsWidget);
    addTagButton=new QToolButton(tagsWidget);addTagButton->setObjectName("inspectorAddTag");Theme::setIcon(addTagButton,"plus","text",16);addTagButton->setIconSize(QSize(16,16));addTagButton->setFixedSize(28,28);addTagButton->setProperty("requiresSelection",true);addTagButton->setAccessibleName(Foldera::I18n::text("ui.795cbff909c4"));
    Theme::style(addTagButton,Theme::Role::AddTag);
    addTagButton->setProperty("uiHoverHint",Foldera::I18n::text("ui.102d372dabc4"));addTagButton->setCursor(Qt::PointingHandCursor);
    connect(addTagButton,&QToolButton::clicked,this,[this] {tagInput->setVisible(!tagInput->isVisible());if(tagInput->isVisible()) tagInput->setFocus();});
    tagInput = new QLineEdit;
    tagInput->setObjectName("inspectorTagInput");
    tagInput->setPlaceholderText(Foldera::I18n::text("ui.0c05f998955f"));
    tagCompleter=new TagCompleter(tagInput);tagInput->setCompleter(tagCompleter);tagCompleter->popup()->setObjectName("inspectorTagSuggestions");Theme::style(tagCompleter->popup(),Theme::Role::Panel);
    connect(tagCompleter,qOverload<const QString&>(&QCompleter::activated),this,[this] {addTags();});
    // Highlighting a suggestion previews its text; only actual edits refilter the list.
    connect(tagInput,&QLineEdit::textEdited,this,[this] {updateTagSuggestions();});
    tagInput->installEventFilter(this);
    connect(tagInput, &QLineEdit::returnPressed, this, [this] { addTags(); });
    form->addWidget(tagInput);
    tagInput->hide();
    auto* cancelTag=new QShortcut(QKeySequence(Qt::Key_Escape),tagInput);cancelTag->setContext(Qt::WidgetShortcut);connect(cancelTag,&QShortcut::activated,this,[this] {if(tagCompleter->popup()->isVisible()) {tagCompleter->popup()->hide();return;}tagInput->clear();tagInput->hide();});
    form->addSpacing(12);
    auto* metadata=new QGridLayout;metadata->setContentsMargins(0,0,0,0);metadata->setHorizontalSpacing(12);metadata->setVerticalSpacing(8);metadata->setColumnMinimumWidth(0,112);metadata->setColumnStretch(1,1);
    auto caption=[&](const QString& text,int row) {auto* label=new QLabel(text);label->setObjectName("muted");label->setFixedHeight(26);metadata->addWidget(label,row,0,Qt::AlignLeft|Qt::AlignVCenter);};
    caption(Foldera::I18n::text("ui.96fff2e26c8d"),0);
    ratingControl=new RatingControl;ratingControl->setObjectName("inspectorRating");connect(ratingControl,&RatingControl::ratingChosen,this,[this](int value){emit editRequested(ids(),"rating",value);});metadata->addWidget(ratingControl,0,1);
    int line=1;
    for(const auto& pair:QList<QPair<QString,QString>>{{"size",Foldera::I18n::text("ui.b9bf6916437a")},{"dimensions",Foldera::I18n::text("ui.246df7d8db84")},{"type",Foldera::I18n::text("ui.ba40014ff496")},{"added",Foldera::I18n::text("ui.f9294e9ea241")},{"modified",Foldera::I18n::text("ui.257bbcc44c83")}}) {
        caption(pair.second,line);auto* valueLabel=new QLabel(QString::fromUtf8("—"));valueLabel->setObjectName("inspectorValue_"+pair.first);valueLabel->setFixedHeight(26);valueLabel->setMinimumWidth(0);valueLabel->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);metadata->addWidget(valueLabel,line++,1);info[pair.first]=valueLabel;
    }
    metadata->setRowMinimumHeight(line++,14);
    caption(Foldera::I18n::text("ui.4b04b892476e"),line);auto* paletteWidget=new QWidget;paletteWidget->setObjectName("inspectorPalette");paletteLayout=new QHBoxLayout(paletteWidget);paletteLayout->setContentsMargins(0,0,0,0);paletteLayout->setSpacing(5);metadata->addWidget(paletteWidget,line,1);form->addLayout(metadata);paletteFeedback=new QLabel;paletteFeedback->setObjectName("muted");form->addWidget(paletteFeedback);
    source = new QLineEdit;
    source->setPlaceholderText(Foldera::I18n::text("ui.4d1b7b08c878"));
    connect(source, &QLineEdit::textEdited, this, [this](const QString &value) {
        if (!building && !rows.isEmpty()) {
            sourceIds = ids();
            pendingSource = value.trimmed();
            sourcePending = true;
        }
    });
    connect(source, &QLineEdit::editingFinished, this, [this] { flush(); });
    auto* sourceRow=new QHBoxLayout;sourceRow->addWidget(source,1);sourceOpen=Theme::button(Foldera::I18n::text("ui.c771248e511f"));sourceOpen->setObjectName("openSourceLink");sourceRow->addWidget(sourceOpen);form->addLayout(sourceRow);connect(sourceOpen,&QPushButton::clicked,this,&Inspector::openSource);connect(source,&QLineEdit::textChanged,this,[this]{const QUrl url(source->text().trimmed());sourceOpen->setEnabled(url.isValid()&&!url.host().isEmpty()&&(url.scheme()=="http"||url.scheme()=="https"));});
    source->setObjectName("inspectorSource");
    source->show();
    path = new QLabel;
    path->setWordWrap(true);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addWidget(path);
    path->setObjectName("inspectorPath");
    path->setVisible(settings.value("inspector_locations_visible",false).toBool());
    form->addStretch();
    for (auto *label : {name, path, preview})
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    setRows({});
}
bool Inspector::eventFilter(QObject* watched,QEvent* event) {
    if(watched==tagInput) {
        if(event->type()==QEvent::FocusIn) QTimer::singleShot(0,this,[this] {updateTagSuggestions(true);});
        else if(event->type()==QEvent::MouseButtonRelease) QTimer::singleShot(0,this,[this] {updateTagSuggestions();});
        else if(event->type()==QEvent::KeyRelease) {
            const auto key=static_cast<QKeyEvent*>(event)->key();
            if(key==Qt::Key_Left||key==Qt::Key_Right||key==Qt::Key_Home||key==Qt::Key_End) updateTagSuggestions();
        }
        else if(event->type()==QEvent::Hide) tagCompleter->popup()->hide();
    }
    return QFrame::eventFilter(watched,event);
}
void Inspector::updateTagSuggestions(bool reload) {
    if(!tagInput->isVisible()||!tagInput->hasFocus()||rows.isEmpty()) return;
    if(reload) {
        availableTagNames.clear();const auto root=rows.first().value("root_id").toInteger();
        try {if(root) for(const auto& tag:catalog.tags(root)) availableTagNames.append(tag.value("name").toString());}
        catch(const std::exception&) {tagCompleter->popup()->hide();return;}
    }
    QSet<QString> excluded;for(const auto& name:displayedTags) excluded.insert(name.toCaseFolded());
    const auto token=tagToken(tagInput);auto other=tagInput->text().left(token.first)+","+tagInput->text().mid(token.second);other.replace(QChar(0xff0c),',');
    for(const auto& name:other.split(',')) if(!name.trimmed().isEmpty()) excluded.insert(name.trimmed().toCaseFolded());
    QStringList choices;for(const auto& name:availableTagNames) if(!excluded.contains(name.toCaseFolded())) choices.append(name);
    auto* model=static_cast<QStringListModel*>(tagCompleter->model());if(model->stringList()!=choices) model->setStringList(choices);
    tagCompleter->setCompletionPrefix(tagInput->text());
    if(!tagCompleter->completionCount()) {tagCompleter->popup()->hide();return;}
    tagCompleter->complete(tagInput->rect());
}
QJsonArray Inspector::ids() const {
    QJsonArray result;
    for (const auto &row : rows)
        result.append(row.value("id"));
    return result;
}
void Inspector::flush() {
    noteTimer.stop();
    const bool saveNote = pending, saveSource = sourcePending;
    const auto selected = pendingIds, selectedSource = sourceIds;
    const auto value = pendingNote, sourceValue = pendingSource;
    pending = false;
    pendingIds = {};
    sourcePending = false;
    sourceIds = {};
    if (saveNote)
        emit editRequested(selected, "note", value);
    if (saveSource)
        emit editRequested(selectedSource, "source", sourceValue);
}
void Inspector::addTags() {
    QJsonArray names;
    auto text = tagInput->text();
    text.replace(QStringLiteral("，"), ",");
    for (const auto &item : text.split(','))
        if (!item.trimmed().isEmpty())
            names.append(item.trimmed());
    if (names.isEmpty() || rows.isEmpty())
        return;
    tagInput->clear();
    tagInput->hide();
    requestTags("add",names);
}
void Inspector::requestTags(const QString& mode,const QJsonArray& names) {
    if(rows.isEmpty()||names.isEmpty()) return;
    const auto token=++nextTagEdit;const auto selected=ids();
    tagEdits.insert(token,{selected,names,mode});renderTags();
    emit tagEditRequested(token,selected,mode,names);
}
void Inspector::finishTagEdit(quint64 token) {
    if(!tagEdits.remove(token)) return;
    Rows current;for(const auto& id:ids()) {const auto row=catalog.asset(id.toInteger());if(!row.isEmpty()) current.append(row);}
    setRows(current);
}
void Inspector::renderTags() {
    QSet<QString> common;bool first=true;
    for(const auto& row:rows) {
        QSet<QString> current;for(const auto& tag:row.value("tags").toArray()) current.insert(tag.toString());
        for(const auto& edit:tagEdits) if(edit.ids.contains(row.value("id"))) {
            for(const auto& tag:edit.names) {
                const auto name=tag.toString();
                if(edit.mode=="remove") {for(auto it=current.begin();it!=current.end();) {if(it->compare(name,Qt::CaseInsensitive)==0) it=current.erase(it);else ++it;}}
                else {bool found=false;for(const auto& existing:current) if(existing.compare(name,Qt::CaseInsensitive)==0) found=true;if(!found) current.insert(name);}
            }
        }
        if(first) {common=current;first=false;}else common.intersect(current);
    }
    auto names=common.values();std::sort(names.begin(),names.end());
    if(names==displayedTags&&addTagButton->isHidden()==rows.isEmpty()) return;
    for(auto it=tagChips.begin();it!=tagChips.end();) {
        if(common.contains(it.key())) {++it;continue;}
        auto* chip=it.value();if(chip->isAncestorOf(QApplication::focusWidget())) addTagButton->setFocus();
        tagsLayout->removeWidget(chip);chip->hide();chip->setObjectName({});chip->deleteLater();it=tagChips.erase(it);
    }
    while(auto* item=tagsLayout->takeAt(0)) delete item;
    for(const auto& tag:names) {
        auto* chip=tagChips.value(tag);
        if(!chip) {
            chip=new QFrame;chip->setObjectName("inspectorTagChip");chip->setFixedHeight(30);Theme::style(chip,Theme::Role::TagChip);
            auto* layout=new QHBoxLayout(chip);layout->setContentsMargins(8,0,2,0);layout->setSpacing(3);
            auto* label=new QLabel;label->setTextFormat(Qt::PlainText);label->setText(label->fontMetrics().elidedText(tag,Qt::ElideRight,150));label->setAccessibleName(tag);label->setProperty("uiHoverHint",tag);layout->addWidget(label);
            auto* remove=new QToolButton;remove->setObjectName("inspectorRemoveTag");remove->setProperty("tag",tag);remove->setAccessibleName(Foldera::I18n::text("ui.9d878eb34f37")+tag);remove->setProperty("uiHoverHint",remove->accessibleName());Theme::setIcon(remove,"close","text",14);remove->setIconSize({14,14});remove->setFixedSize(26,26);remove->setCursor(Qt::PointingHandCursor);remove->setFocusPolicy(Qt::StrongFocus);Theme::style(remove,Theme::Role::TagRemove);
            connect(remove,&QToolButton::clicked,this,[this,tag] {requestTags("remove",QJsonArray{tag});});layout->addWidget(remove);tagChips.insert(tag,chip);
        }
        tagsLayout->addWidget(chip);chip->show();
    }
    tagsLayout->addWidget(addTagButton);addTagButton->setVisible(!rows.isEmpty());
    displayedTags=names;tagsLayout->invalidate();
}
void Inspector::openSource() {
    const auto value = source->text().trimmed();
    if (value.isEmpty())
        return;
    const QUrl url(value);
    if (url.isValid()&&!url.host().isEmpty()&&(url.scheme() == "http" || url.scheme() == "https"))
        QDesktopServices::openUrl(url);
}
void Inspector::setRows(const Rows &values) {
    QJsonArray nextIds;
    for (const auto &row : values)
        nextIds.append(row.value("id"));
    const bool same = ids() == nextIds;
    if (pending && !same) {
        const auto previous = pendingIds;
        const auto text = pendingNote;
        pending = false;
        noteTimer.stop();
        QTimer::singleShot(0, this, [this, previous, text] { emit editRequested(previous, "note", text); });
    }
    if (sourcePending && !same) {
        const auto previous = sourceIds;
        const auto text = pendingSource;
        sourcePending = false;
        sourceIds = {};
        QTimer::singleShot(0, this, [this, previous, text] { emit editRequested(previous, "source", text); });
    }
    if(same&&rows==values&&!rows.isEmpty()) {renderTags();return;}
    rows = values;
    for (auto *button : findChildren<QAbstractButton *>())
        if (button->property("requiresSelection").toBool())
            button->setEnabled(!rows.isEmpty());
    building = true;
    note->setEnabled(!rows.isEmpty());
    source->setEnabled(!rows.isEmpty());
    tagInput->setEnabled(!rows.isEmpty());
    ratingControl->setEnabled(!rows.isEmpty());
    tagScope->setText(rows.size()>1?Foldera::I18n::text("ui.57d855f5b5dc"):Foldera::I18n::text("ui.1d0fd5f9336d"));
    editScope->setText(rows.size()>1?Foldera::I18n::text("ui.781b5f450300").arg(rows.size()):QString());paletteFeedback->clear();
    if(!same) {tagInput->clear();tagInput->hide();}
    renderTags();
    if (rows.isEmpty()) {
        clearLayout(paletteLayout);paletteKey.clear();previewKey.clear();
        preview->setPixmap(Theme::icon("image", {}, 54).pixmap(54, 54));
        name->setText(Foldera::I18n::text("ui.1ec8b306f4c8"));
        path->clear();
        note->clear();note->setPlaceholderText(Foldera::I18n::text("ui.39740fdcbf44"));
        source->clear();source->setPlaceholderText(Foldera::I18n::text("ui.4d1b7b08c878"));
        for (auto *label : info)
            label->setText(QString::fromUtf8("—"));
        ratingControl->setRating(0);sourceOpen->setEnabled(false);
        building = false;
        return;
    }
    const auto row = rows.first();
    const bool multi = rows.size() > 1;
    const auto nextPreview=QString::number(row.value("id").toInteger())+'/'+row.value("thumb").toString()+'/'+QString::number(rows.size())+'/'+row.value("kind").toString();
    if(previewKey!=nextPreview) {
    previewKey=nextPreview;
    const QPixmap pix(row.value("thumb").toString().isEmpty()
                          ? QString()
                          : QDir(catalog.dataDirectory).filePath("thumbs/" + row.value("thumb").toString()));
    if (!pix.isNull() && !multi)
        preview->setPixmap(
            pix);
    else
        preview->setPixmap(
            Theme::icon(
                multi ? "duplicate"
                      : "image",
                {}, 54)
                .pixmap(54, 54));
    }
    name->setText(multi ? I18n::plural("selection.assets",rows.size())
                        : QFileInfo(row.value("name").toString()).completeBaseName());
    int rating = row.value("rating").toInt();
    for (const auto &r : rows)
        if (r.value("rating").toInt() != rating)
            rating = -1;
    ratingControl->setRating(rating);
    auto commonText = [&](const QString &key) {
        const auto value = row.value(key).toString();
        for (const auto &r : rows)
            if (r.value(key).toString() != value)
                return QString();
        return value;
    };
    bool noteMixed=false,sourceMixed=false;for(const auto& r:rows) {noteMixed|=r.value("note")!=row.value("note");sourceMixed|=r.value("source")!=row.value("source");}
    note->setPlaceholderText(noteMixed?Foldera::I18n::text("ui.d013d4380d9a"):Foldera::I18n::text("ui.39740fdcbf44"));source->setPlaceholderText(sourceMixed?Foldera::I18n::text("ui.bedc164063a3"):Foldera::I18n::text("ui.4d1b7b08c878"));
    if (!same || (!note->hasFocus() && !pending))
        note->setPlainText(commonText("note"));
    if (!same || (!source->hasFocus() && !sourcePending))
        source->setText(commonText("source"));
    info["type"]->setText(commonText("ext").isEmpty()?Foldera::I18n::text("ui.f2632a784b0d"):commonText("ext").toUpper());
    info["dimensions"]->setText(
        !row.value("width").toInt()
            ? QString::fromUtf8("—")
            : QString("%1 × %2").arg(row.value("width").toInt()).arg(row.value("height").toInt()));
    for(const auto& r:rows) if(r.value("width")!=row.value("width")||r.value("height")!=row.value("height")) info["dimensions"]->setText(Foldera::I18n::text("ui.f2632a784b0d"));
    qint64 total = 0;
    for (const auto &r : rows)
        total += r.value("size").toInteger();
    info["size"]->setText(Theme::humanSize(total));
    bool sameAdded=true,sameModified=true;for(const auto& r:rows){sameAdded &= r.value("added")==row.value("added");sameModified &= r.value("mtime_ns")==row.value("mtime_ns");}
    info["modified"]->setText(
        !sameModified ? Foldera::I18n::text("ui.f2632a784b0d")
              : QDateTime::fromMSecsSinceEpoch(row.value("mtime_ns").toInteger() / 1000000)
                    .toString("yyyy/MM/dd HH:mm"));
    info["added"]->setText(!sameAdded
                               ? Foldera::I18n::text("ui.f2632a784b0d")
                               : QDateTime::fromMSecsSinceEpoch(qint64(row.value("added").toDouble() * 1000))
                                     .toString("yyyy/MM/dd HH:mm"));
    path->setText(multi ? I18n::plural("selection.assets",rows.size()) : catalog.pathFor(row));
    const auto nextPalette=multi?QStringLiteral("multi"):QString::fromUtf8(QJsonDocument(row.value("palette").toArray()).toJson(QJsonDocument::Compact));
    if(paletteKey!=nextPalette) {
    paletteKey=nextPalette;clearLayout(paletteLayout);
    if (!multi)
        for (const auto &color : row.value("palette").toArray()) {
            const auto colorText=color.toString();
            auto *button = Theme::button();
            button->setFixedSize(22, 22);
            Theme::swatch(button,QColor(colorText));
            button->setAccessibleName(colorText + Foldera::I18n::text("ui.7a41fe9b4345"));
            connect(button, &QPushButton::clicked, this,
                    [this,colorText] { QApplication::clipboard()->setText(colorText);paletteFeedback->setText(Foldera::I18n::text("ui.b4fd6c828494")+colorText);QTimer::singleShot(2200,paletteFeedback,&QLabel::clear); });
            paletteLayout->addWidget(button);
        }
    paletteLayout->addStretch();
    }
    building = false;
}
} // namespace Foldera
