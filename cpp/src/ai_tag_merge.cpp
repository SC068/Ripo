#include "ui_language.h"
#include "main_window.h"
#include "ai_tags.h"
#include "ui_theme.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QtCore/QJsonDocument>
#include <QtGui/QScreen>

namespace Foldera {
namespace {
QLabel* text(const QString& value,Theme::Role role=Theme::Role::Body) {
    auto* label=new QLabel(value);label->setTextFormat(Qt::PlainText);label->setWordWrap(true);Theme::style(label,role);return label;
}
struct MergeState {
    bool running=false;
    std::shared_ptr<std::atomic_bool> stopped=std::make_shared<std::atomic_bool>(false);
    std::shared_ptr<std::atomic_bool> authorized=std::make_shared<std::atomic_bool>(true);
};
}
void MainWindow::mergeTagsWithAi(const QJsonArray& tagIds) {
    if(tagMergeWindow) {tagMergeWindow->showNormal();tagMergeWindow->raise();tagMergeWindow->activateWindow();return;}
    const auto root=session.activeLibrary();if(!root||tagIds.size()<2||tagMergePending) return;
    const auto config=aiTagSettings(settings);
    if(config.apiKey.trimmed().isEmpty()||config.model.trimmed().isEmpty()) {showSettingsPage(3);notice->display(Foldera::I18n::text("ui.465369d85544"));return;}
    const auto selected=session.catalog.query("SELECT id,name FROM tags WHERE id IN (SELECT value FROM json_each(?)) ORDER BY name COLLATE NOCASE",{QString::fromUtf8(QJsonDocument(tagIds).toJson(QJsonDocument::Compact))});
    if(selected.size()!=tagIds.size()) {notice->display(Foldera::I18n::text("ui.8bf3dce263db"));return;}
    auto* window=new PanelWindow(Foldera::I18n::text("ui.8d157e00ebe9"),this);tagMergeWindow=window;window->setObjectName("aiTagMergeWindow");
    auto state=std::make_shared<MergeState>();
    connect(window,&QObject::destroyed,this,[state] {state->stopped->store(true);state->authorized->store(false);});
    connect(&session,&LibrarySession::libraryChanged,window,[window,state,root](qint64 current) {if(current!=root) {state->stopped->store(true);state->authorized->store(false);window->close();}});
    auto* body=new QWidget;window->setCentralWidget(body);auto* host=new QVBoxLayout(body);host->setContentsMargins(0,0,0,0);host->setSpacing(0);host->addWidget(new WindowHeader(Foldera::I18n::text("ui.8d157e00ebe9"),window));
    auto* layout=new QVBoxLayout;layout->setContentsMargins(24,8,24,24);layout->setSpacing(16);host->addLayout(layout,1);
    layout->addWidget(text(Foldera::I18n::text("ui.30b9f404065d").arg(selected.size()),Theme::Role::SectionTitle));
    QStringList names;for(const auto& tag:selected) names.append(tag.value("name").toString());
    auto* source=new QPlainTextEdit(names.join(Foldera::I18n::text("ui.c4a40ea8fe35")));source->setReadOnly(true);source->setAccessibleName(Foldera::I18n::text("ui.c2700285730b"));source->setMaximumHeight(110);layout->addWidget(source);
    auto* row=new QHBoxLayout;row->addWidget(text(Foldera::I18n::text("ui.419c855c9eeb")));auto* desired=new QSpinBox;desired->setObjectName("aiTagMergeDesired");desired->setRange(1,int(selected.size()));desired->setValue(qMax(1,int(selected.size())/2));desired->setButtonSymbols(QAbstractSpinBox::NoButtons);desired->setMinimumWidth(85);row->addWidget(desired);row->addWidget(text(Foldera::I18n::text("ui.a3a12345f83a")));row->addStretch();layout->addLayout(row);
    layout->addWidget(text(Foldera::I18n::text("ui.99e86829bbb2"),Theme::Role::BodyMuted));
    layout->addWidget(text(Foldera::I18n::text("ui.1f9769a5e567"),Theme::Role::CaptionMuted));layout->addStretch();
    auto* status=text({},Theme::Role::BodyMuted);status->setObjectName("aiTagMergeStatus");layout->addWidget(status);
    auto* details=Theme::button(Foldera::I18n::text("ui.a748cc074f78"));details->hide();layout->addWidget(details,0,Qt::AlignLeft);connect(details,&QPushButton::clicked,window,[this,status]{info(Foldera::I18n::text("ui.cc118b996f6c"),status->accessibleDescription());});
    auto* footer=new QHBoxLayout;footer->addStretch();auto* cancel=Theme::button(Foldera::I18n::text("ui.2cd0f3be8738"));cancel->setObjectName("cancelAiTagMerge");auto* generate=Theme::button(Foldera::I18n::text("ui.fa3b4e00c258"),nullptr,Theme::Role::Primary);generate->setObjectName("generateAiTagMerge");footer->addWidget(cancel);footer->addWidget(generate);layout->addLayout(footer);connect(cancel,&QPushButton::clicked,window,&QWidget::close);
    connect(generate,&QPushButton::clicked,window,[this,window,state,root,tagIds,desired,generate,status,cancel,details] {
        if(state->running) {state->stopped->store(true);generate->setEnabled(false);status->setText(Foldera::I18n::text("ui.f4c0ddcefc78"));return;}
        details->hide();cancel->setText(Foldera::I18n::text("ui.2cd0f3be8738"));state->running=true;state->stopped=std::make_shared<std::atomic_bool>(false);const auto stopped=state->stopped;
        const auto config=aiTagSettings(settings);const auto directory=session.catalog.dataDirectory;const int count=desired->value();desired->setEnabled(false);generate->setText(Foldera::I18n::text("ui.9ad0aac32ea3"));Theme::style(status,Theme::Role::BodyMuted);status->setText(Foldera::I18n::text("ui.bad31bd710e0"));
        auto* watcher=new QFutureWatcher<QJsonObject>(window);
        connect(watcher,&QFutureWatcher<QJsonObject>::finished,window,[this,window,state,root,desired,generate,status,watcher,stopped,cancel,details] {
            const auto result=watcher->result();watcher->deleteLater();state->running=false;desired->setEnabled(true);generate->setText(Foldera::I18n::text("ui.6641047eb381"));generate->setEnabled(true);
            if(stopped->load()||!state->authorized->load()) {status->setText(Foldera::I18n::text("ui.8b7ad1e2968a"));return;}
            if(result.contains("error")) {Theme::style(status,Theme::Role::Error);status->setText(Foldera::I18n::text("ui.4d191d08f963"));status->setAccessibleDescription(result.value("error").toString());details->show();return;}
            const auto references=result.value("references").toObject();const auto tags=references.value("tags").toArray(),groups=result.value("groups").toArray();
            QHash<qint64,QString> names;for(const auto& value:tags) {const auto tag=value.toObject();names.insert(tag.value("id").toInteger(),tag.value("name").toString());}
            int merged=0;for(const auto& value:groups) if(value.toObject().value("source_ids").toArray().size()>1) ++merged;
            if(!merged){status->setText(Foldera::I18n::text("ui.81e863932d59"));cancel->setText(Foldera::I18n::text("ui.c0b3fbff51cc"));return;}
            auto* preview=new ConfirmationDialog(Foldera::I18n::text("ui.bd6b72de0855"),Foldera::I18n::text("ui.cb63a146e56d").arg(tags.size()).arg(groups.size()).arg(merged).arg(groups.size()-merged),window);
            preview->setObjectName("aiTagMergePreview");preview->messageLabel()->setTextFormat(Qt::PlainText);preview->setFixedWidth(qMin(840,window->screen()->availableGeometry().width()-32));preview->confirmButton()->setObjectName("confirmAiTagMerge");preview->confirmButton()->setText(Foldera::I18n::text("ui.058135707c89"));preview->confirmButton()->setEnabled(merged>0);preview->cancelButton()->setText(Foldera::I18n::text("ui.2cd0f3be8738"));
            auto* content=new QWidget;auto* review=new QVBoxLayout(content);review->setContentsMargins(24,0,24,0);review->setSpacing(12);
            auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);scroll->setFrameShape(QFrame::NoFrame);auto* cards=new QWidget;auto* items=new QVBoxLayout(cards);items->setContentsMargins(0,0,8,0);items->setSpacing(12);
            QList<QPair<int,QLineEdit*>> edits;QMap<int,QCheckBox*> included;QStringList retained;
            for(int i=0;i<groups.size();++i) {
                const auto group=groups[i].toObject();const auto sources=group.value("source_ids").toArray();if(sources.size()==1) {retained.append(group.value("name").toString());continue;}
                auto* card=new QFrame;Theme::style(card,Theme::Role::Card);auto* box=new QVBoxLayout(card);box->setContentsMargins(16,14,16,14);box->setSpacing(10);auto* use=new QCheckBox(Foldera::I18n::text("ui.d484e3b3acd9"));use->setObjectName("includeAiTagMergeGroup");use->setChecked(true);included[i]=use;box->addWidget(use);auto* mapping=new QHBoxLayout;mapping->setSpacing(16);
                auto* originals=new QVBoxLayout;originals->setSpacing(6);originals->addWidget(text(Foldera::I18n::text("ui.1bcb886711f1"),Theme::Role::CaptionMuted));
                for(const auto& id:sources) {auto* label=text(names.value(id.toInteger()),Theme::Role::TagChip);originals->addWidget(label);}mapping->addLayout(originals,2);
                auto* arrow=text(QStringLiteral("→"),Theme::Role::SectionTitle);arrow->setAlignment(Qt::AlignCenter);mapping->addWidget(arrow);
                auto* destination=new QVBoxLayout;destination->addWidget(text(Foldera::I18n::text("ui.844fdf103310"),Theme::Role::CaptionMuted));auto* name=new QLineEdit(group.value("name").toString());name->setObjectName("aiTagMergeTarget");name->setMaxLength(80);name->setAccessibleName(Foldera::I18n::text("ui.c9b761c546f7"));destination->addWidget(name);destination->addStretch();mapping->addLayout(destination,2);box->addLayout(mapping);auto* why=Theme::button(Foldera::I18n::text("ui.d9e462a6ae68"));auto* reason=text(group.value("reason").toString(),Theme::Role::BodyMuted);reason->hide();box->addWidget(why,0,Qt::AlignLeft);box->addWidget(reason);connect(why,&QPushButton::clicked,preview,[reason,why]{reason->setVisible(reason->isHidden());why->setText(reason->isHidden()?Foldera::I18n::text("ui.d9e462a6ae68"):Foldera::I18n::text("ui.090a85f64a8f"));});auto* existing=text({},Theme::Role::CaptionMuted);box->addWidget(existing);auto updateTarget=[this,root,name,existing,sources]{const auto targets=session.catalog.query("SELECT id FROM tags WHERE name=? COLLATE NOCASE",{name->text().trimmed()});existing->setText(!targets.isEmpty()&&!sources.contains(targets.first().value("id"))?Foldera::I18n::text("ui.2ed36e539edd")+name->text().trimmed():QString());};connect(name,&QLineEdit::textChanged,preview,updateTarget);updateTarget();connect(use,&QCheckBox::toggled,name,&QWidget::setEnabled);items->addWidget(card);edits.append({i,name});
            }
            if(!retained.isEmpty()) {auto* card=new QFrame;Theme::style(card,Theme::Role::SoftCard);auto* box=new QVBoxLayout(card);box->setContentsMargins(16,14,16,14);box->addWidget(text(Foldera::I18n::text("ui.4874b55acdb5").arg(retained.size()),Theme::Role::Strong));box->addWidget(text(retained.join(Foldera::I18n::text("ui.c4a40ea8fe35")),Theme::Role::BodyMuted));items->addWidget(card);}
            items->addStretch();scroll->setWidget(cards);review->addWidget(scroll,1);
            review->addWidget(text(Foldera::I18n::text("ui.fe52669dcf95").arg(references.value("assets").toInt()).arg(references.value("removed").toInt()),Theme::Role::CaptionMuted));
            auto* problem=text({},Theme::Role::Error);problem->setObjectName("aiTagMergePlanError");review->addWidget(problem);preview->setContentWidget(content);
            auto approved=std::make_shared<QJsonArray>(groups);
            auto validate=[preview,approved,groups,tags,edits,problem,included,names] {
                QJsonArray changed;int merged=0;for(int i=0;i<groups.size();++i){auto group=groups[i].toObject();if(included.contains(i)&&!included[i]->isChecked()){for(const auto& id:group.value("source_ids").toArray())changed.append(QJsonObject{{"source_ids",QJsonArray{id}},{"name",names.value(id.toInteger())}});}else{for(const auto& edit:edits)if(edit.first==i)group["name"]=edit.second->text().trimmed();if(group.value("source_ids").toArray().size()>1)++merged;changed.append(group);}}
                try {*approved=validateTagMergeGroups(tags,changed);problem->clear();preview->messageLabel()->setText(Foldera::I18n::text("ui.806d8e7ec6b7").arg(tags.size()).arg(changed.size()).arg(merged));preview->confirmButton()->setEnabled(merged>0);}catch(const std::exception& error) {*approved=QJsonArray();problem->setText(QString::fromUtf8(error.what()));preview->confirmButton()->setEnabled(false);}
            };
            for(const auto& edit:edits) connect(edit.second,&QLineEdit::textChanged,preview,validate);for(auto* use:included)connect(use,&QCheckBox::toggled,preview,validate);
            connect(preview,&QDialog::accepted,this,[this,window,state,root,references,approved,generate,status,desired,details] {
                if(root!=session.activeLibrary()||!state->authorized->load()||approved->isEmpty()||tagMergePending) return;
                tagMergePending=true;generate->setEnabled(false);desired->setEnabled(false);status->setText(Foldera::I18n::text("ui.4b610d5ee3b8"));QPointer<PanelWindow> safe(window);const auto groups=*approved;const auto authorized=state->authorized;
                session.tagOperation(root,[root,groups,references,authorized](Catalog& worker,const FileTask&) {if(!authorized->load()) return QJsonObject();return worker.mergeLibraryTags(root,groups,references.value("fingerprint").toString());},Foldera::I18n::text("ui.8d157e00ebe9"),[this,root,safe,generate,status,desired,details](const QJsonObject& outcome) {
                    tagMergePending=false;
                    if(safe) {generate->setEnabled(true);desired->setEnabled(true);}
                    if(root!=session.activeLibrary()) return;
                    if(outcome.contains("referencesChanged")) {if(safe) {Theme::style(status,Theme::Role::Warning);status->setText(Foldera::I18n::text("ui.3f5f3819acea"));}return;}
                    if(outcome.contains("error")) {if(safe) {Theme::style(status,Theme::Role::Error);status->setText(Foldera::I18n::text("ui.6f65d14fd7dd"));status->setAccessibleDescription(outcome.value("error").toString());details->show();}return;}
                    const auto mapping=outcome.value("mapping").toArray();if(mapping.isEmpty()) return;
                    auto filtered=filters.value("tags").toArray();
                    for(const auto& value:mapping) {const auto map=value.toObject();const auto source=map.value("source").toObject(),target=map.value("target").toObject();for(int i=0;i<filtered.size();++i) if(filtered[i].toString().compare(source.value("name").toString(),Qt::CaseInsensitive)==0) filtered[i]=target.value("name");if(navKey.value("type")=="tag"&&navKey.value("id")==source.value("id")) {navKey={{"type","tag"},{"id",target.value("id")}};scopeTitle=target.value("name").toString();}}
                    QJsonArray unique;for(const auto& name:filtered) if(!unique.contains(name)) unique.append(name);filters["tags"]=unique;
                    notice->display(Foldera::I18n::text("ui.d8aea282892e"));if(safe) safe->close();
                });
            });
            status->setText(merged?Foldera::I18n::text("ui.611154c2e224"):Foldera::I18n::text("ui.81e863932d59"));
            preview->resize(preview->width(),qMin(650,window->screen()->availableGeometry().height()-48));preview->move(window->frameGeometry().center()-QPoint(preview->width()/2,preview->height()/2));preview->open();preview->cancelButton()->setFocus();
        });
        watcher->setFuture(QtConcurrent::run([directory,root,tagIds,count,config,stopped] {
            try {FileTask task;task.cancelled=[stopped]{return stopped->load();};task.check();Catalog worker(directory);const auto references=worker.tagReferences(root,tagIds);const auto tags=references.value("tags").toArray();if(tags.size()!=tagIds.size()) throw Error(Foldera::I18n::text("ui.8bf3dce263db"));return QJsonObject{{"references",references},{"groups",generateAiTagMerge(config,tags,count,task)}};}catch(const std::exception& error) {return QJsonObject{{"error",QString::fromUtf8(error.what())}};}
        }));
    });
    window->resize(660,490);window->move(frameGeometry().center()-QPoint(window->width()/2,window->height()/2));window->show();window->raise();window->activateWindow();desired->setFocus();desired->selectAll();
}
}
