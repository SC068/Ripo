#pragma once
#include "native.h"
#include <QtCore/QObject>
#include <QtCore/QAbstractNativeEventFilter>
#include <QtGui/QKeySequence>
#include <QtWidgets/QPushButton>
#include <functional>
namespace Foldera {
class FOLDERA_API GlobalShortcut final : public QObject,public QAbstractNativeEventFilter {
    QKeySequence sequence;
    int id=0;
    bool registered=false;
    std::function<void()> activate;
public:
    explicit GlobalShortcut(QObject* parent,std::function<void()> callback);
    ~GlobalShortcut() override;
    bool setShortcut(const QKeySequence& value,QString* error=nullptr);
    QKeySequence shortcut() const {return sequence;}
    void suspend();
    bool resume(QString* error=nullptr);
    bool nativeEventFilter(const QByteArray& type,void* message,qintptr* result) override;
};
class FOLDERA_API ShortcutCaptureButton final : public QPushButton {
    Q_OBJECT
    bool recording=false;
    QKeySequence sequence;
    void finish();
public:
    explicit ShortcutCaptureButton(QWidget* parent=nullptr);
    std::function<void(bool)> recordingChanged;
    std::function<bool(const QKeySequence&)> save;
    void setShortcut(const QKeySequence& value);
protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
};
}
