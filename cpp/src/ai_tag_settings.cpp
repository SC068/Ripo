#include "ui_language.h"
#include "main_window.h"
#include "ai_tags.h"
#include "ui_theme.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QtCore/QFutureWatcher>
#include <QtWidgets/QCompleter>
#include <QtWidgets/QSpinBox>
#include <memory>
#include <QtCore/QSaveFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QUuid>
namespace Foldera {
void MainWindow::resumePendingAiTags() {
    const auto files=QDir(session.catalog.dataDirectory).entryInfoList({"ai-tags-pending-*.json"},QDir::Files,QDir::Time);
    for(const auto& file:files){QFile input(file.absoluteFilePath());if(!input.open(QIODevice::ReadOnly))continue;const auto record=QJsonDocument::fromJson(input.readAll()).object();const auto root=record.value("root_id").toInteger();const auto items=record.value("items").toArray();if(!root||items.isEmpty())continue;notice->display(Foldera::I18n::text("ui.d5e7efeb76ab").arg(items.size()),true,Foldera::I18n::text("ui.b8784c8dd563"),[this,root,items,path=file.absoluteFilePath()]{retryAiTagResults(root,items,path);});break;}
}
void MainWindow::retryAiTagResults(qint64 root,const QJsonArray& items,const QString& pending) {
    try {const auto count=session.applyGeneratedTags(root,items);QFile::remove(pending);notice->display(Foldera::I18n::text("ui.33cd4dcb82d1").arg(count).arg(items.size()-count));}
    catch(const std::exception& e) {reportError(QString::fromUtf8(e.what()),Foldera::I18n::text("ui.fc831d4d6905"));notice->display(Foldera::I18n::text("ui.aa6d2493789c"),true,Foldera::I18n::text("ui.b8784c8dd563"),[this,root,items,pending]{retryAiTagResults(root,items,pending);});}
}
void MainWindow::tagSelectedImages() {
    if(session.busy()) {notice->display(Foldera::I18n::text("ui.33039905f83a"));return;}
    QJsonArray ids;const auto root=session.activeLibrary();
    for(const auto& id:selectedIds()) {const auto row=session.catalog.asset(id.toInteger());if(row.value("root_id").toInteger()==root&&row.value("kind")=="image"&&!row.value("hidden").toInt()) ids.append(id);}
    if(ids.isEmpty()) {notice->display(Foldera::I18n::text("ui.6a92985b6d11"));return;}
    const int preSkipped=selectedIds().size()-ids.size();
    const auto config=aiTagSettings(settings);
    if(config.apiKey.isEmpty()||config.model.trimmed().isEmpty()) {showSettingsPage(3);notice->display(Foldera::I18n::text("ui.465369d85544"));return;}
    const auto approved=session.catalog.snapshot(ids);
    session.enqueue([root,ids,config,approved](Catalog& catalog,const FileTask& task) {for(const auto& value:approved){const auto row=value.toObject(),current=catalog.asset(row.value("id").toInteger());if(current.value("root_id").toInteger()!=root||current.value("instance_id")!=row.value("instance_id"))throw Error(Foldera::I18n::text("ui.9834d1be4ea4"));}return generateAiTags(catalog,root,ids,config,task);},[this,root,preSkipped](const QJsonObject& result) {
        const auto items=result.value("items").toArray();int count=0;
        try {count=session.applyGeneratedTags(root,items);}catch(const std::exception& e){
            const auto pending=QDir(session.catalog.dataDirectory).filePath("ai-tags-pending-"+QUuid::createUuid().toString(QUuid::Id128)+".json");QSaveFile output(pending);const auto bytes=QJsonDocument(QJsonObject{{"root_id",root},{"items",items}}).toJson();const bool saved=output.open(QIODevice::WriteOnly)&&output.write(bytes)==bytes.size()&&output.commit();
            reportError(QString::fromUtf8(e.what()),saved?Foldera::I18n::text("ui.4e699f2565d6")+pending:Foldera::I18n::text("ui.6908a7950148"));notice->display(Foldera::I18n::text("ui.aa6d2493789c"),true,Foldera::I18n::text("ui.b8784c8dd563"),[this,root,items,pending]{retryAiTagResults(root,items,pending);});return;
        }const int failed=result.value("failed").toInt(),unprocessed=result.value("unprocessed").toInt();const int skipped=preSkipped+int(items.size())-count;
        const auto message=(result.value("cancelled").toBool()?Foldera::I18n::text("ui.a3012731b35b"):count?Foldera::I18n::text("ui.6e1519c69afd"):Foldera::I18n::text("ui.07371544285f")).arg(count)+Foldera::I18n::text("ui.1221af8bb324").arg(failed).arg(skipped).arg(unprocessed);
        const auto problem=result.value("error").toString();if(problem.isEmpty())notice->display(message,count==0||failed>0);else reportError(problem,message+Foldera::I18n::text("ui.bc14c6777f7a"));
    },Foldera::I18n::text("ui.dd657e9eb3cc"),root,false,true);
}
QWidget* MainWindow::createAiTagSettingsPage(QWidget*) {
    const auto saved=aiTagSettings(settings);
    auto* page=new QWidget;page->setObjectName("aiTagConfiguration");auto* outer=new QVBoxLayout(page);outer->setContentsMargins(24,16,24,16);outer->setSpacing(16);
    auto text=[](const QString& copy,Theme::Role role) {auto* label=new QLabel(copy);label->setTextFormat(Qt::PlainText);label->setWordWrap(true);Theme::style(label,role);return label;};
    outer->addWidget(text(Foldera::I18n::text("ui.dd657e9eb3cc"),Theme::Role::SectionTitle));
    outer->addWidget(text(Foldera::I18n::text("ui.257b16f90ecf"),Theme::Role::BodyMuted));
    auto* scroll=new QScrollArea;scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);auto* content=new QWidget;auto* layout=new QVBoxLayout(content);layout->setContentsMargins(0,0,8,0);layout->setSpacing(16);
    auto* card=new QFrame;Theme::style(card,Theme::Role::Panel);auto* fields=new QVBoxLayout(card);fields->setContentsMargins(18,18,18,18);fields->setSpacing(10);
    fields->addWidget(text(Foldera::I18n::text("ui.cc1781cdb69b"),Theme::Role::Strong));auto* base=new QLineEdit(saved.baseUrl);base->setObjectName("aiTagBaseUrl");base->setPlaceholderText("https://api.openai.com/v1");fields->addWidget(base);

    auto* keyRow=new QHBoxLayout;keyRow->addWidget(text(Foldera::I18n::text("ui.80165b8d3994"),Theme::Role::Strong),1);auto* reveal=new QCheckBox(Foldera::I18n::text("ui.4e1449e7d5e5"));keyRow->addWidget(reveal);fields->addLayout(keyRow);
    auto* key=new QLineEdit(saved.apiKey);key->setObjectName("aiTagApiKey");key->setEchoMode(QLineEdit::Password);key->setPlaceholderText(Foldera::I18n::text("ui.ac33827a85ef"));fields->addWidget(key);connect(reveal,&QCheckBox::toggled,key,[key](bool shown){key->setEchoMode(shown?QLineEdit::Normal:QLineEdit::Password);});
    fields->addWidget(text(Foldera::I18n::text("ui.c98e118e0a43"),Theme::Role::Strong));auto* modelRow=new QHBoxLayout;auto* model=new QComboBox;model->setObjectName("aiTagModel");model->setEditable(true);model->setInsertPolicy(QComboBox::NoInsert);model->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);model->setMinimumContentsLength(16);model->lineEdit()->setPlaceholderText(Foldera::I18n::text("ui.16ac34e06dec"));model->setEditText(saved.model);model->completer()->setCaseSensitivity(Qt::CaseInsensitive);modelRow->addWidget(model,1);
    auto* fetch=Theme::button(Foldera::I18n::text("ui.83fcfb4c1f2c"));fetch->setObjectName("fetchAiTagModels");modelRow->addWidget(fetch);fields->addLayout(modelRow);
    auto* status=text(Foldera::I18n::text("ui.a199e486c27b"),Theme::Role::CaptionMuted);status->setObjectName("aiTagModelStatus");fields->addWidget(status);layout->addWidget(card);
    auto* rangeCard=new QFrame;Theme::style(rangeCard,Theme::Role::Panel);auto* rangeLayout=new QVBoxLayout(rangeCard);rangeLayout->setContentsMargins(18,16,18,16);rangeLayout->setSpacing(12);rangeLayout->addWidget(text(Foldera::I18n::text("ui.64c6e672a966"),Theme::Role::Strong));
    auto* range=new QHBoxLayout;auto* minimum=new QSpinBox;auto* maximum=new QSpinBox;minimum->setObjectName("aiTagMinimum");maximum->setObjectName("aiTagMaximum");for(auto* spin:{minimum,maximum}) {spin->setRange(1,100);spin->setButtonSymbols(QAbstractSpinBox::NoButtons);spin->setMinimumWidth(90);}minimum->setValue(saved.minimum);maximum->setValue(saved.maximum);
    range->addWidget(text(Foldera::I18n::text("ui.477e3eac4043"),Theme::Role::Body));range->addWidget(minimum);range->addSpacing(18);range->addWidget(text(Foldera::I18n::text("ui.eea3b2d2f03b"),Theme::Role::Body));range->addWidget(maximum);range->addStretch();rangeLayout->addLayout(range);layout->addWidget(rangeCard);
    auto* concurrencyCard=new QFrame;Theme::style(concurrencyCard,Theme::Role::SoftCard);auto* concurrencyLayout=new QVBoxLayout(concurrencyCard);concurrencyLayout->setContentsMargins(18,16,18,16);concurrencyLayout->setSpacing(12);concurrencyLayout->addWidget(text(Foldera::I18n::text("ui.1df6171636bd"),Theme::Role::Strong));
    auto* concurrencyRow=new QHBoxLayout;auto* concurrency=new QSpinBox;concurrency->setObjectName("aiTagConcurrency");concurrency->setRange(1,100);concurrency->setButtonSymbols(QAbstractSpinBox::NoButtons);concurrency->setMinimumWidth(90);concurrency->setValue(saved.concurrency);concurrencyRow->addWidget(text(Foldera::I18n::text("ui.97390316e0b1"),Theme::Role::Body));concurrencyRow->addWidget(concurrency);concurrencyRow->addWidget(text(Foldera::I18n::text("ui.4f6f26f2dd88"),Theme::Role::Body));concurrencyRow->addStretch();concurrencyLayout->addLayout(concurrencyRow);layout->addWidget(concurrencyCard);
    layout->addWidget(text(Foldera::I18n::text("ui.14cd976dee2d"),Theme::Role::BodyMuted));layout->addStretch();scroll->setWidget(content);outer->addWidget(scroll,1);
    auto* footer=new QHBoxLayout;auto* message=text(Foldera::I18n::text("ui.1bd91a7d0c53"),Theme::Role::BodyMuted);message->setObjectName("aiTagConfigurationMessage");footer->addWidget(message,1);auto* save=Theme::button(Foldera::I18n::text("ui.a3030bf8f16d"));save->setObjectName("saveAiTagConfiguration");Theme::style(save,Theme::Role::Primary);footer->addWidget(save);outer->addLayout(footer);
    auto read=[base,key,model,minimum,maximum,concurrency] {return AiTagSettings{base->text().trimmed(),key->text().trimmed(),model->currentText().trimmed(),minimum->value(),maximum->value(),concurrency->value()};};
    connect(save,&QPushButton::clicked,page,[this,read,message] {try {saveAiTagSettings(settings,read());Theme::style(message,Theme::Role::BodyMuted);message->setText(Foldera::I18n::text("ui.1bd91a7d0c53"));}catch(const std::exception& e) {Theme::style(message,Theme::Role::Error);message->setText(QString::fromUtf8(e.what()));}});
    auto dirty=[this,message,read]{const auto value=read(),saved=aiTagSettings(settings);const bool changed=value.baseUrl!=saved.baseUrl||value.apiKey!=saved.apiKey||value.model!=saved.model||value.minimum!=saved.minimum||value.maximum!=saved.maximum||value.concurrency!=saved.concurrency;Theme::style(message,Theme::Role::BodyMuted);message->setText(changed?Foldera::I18n::text("ui.6a1be012c99c"):Foldera::I18n::text("ui.1bd91a7d0c53"));};for(auto* field:{base,key})connect(field,&QLineEdit::textEdited,page,dirty);connect(model,&QComboBox::editTextChanged,page,dirty);for(auto* field:{minimum,maximum,concurrency})connect(field,&QSpinBox::valueChanged,page,dirty);
    struct FetchState {int revision=0;std::shared_ptr<std::atomic_bool> cancelled;};auto state=std::make_shared<FetchState>();
    auto load=[this,page,base,key,model,fetch,status,read,state] {
        const auto config=read();if(config.baseUrl.isEmpty()||config.apiKey.isEmpty()) {status->setText(Foldera::I18n::text("ui.2af105ea28ba"));return;}
        if(state->cancelled) state->cancelled->store(true);state->cancelled=std::make_shared<std::atomic_bool>(false);const auto cancelled=state->cancelled;const int revision=++state->revision;
        fetch->setEnabled(false);Theme::style(status,Theme::Role::CaptionMuted);status->setText(Foldera::I18n::text("ui.992b4416c9d2"));
        using Result=QPair<QStringList,QString>;auto* watcher=new QFutureWatcher<Result>(page);
        connect(page,&QObject::destroyed,watcher,[cancelled]{cancelled->store(true);});
        connect(watcher,&QFutureWatcher<Result>::finished,page,[this,watcher,base,key,model,fetch,status,state,revision,config] {
            const auto result=watcher->result();watcher->deleteLater();if(state->revision!=revision) return;fetch->setEnabled(true);
            if(base->text().trimmed()!=config.baseUrl||key->text().trimmed()!=config.apiKey) {status->setText(Foldera::I18n::text("ui.8a3f34ba6d81"));return;}
            if(!result.second.isEmpty()) {Theme::style(status,Theme::Role::Warning);status->setText(Foldera::I18n::text("ui.1d7bff1869e5"));reportError(result.second,Foldera::I18n::text("ui.9845993ca4b4"));return;}
            const auto current=model->currentText();model->clear();model->addItems(result.first);model->setEditText(current);
            Theme::style(status,Theme::Role::CaptionMuted);status->setText(result.first.isEmpty()?Foldera::I18n::text("ui.a55d228a9ba2"):Foldera::I18n::text("ui.9a9cb1cdce4c").arg(result.first.size()));
        });
        watcher->setFuture(QtConcurrent::run([config,cancelled]()->Result {try {FileTask task;task.cancelled=[cancelled]{return cancelled->load();};return {aiTagModels(config,task),{}};}catch(const std::exception& e) {return {{},QString::fromUtf8(e.what())};}}));
    };
    auto* debounce=new QTimer(page);debounce->setSingleShot(true);debounce->setInterval(500);connect(debounce,&QTimer::timeout,page,load);
    for(auto* edit:{base,key}) connect(edit,&QLineEdit::editingFinished,page,[debounce]{debounce->start();});
    connect(fetch,&QPushButton::clicked,page,[debounce,load]{debounce->stop();load();});
    if(!saved.apiKey.isEmpty()) QTimer::singleShot(0,page,load);
    return page;
}
}
