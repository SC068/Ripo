#include "deployment.h"
#include "bilibili.h"
#include "ui_language.h"
#include "main_window.h"
#include "ui_theme.h"
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtGui/QClipboard>
#include <QtGui/QDesktopServices>
#include <QtGui/QScreen>
#include <memory>

namespace Foldera {
QWidget* MainWindow::createBrowserSettingsPage(QWidget* window) {
    auto* body=new QWidget;body->setObjectName("browserSupportPage");
    auto* layout=new QVBoxLayout(body);layout->setContentsMargins(24,8,24,8);layout->setSpacing(14);
    auto text=[](const QString& value,QVBoxLayout* target,Theme::Role role=Theme::Role::Body) {
        auto* label=new QLabel(value);label->setTextFormat(Qt::PlainText);label->setWordWrap(true);Theme::style(label,role);target->addWidget(label);return label;
    };
    text(Foldera::I18n::text("ui.3ca0b9bc1a73"),layout,Theme::Role::BodyMuted);
    auto* tabs=new QTabWidget;tabs->setObjectName("browserSupportTabs");layout->addWidget(tabs,1);
    const auto root=Deployment::root();
    for(const auto& item:QList<QStringList>{{"chrome","Chrome"},{"edge","Edge"},{"firefox","Firefox"}}) {
        const auto id=item[0];auto* page=new QWidget;page->setObjectName(id+"SupportPage");auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);scroll->setWidget(page);tabs->addTab(scroll,item[1]);
        auto* fields=new QVBoxLayout(page);fields->setContentsMargins(16,18,16,16);fields->setSpacing(12);
        text(item[1]+Foldera::I18n::text("ui.ecce9a7b02db"),fields,Theme::Role::SectionTitle);
        auto* guide=new QWidget;auto* guideFields=new QVBoxLayout(guide);guideFields->setContentsMargins(0,0,0,0);fields->addWidget(guide);auto* guideToggle=Theme::button(Foldera::I18n::text("ui.57cc15c3c8be"));fields->addWidget(guideToggle);connect(guideToggle,&QPushButton::clicked,page,[guide,guideToggle]{guide->setVisible(guide->isHidden());guideToggle->setText(guide->isHidden()?Foldera::I18n::text("ui.bef61679d4fa"):Foldera::I18n::text("ui.57cc15c3c8be"));});
        auto step=[&](const QString& number,const QString& title,const QString& description) {
            auto* line=new QHBoxLayout;auto* badge=new QLabel(number);badge->setFixedSize(27,27);badge->setAlignment(Qt::AlignCenter);Theme::style(badge,Theme::Role::StepBadge);line->addWidget(badge);auto* heading=new QLabel(title);Theme::style(heading,Theme::Role::Strong);line->addWidget(heading,1);guideFields->addLayout(line);text(description,guideFields,Theme::Role::BodyMuted);
        };
        if(id=="firefox") {
            step("1",Foldera::I18n::text("ui.74501e7a256f"),Foldera::I18n::text("ui.bd69696a91e2"));
            step("2",Foldera::I18n::text("ui.13c5044eba33"),Foldera::I18n::text("ui.0748b4d3540e"));
        } else {
            step("1",Foldera::I18n::text("ui.7569e2218a6d"),id=="edge"?Foldera::I18n::text("ui.d11cfe9ca331"):Foldera::I18n::text("ui.b9668a6cb59c"));
            step("2",Foldera::I18n::text("ui.dedaf744353e"),Foldera::I18n::text("ui.e1a413039420"));
        }
        const auto source=id=="firefox"?root+"/assets/browser-extensions":root+"/chrome-extension";
        auto* actions=new QHBoxLayout;auto* copy=Theme::button(Foldera::I18n::text("ui.eee729e7384d"));copy->setObjectName(id+"CopyInstallLocation");actions->addWidget(copy);auto* reveal=Theme::button(Foldera::I18n::text("ui.20705e374990"));reveal->setObjectName(id+"OpenExtensionFolder");actions->addWidget(reveal);actions->addStretch();guideFields->addLayout(actions);
        step("3",Foldera::I18n::text("ui.ae0133abb43e"),Foldera::I18n::text("ui.167eeaa5799b"));
        auto* check=Theme::button(I18n::text("ui.9fada042cf88"));check->setObjectName(id+"CheckConnection");guideFields->addWidget(check,0,Qt::AlignLeft);
        auto* status=text(Foldera::I18n::text("ui.24e46936bae9"),fields,Theme::Role::BodyMuted);status->setObjectName(id+"ExtensionStatus");fields->addStretch();
        auto* process=new QProcess(page);auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FOLDERA_UI_LANGUAGE",I18n::locale());process->setProcessEnvironment(environment);process->setWorkingDirectory(root);process->setProcessChannelMode(QProcess::SeparateChannels);
        auto pending=std::make_shared<QByteArray>();auto received=std::make_shared<bool>(false);
        auto prepared=std::make_shared<bool>(false);auto afterPrepare=std::make_shared<std::function<void()>>();
        auto busy=[copy,reveal,check](bool value){copy->setEnabled(!value);reveal->setEnabled(!value);check->setEnabled(!value);};
        auto run=[id,process,root,status,busy,pending,received,guide,guideToggle](bool checkOnly) {
            if(process->state()!=QProcess::NotRunning) return;
            if(!checkOnly) {guide->show();guideToggle->setText(I18n::text("ui.57cc15c3c8be"));}
            pending->clear();*received=false;
            status->setText(checkOnly?Foldera::I18n::text("ui.79f0e0a34404"):Foldera::I18n::text("ui.a18898508c7b"));Theme::style(status,Theme::Role::BodyMuted);busy(true);
            QStringList arguments{"-u",root+"/scripts/browser_support.py",id};if(checkOnly)arguments.append("--check-connection");process->start(root+"/.venv/Scripts/python.exe",arguments);
        };
        connect(process,&QProcess::readyReadStandardOutput,page,[process,status,pending,received,guide,guideToggle,prepared] {
            pending->append(process->readAllStandardOutput());
            while(pending->contains('\n')) {
                const auto end=pending->indexOf('\n');const auto line=pending->left(end);pending->remove(0,end+1);
                const auto result=QJsonDocument::fromJson(line).object();if(!result.contains("state")) continue;
                *received=true;const auto state=result.value("state").toString();if(state=="ready")*prepared=true;status->setText(result.value("instructions").toString());
                Theme::style(status,state=="error"?Theme::Role::Error:state=="pending"?Theme::Role::Warning:Theme::Role::Body);
                status->setProperty("connectionState",state);if(state=="connected"){guide->hide();guideToggle->setText(Foldera::I18n::text("ui.bef61679d4fa"));}
            }
        });
        connect(process,&QProcess::errorOccurred,page,[status,busy](QProcess::ProcessError error){if(error==QProcess::FailedToStart) {status->setText(Foldera::I18n::text("ui.dbc7b9bdaf26"));Theme::style(status,Theme::Role::Error);busy(false);}});
        connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),page,[status,busy,received,prepared,afterPrepare](int code,QProcess::ExitStatus){
            busy(false);auto next=std::move(*afterPrepare);*afterPrepare={};
            if(code!=0&&!*received) {status->setText(I18n::text("ui.8838d183f7e9"));Theme::style(status,Theme::Role::Error);}
            if(code==0&&*prepared&&next)next();
        });
        auto ensureReady=[prepared,afterPrepare,run](const std::function<void()>& action) {
            if(*prepared)action();else {*afterPrepare=action;run(false);}
        };
        connect(copy,&QPushButton::clicked,page,[ensureReady,source,id,copy]{ensureReady([source,id,copy]{QApplication::clipboard()->setText(QDir::toNativeSeparators(source+(id=="firefox"?"/ripo-firefox.xpi":"")));copy->setText(I18n::text("ui.b5292c50c146"));});});
        connect(reveal,&QPushButton::clicked,page,[ensureReady,source]{ensureReady([source]{if(QFileInfo(source).isDir())QDesktopServices::openUrl(QUrl::fromLocalFile(source));});});
        connect(check,&QPushButton::clicked,page,[ensureReady,run]{ensureReady([run]{run(true);});});
        connect(window,&QObject::destroyed,process,[process]{if(process->state()!=QProcess::NotRunning) {process->terminate();process->waitForFinished(1000);}});
    }
    auto* biliScroll=new QScrollArea; biliScroll->setWidgetResizable(true);biliScroll->setFrameShape(QFrame::NoFrame);biliScroll->setWidget(createBilibiliAccount(session.catalog.dataDirectory));tabs->addTab(biliScroll,I18n::text("bili.settings_title"));
    return body;
}
}
