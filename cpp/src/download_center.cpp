#include "download_center.h"
#include "ui_theme.h"
namespace Foldera {
DownloadCenter::DownloadCenter(QWidget *parent) : QWidget(parent) {
    setObjectName("downloadCenter");
    auto *box = new QHBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(8);
    button = Theme::button(I18n::text("bili.downloads"), this, Theme::Role::CompactSecondary);
    button->setObjectName("biliDownloadsButton");
    box->addWidget(button);
    overall = new QProgressBar;
    overall->setObjectName("biliOverallProgress");
    Theme::style(overall, Theme::Role::DownloadProgress);
    overall->setFixedSize(100, Theme::metric("download_progress_height"));
    overall->setTextVisible(false);
    overall->setRange(0, 1000);
    box->addWidget(overall);
    connect(button, &QPushButton::clicked, this, [this] { open(); });
    hide();
}
int DownloadCenter::add(const QString &title, const QString &destination) {
    auto entry = std::make_shared<Entry>();
    entry->title = title;
    entry->destination = destination;
    entry->stage = I18n::text("bili.queued");
    entries.append(entry);
    if (panel)
        row(entry);
    update();
    return int(entries.size() - 1);
}
FileTask DownloadCenter::task(int id, const FileTask &original) {
    auto entry = entries[id];
    FileTask task;
    task.cancelled = [original, entry] { return original.cancelled() || entry->cancel->load(); };
    QPointer<DownloadCenter> self(this);
    task.progress = [self, id, original](const QString &text) {
        original.progress(text);
        if (self)
            QMetaObject::invokeMethod(
                self,
                [self, id, text] {
                    if (self) {
                        auto e = self->entries[id];
                        e->running = true;
                        e->stage = text;
                        self->update();
                    }
                },
                Qt::QueuedConnection);
    };
    task.phase = [self, id](int phase) {
        if (self)
            QMetaObject::invokeMethod(
                self,
                [self, id, phase] {
                    if (self) {
                        auto e = self->entries[id];
                        e->phase = phase;
                        e->done = 0;
                        e->total = 0;
                        const double starts[] = {0., 0., .85, .95, .97};
                        e->fraction = qMax(e->fraction, starts[qBound(0, phase, 4)]);
                        self->update();
                    }
                },
                Qt::QueuedConnection);
    };
    task.transfer = [self, id](qint64 done, qint64 total) {
        if (self)
            QMetaObject::invokeMethod(
                self,
                [self, id, done, total] {
                    if (self) {
                        auto e = self->entries[id];
                        e->running = true;
                        e->done = done;
                        e->total = total;
                        if (total > 0) {
                            const double starts[] = {0., 0., .85, .95, .97},
                                         weights[] = {0., .85, .10, .02, .02};
                            e->fraction = qMax(e->fraction, starts[qBound(0, e->phase, 4)] +
                                                                weights[qBound(0, e->phase, 4)] *
                                                                    qBound(0., double(done) / total, 1.));
                        }
                        self->update();
                    }
                },
                Qt::QueuedConnection);
    };
    return task;
}
void DownloadCenter::finish(int id, const QString &error) {
    auto entry = entries[id];
    entry->finished = true;
    entry->running = false;
    entry->error = error;
    entry->stage = I18n::text(error.isEmpty()         ? "bili.complete"
                              : entry->cancel->load() ? "bili.cancelled"
                                                      : "bili.failed");
    update();
}
void DownloadCenter::row(const std::shared_ptr<Entry> &e) {
    auto *card = new QFrame;
    Theme::style(card, Theme::Role::Card);
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(7);
    e->label = new QLabel(e->title);
    e->label->setTextFormat(Qt::PlainText);
    e->label->setWordWrap(true);
    Theme::style(e->label, Theme::Role::Strong);
    layout->addWidget(e->label);
    auto *destination = new QLabel(e->destination);
    destination->setTextFormat(Qt::PlainText);
    destination->setWordWrap(true);
    Theme::style(destination, Theme::Role::CaptionMuted);
    layout->addWidget(destination);
    auto *line = new QHBoxLayout;
    e->detail = new QLabel;
    e->detail->setTextFormat(Qt::PlainText);
    e->detail->setWordWrap(true);
    Theme::style(e->detail, Theme::Role::BodyMuted);
    line->addWidget(e->detail, 1);
    e->stop = Theme::button(I18n::text("bili.cancel"));
    e->stop->setObjectName("biliCancelDownload");
    line->addWidget(e->stop);
    connect(e->stop, &QPushButton::clicked, this, [this, e] {
        e->cancel->store(true);
        e->stage = I18n::text("bili.cancelling");
        update();
    });
    layout->addLayout(line);
    e->bar = new QProgressBar;
    Theme::style(e->bar, Theme::Role::DownloadProgress);
    e->bar->setTextVisible(false);
    e->bar->setFixedHeight(Theme::metric("download_progress_height"));
    layout->addWidget(e->bar);
    rows->addWidget(card);
}
void DownloadCenter::open() {
    if (panel) {
        panel->show();
        panel->raise();
        panel->activateWindow();
        return;
    }
    panel = new PanelWindow(I18n::text("bili.downloads"), window());
    panel->setObjectName("biliDownloadsWindow");
    panel->resize(720, 540);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *body = new QWidget;
    rows = new QVBoxLayout(body);
    rows->setContentsMargins(18, 18, 18, 18);
    rows->setSpacing(10);
    rows->setAlignment(Qt::AlignTop);
    scroll->setWidget(body);
    auto *central = new QWidget;
    auto *host = new QVBoxLayout(central);
    host->setContentsMargins(0, 0, 0, 0);
    host->setSpacing(0);
    host->addWidget(new WindowHeader(I18n::text("bili.downloads"), panel));
    host->addWidget(scroll, 1);
    panel->setCentralWidget(central);
    for (const auto &e : entries)
        row(e);
    connect(panel, &QObject::destroyed, this, [this] {
        panel = nullptr;
        rows = nullptr;
    });
    update();
    panel->show();
}
void DownloadCenter::update() {
    if (entries.isEmpty())
        return;
    int finished = 0;
    double value = 0;
    for (const auto &e : entries) {
        if (e->finished) {
            ++finished;
            value += 1.;
        } else
            value += e->fraction;
        if (e->detail) {
            const auto bytes = e->total > 0 && !e->finished
                                   ? I18n::text("bili.transfer")
                                         .arg(QString::number(e->done / 1048576., 'f', 1))
                                         .arg(QString::number(e->total / 1048576., 'f', 1))
                                   : QString();
            e->detail->setText(e->stage + (bytes.isEmpty() ? QString() : "\n" + bytes) +
                               (e->error.isEmpty() ? QString() : "\n" + e->error));
            Theme::style(e->detail, e->error.isEmpty() ? Theme::Role::BodyMuted : Theme::Role::Error);
            e->stop->setVisible(!e->finished);
            e->stop->setEnabled(!e->cancel->load());
            if (e->finished) {
                e->bar->setRange(0, 1000);
                e->bar->setValue(e->error.isEmpty() ? 1000 : 0);
            } else if (e->total > 0) {
                e->bar->setRange(0, 1000);
                e->bar->setValue(int(1000. * e->fraction));
            } else {
                e->bar->setRange(0, e->running ? 0 : 1000);
                e->bar->setValue(0);
            }
        }
    }
    setVisible(finished < entries.size());
    button->setText(I18n::text("bili.download_summary").arg(finished).arg(entries.size()));
    overall->setValue(int(1000 * value / entries.size()));
}
} // namespace Foldera
