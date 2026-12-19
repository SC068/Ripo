#pragma once
#include "workspace_widgets.h"
#include <QtCore/QJsonArray>
#include <QtCore/QLockFile>
#include <QtCore/QTimer>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QTextEdit>
#include <memory>
namespace Foldera {
class FOLDERA_API QuickNotebook final : public QWidget {
    QString path;
    std::unique_ptr<QLockFile> lock;
    QJsonArray notes;
    QListWidget* entries;
    QTextEdit* editor;
    QLabel* status;
    QTimer saveTimer;
    int current=-1;
    bool loading=false,dirty=false,ready=false;
    void capture();
    void select(int index);
    void addNote();
    void removeNote();
protected:
    bool eventFilter(QObject* object,QEvent* event) override;
public:
    QuickNotebook(const QString& libraryPath,PanelWindow* window);
    bool flush();
    bool isReady() const {return ready;}
    void focusEditor();
};
}
