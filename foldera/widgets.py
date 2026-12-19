"""Non-modal workspace controls. No acknowledgement dialogs."""
from PySide6.QtCore import Qt,Signal,QTimer,QSize
from PySide6.QtGui import QFontMetrics
from PySide6.QtWidgets import (QFrame,QLabel,QHBoxLayout,QVBoxLayout,QToolButton,QPushButton,QLineEdit,QDialog,QDialogButtonBox,QPlainTextEdit,QSizePolicy)
from .theme import COLORS,icon


class LibraryCard(QFrame):
    clicked=Signal()
    def __init__(self,parent=None):
        super().__init__(parent)
        self.setObjectName('libraryCard')
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.setFixedHeight(64)
        self.setStyleSheet('QFrame#libraryCard {background:'+COLORS['card']+';border:1px solid '+COLORS['line']+';border-radius:8px;} QFrame#libraryCard:hover {border-color:'+COLORS['accent']+';}')
        layout=QHBoxLayout(self);layout.setContentsMargins(10,8,8,8);layout.setSpacing(9)
        mark=QLabel();mark.setPixmap(icon('folder',COLORS['accent'],24).pixmap(24,24));layout.addWidget(mark)
        text=QVBoxLayout();text.setSpacing(2)
        self.caption=QLabel('当前素材库');self.caption.setObjectName('muted');self.caption.setStyleSheet('font-size:10px;')
        self.name=QLabel('打开素材库');self.name.setStyleSheet('font-size:14px;font-weight:600;')
        self.name.setSizePolicy(QSizePolicy.Policy.Ignored,QSizePolicy.Policy.Preferred)
        text.addWidget(self.caption);text.addWidget(self.name);layout.addLayout(text,1)
        arrow=QLabel();arrow.setPixmap(icon('down',size=15).pixmap(15,15));layout.addWidget(arrow)
        self.full_name='打开素材库'
    def set_library(self,library):
        self.full_name=library['name'] if library else '打开素材库'
        self.setToolTip((library['path']+'\n点击切换素材库') if library else '选择一个文件夹作为素材库')
        self.caption.setText('当前素材库' if library else '从文件夹开始')
        self.elide()
    def elide(self):
        self.name.setText(self.name.fontMetrics().elidedText(self.full_name,Qt.TextElideMode.ElideRight,max(80,self.name.width())))
    def resizeEvent(self,event):super().resizeEvent(event);self.elide()
    def mousePressEvent(self,event):
        if event.button()==Qt.MouseButton.LeftButton:self.clicked.emit()
    def keyPressEvent(self,event):
        if event.key() in (Qt.Key.Key_Return,Qt.Key.Key_Space):self.clicked.emit()
        else:super().keyPressEvent(event)


class Notice(QFrame):
    def __init__(self,parent):
        super().__init__(parent)
        self.setObjectName('notice')
        self.setStyleSheet('QFrame#notice{background:'+COLORS['panel']+';border:1px solid '+COLORS['line']+';border-radius:8px;}')
        layout=QHBoxLayout(self);layout.setContentsMargins(13,10,9,10)
        self.symbol=QLabel();layout.addWidget(self.symbol)
        self.message=QLabel();self.message.setWordWrap(True);layout.addWidget(self.message,1)
        self.action=QPushButton();layout.addWidget(self.action)
        close=QToolButton();close.setIcon(icon('close',size=15));close.clicked.connect(self.hide);layout.addWidget(close)
        self.callback=None
        self.action.clicked.connect(self.invoke)
        self.timer=QTimer(self);self.timer.setSingleShot(True);self.timer.timeout.connect(self.hide)
        self.hide()
    def display(self,message,level='info',action=None,callback=None):
        self.message.setText(message)
        self.symbol.setPixmap(icon('warning' if level=='error' else 'check', '#e5a277' if level=='error' else COLORS['accent'],18).pixmap(18,18))
        self.action.setText(action or '')
        self.action.setVisible(bool(action))
        self.callback=callback
        width=min(650,max(340,self.parentWidget().width()-80))
        self.setFixedWidth(width)
        self.adjustSize();self.reposition();self.show();self.raise_()
        self.timer.start(6500 if level=='error' else 3800)
    def reposition(self):
        self.move(max(12,self.parentWidget().width()-self.width()-22),max(15,self.parentWidget().height()-self.height()-46))
    def invoke(self):
        callback=self.callback;self.hide()
        if callback:callback()


class TextSheet(QDialog):
    def __init__(self,title,label,text='',button='完成',validator=None,parent=None):
        super().__init__(parent)
        self.setWindowTitle(title);self.validator=validator
        layout=QVBoxLayout(self);layout.setSpacing(8)
        self.description=QLabel(label);self.description.setWordWrap(True);self.description.setObjectName('muted');layout.addWidget(self.description)
        self.input=QLineEdit(text);layout.addWidget(self.input)
        self.validation=QLabel();self.validation.setStyleSheet('color:#e5a277;');layout.addWidget(self.validation)
        buttons=QDialogButtonBox(QDialogButtonBox.StandardButton.Ok|QDialogButtonBox.StandardButton.Cancel)
        self.apply=buttons.button(QDialogButtonBox.StandardButton.Ok);self.apply.setText(button)
        buttons.button(QDialogButtonBox.StandardButton.Cancel).setText('取消')
        buttons.accepted.connect(self.submit);buttons.rejected.connect(self.reject);layout.addWidget(buttons)
        self.input.textChanged.connect(self.validate)
        self.input.returnPressed.connect(self.submit)
        self.validate()
    def validate(self):
        error=''
        try:
            if not self.input.text().strip():raise ValueError('请输入名称')
            if self.validator:self.validator(self.input.text().strip())
        except Exception as exc:error=str(exc)
        self.validation.setText(error);self.validation.setVisible(bool(error));self.apply.setEnabled(not error)
    def submit(self):
        self.validate()
        if self.apply.isEnabled():self.accept()
    def value(self):return self.input.text().strip()


class InfoSheet(QDialog):
    def __init__(self,title,text,parent=None):
        super().__init__(parent);self.setWindowTitle(title)
        layout=QVBoxLayout(self)
        content=QPlainTextEdit();content.setReadOnly(True);content.setPlainText(text);content.setFixedHeight(230);layout.addWidget(content)
        buttons=QDialogButtonBox(QDialogButtonBox.StandardButton.Close);buttons.rejected.connect(self.reject)
        buttons.button(QDialogButtonBox.StandardButton.Close).setText('收起');layout.addWidget(buttons)


class WorkspaceSheet(QFrame):
    def __init__(self,parent=None):
        super().__init__(parent)
        self.setObjectName('workspaceSheet')
        self.setStyleSheet('QFrame#workspaceSheet {border-bottom:1px solid '+COLORS['line']+';background:'+COLORS['panel']+';}')
        self.layout_=QVBoxLayout(self);self.layout_.setContentsMargins(18,10,18,10);self.layout_.setSpacing(0)
        top=QHBoxLayout();self.heading=QLabel();self.heading.setStyleSheet('font-size:14px;font-weight:600;');top.addWidget(self.heading,1)
        close=QToolButton();close.setIcon(icon('close'));close.setToolTip('收起面板 · Esc');close.clicked.connect(self.dismiss);top.addWidget(close);self.layout_.addLayout(top)
        self.dialog=None;self.hide()
    def present(self,dialog,accepted=None):
        self.dismiss()
        self.dialog=dialog;self.heading.setText(dialog.windowTitle())
        dialog.setParent(self);dialog.setWindowFlags(Qt.WindowType.Widget)
        dialog.setMinimumSize(0,0);dialog.setMaximumHeight(400)
        self.layout_.addWidget(dialog)
        def finish():
            if accepted:accepted()
            self.dismiss()
        dialog.accepted.connect(finish);dialog.rejected.connect(self.dismiss)
        dialog.show();self.show()
        if hasattr(dialog,'input'):dialog.input.setFocus();dialog.input.selectAll()
    def dismiss(self):
        if self.dialog:
            dialog=self.dialog;self.dialog=None
            self.layout_.removeWidget(dialog);dialog.hide();dialog.deleteLater()
        self.hide()


class InlineNameEditor(QLineEdit):
    """An editor attached to the name itself; never opens a separate surface."""
    accepted=Signal(str)
    cancelled=Signal()
    invalid=Signal(str)
    def __init__(self,parent,text,anchor,validator):
        super().__init__(parent)
        self.anchor=anchor;self.validator=validator;self.finished=False
        self.setObjectName('inlineNameEditor');self.setText(text)
        self.apply_style()
        parent.installEventFilter(self)
        self.installEventFilter(self)
        self.textEdited.connect(self.clear_error)
        self.reposition();self.show();self.setFocus(Qt.FocusReason.OtherFocusReason);self.selectAll()
    def reposition(self,*_):
        if not self.finished:self.setGeometry(self.anchor())
    def apply_style(self,error=False):
        border='#e5a277' if error else COLORS['accent']
        self.setStyleSheet('QLineEdit { padding:1px 3px; border:1px solid '+border+'; border-radius:3px; background:'+COLORS['panel']+'; color:'+COLORS['text']+'; selection-background-color:#2864bd; selection-color:#ffffff; }')
    def clear_error(self,*_):
        self.setToolTip('');self.apply_style()
    def finish(self,commit):
        if self.finished:return
        value=self.text()
        if commit:
            try:self.validator(value)
            except (ValueError,OSError) as exc:
                self.apply_style(error=True);self.setToolTip(str(exc));self.invalid.emit(str(exc));return
        self.finished=True
        self.hide()
        if commit:self.accepted.emit(value)
        else:self.cancelled.emit()
        self.deleteLater()
    def keyPressEvent(self,event):
        if event.key() in (Qt.Key.Key_Return,Qt.Key.Key_Enter):self.finish(True);event.accept()
        elif event.key()==Qt.Key.Key_Escape:self.finish(False);event.accept()
        else:super().keyPressEvent(event)
    def focusOutEvent(self,event):
        if event.reason()!=Qt.FocusReason.PopupFocusReason and not self.finished:
            self.finish(True)
            if not self.finished:self.finish(False)
        super().focusOutEvent(event)
    def eventFilter(self,obj,event):
        from PySide6.QtCore import QEvent
        if obj is self.parentWidget() and event.type() in (QEvent.Type.Resize,QEvent.Type.Move):self.reposition()
        if obj is self and event.type()==QEvent.Type.ShortcutOverride and event.key() in (Qt.Key.Key_Escape,Qt.Key.Key_Return,Qt.Key.Key_Enter):
            event.accept();return True
        return super().eventFilter(obj,event)
