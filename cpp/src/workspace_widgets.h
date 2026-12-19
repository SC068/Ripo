#pragma once
#include "library.h"
#include "hover_animation.h"
#include <QtCore/QPropertyAnimation>
#include <QtWidgets/QtWidgets>
#include <functional>
namespace Foldera {
class FOLDERA_API FlowLayout final:public QLayout {
    QList<QLayoutItem*> items;
    int arrange(const QRect& rect,bool test) const;
public:
    explicit FlowLayout(QWidget* parent=nullptr);
    ~FlowLayout() override;
    void addItem(QLayoutItem* item) override;
    int count() const override;
    QLayoutItem* itemAt(int index) const override;
    QLayoutItem* takeAt(int index) override;
    Qt::Orientations expandingDirections() const override {return {};}
    bool hasHeightForWidth() const override {return true;}
    int heightForWidth(int width) const override;
    void setGeometry(const QRect& rect) override;
    QSize sizeHint() const override {return minimumSize();}
    QSize minimumSize() const override;
};
QPair<int,int> tagToken(const QLineEdit* input);
class FOLDERA_API TagCompleter final:public QCompleter {
    QLineEdit* input;
public:
    explicit TagCompleter(QLineEdit* input);
    QStringList splitPath(const QString&) const override;
    QString pathFromIndex(const QModelIndex& index) const override;
};
class FOLDERA_API RatingControl final:public QWidget {
    Q_OBJECT
    int value=0,hovered=-1;
    QList<QToolButton*> stars;
    QLabel* state;
    void refreshStars();
protected:
    bool eventFilter(QObject*,QEvent*) override;
public:
    explicit RatingControl(QWidget* parent=nullptr);
    void setRating(int rating);
    int rating() const {return value;}
signals:void ratingChosen(int rating);
};
class FOLDERA_API DragBar:public QFrame {
public:using QFrame::QFrame;
protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
};
class FOLDERA_API WindowControls final:public DragBar {
public:explicit WindowControls(QWidget* parent=nullptr,bool closeOnly=false);
};
class FOLDERA_API WindowHeader final:public DragBar {
public:
    WindowHeader(const QString& title,QWidget* owner,const QString& subtitle={});
};
class FOLDERA_API ConfirmationDialog final:public QDialog {
    QPushButton *confirmAction,*cancelAction;
    QLabel* description;
    QHBoxLayout* actions;
public:
    ConfirmationDialog(const QString& title,const QString& message,QWidget* parent);
    QPushButton* confirmButton() const {return confirmAction;}
    QPushButton* cancelButton() const {return cancelAction;}
    QLabel* messageLabel() const {return description;}
    void setContentWidget(QWidget* widget);
    QPushButton* addSecondaryAction(const QString& text);
};
class FOLDERA_API BrandHeader final:public DragBar {
    Q_OBJECT
    QPushButton* brand;
    QLabel* libraryName;
    QToolButton* libraryButton;
public:
    explicit BrandHeader(QWidget* parent=nullptr);
    void setLibrary(const QJsonObject& library);
    QRect libraryMenuButtonRect() const;
signals:void clicked();void menuRequested();
};
template<class Base> class AnimatedDialog:public Base {
    bool finishing=false;
    QPointer<QPropertyAnimation> fade;
protected:
    void showEvent(QShowEvent* event) override {
        Base::showEvent(event);
        if(fade) fade->stop();
        this->setWindowOpacity(0);
        fade=new QPropertyAnimation(this,"windowOpacity",this);fade->setDuration(HoverDuration);fade->setStartValue(0.0);fade->setEndValue(1.0);fade->start(QAbstractAnimation::DeleteWhenStopped);
    }
    void done(int result) override {
        if(finishing) return;
        if(!this->isVisible()) {Base::done(result);return;}
        finishing=true;this->setEnabled(false);if(fade) fade->stop();
        fade=new QPropertyAnimation(this,"windowOpacity",this);fade->setDuration(HoverDuration);fade->setStartValue(this->windowOpacity());fade->setEndValue(0.0);
        QObject::connect(fade,&QPropertyAnimation::finished,this,[this,result]{Base::done(result);});fade->start(QAbstractAnimation::DeleteWhenStopped);
    }
public:using Base::Base;
};
using OperationDialog=AnimatedDialog<QDialog>;
class FOLDERA_API FilePickerDialog final:public AnimatedDialog<QFileDialog> {
    bool updatingLocations=false;
    void localizeLocations();
protected:
    void showEvent(QShowEvent* event) override;
public:
    explicit FilePickerDialog(QWidget* parent=nullptr,const QString& caption={},const QString& directory={},const QString& filter={});
};
using ColorPickerDialog=AnimatedDialog<QColorDialog>;

class FOLDERA_API DialogWindows final:public QObject {
    Q_OBJECT
    QPointer<QDialog> dialog;
    QWidget* owner;
public:
    explicit DialogWindows(QWidget* parent);
    void present(QDialog* value,const std::function<void()>& accepted={},const QSize& preferredSize={});
    void dismiss();
    bool isVisible() const {return dialog&&dialog->isVisible();}
    QDialog* currentDialog() const {return dialog;}
};
class FOLDERA_API InlineNameEditor final:public QLineEdit {
    Q_OBJECT
    std::function<QRect()> anchor;
    std::function<void(const QString&)> validator;
    bool finished=false,activating=true;
    QLabel* errorLabel=nullptr;
    void applyStyle(bool error=false);
public:
    InlineNameEditor(QWidget* parent,const QString& text,const std::function<QRect()>& anchor,const std::function<void(const QString&)>& validator);
    void finish(bool commit);
    void reposition();
signals:void accepted(const QString& value);void cancelled();void invalid(const QString& message);
protected:
    void keyPressEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool eventFilter(QObject* object,QEvent* event) override;
};
class FOLDERA_API Notice final:public QFrame {
    QLabel *symbol,*message;
    QPushButton* action;
    QTimer timer;
    quint64 serial=0;
    std::function<void()> callback;
public:
    explicit Notice(QWidget* parent);
    quint64 revision() const {return serial;}
    void warning(const QString& value);
    void hold() {timer.stop();}
    void display(const QString& message,bool error=false,const QString& action={},const std::function<void()>& callback={});
    void reposition();
};
class FOLDERA_API FramelessWindow:public QMainWindow {
    QWidget* outline;
    QList<QWidget*> resizeEdges;
    void updateShape();
public:explicit FramelessWindow(QWidget* parent=nullptr);
    void toggleMaximized();
protected:
    bool nativeEvent(const QByteArray& type,void* message,qintptr* result) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
};
class FOLDERA_API PanelWindow final:public FramelessWindow {
public:PanelWindow(const QString& title,QWidget* parent=nullptr);
protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
};

}
