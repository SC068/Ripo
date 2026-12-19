#include "main_window.h"
#include "announcements.h"
#include "ui_theme.h"
#include <QtWidgets/QPlainTextEdit>
namespace Foldera {
void MainWindow::startAnnouncementCheck(const QUrl& endpoint,int timeoutMs) {
    if(!announcementClient) {
        announcementClient=new AnnouncementClient(settings.fileName(),this,endpoint,timeoutMs);
        connect(announcementClient,&AnnouncementClient::received,this,[this](const QString& content,bool changed){
            if(exiting||closed)return;
            if(aboutWindow) {
                aboutWindow->findChild<QPlainTextEdit*>("announcementContent")->setPlainText(content);
                aboutWindow->findChild<QLabel*>("announcementStatus")->setText(content.isEmpty()?I18n::text("announcement.empty"):QString());
                aboutWindow->findChild<QPushButton*>("refreshAnnouncement")->setEnabled(true);
            }
            if(changed&&!content.isEmpty())showAbout(false);
        });
        connect(announcementClient,&AnnouncementClient::failed,this,[this]{
            if(!aboutWindow)return;
            aboutWindow->findChild<QLabel*>("announcementStatus")->setText(I18n::text("announcement.unavailable"));
            aboutWindow->findChild<QPushButton*>("refreshAnnouncement")->setEnabled(true);
        });
    }
    announcementClient->check();
}
void MainWindow::showAbout(bool refresh) {
    if(exiting||closed)return;
    if(!announcementClient)startAnnouncementCheck();
    if(!aboutWindow) {
        auto* window=new PanelWindow(I18n::text("ui.a2a6b3f0ef9d"),this);aboutWindow=window;
        window->setObjectName("ripoAboutWindow");window->setMinimumSize(480,320);window->resize(600,400);
        auto* content=new QWidget;window->setCentralWidget(content);
        auto* layout=new QVBoxLayout(content);layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
        layout->addWidget(new WindowHeader(I18n::text("ui.a2a6b3f0ef9d"),window));
        auto* body=new QVBoxLayout;body->setContentsMargins(24,12,24,24);body->setSpacing(14);layout->addLayout(body,1);
        auto* title=new QLabel(I18n::text("announcement.title"));Theme::style(title,Theme::Role::SectionTitle);body->addWidget(title);
        auto* text=new QPlainTextEdit; text->setObjectName("announcementContent");text->setReadOnly(true);
        text->setAccessibleName(I18n::text("announcement.title"));Theme::style(text,Theme::Role::Body);body->addWidget(text,1);
        auto* status=new QLabel;status->setObjectName("announcementStatus");status->setWordWrap(true);Theme::style(status,Theme::Role::BodyMuted);body->addWidget(status);
        auto* buttons=new QHBoxLayout;body->addLayout(buttons);
        auto* retry=Theme::button(I18n::text("announcement.refresh"));retry->setObjectName("refreshAnnouncement");buttons->addWidget(retry);buttons->addStretch();
        auto* close=Theme::button(I18n::text("ui.3fd47edce45b"));buttons->addWidget(close);
        connect(close,&QPushButton::clicked,window,&QWidget::close);
        connect(retry,&QPushButton::clicked,window,[this]{showAbout();});
    }
    aboutWindow->findChild<QPlainTextEdit*>("announcementContent")->setPlainText(announcementClient->content());
    if(refresh&&!announcementClient->checking())announcementClient->check();
    const bool checking=announcementClient->checking();
    aboutWindow->findChild<QLabel*>("announcementStatus")->setText(checking?I18n::text("announcement.loading"):
        announcementClient->content().isEmpty()?I18n::text("announcement.empty"):QString());
    aboutWindow->findChild<QPushButton*>("refreshAnnouncement")->setEnabled(!checking);
    aboutWindow->showNormal();aboutWindow->raise();aboutWindow->activateWindow();
}
}
