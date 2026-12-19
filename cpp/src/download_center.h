#pragma once
#include "file_operations.h"
#include "workspace_widgets.h"
#include <atomic>
#include <memory>
namespace Foldera {
class FOLDERA_API DownloadCenter final : public QWidget {
    struct Entry {
        QString title, destination, stage, error;
        qint64 done = 0, total = 0;
        int phase = 0;
        double fraction = 0;
        bool running = false, finished = false;
        std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false);
        QPointer<QLabel> label, detail;
        QPointer<QProgressBar> bar;
        QPointer<QPushButton> stop;
    };
    QList<std::shared_ptr<Entry>> entries;
    QPushButton *button;
    QProgressBar *overall;
    QPointer<PanelWindow> panel;
    QVBoxLayout *rows = nullptr;
    void update();
    void row(const std::shared_ptr<Entry> &entry);
    void open();

  public:
    explicit DownloadCenter(QWidget *parent = nullptr);
    int add(const QString &title, const QString &destination);
    FileTask task(int id, const FileTask &original);
    void finish(int id, const QString &error = {});
};
} // namespace Foldera
