#include "ui_language.h"
#include "global_shortcut.h"
#include <QtCore/QCoreApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QFocusEvent>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace Foldera {
namespace {
int nextShortcutId() {static int next=0x2000;const int result=next++;if(next>=0xb000) next=0x2000;return result;}
bool nativeKeys(const QKeySequence& sequence,unsigned& modifiers,unsigned& key) {
    if(sequence.count()!=1) return false;
    const auto combination=sequence[0];const auto qtKey=combination.key();const auto mods=combination.keyboardModifiers();
    if(!(mods&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier)) && !(qtKey>=Qt::Key_F1&&qtKey<=Qt::Key_F24)) return false;
#ifdef Q_OS_WIN
    modifiers=MOD_NOREPEAT;if(mods&Qt::ControlModifier) modifiers|=MOD_CONTROL;if(mods&Qt::AltModifier) modifiers|=MOD_ALT;if(mods&Qt::ShiftModifier) modifiers|=MOD_SHIFT;if(mods&Qt::MetaModifier) modifiers|=MOD_WIN;
    if(qtKey>=Qt::Key_A&&qtKey<=Qt::Key_Z || qtKey>=Qt::Key_0&&qtKey<=Qt::Key_9) key=unsigned(qtKey);
    else if(qtKey>=Qt::Key_F1&&qtKey<=Qt::Key_F24) key=VK_F1+qtKey-Qt::Key_F1;
    else {switch(qtKey) {case Qt::Key_Space:key=VK_SPACE;break;case Qt::Key_Tab:key=VK_TAB;break;case Qt::Key_Return:case Qt::Key_Enter:key=VK_RETURN;break;case Qt::Key_Backspace:key=VK_BACK;break;case Qt::Key_Delete:key=VK_DELETE;break;case Qt::Key_Insert:key=VK_INSERT;break;case Qt::Key_Home:key=VK_HOME;break;case Qt::Key_End:key=VK_END;break;case Qt::Key_PageUp:key=VK_PRIOR;break;case Qt::Key_PageDown:key=VK_NEXT;break;case Qt::Key_Left:key=VK_LEFT;break;case Qt::Key_Right:key=VK_RIGHT;break;case Qt::Key_Up:key=VK_UP;break;case Qt::Key_Down:key=VK_DOWN;break;default:if(qtKey>0&&qtKey<0x10000) {const auto mapped=VkKeyScanW(wchar_t(qtKey));if(mapped==-1) return false;key=LOBYTE(mapped);}else return false;}}
    return true;
#else
    Q_UNUSED(modifiers);Q_UNUSED(key);return false;
#endif
}
}
GlobalShortcut::GlobalShortcut(QObject* parent,std::function<void()> callback):QObject(parent),activate(std::move(callback)) {id=nextShortcutId();QCoreApplication::instance()->installNativeEventFilter(this);}
GlobalShortcut::~GlobalShortcut() {suspend();QCoreApplication::instance()->removeNativeEventFilter(this);}
void GlobalShortcut::suspend() {
#ifdef Q_OS_WIN
    if(registered) UnregisterHotKey(nullptr,id);
#endif
    registered=false;
}
bool GlobalShortcut::resume(QString* error) {return setShortcut(sequence,error);}
bool GlobalShortcut::setShortcut(const QKeySequence& value,QString* error) {
    if(value.isEmpty()) {suspend();sequence={};return true;}
    unsigned modifiers=0,key=0;
    if(!nativeKeys(value,modifiers,key)) {if(error) *error=Foldera::I18n::text("ui.8fb4f480bc9d");return false;}
    if(registered&&sequence==value) return true;
#ifdef Q_OS_WIN
    const int candidate=registered?nextShortcutId():id;
    if(!RegisterHotKey(nullptr,candidate,modifiers,key)) {if(error) *error=Foldera::I18n::text("ui.21dec690e91d");return false;}
    suspend();id=candidate;registered=true;sequence=value;return true;
#else
    if(error) *error=Foldera::I18n::text("ui.af659fa9288c");return false;
#endif
}
bool GlobalShortcut::nativeEventFilter(const QByteArray&,void* message,qintptr* result) {
#ifdef Q_OS_WIN
    const auto* event=static_cast<MSG*>(message);if(registered&&event->message==WM_HOTKEY&&event->wParam==quintptr(id)) {if(activate) activate();if(result) *result=0;return true;}
#else
    Q_UNUSED(message);Q_UNUSED(result);
#endif
    return false;
}
ShortcutCaptureButton::ShortcutCaptureButton(QWidget* parent):QPushButton(parent) {
    setShortcut({});setFocusPolicy(Qt::StrongFocus);connect(this,&QPushButton::clicked,this,[this] {if(recording) return;recording=true;setText(Foldera::I18n::text("ui.b0cdfab516dd"));setFocus(Qt::OtherFocusReason);if(recordingChanged) recordingChanged(true);});
}
void ShortcutCaptureButton::setShortcut(const QKeySequence& value) {sequence=value;if(!recording) setText(value.isEmpty()?Foldera::I18n::text("ui.782982a9fdb2"):value.toString(QKeySequence::NativeText));}
void ShortcutCaptureButton::finish() {if(!recording) return;recording=false;setShortcut(sequence);if(recordingChanged) recordingChanged(false);}
bool ShortcutCaptureButton::event(QEvent* event) {if(recording&&event->type()==QEvent::ShortcutOverride) {event->accept();return true;}return QPushButton::event(event);}
void ShortcutCaptureButton::keyPressEvent(QKeyEvent* event) {
    if(!recording) {QPushButton::keyPressEvent(event);return;}
    event->accept();if(event->isAutoRepeat()) return;
    const auto key=event->key();if(key==Qt::Key_Escape) {finish();return;}
    if(key==Qt::Key_Control||key==Qt::Key_Shift||key==Qt::Key_Alt||key==Qt::Key_Meta||key==Qt::Key_AltGr||key==Qt::Key_unknown) return;
    const auto modifiers=event->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::ShiftModifier|Qt::MetaModifier);
    const QKeySequence next(QKeyCombination(modifiers,Qt::Key(key)));if(save&&save(next)) sequence=next;finish();
}
void ShortcutCaptureButton::keyReleaseEvent(QKeyEvent* event) {event->accept();}
void ShortcutCaptureButton::focusOutEvent(QFocusEvent* event) {finish();QPushButton::focusOutEvent(event);}
}
