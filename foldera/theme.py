from pathlib import Path
from PySide6.QtCore import QByteArray, Qt
from PySide6.QtGui import QColor, QIcon, QPainter, QPixmap, QPalette
from PySide6.QtSvg import QSvgRenderer

DARK = {"bg":"#242628","panel":"#282a2d","card":"#2c2e31","hover":"#35383c","line":"#383b3e","text":"#e4e4e4","muted":"#a1a3a5","accent":"#397fee","selected":"#3278e8","canvas":"#202224"}
LIGHT = {"bg":"#f3f4f7","panel":"#ffffff","card":"#ffffff","hover":"#e8eaf1","line":"#dfe2eb","text":"#242735","muted":"#737b90","accent":"#7359d7","selected":"#ece6ff","canvas":"#e8eaf0"}
COLORS = DARK.copy()
PATHS = {
 "brand": '<rect x="2" y="2" width="20" height="20" rx="5"/><path d="M6 16l5-9 3 6 4-3M6 18h12"/>',
 "menu": '<path d="M5 6h14M5 12h14M5 18h14"/>',
 "minimize": '<path d="M6 12h12"/>',
 "maximize": '<rect x="6" y="6" width="12" height="12" rx="1"/>',
 "grid": '<rect x="3" y="3" width="7" height="7" rx="1.3"/><rect x="14" y="3" width="7" height="7" rx="1.3"/><rect x="3" y="14" width="7" height="7" rx="1.3"/><rect x="14" y="14" width="7" height="7" rx="1.3"/>',
 "list": '<path d="M8 6h13M8 12h13M8 18h13M3 6h.01M3 12h.01M3 18h.01"/>',
 "folder": '<path d="M3 7a2 2 0 012-2h5l2 2h7a2 2 0 012 2v10a2 2 0 01-2 2H5a2 2 0 01-2-2z"/>',
 "heart": '<path d="M20.8 4.6a5.5 5.5 0 00-7.8 0l-1 1-1-1a5.5 5.5 0 00-7.8 7.8L12 21l8.8-8.6a5.5 5.5 0 000-7.8z"/>',
 "clock": '<circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/>',
 "tag": '<path d="M20 13l-7 7a2 2 0 01-3 0l-8-8V3h9l9 8a1.5 1.5 0 010 2z"/><circle cx="7" cy="7" r="1"/>',
 "trash": '<path d="M3 6h18M9 6V3h6v3M6 6l1 15h10l1-15M10 10v7M14 10v7"/>',
 "search": '<circle cx="10.5" cy="10.5" r="6.5"/><path d="M16 16l5 5"/>',
 "plus": '<path d="M12 5v14M5 12h14"/>',
 "sync": '<path d="M20 7v5h-5M4 17v-5h5M6 7a7 7 0 0112-2l2 2M4 17l2 2a7 7 0 0012-2"/>',
 "settings": '<path d="M12 3v3M12 18v3M3 12h3M18 12h3M5.6 5.6l2 2M16.4 16.4l2 2M5.6 18.4l2-2M16.4 7.6l2-2"/><circle cx="12" cy="12" r="5"/>',
 "more": '<circle cx="5" cy="12" r="1"/><circle cx="12" cy="12" r="1"/><circle cx="19" cy="12" r="1"/>',
 "chevron": '<path d="M9 5l7 7-7 7"/>',
 "back": '<path d="M15 5l-7 7 7 7"/>',
 "down": '<path d="M5 9l7 7 7-7"/>',
 "close": '<path d="M6 6l12 12M6 18L18 6"/>',
 "info": '<circle cx="12" cy="12" r="9"/><path d="M12 11v6M12 7h.01"/>',
 "link": '<path d="M10 13a5 5 0 007 0l3-3a5 5 0 00-7-7l-2 2M14 11a5 5 0 00-7 0l-3 3a5 5 0 007 7l2-2"/>',
 "export": '<path d="M12 16V3M7 8l5-5 5 5M4 15v6h16v-6"/>',
 "image": '<rect x="3" y="3" width="18" height="18" rx="3"/><circle cx="8" cy="8" r="1.5"/><path d="M3 17l5-5 4 4 4-6 5 6"/>',
 "file": '<path d="M14 2H5v20h14V7zM14 2v5h5M8 12h8M8 16h6"/>',
 "star": '<path d="M12 2l3 6 7 1-5 5 1 7-6-3-6 3 1-7-5-5 7-1z"/>',
 "check": '<path d="M5 12l4 4L19 6"/>',
 "filter": '<path d="M4 6h16M7 12h10M10 18h4"/>',
 "duplicate": '<rect x="8" y="8" width="13" height="13" rx="2"/><path d="M16 8V3H3v13h5"/>',
 "warning": '<path d="M12 3l10 18H2zM12 9v5M12 17h.01"/>',
 "play": '<path d="M8 4l13 8-13 8z"/>',
 "pause": '<path d="M8 4v16M16 4v16"/>',
 "zoom": '<circle cx="10" cy="10" r="7"/><path d="M15 15l6 6M10 6v8M6 10h8"/>',
 "undo": '<path d="M3 10h11a6 6 0 010 12M3 10l5-5M3 10l5 5"/>',
 "pin": '<path d="M8 3h8l-1 6 4 4H5l4-4zM12 13v9"/>',
}

def icon(name,color=None,size=20):
    if name=='brand':
        artwork=Path(__file__).resolve().parent.parent/'assets/app-icon.png'
        if artwork.is_file():return QIcon(str(artwork))
    color=color or COLORS["muted"]
    body=PATHS.get("star" if name=="star-filled" else name,PATHS["file"])
    fill=color if name=="star-filled" else "none"
    svg=f'<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="{fill}" stroke="{color}" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round">{body}</svg>'
    pix=QPixmap(size*2,size*2)
    pix.fill(Qt.GlobalColor.transparent)
    painter=QPainter(pix)
    QSvgRenderer(QByteArray(svg.encode())).render(painter)
    painter.end()
    pix.setDevicePixelRatio(2)
    return QIcon(pix)

def stylesheet(light=False):
    COLORS.update(LIGHT if light else DARK)
    c=COLORS
    arrow=Path(__file__).with_name("down.svg").as_posix()
    branch_closed=Path(__file__).with_name("branch_closed.svg").as_posix()
    from PySide6.QtWidgets import QApplication
    app=QApplication.instance()
    if app:
        palette=QPalette()
        for role,key in [(QPalette.ColorRole.Window,"bg"),(QPalette.ColorRole.WindowText,"text"),(QPalette.ColorRole.Base,"panel"),(QPalette.ColorRole.AlternateBase,"card"),(QPalette.ColorRole.Text,"text"),(QPalette.ColorRole.Button,"panel"),(QPalette.ColorRole.ButtonText,"text"),(QPalette.ColorRole.Highlight,"selected"),(QPalette.ColorRole.HighlightedText,"accent"),(QPalette.ColorRole.PlaceholderText,"muted")]:palette.setColor(role,QColor(c[key]))
        app.setPalette(palette)
    return f"""
    * {{ font-family: 'Microsoft YaHei UI', 'Segoe UI'; font-size: 13px; }}
    QWidget {{ color:{c['text']}; background:{c['bg']}; }}
    QMainWindow, QDialog {{ background:{c['bg']}; }}
    QLabel {{ background:transparent; }}
    QLabel#muted {{ color:{c['muted']}; }}
    QLabel#title {{ font-size:23px; font-weight:650; }}
    QLabel#section {{ font-size:11px; color:{c['muted']}; font-weight:600; }}
    QFrame#sidebar, QFrame#inspector {{ background:{c['panel']}; }}
    QFrame#sidebar {{ border-right:1px solid {c['line']}; }}
    QFrame#inspector {{ border-left:1px solid {c['line']}; }}
    QFrame#toolbar {{ border-bottom:1px solid {c['line']}; }}
    QFrame#bottom {{ border-top:1px solid {c['line']}; }}
    QPushButton, QToolButton {{ background:transparent; border:1px solid transparent; border-radius:6px; padding:6px 9px; }}
    QWidget#previewPane {{ background:{c['canvas']}; }}
    QFrame#previewToolbar, QFrame#previewFooter {{ background:{c['bg']}; border:1px solid {c['line']}; border-radius:5px; }}
    QWidget#previewPane QToolButton, QWidget#previewPane QPushButton {{ border-radius:4px; padding:0 6px; }}
    QPushButton:hover, QToolButton:hover {{ background:{c['hover']}; }}
    QPushButton:pressed, QToolButton:pressed, QToolButton:checked {{ background:{c['selected']}; color:{c['accent']}; }}
    QPushButton:disabled, QToolButton:disabled {{ color:{c['muted']}; }}
    QPushButton#primary {{ background:{c['accent']}; color:#ffffff; font-weight:600; padding:9px 15px; }}
    QPushButton#primary:hover {{ background:#4a8df8; }}
    QPushButton#secondary {{ border:1px solid {c['line']}; padding:8px 13px; background:{c['panel']}; }}
    QLineEdit, QPlainTextEdit, QTextEdit, QSpinBox, QComboBox {{ background:{c['panel']}; border:1px solid {c['line']}; border-radius:6px; padding:7px 9px; selection-background-color:{c['selected']}; }}
    QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus {{ border-color:{c['accent']}; }}
    QLineEdit#search {{ background:{c['card']}; border:1px solid {c['line']}; padding:9px 12px; }}
    QLineEdit#assetName {{ background:transparent; border:0; padding:2px 0; font-size:15px; font-weight:600; }}
    QComboBox {{ min-height:18px; padding-right:22px; }}
    QComboBox::drop-down {{ border:0; width:20px; }}
    QComboBox::down-arrow {{ image:url("{arrow}"); width:12px; height:12px; }}
    QComboBox QAbstractItemView {{ border:1px solid {c['line']}; selection-background-color:{c['selected']}; padding:5px; }}
    QTreeWidget {{ border:0; background:transparent; outline:none; }}
    QTreeWidget::item {{ height:35px; border-radius:4px; padding-left:3px; }}
    QTreeWidget::item:hover {{ background:{c['hover']}; }}
    QTreeWidget::item:selected {{ background:{c['selected']}; color:#ffffff; }}
    QTreeWidget::branch {{ background:transparent; }}
    QTreeWidget::branch:has-children:closed {{ image:url("{branch_closed}"); }}
    QTreeWidget::branch:has-children:open {{ image:url("{arrow}"); }}
    QTreeWidget#navigationTree::item {{ border-radius:0; }}
    QTreeWidget#navigationTree::item:hover, QTreeWidget#navigationTree::item:selected {{ background:transparent; }}
    QListView {{ background:transparent; border:0; outline:none; }}
    QScrollArea {{ background:transparent; border:0; }}
    QScrollArea>QWidget>QWidget {{ background:transparent; }}
    QSplitter::handle {{ background:{c['line']}; width:1px; }}
    QScrollBar:vertical {{ background:transparent; width:8px; margin:2px; }}
    QScrollBar::handle:vertical {{ background:{c['line']}; border-radius:3px; min-height:35px; }}
    QScrollBar::handle:vertical:hover {{ background:{c['muted']}; }}
    QScrollBar:horizontal {{ background:transparent; height:8px; }}
    QScrollBar::handle:horizontal {{ background:{c['line']}; border-radius:3px; min-width:35px; }}
    QScrollBar::add-line, QScrollBar::sub-line {{ height:0; width:0; }}
    QScrollBar::add-page, QScrollBar::sub-page {{ background:transparent; }}
    QMenu {{ background:{c['panel']}; border:1px solid {c['line']}; border-radius:7px; padding:6px; }}
    QMenu::item {{ padding:8px 30px 8px 12px; border-radius:4px; }}
    QMenu::item:selected {{ background:{c['selected']}; }}
    QMenu::separator {{ height:1px; background:{c['line']}; margin:5px; }}
    QMenuBar {{ background:{c['panel']}; }}
    QMenuBar::item:selected {{ background:{c['selected']}; }}
    QToolTip {{ background:{c['panel']}; color:{c['text']}; border:1px solid {c['line']}; padding:7px; }}
    QSlider::groove:horizontal {{ height:3px; background:{c['line']}; border-radius:1px; }}
    QSlider::handle:horizontal {{ background:{c['muted']}; width:11px; margin:-4px 0; border-radius:5px; }}
    QSlider::sub-page:horizontal {{ background:{c['accent']}; }}
    QProgressBar {{ background:{c['card']}; border:0; border-radius:2px; height:3px; }}
    QProgressBar::chunk {{ background:{c['accent']}; border-radius:2px; }}
    QCheckBox {{ spacing:8px; padding:4px 0; }}
    QFrame#toolbar QComboBox {{ min-height:18px; padding:4px 20px 4px 10px; border-radius:4px; }}
    QFrame#toolbar QPushButton#filterChip {{ border:1px solid {c['line']}; border-radius:4px; padding:5px 10px; }}
    QLineEdit#search {{ padding:5px 8px; border-radius:4px; }}
    QToolButton#window_close:hover {{ background:#c84444; }}
    QToolButton#window_minimize, QToolButton#window_maximize, QToolButton#window_close {{ border-radius:0; padding:0; }}
    QTreeWidget::item:selected {{ color:#ffffff; }}
    QDialogButtonBox {{ background:transparent; }}
    QTableWidget {{ background:{c['panel']}; gridline-color:{c['line']}; border:1px solid {c['line']}; selection-background-color:{c['selected']}; }}
    QHeaderView::section {{ background:{c['card']}; border:0; border-bottom:1px solid {c['line']}; padding:8px; color:{c['muted']}; }}
    """
