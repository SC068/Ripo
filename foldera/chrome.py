from PySide6.QtCore import Qt, Signal, QSize, QRectF
from PySide6.QtGui import QPainterPath, QRegion, QPainter, QPen, QColor
from PySide6.QtWidgets import QMainWindow, QFrame, QHBoxLayout, QPushButton, QToolButton
from .theme import icon, COLORS

class ResizeEdge(QFrame):
    def __init__(self,window,edges,cursor):
        super().__init__(window)
        self.edges=edges;self.origin=None;self.original=None
        self.setObjectName('resizeEdge');self.setCursor(cursor)
        self.setStyleSheet('QFrame#resizeEdge { background:transparent; border:0; }')
        self.setMouseTracking(True)
    def mousePressEvent(self,event):
        if event.button()!=Qt.MouseButton.LeftButton:return
        window=self.window()
        if window.isMaximized() or window.isFullScreen():return
        self.origin=event.globalPosition().toPoint();self.original=window.geometry()
        handle=window.windowHandle()
        if handle and handle.startSystemResize(self.edges):self.origin=None
        event.accept()
    def mouseMoveEvent(self,event):
        if self.origin is None:return
        window=self.window();delta=event.globalPosition().toPoint()-self.origin
        rect=self.original.adjusted(0,0,0,0)
        if self.edges & Qt.Edge.LeftEdge:rect.setLeft(min(rect.right()-window.minimumWidth()+1,rect.left()+delta.x()))
        if self.edges & Qt.Edge.RightEdge:rect.setRight(max(rect.left()+window.minimumWidth()-1,rect.right()+delta.x()))
        if self.edges & Qt.Edge.TopEdge:rect.setTop(min(rect.bottom()-window.minimumHeight()+1,rect.top()+delta.y()))
        if self.edges & Qt.Edge.BottomEdge:rect.setBottom(max(rect.top()+window.minimumHeight()-1,rect.bottom()+delta.y()))
        window.setGeometry(rect);event.accept()
    def mouseReleaseEvent(self,event):
        self.origin=None;self.original=None;event.accept()

class WindowOutline(QFrame):
    """Draw one continuous border with the same curve as the window mask."""
    def paintEvent(self,event):
        painter=QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(QPen(QColor('#65686c'),1))
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRoundedRect(QRectF(self.rect()).adjusted(.5,.5,-.5,-.5),5.5,5.5)


class FramelessWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowFlags(Qt.WindowType.Window | Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowMinMaxButtonsHint)
        edge=Qt.Edge;cursor=Qt.CursorShape
        self.resize_edges=[ResizeEdge(self,flags,shape) for flags,shape in [
            (edge.LeftEdge,cursor.SizeHorCursor),(edge.RightEdge,cursor.SizeHorCursor),
            (edge.TopEdge,cursor.SizeVerCursor),(edge.BottomEdge,cursor.SizeVerCursor),
            (edge.LeftEdge|edge.TopEdge,cursor.SizeFDiagCursor),(edge.RightEdge|edge.TopEdge,cursor.SizeBDiagCursor),
            (edge.LeftEdge|edge.BottomEdge,cursor.SizeBDiagCursor),(edge.RightEdge|edge.BottomEdge,cursor.SizeFDiagCursor)]]
        self.window_outline=WindowOutline(self)
        self.window_outline.setObjectName('windowOutline')
        self.window_outline.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents,True)
        self.window_outline.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.window_outline.setStyleSheet('QFrame#windowOutline { background:transparent; border:0; }')
    def toggle_maximized(self):
        self.showNormal() if self.isMaximized() else self.showMaximized()
    def update_resize_edges(self):
        if not hasattr(self,'resize_edges'):return
        # Clip the whole native window, including child panels, on Windows 10 too.
        if self.isFullScreen():
            self.clearMask()
        else:
            shape=QPainterPath()
            shape.addRoundedRect(QRectF(self.rect()),6,6)
            self.setMask(QRegion(shape.toFillPolygon().toPolygon()))
        w,h=self.width(),self.height();e=6;c=12
        bounds=[(0,c,e,max(0,h-2*c)),(w-e,c,e,max(0,h-2*c)),(c,0,max(0,w-2*c),e),(c,h-e,max(0,w-2*c),e),
                (0,0,c,c),(w-c,0,c,c),(0,h-c,c,c),(w-c,h-c,c,c)]
        for grip,rect in zip(self.resize_edges,bounds):
            grip.setGeometry(*rect);grip.setVisible(not self.isMaximized() and not self.isFullScreen());grip.raise_()
        if hasattr(self,"window_outline"):
            self.window_outline.setGeometry(self.rect());self.window_outline.setVisible(not self.isFullScreen());self.window_outline.raise_()
    def resizeEvent(self,event):
        super().resizeEvent(event);self.update_resize_edges()
    def changeEvent(self,event):
        super().changeEvent(event)
        from PySide6.QtCore import QEvent
        if event.type()==QEvent.Type.WindowStateChange:self.update_resize_edges()
    def showEvent(self,event):
        super().showEvent(event)
        import sys
        if sys.platform=='win32':
            import ctypes
            from ctypes import wintypes
            user=ctypes.windll.user32
            get_style=user.GetWindowLongPtrW;get_style.argtypes=[wintypes.HWND,ctypes.c_int];get_style.restype=ctypes.c_ssize_t
            set_style=user.SetWindowLongPtrW;set_style.argtypes=[wintypes.HWND,ctypes.c_int,ctypes.c_ssize_t];set_style.restype=ctypes.c_ssize_t
            user.SetWindowPos.argtypes=[wintypes.HWND,wintypes.HWND,ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_int,wintypes.UINT]
            hwnd=int(self.winId());style=get_style(hwnd,-16);resizable=style | 0x00040000 | 0x00020000 | 0x00010000
            if resizable!=style:
                set_style(hwnd,-16,resizable);user.SetWindowPos(hwnd,None,0,0,0,0,0x0037)
            if __import__('PySide6.QtWidgets',fromlist=['QApplication']).QApplication.platformName()=='windows':
                from .windows_identity import configure_window
                configure_window(hwnd)
        self.update_resize_edges()
    def nativeEvent(self,event_type,message):
        import sys
        if sys.platform=='win32':
            import ctypes
            from ctypes import wintypes
            msg=wintypes.MSG.from_address(int(message))
            if msg.message==0x0083:return True,0
            if msg.message==0x0084 and not self.isMaximized() and not self.isFullScreen():
                x=ctypes.c_short(msg.lParam & 0xffff).value;y=ctypes.c_short((msg.lParam >> 16) & 0xffff).value
                rect=wintypes.RECT();user=ctypes.windll.user32
                user.GetWindowRect.argtypes=[wintypes.HWND,ctypes.POINTER(wintypes.RECT)]
                if user.GetWindowRect(int(self.winId()),ctypes.byref(rect)):
                    edge=max(6,round(6*self.devicePixelRatioF()));corner=max(12,round(12*self.devicePixelRatioF()))
                    left,right=0<=x-rect.left<edge,0<=rect.right-x<=edge
                    top,bottom=0<=y-rect.top<edge,0<=rect.bottom-y<=edge
                    near_left,near_right=x<rect.left+corner,x>=rect.right-corner
                    near_top,near_bottom=y<rect.top+corner,y>=rect.bottom-corner
                    hit=13 if (left and near_top) or (top and near_left) else 14 if (right and near_top) or (top and near_right) else 16 if (left and near_bottom) or (bottom and near_left) else 17 if (right and near_bottom) or (bottom and near_right) else 10 if left else 11 if right else 12 if top else 15 if bottom else 0
                    if hit:return True,hit
        return super().nativeEvent(event_type,message)

class DragBar(QFrame):
    def mousePressEvent(self,event):
        if event.button() == Qt.MouseButton.LeftButton and self.window().windowHandle():
            self.window().windowHandle().startSystemMove()
            event.accept()
    def mouseDoubleClickEvent(self,event):
        if event.button() == Qt.MouseButton.LeftButton:
            self.window().toggle_maximized()
            event.accept()

class WindowControls(DragBar):
    def __init__(self,parent=None):
        super().__init__(parent)
        self.setFixedHeight(53)
        row=QHBoxLayout(self);row.setContentsMargins(0,0,0,0);row.setSpacing(0);row.addStretch()
        for name,tip,callback in [('minimize','最小化',lambda:self.window().showMinimized()),('maximize','最大化 / 还原',lambda:self.window().toggle_maximized()),('close','关闭',lambda:self.window().close())]:
            button=QToolButton(self);button.setObjectName('window_'+name);button.setIcon(icon(name));button.setFixedSize(48,45);button.setToolTip(tip);button.clicked.connect(callback);row.addWidget(button)

class BrandHeader(DragBar):
    clicked=Signal()
    menuRequested=Signal()
    def __init__(self):
        super().__init__();self.setFixedHeight(57)
        row=QHBoxLayout(self);row.setContentsMargins(10,0,7,0);row.setSpacing(6)
        self.brand=QPushButton('Ripo');self.brand.setIcon(icon('brand','#68a6ff',28));self.brand.setIconSize(QSize(28,28));self.brand.setStyleSheet('font-size:20px;font-weight:600;padding:4px 0;text-align:left;');self.brand.clicked.connect(self.clicked)
        row.addWidget(self.brand);row.addStretch()
        menu=QToolButton();menu.setIcon(icon('menu'));menu.setToolTip('应用菜单');menu.clicked.connect(self.menuRequested);row.addWidget(menu)
    def set_library(self,library):
        self.brand.setToolTip(('当前素材库：'+library['name']+'\n点击切换素材库') if library else '打开素材库')
