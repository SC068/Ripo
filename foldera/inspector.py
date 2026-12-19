from datetime import datetime
from PySide6.QtCore import Qt,QSize,QRect,QPoint,Signal,QTimer
from PySide6.QtGui import QPixmap
from PySide6.QtWidgets import (QFrame,QWidget,QVBoxLayout,QHBoxLayout,QLabel,QPushButton,QToolButton,QScrollArea,QLineEdit,QPlainTextEdit,QLayout,QSizePolicy,QMenu)
from .theme import COLORS,icon
from .config import human_size,KIND_NAMES


class FlowLayout(QLayout):
    def __init__(self,parent=None,spacing=5):
        super().__init__(parent)
        self.items=[]
        self.setContentsMargins(0,0,0,0)
        self.setSpacing(spacing)
    def addItem(self,item): self.items.append(item)
    def count(self): return len(self.items)
    def itemAt(self,index): return self.items[index] if index<len(self.items) else None
    def takeAt(self,index): return self.items.pop(index) if index<len(self.items) else None
    def expandingDirections(self): return Qt.Orientation(0)
    def hasHeightForWidth(self): return True
    def heightForWidth(self,width): return self.do_layout(QRect(0,0,width,0),True)
    def setGeometry(self,rect):
        super().setGeometry(rect)
        self.do_layout(rect,False)
    def sizeHint(self): return self.minimumSize()
    def minimumSize(self):
        size=QSize()
        for item in self.items: size=size.expandedTo(item.minimumSize())
        return size
    def do_layout(self,rect,test):
        x,y=rect.x(),rect.y()
        line=0
        for item in self.items:
            size=item.sizeHint()
            if x+size.width()>rect.right()+1 and line:
                x=rect.x();y+=line+self.spacing();line=0
            if not test: item.setGeometry(QRect(QPoint(x,y),size))
            x+=size.width()+self.spacing()
            line=max(line,size.height())
        return y+line-rect.y()


class ClickablePreview(QLabel):
    activated=Signal()
    def mouseDoubleClickEvent(self,event): self.activated.emit()


class Inspector(QFrame):
    editRequested=Signal(list,str,object)
    previewRequested=Signal()
    renameRequested=Signal()
    revealRequested=Signal()
    exportRequested=Signal()
    def __init__(self,cache,parent=None):
        super().__init__(parent)
        from .chrome import WindowControls
        self.cache=cache;self.rows=[];self.pending_note=None;self.building=False
        self.setObjectName('inspector');self.setMinimumWidth(290);self.setMaximumWidth(430)
        layout=QVBoxLayout(self);layout.setContentsMargins(0,0,0,0);layout.setSpacing(0)
        layout.addWidget(WindowControls())
        scroll=QScrollArea();scroll.setWidgetResizable(True);scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff);layout.addWidget(scroll,1)
        content=QWidget();scroll.setWidget(content)
        self.form=QVBoxLayout(content);self.form.setContentsMargins(19,15,19,12);self.form.setSpacing(14)
        self.preview=ClickablePreview();self.preview.setAlignment(Qt.AlignmentFlag.AlignCenter);self.preview.setFixedHeight(199);self.preview.setStyleSheet('background:'+COLORS['card']+';border-radius:6px;');self.preview.activated.connect(self.previewRequested);self.form.addWidget(self.preview)
        self.form.addSpacing(12)
        self.name=QLabel('选择素材');self.name.setStyleSheet('font-size:15px;');self.name.setWordWrap(True);self.name.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse);self.form.addWidget(self.name)
        self.note=QPlainTextEdit();self.note.setPlaceholderText('添加描述…');self.note.setFixedHeight(65);self.note.textChanged.connect(self.note_changed);self.form.addWidget(self.note)
        self.note_timer=QTimer(self);self.note_timer.setSingleShot(True);self.note_timer.setInterval(700);self.note_timer.timeout.connect(self.flush)
        tag_row=QHBoxLayout();tag_row.setSpacing(5)
        self.tags_widget=QWidget();self.tags_layout=FlowLayout(self.tags_widget);tag_row.addWidget(self.tags_widget,1)
        add=QToolButton();add.setText('+');add.setToolTip('添加标签');add.clicked.connect(self.show_tag_input);tag_row.addWidget(add);self.form.addLayout(tag_row)
        self.tag_input=QLineEdit();self.tag_input.setPlaceholderText('标签，逗号分隔 · 回车保存');self.tag_input.returnPressed.connect(self.add_tags);self.form.addWidget(self.tag_input);self.tag_input.hide()
        self.form.addSpacing(7)
        ratings=QHBoxLayout();caption=QLabel('评分');caption.setObjectName('muted');caption.setFixedWidth(112);ratings.addWidget(caption);ratings.setSpacing(0)
        self.stars=[]
        for n in range(1,6):
            button=QToolButton();button.setIcon(icon('star','#efb456',18));button.setIconSize(QSize(18,18));button.setFixedSize(21,26);button.setStyleSheet('padding:0;');button.setToolTip(str(n)+' 星 · 右键清除');button.clicked.connect(lambda checked=False,n=n:self.editRequested.emit(self.ids(),'rating',n));button.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu);button.customContextMenuRequested.connect(lambda _:self.editRequested.emit(self.ids(),'rating',0));ratings.addWidget(button);self.stars.append(button)
        ratings.addStretch();self.form.addLayout(ratings)
        self.info={}
        for key,title in [('size','文件大小'),('dimensions','尺寸'),('type','类型'),('added','创建时间'),('modified','修改时间')]:
            row=QHBoxLayout();row.setContentsMargins(0,0,0,0);caption=QLabel(title);caption.setObjectName('muted');caption.setFixedWidth(112);row.addWidget(caption)
            value=QLabel('—');value.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse);row.addWidget(value,1);self.info[key]=value;self.form.addLayout(row)
        self.form.addSpacing(7)
        colors=QHBoxLayout();caption=QLabel('主色调');caption.setObjectName('muted');caption.setFixedWidth(112);colors.addWidget(caption)
        self.palette_widget=QWidget();self.palette_layout=QHBoxLayout(self.palette_widget);self.palette_layout.setContentsMargins(0,0,0,0);self.palette_layout.setSpacing(5);colors.addWidget(self.palette_widget,1);self.form.addLayout(colors)
        self.subtitle=QLabel();self.subtitle.hide()
        self.heart=QToolButton();self.heart.clicked.connect(self.favorite);self.heart.hide()
        self.rename=QToolButton();self.rename.clicked.connect(self.renameRequested);self.rename.hide()
        self.source=QLineEdit();self.source.setPlaceholderText('来源链接');self.source.editingFinished.connect(self.save_source);self.form.addWidget(self.source);self.source.hide()
        self.path=QLabel();self.path.setWordWrap(True);self.path.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse);self.form.addWidget(self.path);self.path.hide()
        self.form.addStretch()
        footer=QFrame();footer.setStyleSheet('QFrame { border-top:1px solid '+COLORS['line']+'; }');row=QHBoxLayout(footer);row.setContentsMargins(19,19,19,20);row.setSpacing(8)
        export=QPushButton('导出素材');export.setObjectName('secondary');export.clicked.connect(self.exportRequested);row.addWidget(export,1)
        more=QToolButton();more.setText('···');more.setObjectName('secondary');more.setFixedSize(36,38);more.clicked.connect(self.details_menu);row.addWidget(more);layout.addWidget(footer)
        for label in [self.name,self.path,self.preview]:label.setSizePolicy(QSizePolicy.Policy.Ignored,QSizePolicy.Policy.Preferred)
        self.set_rows([])

    def show_tag_input(self):
        self.tag_input.setVisible(not self.tag_input.isVisible())
        if self.tag_input.isVisible():self.tag_input.setFocus()

    def details_menu(self):
        menu=QMenu(self)
        menu.addAction('重命名 · F2',self.renameRequested.emit)
        menu.addAction('收藏 / 取消收藏 · F',self.favorite)
        menu.addAction('在文件夹中显示',self.revealRequested.emit)
        menu.addAction('显示来源与文件位置',lambda:(self.source.setVisible(not self.source.isVisible()),self.path.setVisible(not self.path.isVisible())))
        menu.addAction('打开来源链接',self.open_source)
        menu.exec(self.mapToGlobal(self.rect().bottomRight()-QPoint(20,60)))

    def section(self,text):
        label=QLabel(text)
        label.setObjectName("section")
        self.form.addWidget(label)

    def ids(self): return [r["id"] for r in self.rows]

    def note_changed(self):
        if not self.building and self.rows:
            self.pending_note=(self.ids(),self.note.toPlainText())
            self.note_timer.start()

    def flush(self):
        self.note_timer.stop()
        pending=self.pending_note
        self.pending_note=None
        if pending:
            self.editRequested.emit(pending[0],"note",pending[1])

    def save_source(self):
        if not self.building and self.rows:
            value=self.source.text().strip()
            if any(r["source"]!=value for r in self.rows):
                self.editRequested.emit(self.ids(),"source",value)

    def open_source(self):
        from PySide6.QtCore import QUrl
        from PySide6.QtGui import QDesktopServices
        value=self.source.text().strip()
        if value:
            url=QUrl.fromUserInput(value)
            if url.scheme() in {"http","https"}:
                QDesktopServices.openUrl(url)

    def add_tags(self):
        names=[x.strip() for x in self.tag_input.text().replace("，",",").split(",") if x.strip()]
        if names and self.rows:
            self.tag_input.clear()
            self.tag_input.hide()
            self.editRequested.emit(self.ids(),"tags_add",names)

    def favorite(self):
        if self.rows:
            self.editRequested.emit(self.ids(),"favorite",0 if all(r["favorite"] for r in self.rows) else 1)

    def set_rows(self,rows):
        if self.pending_note and self.ids()!=[r["id"] for r in rows]:
            pending=self.pending_note
            self.pending_note=None
            self.note_timer.stop()
            QTimer.singleShot(0,lambda:self.editRequested.emit(pending[0],"note",pending[1]))
        same=self.ids()==[r["id"] for r in rows]
        self.rows=rows
        self.building=True
        for control in [self.heart,self.rename,self.tag_input,self.note,self.source,*self.stars]:
            control.setEnabled(bool(rows))
        for layout in [self.tags_layout,self.palette_layout]:
            while layout.count():
                item=layout.takeAt(0)
                if item.widget(): item.widget().deleteLater()
        if not rows:
            self.preview.setPixmap(icon("image",size=54).pixmap(54,54))
            self.name.setText("选择素材")
            self.subtitle.setText("查看详情、添加标签或记录灵感。")
            self.path.setText("原文件始终保留在你的文件夹中。")
            self.note.clear()
            self.source.clear()
            for v in self.info.values():v.setText("—")
            self.heart.setIcon(icon("heart"))
            for star in self.stars:star.setIcon(icon("star",COLORS["muted"],18))
            self.building=False
            return
        row=rows[0]
        multi=len(rows)>1
        pix=self.cache.get(row["thumb"])
        if not pix.isNull() and not multi:
            self.preview.setPixmap(pix.scaled(max(180,self.width()-40),199,Qt.AspectRatioMode.KeepAspectRatio,Qt.TransformationMode.SmoothTransformation))
        else:
            self.preview.setPixmap(icon("duplicate" if multi else "image",size=54).pixmap(54,54))
        self.name.setText(f"已选择 {len(rows)} 个素材" if multi else __import__("pathlib").Path(row["name"]).stem)
        self.subtitle.setText("修改标签、评分或备注会应用到全部所选素材。" if multi else KIND_NAMES.get(row["kind"],"文件")+("  ·  原文件不可访问" if row["missing"] else ""))
        rating=row["rating"] if all(r["rating"]==row["rating"] for r in rows) else 0
        for i,star in enumerate(self.stars,1):star.setIcon(icon("star-filled" if i<=rating else "star","#efb456",18))
        self.heart.setIcon(icon("heart",COLORS["accent"] if all(r["favorite"] for r in rows) else COLORS["muted"]))
        common=set(row["tags"])
        for r in rows[1:]:common.intersection_update(r["tags"])
        for name in sorted(common):
            chip=QPushButton(name+"  ×")
            chip.setStyleSheet("background:"+COLORS["hover"]+";color:"+COLORS["text"]+";padding:4px 8px;font-size:11px;")
            chip.setToolTip("移除标签："+name)
            chip.clicked.connect(lambda checked=False,n=name:self.editRequested.emit(self.ids(),"tags_remove",[n]))
            self.tags_layout.addWidget(chip)
        if not common:
            label=QLabel("没有共有标签" if multi else "暂无标签")
            label.setObjectName("muted")
            self.tags_layout.addWidget(label)
        self.tags_layout.invalidate()
        if not same or not self.note.hasFocus() and not self.pending_note:
            self.note.setPlainText(row["note"] if all(r["note"]==row["note"] for r in rows) else "")
        if not same or not self.source.hasFocus():
            self.source.setText(row["source"] if all(r["source"]==row["source"] for r in rows) else "")
        self.info["type"].setText("多种类型" if multi else row["ext"].upper())
        self.info["dimensions"].setText("—" if multi or not row["width"] else f"{row['width']} × {row['height']}")
        self.info["size"].setText(human_size(sum(r["size"] for r in rows)))
        self.info["modified"].setText("—" if multi else datetime.fromtimestamp(row["mtime_ns"]/1e9).strftime("%Y/%m/%d %H:%M"))
        self.info["added"].setText("—" if multi else datetime.fromtimestamp(row["added"]).strftime("%Y/%m/%d %H:%M"))
        self.path.setText("分布在多个原文件中" if multi else str(__import__('pathlib').Path(row["root_path"])/row["rel_path"]))
        if not multi:
            for color in row["palette"]:
                button=QPushButton()
                button.setFixedSize(22,22)
                button.setStyleSheet("background:"+color+";border-radius:11px;border:1px solid "+COLORS["line"]+";")
                button.setToolTip(color+" · 点击复制")
                button.clicked.connect(lambda checked=False,v=color:__import__('PySide6.QtWidgets',fromlist=['QApplication']).QApplication.clipboard().setText(v))
                self.palette_layout.addWidget(button)
        self.palette_layout.addStretch()
        self.building=False
