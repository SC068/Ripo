import os
from pathlib import Path
from PySide6.QtCore import Qt, QUrl, QSize, Signal, QTimer, QObject, QRunnable, QThreadPool
from PySide6.QtGui import QImage, QPixmap, QPainter, QColor, QBrush, QImageReader, QMovie, QDesktopServices, QShortcut, QKeySequence, QTransform, QImageIOHandler
from PySide6.QtWidgets import (QDialog,QWidget,QVBoxLayout,QHBoxLayout,QLabel,QPushButton,QToolButton,QStackedWidget,QGraphicsView,QGraphicsScene,QGraphicsPixmapItem,QSlider,QPlainTextEdit,QSpinBox,QFrame,QSizePolicy)
from .theme import COLORS,icon
from .chrome import DragBar
from .config import human_size,KIND_NAMES


def tool(name,tip,callback=None):
    button=QToolButton()
    button.setIcon(icon(name))
    button.setToolTip(tip)
    button.setFixedSize(34,32)
    if callback:
        button.clicked.connect(callback)
    return button


class DecodeSignals(QObject):
    loaded=Signal(int,QImage,str)


class ImageDecodeJob(QRunnable):
    def __init__(self,path,token):
        super().__init__();self.path=path;self.token=token;self.signals=DecodeSignals();self.cancelled=False
    def run(self):
        image=QImage();error=''
        try:
            if not self.cancelled:
                from .native import read_image
                image=read_image(self.path)
                if image is None:
                    reader=QImageReader(str(self.path));reader.setAutoTransform(True);size=reader.size()
                    if size.width()>14000 or size.height()>14000:reader.setScaledSize(size.scaled(QSize(14000,14000),Qt.AspectRatioMode.KeepAspectRatio))
                    image=reader.read()
                if image.isNull() and not self.cancelled:
                    try:
                        from PIL import Image,ImageOps,ImageQt
                        with Image.open(self.path) as source:
                            source.thumbnail((10000,10000));image=ImageQt.ImageQt(ImageOps.exif_transpose(source).convert('RGBA').copy()).copy()
                    except Exception:error='此格式暂时无法内嵌预览，可用默认应用打开。'
        except Exception as exc:error=str(exc)
        self.signals.loaded.emit(self.token,image,error)


_IMAGE_POOL=QThreadPool()
_IMAGE_POOL.setMaxThreadCount(2)


class ImageCanvas(QGraphicsView):
    def __new__(cls,parent=None):
        from .native import create_canvas
        native=create_canvas(parent)
        return native if native is not None else super().__new__(cls)

    zoomChanged=Signal(str)
    loadFailed=Signal(str)
    def __init__(self,parent=None):
        super().__init__(parent)
        self.scene_=QGraphicsScene(self)
        self.setScene(self.scene_)
        self.item=QGraphicsPixmapItem()
        self.item.setTransformationMode(Qt.TransformationMode.SmoothTransformation)
        self.scene_.addItem(self.item)
        self.setFrameShape(QFrame.Shape.NoFrame)
        self.setRenderHints(QPainter.RenderHint.Antialiasing|QPainter.RenderHint.SmoothPixmapTransform)
        self.setDragMode(QGraphicsView.DragMode.ScrollHandDrag)
        self.setTransformationAnchor(QGraphicsView.ViewportAnchor.AnchorUnderMouse)
        self.setResizeAnchor(QGraphicsView.ViewportAnchor.AnchorViewCenter)
        self.fitted=True
        self.allow_upscale=False
        self.rotation=0
        self.setBackgroundBrush(QColor(COLORS["canvas"]))
        self.movie=None
        self.generation=0
        self.jobs={}
        self.path=None

    def load(self,path,thumbnail=None,source_size=None):
        self.clear();self.path=Path(path);self.fitted=True
        if thumbnail and Path(thumbnail).is_file():
            pix=QPixmap(str(thumbnail))
            if not pix.isNull():
                size=QSize(*(source_size or (0,0)))
                if not size.isValid() or size.isEmpty():
                    reader=QImageReader(str(path))
                    size=reader.size()
                    if reader.transformation() & QImageIOHandler.Transformation.TransformationRotate90:
                        size.transpose()
                if size.isValid() and not size.isEmpty():
                    # Keep scene coordinates in original-image pixels so the
                    # placeholder and decoded image share one fitted size.
                    self.item.setPixmap(pix)
                    self.item.setTransform(QTransform.fromScale(size.width()/pix.width(),size.height()/pix.height()))
                    self.scene_.setSceneRect(self.item.sceneBoundingRect())
                    self.fit_image()
        self.zoomChanged.emit('加载中')
        token=self.generation;job=ImageDecodeJob(path,token);self.jobs[token]=job
        job.signals.loaded.connect(self.decoded);_IMAGE_POOL.start(job)
        return True

    def decoded(self,token,image,error):
        self.jobs.pop(token,None)
        if token!=self.generation:return
        if image.isNull():
            self.loadFailed.emit(error or '这个格式暂时无法预览');return
        fitted=self.fitted
        old_width=max(1,self.item.sceneBoundingRect().width())
        self.item.setTransform(QTransform())
        self.item.setPixmap(QPixmap.fromImage(image));self.scene_.setSceneRect(self.item.sceneBoundingRect())
        if fitted:self.fit_image()
        else:self.scale(old_width/max(1,image.width()),old_width/max(1,image.width()));self._notify()
        if self.path and self.path.suffix.lower() in {'.gif','.webp'}:
            movie=QMovie(str(self.path))
            if movie.isValid() and movie.frameCount()>1:
                self.movie=movie;movie.frameChanged.connect(self._frame);movie.start()

    def _frame(self,_):
        if self.movie:
            self.item.setPixmap(self.movie.currentPixmap())

    def clear(self):
        self.generation=getattr(self,"generation",0)+1
        for job in getattr(self,"jobs",{}).values():job.cancelled=True
        if self.movie:
            self.movie.stop()
            self.movie.deleteLater()
            self.movie=None
        self.item.setPixmap(QPixmap())
        self.item.setTransform(QTransform())
        self.rotation=0
        self.resetTransform()

    def fit_image(self):
        if not self.item.pixmap().isNull():
            self.resetTransform()
            self.rotate(self.rotation)
            self.fitInView(self.item.sceneBoundingRect().adjusted(-12,-12,12,12),Qt.AspectRatioMode.KeepAspectRatio)
            if not self.allow_upscale and abs(self.transform().m11())>1 and self.rotation%180==0:
                self.resetTransform()
                self.rotate(self.rotation)
            self.fitted=True
            self._notify()

    def actual_size(self):
        self.resetTransform()
        self.rotate(self.rotation)
        self.fitted=False
        self._notify()

    def zoom(self,factor):
        current=(self.transform().m11()**2+self.transform().m12()**2)**.5
        if .015<current*factor<32:
            self.scale(factor,factor)
            self.fitted=False
            self._notify()

    def rotate_image(self):
        self.rotation=(self.rotation+90)%360
        self.fit_image()

    def _notify(self):
        scale=(self.transform().m11()**2+self.transform().m12()**2)**.5
        self.zoomChanged.emit(f"{scale*100:.0f}%")

    def wheelEvent(self,event):
        self.zoom(1.15 if event.angleDelta().y()>0 else 1/1.15)
        event.accept()

    def resizeEvent(self,event):
        super().resizeEvent(event)
        if self.fitted:
            self.fit_image()

    def mouseDoubleClickEvent(self,event):
        self.actual_size() if self.fitted else self.fit_image()
        event.accept()

    def keyPressEvent(self,event):
        event.ignore()


class QuickImagePreview(QFrame):
    """Temporary image overlay inside the main window, without taking mouse focus."""
    def __init__(self,parent):
        super().__init__(parent)
        self.setObjectName('quickImagePreview')
        self.setStyleSheet('#quickImagePreview { background:#181a1e; border:1px solid #646b78; border-radius:8px; }')
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents,True)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        layout=QVBoxLayout(self);layout.setContentsMargins(8,8,8,8)
        self.canvas=ImageCanvas(self)
        self.canvas.allow_upscale=True
        self.canvas.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        layout.addWidget(self.canvas)
        self.error=QLabel(self)
        self.error.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.error.setWordWrap(True)
        self.error.hide();layout.addWidget(self.error)
        self.canvas.loadFailed.connect(self.load_failed)
        self.hide()

    def reposition(self):
        bounds=self.parentWidget().rect()
        width=round(bounds.width()*.72);height=round(bounds.height()*.78)
        self.setGeometry((bounds.width()-width)//2,(bounds.height()-height)//2,width,height)

    def show_image(self,path,thumbnail=None):
        self.error.hide();self.canvas.show();self.reposition()
        self.show();self.raise_();self.canvas.load(path,thumbnail)

    def load_failed(self,message):
        self.canvas.hide();self.error.setText(message);self.error.show()

    def release(self):
        self.hide();self.canvas.clear()


class PreviewDialog(QWidget):
    exitRequested=Signal()
    currentChanged=Signal(int)
    metadataRequested=Signal(int)
    def __init__(self,catalog,rows,current=0,parent=None):
        super().__init__(parent)
        self.catalog=catalog
        self.rows=rows
        self.position=current
        self.setObjectName("previewPane")
        self.setMinimumSize(0,0)
        layout=QVBoxLayout(self)
        layout.setContentsMargins(4,4,4,4)
        layout.setSpacing(4)
        top=DragBar()
        self.title_bar=top
        top.setObjectName("previewToolbar")
        top.setFixedHeight(34)
        bar=QHBoxLayout(top)
        bar.setContentsMargins(6,3,6,3)
        bar.setSpacing(4)
        bar.addWidget(tool("back","返回素材 · Esc / Space",self.request_close))
        self.title=QLabel()
        self.title.setSizePolicy(QSizePolicy.Policy.Expanding,QSizePolicy.Policy.Preferred)
        self.counter=QLabel()
        self.counter.setObjectName("muted")
        self.title.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents,True)
        self.counter.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents,True)
        bar.addWidget(self.title,1)
        bar.addWidget(self.counter)
        bar.addSpacing(6)
        self.favorite=tool("heart","收藏 / 取消收藏",self.toggle_favorite)
        bar.addWidget(self.favorite)
        bar.addWidget(tool("folder","在文件夹中显示",self.reveal))
        bar.addWidget(tool("export","用默认应用打开",self.open_external))
        
        layout.addWidget(top)
        self.stack=QStackedWidget()
        layout.addWidget(self.stack,1)
        self.canvas=ImageCanvas()
        self.stack.addWidget(self.canvas)
        self.unsupported=QWidget()
        ul=QVBoxLayout(self.unsupported)
        ul.addStretch()
        self.file_symbol=QLabel()
        self.file_symbol.setAlignment(Qt.AlignmentFlag.AlignCenter)
        ul.addWidget(self.file_symbol)
        self.fallback=QLabel()
        self.fallback.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.fallback.setWordWrap(True)
        ul.addWidget(self.fallback)
        external=QPushButton("使用默认应用打开")
        external.setObjectName("secondary")
        external.clicked.connect(self.open_external)
        ul.addWidget(external,0,Qt.AlignmentFlag.AlignHCenter)
        ul.addStretch()
        self.stack.addWidget(self.unsupported)
        self.canvas.loadFailed.connect(self.image_load_failed)
        footer=QFrame()
        footer.setObjectName("previewFooter")
        footer.setFixedHeight(34)
        self.footer=footer
        foot=QHBoxLayout(footer)
        foot.setContentsMargins(8,3,6,3)
        foot.setSpacing(4)
        self.details=QLabel()
        self.details.setObjectName("muted")
        foot.addWidget(self.details,1)
        self.image_tools=QWidget()
        tools=QHBoxLayout(self.image_tools)
        tools.setContentsMargins(0,0,0,0)
        tools.setSpacing(2)
        minus=QPushButton("−")
        minus.clicked.connect(lambda:self.canvas.zoom(1/1.2))
        tools.addWidget(minus)
        self.zoom_label=QLabel("100%")
        self.zoom_label.setFixedWidth(44)
        self.zoom_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        tools.addWidget(self.zoom_label)
        plus=QPushButton("+")
        plus.clicked.connect(lambda:self.canvas.zoom(1.2))
        tools.addWidget(plus)
        fit=QPushButton("适应")
        fit.clicked.connect(self.canvas.fit_image)
        tools.addWidget(fit)
        actual=QPushButton("1:1")
        actual.clicked.connect(self.canvas.actual_size)
        tools.addWidget(actual)
        rotate=QPushButton("旋转")
        rotate.clicked.connect(self.canvas.rotate_image)
        tools.addWidget(rotate)
        self.canvas.zoomChanged.connect(self.zoom_label.setText)
        foot.addWidget(self.image_tools)
        foot.addSpacing(6)
        self.previous=tool("back","上一项 · ←",lambda:self.navigate(-1))
        self.next=tool("chevron","下一项 · →",lambda:self.navigate(1))
        foot.addWidget(self.previous)
        foot.addWidget(self.next)
        layout.addWidget(footer)
        for button in self.findChildren(QToolButton):
            button.setFixedSize(28,26)
            button.setIconSize(QSize(16,16))
        for button in self.image_tools.findChildren(QPushButton):
            button.setFixedHeight(26)
            button.setMinimumWidth(28)
        self.show_current()

    def show_current(self):
        self.canvas.clear()
        old=self.rows[self.position]
        row=self.catalog.asset(old["id"]) or old
        self.rows[self.position]=row
        self.row=row
        path=self.catalog.path_for(row)
        self.title.setText(row["name"])
        self.title.setToolTip(str(path))
        self.counter.setText(f"{self.position+1} / {len(self.rows)}")
        self.favorite.setIcon(icon("heart",COLORS["accent"] if row["favorite"] else COLORS["muted"]))
        self.details.setText(f"{row['ext'].upper()}   ·   {human_size(row['size'])}"+(f"   ·   {row['width']} × {row['height']}" if row["width"] else ""))
        self.previous.setEnabled(self.position>0)
        self.next.setEnabled(self.position<len(self.rows)-1)
        self.image_tools.hide()
        self.file_symbol.setPixmap(icon("file",size=64).pixmap(64,64))
        self.fallback.setText(KIND_NAMES.get(row["kind"],"文件")+" · "+row["ext"].upper()+"\n\n此格式可管理、标记、检索，并使用默认应用查看。")
        self.stack.setCurrentWidget(self.unsupported)
        if not path or not path.is_file():
            self.file_symbol.setPixmap(icon("warning",size=64).pixmap(64,64))
            self.fallback.setText("原文件暂不可访问\n\n请检查磁盘连接或重新定位映射文件夹。")
        elif row["kind"] in {"image","vector","design"}:
            thumbnail=self.catalog.data_dir/"thumbs"/row["thumb"] if row["thumb"] else None
            if self.canvas.load(path,thumbnail,(row['width'],row['height'])):
                self.stack.setCurrentWidget(self.canvas)
                self.image_tools.show()
        self.currentChanged.emit(row["id"])

    def image_load_failed(self,message):
        self.fallback.setText(message);self.stack.setCurrentWidget(self.unsupported);self.image_tools.hide()

    def navigate(self,step):
        new=self.position+step
        if 0<=new<len(self.rows):
            self.position=new
            self.show_current()

    def toggle_favorite(self):
        self.metadataRequested.emit(self.row["id"])
        self.row=self.catalog.asset(self.row["id"])
        self.favorite.setIcon(icon("heart",COLORS["accent"] if self.row["favorite"] else COLORS["muted"]))

    def open_external(self):
        path=self.catalog.path_for(self.row)
        if path and path.exists():
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(path)))

    def reveal(self):
        path=self.catalog.path_for(self.row)
        if path:
            from .operations import reveal_file
            reveal_file(path)

    def keyPressEvent(self,event):
        key=event.key()
        editable=False
        if key==Qt.Key.Key_Escape or key==Qt.Key.Key_Space and not editable:
            self.request_close()
        elif key==Qt.Key.Key_Right and not editable:
            self.navigate(1)
        elif key==Qt.Key.Key_Left and not editable:
            self.navigate(-1)
        elif key==Qt.Key.Key_0 and not editable:
            self.canvas.fit_image()
        elif key==Qt.Key.Key_1 and not editable:
            self.canvas.actual_size()
        elif key in (Qt.Key.Key_Plus,Qt.Key.Key_Equal):
            self.canvas.zoom(1.2)
        elif key==Qt.Key.Key_Minus:
            self.canvas.zoom(1/1.2)
        else:
            super().keyPressEvent(event)

    def request_close(self):
        self.exitRequested.emit()

    def release(self):
        self.canvas.clear()

    def refresh_metadata(self):
        row=self.catalog.asset(self.row['id'])
        if row:self.row=row;self.favorite.setIcon(icon('heart',COLORS['accent'] if row['favorite'] else COLORS['muted']))

    def closeEvent(self,event):
        self.release();self.exitRequested.emit();event.accept()
