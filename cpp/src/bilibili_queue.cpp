#include "bilibili.h"
#include "download_center.h"
#include "main_window.h"
#include "ui_theme.h"
#include <QtWidgets/QtWidgets>
namespace Foldera {
QDialog *createBilibiliPartPicker(const QJsonObject &resolved, QWidget *parent) {
    const auto choices = resolved.value("choices").toArray();
    auto *dialog = new OperationDialog(parent);
    dialog->setObjectName("biliPartPicker");
    dialog->setWindowTitle(I18n::text("bili.choose"));
    auto *layout = new QVBoxLayout(dialog);
    auto *title = new QLabel(resolved.value("title").toString());
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    Theme::style(title, Theme::Role::Strong);
    layout->addWidget(title);
    auto *description = new QLabel(I18n::text("bili.choose_description"));
    description->setWordWrap(true);
    Theme::style(description, Theme::Role::BodyMuted);
    layout->addWidget(description);
    auto *all = new QCheckBox(I18n::text("bili.select_all"));
    all->setObjectName("biliSelectAll");
    Theme::style(all, Theme::Role::SelectionList);
    layout->addWidget(all);
    auto *list = new QListWidget;
    list->setObjectName("biliPartList");
    Theme::style(list, Theme::Role::SelectionList);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    for (const auto &item : choices) {
        auto *row = new QListWidgetItem(item.toObject().value("title").toString(), list);
        row->setData(Qt::UserRole, item.toObject().value("link").toString());
        row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        row->setCheckState(Qt::Unchecked);
    }
    layout->addWidget(list, 1);
    auto *actions = new QHBoxLayout;
    auto *count = new QLabel;
    Theme::style(count, Theme::Role::BodyMuted);
    actions->addWidget(count, 1);
    auto *cancel = Theme::button(I18n::text("bili.cancel"));
    auto *accept = Theme::button(I18n::text("bili.download_selected"), nullptr, Theme::Role::Primary);
    accept->setObjectName("biliDownloadSelected");
    accept->setEnabled(false);
    actions->addWidget(cancel);
    actions->addWidget(accept);
    layout->addLayout(actions);
    auto update = [list, all, accept, count] {
        int n = 0;
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->checkState() == Qt::Checked)
                ++n;
        QSignalBlocker block(all);
        all->setTristate(n > 0 && n < list->count());
        all->setCheckState(n == 0 ? Qt::Unchecked : n == list->count() ? Qt::Checked : Qt::PartiallyChecked);
        count->setText(I18n::text("bili.selected_count").arg(n).arg(list->count()));
        accept->setEnabled(n > 0);
    };
    QObject::connect(all, &QCheckBox::clicked, dialog, [list, update](bool checked) {
        QSignalBlocker block(list);
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        update();
    });
    QObject::connect(list, &QListWidget::itemChanged, dialog, [update] { update(); });
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(accept, &QPushButton::clicked, dialog, &QDialog::accept);
    update();

    return dialog;
}

void MainWindow::downloadBilibili(const QString &input, qint64 root, const QString &folder,
                                  const std::function<void(const QJsonObject &)> &completion) {
    const auto link = biliVideoLink(input);
    if (link.isEmpty())
        throw Error(I18n::text("bili.invalid_url"));
    if (!root || currentLibrary().isEmpty())
        throw Error(I18n::text("bili.target_missing"));
    const auto directory = session.catalog.dataDirectory;
    const auto fail = [completion](const QString &error) {
        if (completion)
            completion({{"count", 0}, {"failed", QJsonArray{QJsonObject{{"error", error}}}}});
    };
    session.enqueue(
        [link, directory](Catalog &, const FileTask &task) {
            return BilibiliClient(biliReadLogin(directory)).resolve(link, task);
        },
        [this, root, folder, directory, completion, fail](const QJsonObject &resolved) {
            auto run = [this, root, folder, directory, completion, fail, resolved](const QStringList &links) {
                if (links.isEmpty()) {
                    fail(I18n::text("bili.cancelled"));
                    return;
                }
                auto remaining = std::make_shared<int>(links.size());
                auto result =
                    std::make_shared<QJsonObject>(QJsonObject{{"count", 0}, {"failed", QJsonArray()}});
                auto finish = [completion, remaining, result](const QJsonObject &value) {
                    (*result)["count"] = result->value("count").toInt() + value.value("count").toInt();
                    auto failed = result->value("failed").toArray();
                    for (const auto &e : value.value("failed").toArray())
                        failed.append(e);
                    (*result)["failed"] = failed;
                    if (--*remaining == 0 && completion)
                        completion(*result);
                };
                for (const auto &url : links) {
                    QString title = resolved.value("title").toString();
                    for (const auto &choice : resolved.value("choices").toArray())
                        if (choice.toObject().value("link").toString() == url)
                            title = choice.toObject().value("title").toString();
                    if (title.isEmpty())
                        title = url;
                    QString libraryName;
                    for (const auto &library : session.catalog.roots())
                        if (library.value("id").toInteger() == root)
                            libraryName = library.value("name").toString(
                                QFileInfo(library.value("path").toString()).fileName());
                    const auto job = downloads->add(title, libraryName + " / " + folder);
                    const auto progress = downloads->task(job, {});
                    session.enqueue(
                        [url, root, folder, directory, progress](Catalog &catalog, const FileTask &original) {
                            FileTask task = progress;
                            task.cancelled = [original, progress] {
                                return original.cancelled() || progress.cancelled();
                            };
                            task.progress = [original, progress](const QString &text) {
                                original.progress(text);
                                progress.progress(text);
                            };
                            return BilibiliClient(biliReadLogin(directory))
                                .download(catalog, url, root, folder, task);
                        },
                        [this, job, finish](const QJsonObject &result) {
                            downloads->finish(job);
                            finish(result);
                        },
                        I18n::text("bili.downloading"), root, false, true,
                        [this, job, finish](const QString &error) {
                            downloads->finish(job, error);
                            finish({{"count", 0}, {"failed", QJsonArray{QJsonObject{{"error", error}}}}});
                        },
                        true);
                }
            };
            if (!resolved.contains("choices")) {
                run({resolved.value("link").toString()});
                return;
            }
            const auto choices = resolved.value("choices").toArray();
            if (choices.isEmpty()) {
                fail(I18n::text("bili.unavailable"));
                return;
            }
            auto *dialog = createBilibiliPartPicker(resolved, this);
            auto *list = dialog->findChild<QListWidget *>("biliPartList");
            connect(dialog, &QDialog::rejected, dialog, [fail] { fail(I18n::text("bili.cancelled")); });
            dialogs->present(dialog,
                             [list, run] {
                                 QStringList selected;
                                 for (int i = 0; i < list->count(); ++i)
                                     if (list->item(i)->checkState() == Qt::Checked)
                                         selected.append(list->item(i)->data(Qt::UserRole).toString());
                                 run(selected);
                             },
                             {700, 570});
            restore();
        },
        I18n::text("bili.resolving"), root, false, true, fail, true, false);
}
} // namespace Foldera
