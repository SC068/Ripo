#include "ui_language.h"
#include "main_window.h"
#include "ai_detection.h"
#include "ui_theme.h"
#include <QtGui/QPainter>
#include <QtGui/QDesktopServices>
#include <QtGui/QScreen>
#include <QtGui/QKeyEvent>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <memory>
namespace Foldera {
namespace {
class GuideImage final : public QWidget {
    QPixmap image;
public:
    explicit GuideImage(const QString& path,QWidget* parent=nullptr):QWidget(parent),image(path) {
        auto policy=QSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);policy.setHeightForWidth(true);setSizePolicy(policy);
    }
    bool hasHeightForWidth() const override {return true;}
    int heightForWidth(int w) const override {return image.isNull()?0:qRound(w*double(image.height())/image.width());}
    QSize sizeHint() const override {return {560,heightForWidth(560)};}
    QSize minimumSizeHint() const override {return {180,heightForWidth(180)};}
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::SmoothPixmapTransform);const auto fit=image.size().scaled(size(),Qt::KeepAspectRatio);p.drawPixmap(QRect(QPoint((width()-fit.width())/2,0),fit),image);
    }
};
QLabel* paragraph(const QString& text,QVBoxLayout* layout,bool muted=false) {
    auto* label=new QLabel(text);label->setWordWrap(true);label->setTextFormat(Qt::PlainText);Theme::style(label,muted?Theme::Role::BodyMuted:Theme::Role::Body);label->setTextFormat(Qt::RichText);label->setText(Theme::paragraph(text));layout->addWidget(label);return label;
}
}
void MainWindow::configureAiDetection() { showSettingsPage(2); }
QWidget* MainWindow::createAiSettingsPage(QWidget* window) {
    auto* central=new QWidget;central->setObjectName("aiDetectionConfiguration");
    auto* outer=new QVBoxLayout(central);outer->setContentsMargins(0,8,0,8);outer->setSpacing(16);
    auto* body=new QHBoxLayout;body->setContentsMargins(24,0,24,0);body->setSpacing(20);outer->addLayout(body,1);
    auto* config=new QFrame;config->setObjectName("aiAccountsPanel");Theme::style(config,Theme::Role::Panel);config->setMinimumWidth(280);auto* fields=new QVBoxLayout(config);fields->setContentsMargins(16,18,16,16);fields->setSpacing(14);
    auto* service=paragraph(Foldera::I18n::text("ui.ab794628b30a"),fields);Theme::style(service,Theme::Role::SectionTitle);
    auto* accountsScroll=new QScrollArea;accountsScroll->setObjectName("sightengineAccounts");accountsScroll->setWidgetResizable(true);accountsScroll->setFrameShape(QFrame::NoFrame);accountsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);accountsScroll->setMinimumHeight(200);
    auto* accountsWidget=new QWidget;auto* accountsLayout=new QVBoxLayout(accountsWidget);accountsLayout->setContentsMargins(0,0,5,0);accountsLayout->setSpacing(12);accountsLayout->addStretch();accountsScroll->setWidget(accountsWidget);fields->addWidget(accountsScroll,1);
    auto* error=new QLabel;error->setObjectName("aiConfigurationError");error->setWordWrap(true);Theme::style(error,Theme::Role::BodyMuted);error->setText(Foldera::I18n::text("ui.1bd91a7d0c53"));
    auto cards=std::make_shared<QList<QPointer<QFrame>>>();
    auto renumber=[cards] {int number=0;for(const auto& card:*cards) if(card&&!card->property("removed").toBool()) card->findChild<QLabel*>("aiAccountName")->setText(Foldera::I18n::text("ui.ac114132f1d5").arg(++number));};
    auto append=[cards,accountsLayout,renumber,error](const SightengineCredentials& credentials) {
        auto* card=new QFrame;card->setObjectName("sightengineCredentialCard");Theme::style(card,Theme::Role::Card);auto* layout=new QVBoxLayout(card);layout->setContentsMargins(12,10,12,14);layout->setSpacing(9);
        auto* header=new QHBoxLayout;auto* label=new QLabel;label->setObjectName("aiAccountName");Theme::style(label,Theme::Role::Strong);header->addWidget(label,1);auto* remove=Theme::tool("close",Foldera::I18n::text("ui.f83faae70280"),card,[card,renumber,error]{card->setProperty("removed",true);card->hide();renumber();error->setText(Foldera::I18n::text("ui.6a1be012c99c"));card->deleteLater();});remove->setObjectName("removeSightengineAccount");remove->setFixedSize(24,24);remove->setIconSize(QSize(14,14));Theme::style(remove,Theme::Role::CompactIcon);header->addWidget(remove);layout->addLayout(header);
        paragraph(Foldera::I18n::text("ui.9849f8536d1f"),layout,true);auto* user=new QLineEdit(credentials.user);user->setObjectName("sightengineApiUser");user->setPlaceholderText(Foldera::I18n::text("ui.cc577169bb42"));user->setAccessibleName("API User");user->setMinimumHeight(36);layout->addWidget(user);
        auto* secretRow=new QHBoxLayout;auto* secretTitle=new QLabel(Foldera::I18n::text("ui.ce36249088a0"));Theme::style(secretTitle,Theme::Role::CaptionMuted);secretRow->addWidget(secretTitle,1);auto* reveal=new QCheckBox(Foldera::I18n::text("ui.4e1449e7d5e5"));secretRow->addWidget(reveal);layout->addLayout(secretRow);
        auto* secret=new QLineEdit(credentials.secret);secret->setObjectName("sightengineApiSecret");secret->setPlaceholderText(Foldera::I18n::text("ui.b52a4868c0f3"));secret->setAccessibleName("API Secret");secret->setEchoMode(QLineEdit::Password);secret->setMinimumHeight(36);layout->addWidget(secret);QObject::connect(reveal,&QCheckBox::toggled,secret,[secret](bool checked){secret->setEchoMode(checked?QLineEdit::Normal:QLineEdit::Password);});
        for(auto* input:{user,secret})QObject::connect(input,&QLineEdit::textEdited,error,[error]{Theme::style(error,Theme::Role::BodyMuted);error->setText(Foldera::I18n::text("ui.6a1be012c99c"));error->show();});
        cards->append(card);renumber();accountsLayout->insertWidget(accountsLayout->count()-1,card);return user;
    };
    auto initial=sightengineCredentials(settings);if(initial.isEmpty()) initial.append(SightengineCredentials{});for(const auto& item:initial) append(item);
    auto* add=Theme::button(Foldera::I18n::text("ui.09956d09be5d"));add->setObjectName("addSightengineAccount");fields->addWidget(add);connect(add,&QPushButton::clicked,window,[append,accountsScroll]{auto* user=append({});user->setFocus();QTimer::singleShot(0,accountsScroll,[accountsScroll,user]{accountsScroll->ensureWidgetVisible(user);});});
    fields->addWidget(error);
    paragraph(Foldera::I18n::text("ui.cb2ffe589fe4"),fields,true);body->addWidget(config,1);
    auto* help=new QFrame;help->setObjectName("aiHelpPanel");Theme::style(help,Theme::Role::Panel);auto* helpLayout=new QVBoxLayout(help);helpLayout->setContentsMargins(16,8,16,16);helpLayout->setSpacing(12);
    auto* tabs=new QTabWidget;tabs->setObjectName("aiHelpTabs");helpLayout->addWidget(tabs);
    auto makeScroll=[](const QString& name) {auto* scroll=new QScrollArea;scroll->setObjectName(name);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);return scroll;};
    auto* scroll=makeScroll("sightengineSetupGuide");scroll->setMinimumWidth(320);auto* guide=new QWidget;auto* steps=new QVBoxLayout(guide);steps->setContentsMargins(0,14,8,8);steps->setSpacing(20);
    auto stepTitle=[](const QString& number,const QString& text,QVBoxLayout* layout) {auto* row=new QHBoxLayout;row->setSpacing(10);auto* badge=new QLabel(number);badge->setFixedSize(27,27);badge->setAlignment(Qt::AlignCenter);Theme::style(badge,Theme::Role::StepBadge);row->addWidget(badge);auto* title=new QLabel(text);Theme::style(title,Theme::Role::Strong);row->addWidget(title,1);layout->addLayout(row);};
    stepTitle("01",Foldera::I18n::text("ui.600c351f9387"),steps);
    auto* intro=new QHBoxLayout;intro->setSpacing(16);auto* introduction=new QVBoxLayout;introduction->setSpacing(12);paragraph(Foldera::I18n::text("ui.c203a8f65af7"),introduction);auto* account=Theme::button(Foldera::I18n::text("ui.693b8a664ada"));account->setObjectName("openSightengineDashboard");Theme::style(account,Theme::Role::Quiet);connect(account,&QPushButton::clicked,window,[]{QDesktopServices::openUrl(QUrl("https://dashboard.sightengine.com/"));});introduction->addWidget(account,0,Qt::AlignLeft);introduction->addStretch();intro->addLayout(introduction,1);
    auto* menuImage=new GuideImage(":/foldera/ai-guide/api-keys-menu.png");menuImage->setObjectName("sightengineMenuGuide");menuImage->setAccessibleName(Foldera::I18n::text("ui.97d15b3586d9"));menuImage->setMaximumWidth(176);menuImage->setMinimumWidth(136);intro->addWidget(menuImage,0,Qt::AlignTop);steps->addLayout(intro);
    stepTitle("02",Foldera::I18n::text("ui.a2a9ce9f8681"),steps);
    auto* keysImage=new GuideImage(":/foldera/ai-guide/copy-credentials.png");keysImage->setObjectName("sightengineCredentialsGuide");keysImage->setAccessibleName(Foldera::I18n::text("ui.0ac4dcc56780"));steps->addWidget(keysImage);
    paragraph(Foldera::I18n::text("ui.8f518d378b0c"),steps,true);
    stepTitle("03",Foldera::I18n::text("ui.e51817b9faa9"),steps);paragraph(Foldera::I18n::text("ui.f8e740350303"),steps);steps->addStretch();scroll->setWidget(guide);tabs->addTab(scroll,Foldera::I18n::text("ui.0fd5f77113b4"));
    auto* usage=makeScroll("sightengineUsageGuide");auto* usageBody=new QWidget;auto* usageLayout=new QVBoxLayout(usageBody);usageLayout->setContentsMargins(0,14,8,8);usageLayout->setSpacing(16);
    const auto notes=I18n::text("ai.usage.quota")+"\n\n"+I18n::text("ai.usage.credentials")+"\n\n"+I18n::text("ai.usage.accounts");
    const auto sections=notes.split(QRegularExpression("\\n\\s*\\n"),Qt::SkipEmptyParts);const QStringList sectionTitles{Foldera::I18n::text("ui.f5855ca9faca"),Foldera::I18n::text("ui.1077e7eb35f1"),Foldera::I18n::text("ui.6aa3e009cb17")};
    for(int i=0;i<sections.size();++i) {auto* card=new QFrame;card->setObjectName("aiUsageCard");Theme::style(card,Theme::Role::SoftCard);auto* layout=new QVBoxLayout(card);layout->setContentsMargins(16,16,16,16);layout->setSpacing(10);auto* sectionTitle=paragraph(i<sectionTitles.size()?sectionTitles[i]:Foldera::I18n::text("ui.6f3ebd2d3e87"),layout);Theme::style(sectionTitle,Theme::Role::Strong);auto* copy=paragraph(sections[i].trimmed(),layout,true);if(i==0) copy->setObjectName("sightengineQuotaGuide");usageLayout->addWidget(card);}
    usageLayout->addStretch();usage->setWidget(usageBody);tabs->addTab(usage,Foldera::I18n::text("ui.90967c9fe01b"));auto* guideWindow=new PanelWindow(Foldera::I18n::text("ui.22439a54f4ca"),window);guideWindow->setObjectName("aiDetectionHelpWindow");guideWindow->setAttribute(Qt::WA_DeleteOnClose,false);guideWindow->setMinimumSize(420,360);auto* guideBody=new QWidget;guideWindow->setCentralWidget(guideBody);auto* guideLayout=new QVBoxLayout(guideBody);guideLayout->setContentsMargins(0,0,0,0);guideLayout->addWidget(new WindowHeader(Foldera::I18n::text("ui.22439a54f4ca"),guideWindow));guideLayout->addWidget(help,1);guideWindow->hide();
    auto* footer=new QHBoxLayout;footer->setContentsMargins(24,0,24,0);footer->setSpacing(12);auto* hint=new QLabel(Foldera::I18n::text("ui.1267a702befb"));hint->setObjectName("muted");hint->setWordWrap(true);Theme::style(hint,Theme::Role::CaptionMuted);footer->addWidget(hint,1);
    auto* guideToggle=Theme::button(Foldera::I18n::text("ui.0b79b76c14fd"));guideToggle->setObjectName("openAiDetectionHelp");connect(guideToggle,&QPushButton::clicked,central,[window,guideWindow]{const auto available=window->screen()->availableGeometry();guideWindow->resize(qMin(680,available.width()-48),qMin(760,available.height()-48));guideWindow->move(window->frameGeometry().center()-QPoint(guideWindow->width()/2,guideWindow->height()/2));guideWindow->show();guideWindow->raise();guideWindow->activateWindow();});footer->addWidget(guideToggle);
    auto* save=Theme::button(Foldera::I18n::text("ui.a3030bf8f16d"));save->setObjectName("saveAiConfiguration");Theme::style(save,Theme::Role::Primary);save->setMinimumHeight(36);footer->addWidget(save);outer->addLayout(footer);
    connect(save,&QPushButton::clicked,central,[this,cards,error] {
        try {
            QList<SightengineCredentials> credentials;for(const auto& card:*cards) if(card&&!card->property("removed").toBool()) credentials.append({card->findChild<QLineEdit*>("sightengineApiUser")->text(),card->findChild<QLineEdit*>("sightengineApiSecret")->text()});
            saveSightengineCredentials(settings,credentials);Theme::style(error,Theme::Role::BodyMuted);error->setText(Foldera::I18n::text("ui.1bd91a7d0c53"));error->show();
        }catch(const std::exception& exception) {Theme::style(error,Theme::Role::Error);error->setText(QString::fromUtf8(exception.what()));error->show();}
    });
    return central;
}
}
