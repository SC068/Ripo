import json
import os
import shutil
import time
from pathlib import Path
from PySide6.QtCore import Qt,QTimer,QSettings,QFileSystemWatcher,QUrl,QSize,QRect,QItemSelectionModel,Signal,QThread
from PySide6.QtGui import QUndoGroup,QAction,QKeySequence,QUndoStack,QDesktopServices,QShortcut,QPixmap
from PySide6.QtWidgets import (QMainWindow,QApplication,QWidget,QFrame,QVBoxLayout,QHBoxLayout,QLabel,QPushButton,QToolButton,QLineEdit,QComboBox,QSplitter,QStackedWidget,QSlider,QTreeWidgetItem,QHeaderView,QFileDialog,QMenu,QDialog,QDialogButtonBox,QFormLayout,QSpinBox,QProgressBar,QSizePolicy,QAbstractItemView,QStyleOptionViewItem,QStyle,QSystemTrayIcon,QMessageBox,QColorDialog,QCheckBox)
from .config import APP_NAME,KIND_NAMES,human_size,canonical
from .store import Catalog
from .scanner import Indexer
from .models import AssetModel,AssetView,AssetDelegate,ThumbnailCache,NavigationTree,ASSET_ROLE
from .inspector import Inspector
from .preview import PreviewDialog,QuickImagePreview,tool
from .operations import MetadataCommand,TagDialog,PreferencesDialog,rename_many,reveal_file,export_metadata,import_metadata,validate_filename
from .theme import COLORS,stylesheet,icon
from .widgets import LibraryCard,Notice,TextSheet,InfoSheet,WorkspaceSheet,InlineNameEditor
from .operations import ActionCommand,move_many,rename_directory,import_files,undo_import,TaskCancelled


class ExportWorker(QThread):
    progress=Signal(str)
    done=Signal(int,str)
    def __init__(self,plan,parent=None):
        super().__init__(parent)
        self.plan=plan
        self.cancelled=False
    def run(self):
        count=0
        error=""
        try:
            for src,dst in self.plan:
                if self.cancelled:break
                self.progress.emit("导出副本 · "+src.name)
                dst.parent.mkdir(parents=True,exist_ok=True)
                # Exclusive creation prevents accidental overwrite even if another process writes to the destination.
                created=False
                try:
                    source=src.open("rb")
                    try:
                        target=dst.open("xb")
                        created=True
                    except Exception:
                        source.close()
                        raise
                    with source,target:
                        while block:=source.read(1024*1024):
                            if self.cancelled:break
                            target.write(block)
                    if self.cancelled:
                        dst.unlink(missing_ok=True)
                        break
                except Exception:
                    if created:
                        try:dst.unlink(missing_ok=True)
                        except OSError:pass
                    raise
                shutil.copystat(src,dst)
                count+=1
        except Exception as exc:
            error=str(exc)
        self.done.emit(count,error)


class FileTaskWorker(QThread):
    done=Signal(object,str)
    progress=Signal(str)
    def __init__(self,data_dir,operation,parent=None):
        super().__init__(parent);self.data_dir=data_dir;self.operation=operation;self.cancelled=False;self.cancellable=False
    def run(self):
        catalog=None
        try:
            catalog=Catalog(self.data_dir)
            catalog.cancel_requested=lambda:self.cancelled
            catalog.report_progress=self.progress.emit
            self.done.emit(self.operation(catalog),'')
        except TaskCancelled:self.done.emit({'cancelled':True},'')
        except Exception as exc:self.done.emit(None,str(exc))
        finally:
            if catalog:catalog.close()


from .folder_ops import move_folders,delete_folders,top_folders
from .chrome import FramelessWindow,DragBar,WindowControls,BrandHeader

class MainWindow(FramelessWindow):
    closed=Signal()
    def __init__(self,data_dir):
        super().__init__()
        self.data_dir=Path(data_dir)
        self.catalog=Catalog(self.data_dir)
        self.settings=QSettings(str(self.data_dir/"settings.ini"),QSettings.Format.IniFormat)
        QApplication.instance().setStyleSheet(stylesheet(self.settings.value("theme","dark")=="light"))
        self.setAcceptDrops(True)
        self.setWindowTitle(APP_NAME+" · 文件夹映射素材管理")
        from .windows_identity import ICON_PATH
        from PySide6.QtGui import QIcon
        self.setWindowIcon(QIcon(str(ICON_PATH)))
        self.resize(1536,864)
        self.setMinimumSize(1060,680)
        stored=self.settings.value("active_library",None)
        roots=self.catalog.roots()
        self.active_library_id=(int(stored) if stored is not None and str(stored).isdigit() and any(r["id"]==int(stored) for r in roots) else (roots[0]["id"] if roots and stored is None else None))
        self.filters={"root_id":self.active_library_id or -1,"view":"all","sort":self.settings.value("sort","added"),"ascending":self.settings.value("ascending",False,type=bool)}
        self.scope_title="全部素材"
        self.nav_key=("view","all")
        self.history=[]
        self.history_index=-1
        self.refreshing=False
        self.worker=None
        self.export_worker=None
        self.preview_dialog=None
        self.quick_preview=None
        self.close_pending=False
        self.tray_icon=None
        self.exit_requested=False
        self.is_closed=False
        self.pending_scan=False
        self.scan_errors=[]
        self.directories=[]
        self.cache=ThumbnailCache(self.data_dir)
        self.undo_group=QUndoGroup(self)
        self.undo_stacks={}
        self.undo_stack=self.stack_for(self.active_library_id)
        self.undo_group.setActiveStack(self.undo_stack)
        self.io_worker=None
        self.task_queue=[]
        self._file_dialog=None
        self.scanning_library_id=None
        self.pending_select_paths=[]
        self.refresh_timer=QTimer(self)
        self.refresh_timer.setSingleShot(True)
        self.refresh_timer.setInterval(60)
        self.refresh_timer.timeout.connect(self.refresh)
        self.search_timer=QTimer(self)
        self.search_timer.setSingleShot(True)
        self.search_timer.setInterval(180)
        self.search_timer.timeout.connect(self.apply_search)
        self.watch_timer=QTimer(self)
        self.watch_timer.setSingleShot(True)
        self.watch_timer.setInterval(1600)
        self.watch_timer.timeout.connect(self.auto_scan)
        self.watcher=QFileSystemWatcher(self)
        self.watcher.directoryChanged.connect(lambda _:self.watch_timer.start())
        self.poll_timer=QTimer(self)
        self.poll_timer.timeout.connect(self.auto_scan)
        self.build_ui()
        self.build_menus()
        self.menuBar().hide()
        for action in self.menuBar().actions():
            if action.menu():self.addActions(action.menu().actions())
        self.build_shortcuts()
        self.notice=Notice(self.centralWidget())
        self.apply_settings()
        geometry=self.settings.value("geometry")
        if geometry:self.restoreGeometry(geometry)
        splitter=self.settings.value("splitter")
        if self.settings.value("ui_layout_version",0,type=int)==4 and splitter:self.splitter.restoreState(splitter)
        else:
            self.splitter.setSizes([265,949,322]);self.zoom_slider.setValue(182);self.settings.setValue("ui_layout_version",4)
        self.refresh()
        self.record_history()
        if self.active_library_id:QTimer.singleShot(300,self.scan)

    def dragEnterEvent(self,event):
        if event.mimeData().hasUrls() and not event.mimeData().hasFormat("application/x-foldera-assets"):event.acceptProposedAction()

    def dropEvent(self,event):
        if event.mimeData().hasUrls():
            self.map_dropped([u.toLocalFile() for u in event.mimeData().urls() if u.isLocalFile()])
            event.acceptProposedAction()

    def build_ui(self):
        central=QWidget()
        self.setCentralWidget(central)
        outer=QVBoxLayout(central)
        outer.setContentsMargins(0,0,0,0)
        outer.setSpacing(0)
        self.splitter=QSplitter(Qt.Orientation.Horizontal)
        self.splitter.setHandleWidth(1)
        self.splitter.setChildrenCollapsible(False)
        outer.addWidget(self.splitter,1)
        sidebar=QFrame()
        sidebar.setObjectName("sidebar")
        sidebar.setMinimumWidth(210)
        sidebar.setMaximumWidth(360)
        side=QVBoxLayout(sidebar)
        side.setContentsMargins(7,0,7,0)
        side.setSpacing(3)
        self.library_card=BrandHeader()
        self.library_card.clicked.connect(self.library_menu)
        self.library_card.menuRequested.connect(self.app_menu)
        side.addWidget(self.library_card)
        self.nav=NavigationTree()
        self.nav.setEditTriggers(QAbstractItemView.EditTrigger.NoEditTriggers)
        self.nav.setColumnCount(2)
        self.nav.header().setStretchLastSection(False)
        self.nav.header().setSectionResizeMode(0,QHeaderView.ResizeMode.Stretch)
        self.nav.header().setSectionResizeMode(1,QHeaderView.ResizeMode.Fixed)
        self.nav.setColumnWidth(1,64)
        self.nav.itemClicked.connect(self.navigate_item)
        self.nav.itemExpanded.connect(self.save_folder_expansion)
        self.nav.itemCollapsed.connect(self.save_folder_expansion)
        self.nav.customContextMenuRequested.connect(self.nav_menu)
        self.nav.assetsDropped.connect(self.handle_internal_drop)
        self.nav.foldersDropped.connect(self.drop_folders)
        self.nav.externalDrop.connect(self.map_dropped)
        side.addWidget(self.nav,1)
        self.sync_label=QLabel("本地素材库",sidebar)
        self.sync_label.hide()
        self.sync_button=tool("sync","重新扫描 · F5",self.scan_or_cancel)
        self.sync_button.setParent(sidebar);self.sync_button.hide()
        self.splitter.addWidget(sidebar)
        middle=QWidget()
        main=QVBoxLayout(middle)
        main.setContentsMargins(0,0,0,0)
        main.setSpacing(0)
        toolbar=DragBar()
        toolbar.setObjectName("toolbar")
        self.toolbar=toolbar
        bar=QVBoxLayout(toolbar)
        bar.setContentsMargins(0,0,0,0)
        bar.setSpacing(0)
        top_frame=DragBar()
        top_frame.setFixedHeight(54)
        top=QHBoxLayout(top_frame)
        top.setContentsMargins(12,0,16,0);top.setSpacing(5)
        self.back_button=tool("back","后退 · Alt+←",lambda:self.travel(-1))
        self.forward_button=tool("chevron","前进 · Alt+→",lambda:self.travel(1))
        top.addWidget(self.back_button);top.addWidget(self.forward_button)
        folder_icon=QLabel();folder_icon.setPixmap(icon('folder',size=18).pixmap(18,18));top.addWidget(folder_icon)
        self.heading=QLabel("全部素材");self.heading.setMinimumWidth(40);self.heading.setSizePolicy(QSizePolicy.Policy.Ignored,QSizePolicy.Policy.Preferred)
        top.addWidget(self.heading,1)
        self.header_zoom=QSlider(Qt.Orientation.Horizontal);self.header_zoom.setFixedWidth(80);self.header_zoom.setRange(132,340);self.header_zoom.setValue(182)
        self.header_zoom.valueChanged.connect(lambda value:self.zoom_slider.setValue(value))
        top.addWidget(self.header_zoom)
        self.inspector_toggle=tool("info","显示 / 隐藏详情面板 · Tab",self.toggle_inspector);self.inspector_toggle.setCheckable(True);self.inspector_toggle.setStyleSheet("QToolButton:checked { background:#35383c; }");self.inspector_toggle.setChecked(True);top.addWidget(self.inspector_toggle)
        self.search=QLineEdit();self.search.setObjectName("search");self.search.setFixedWidth(188);self.search.setFixedHeight(32);self.search.setPlaceholderText("搜索素材…")
        self.search.addAction(icon("search"),QLineEdit.ActionPosition.LeadingPosition);self.search.setClearButtonEnabled(True);self.search.textChanged.connect(lambda:self.search_timer.start());top.addWidget(self.search)
        self.fallback_controls=WindowControls();self.fallback_controls.hide();top.addWidget(self.fallback_controls)
        bar.addWidget(top_frame)
        filter_frame=QWidget();filter_frame.setFixedHeight(54)
        filters=QHBoxLayout(filter_frame);filters.setContentsMargins(17,4,16,13);filters.setSpacing(9)
        self.kind_combo=QComboBox();self.kind_combo.addItem("类型","")
        for key,name in KIND_NAMES.items():self.kind_combo.addItem(name,key)
        self.kind_combo.setFixedWidth(73);self.kind_combo.currentIndexChanged.connect(self.filter_controls);filters.addWidget(self.kind_combo)
        def chip(text,callback):
            button=QPushButton(text);button.setIcon(icon('down',size=12));button.setIconSize(QSize(12,12));button.setLayoutDirection(Qt.LayoutDirection.RightToLeft);button.setObjectName('filterChip');button.clicked.connect(callback);filters.addWidget(button);return button
        self.tags_filter_button=chip('标签',self.tag_filter_menu)
        self.color_button=chip('颜色',self.color_menu)
        self.dimensions_button=chip('尺寸',lambda:self.preset_filter_menu('min_width',[('不限',0),('宽度 ≥ 1000 px',1000),('宽度 ≥ 2000 px',2000),('宽度 ≥ 4000 px',4000)],self.dimensions_button))
        self.rating_combo=QComboBox();self.rating_combo.addItem('评分',0)
        for n in range(1,6):self.rating_combo.addItem('★'*n+' 及以上',n)
        self.rating_combo.setFixedWidth(73);self.rating_combo.currentIndexChanged.connect(self.filter_controls);filters.addWidget(self.rating_combo)
        self.file_size_button=chip('文件大小',lambda:self.preset_filter_menu('min_size',[('不限',0),('≥ 1 MB',1024**2),('≥ 10 MB',10*1024**2),('≥ 100 MB',100*1024**2)],self.file_size_button))
        self.date_button=chip('日期',lambda:self.preset_filter_menu('added_after',[('不限',0),('最近 7 天',time.time()-7*86400),('最近 30 天',time.time()-30*86400),('最近一年',time.time()-365*86400)],self.date_button))
        self.hierarchy_check=QCheckBox('按目录层级显示');self.hierarchy_check.setChecked(self.settings.value('folder_hierarchy',False,type=bool));self.hierarchy_check.setToolTip('只显示当前层的文件和直接子文件夹；取消后汇总后代素材。');self.hierarchy_check.toggled.connect(self.toggle_folder_hierarchy);filters.addWidget(self.hierarchy_check)
        self.pure_check=QCheckBox('纯净模式');self.pure_check.setChecked(self.settings.value('pure_mode',False,type=bool));self.pure_check.toggled.connect(self.toggle_pure_mode);filters.addWidget(self.pure_check)
        self.hide_subfolders_check=QCheckBox('不显示子文件夹');self.hide_subfolders_check.setChecked(self.settings.value('hide_subfolders',False,type=bool));self.hide_subfolders_check.setEnabled(self.hierarchy_check.isChecked());self.hide_subfolders_check.toggled.connect(self.toggle_hide_subfolders);filters.addWidget(self.hide_subfolders_check)
        self.clear_button=QPushButton('重置');self.clear_button.clicked.connect(self.clear_filters);filters.addWidget(self.clear_button)
        filters.addStretch()
        filters.addWidget(tool('more','排序与更多操作',self.sort_menu))
        self.sort_combo=QComboBox(toolbar)
        for title,key in [("加入时间","added"),("文件名称","name"),("修改时间","modified"),("文件大小","size"),("评分","rating"),("文件类型","type"),("像素尺寸","dimensions"),("随机顺序","random")]:self.sort_combo.addItem(title,key)
        self.sort_combo.setCurrentIndex(max(0,self.sort_combo.findData(self.filters['sort'])));self.sort_combo.currentIndexChanged.connect(self.filter_controls);self.sort_combo.hide()
        self.order_button=QToolButton(toolbar);self.order_button.setText('↑' if self.filters['ascending'] else '↓');self.order_button.clicked.connect(self.toggle_order);self.order_button.hide()
        self.filter_summary=QLabel(toolbar);self.filter_summary.hide()
        bar.addWidget(filter_frame)
        main.addWidget(toolbar)
        self.sheet=WorkspaceSheet()
        main.addWidget(self.sheet)
        self.center_stack=QStackedWidget()
        self.view=AssetView()
        self.model=AssetModel(self.catalog)
        self.delegate=AssetDelegate(self.cache,self.view)
        self.delegate.pure_mode=self.pure_check.isChecked()
        self.view.setModel(self.model)
        self.view.setItemDelegate(self.delegate)
        self.delegate.favoriteClicked.connect(self.toggle_one_favorite)
        self.view.selectionModel().selectionChanged.connect(self.selection_changed)
        self.view.doubleClicked.connect(lambda _:self.open_preview())
        self.view.previewRequested.connect(self.open_preview)
        self.view.quickPreviewRequested.connect(self.show_quick_preview)
        self.view.quickPreviewFinished.connect(self.close_quick_preview)
        self.view.customContextMenuRequested.connect(self.asset_menu)
        self.view.externalDrop.connect(self.map_dropped)
        self.view.externalFolderDrop.connect(self.map_dropped)
        self.view.foldersDropped.connect(self.drop_folders)
        self.view.assetsDropped.connect(self.handle_internal_drop)
        self.view.zoomRequested.connect(lambda delta:self.zoom_slider.setValue(self.zoom_slider.value()+delta))
        self.center_stack.addWidget(self.view)
        self.empty=self.create_empty()
        self.center_stack.addWidget(self.empty)
        main.addWidget(self.center_stack,1)
        self.splitter.addWidget(middle)
        self.inspector=Inspector(self.cache)
        self.inspector.editRequested.connect(self.edit_metadata)
        self.inspector.previewRequested.connect(self.open_preview)
        self.inspector.renameRequested.connect(self.rename_selection)
        self.inspector.revealRequested.connect(self.reveal_selection)
        self.splitter.addWidget(self.inspector)
        self.inspector.exportRequested.connect(self.export_copies)
        self.splitter.setSizes([265,949,322])
        self.splitter.setStretchFactor(1,1)
        bottom=QFrame()
        bottom.setObjectName("bottom")
        foot=QHBoxLayout(bottom)
        foot.setContentsMargins(282,4,18,4)
        bottom.setFixedHeight(39)
        self.status=QLabel("就绪")
        self.status.setObjectName("muted")
        self.status.hide()
        self.progress=QProgressBar()
        self.progress.setTextVisible(False)
        self.progress.setRange(0,0)
        self.progress.setFixedWidth(90)
        self.progress.setFixedHeight(3)
        self.progress.hide()
        foot.addWidget(self.progress)
        self.stop_button=QPushButton("停止")
        self.stop_button.clicked.connect(self.cancel_tasks)
        self.stop_button.hide()
        foot.addWidget(self.stop_button)
        self.count_label=QLabel()
        self.count_label.setObjectName("muted")
        foot.addWidget(self.count_label,1)
        foot.addSpacing(16)
        small=QLabel()
        small.setPixmap(icon("image",size=14).pixmap(14,14))
        foot.addWidget(small)
        self.zoom_slider=QSlider(Qt.Orientation.Horizontal)
        self.zoom_slider.setFixedWidth(115)
        self.zoom_slider.setRange(132,340)
        self.zoom_slider.setValue(self.settings.value("card_width",182,type=int))
        self.zoom_slider.valueChanged.connect(self.resize_cards)
        self.zoom_slider.valueChanged.connect(self.header_zoom.setValue)
        foot.addWidget(self.zoom_slider)
        self.size_label=QLabel()
        self.size_label.setFixedWidth(28)
        self.size_label.hide()
        foot.addWidget(tool("zoom","预览所选素材 · Space",self.open_preview))
        foot.addWidget(tool("maximize","最大化 / 还原",self.toggle_maximized))
        outer.addWidget(bottom)
        self.resize_cards(self.zoom_slider.value())


    def app_menu(self):
        menu=QMenu(self)
        menu.addAction(icon('folder'),'切换素材库',self.library_menu)
        menu.addSeparator()
        for action in self.menuBar().actions():
            if action.menu():menu.addMenu(action.menu())
        menu.exec(self.library_card.mapToGlobal(self.library_card.rect().bottomRight()))

    def tag_filter_menu(self):
        menu=QMenu(self);selected=self.filters.get('tags',[])
        def choose(name):
            self.filters['tags']=[] if name is None else [name];self.refresh()
        menu.addAction('全部标签',lambda:choose(None));menu.addSeparator()
        for tag in self.catalog.tags(self.active_library_id):
            action=menu.addAction(tag['name']+'  ('+str(tag['count'])+')');action.setCheckable(True);action.setChecked(tag['name'] in selected);action.triggered.connect(lambda checked=False,name=tag['name']:choose(name))
        if not self.catalog.tags(self.active_library_id):menu.addAction('当前库还没有标签').setEnabled(False)
        menu.exec(self.tags_filter_button.mapToGlobal(self.tags_filter_button.rect().bottomLeft()))

    def preset_filter_menu(self,key,options,anchor):
        menu=QMenu(self)
        for title,value in options:
            action=menu.addAction(title);action.setCheckable(True);action.setChecked(self.filters.get(key,0)==value)
            action.triggered.connect(lambda checked=False,value=value:(self.filters.update({key:value}),self.refresh()))
        menu.exec(anchor.mapToGlobal(anchor.rect().bottomLeft()))

    def sort_menu(self):
        menu=QMenu(self);menu.addSection('排序')
        for n in range(self.sort_combo.count()):
            action=menu.addAction(self.sort_combo.itemText(n));action.setCheckable(True);action.setChecked(n==self.sort_combo.currentIndex());action.triggered.connect(lambda checked=False,n=n:self.sort_combo.setCurrentIndex(n))
        menu.addSeparator();menu.addAction('升序 / 降序',self.toggle_order);menu.addAction('更多筛选条件',self.advanced_filters);menu.addAction('保存为智能文件夹',self.save_collection)
        menu.exec(self.toolbar.mapToGlobal(self.toolbar.rect().bottomRight()))

    def create_empty(self):
        widget=QWidget()
        layout=QVBoxLayout(widget)
        layout.setContentsMargins(50,30,50,30)
        layout.addStretch()
        symbol=QLabel()
        symbol.setPixmap(icon("folder",COLORS["accent"],76).pixmap(76,76))
        symbol.setAlignment(Qt.AlignmentFlag.AlignCenter)
        layout.addWidget(symbol)
        layout.addSpacing(18)
        self.empty_title=QLabel("打开文件夹，进入素材库")
        self.empty_title.setStyleSheet("font-size:24px;font-weight:600;")
        self.empty_title.setAlignment(Qt.AlignmentFlag.AlignCenter)
        layout.addWidget(self.empty_title)
        self.empty_description=QLabel("选择一个素材文件夹，开始浏览、筛选和整理。\n原文件留在原处，标签与灵感由Ripo管理。")
        self.empty_description.setObjectName("muted")
        self.empty_description.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.empty_description.setWordWrap(True)
        self.empty_description.setStyleSheet("line-height:1.7;color:"+COLORS["muted"]+";")
        layout.addWidget(self.empty_description)
        layout.addSpacing(18)
        self.empty_map=QPushButton("打开素材库")
        self.empty_map.setObjectName("primary")
        self.empty_map.clicked.connect(self.map_folder)
        layout.addWidget(self.empty_map,0,Qt.AlignmentFlag.AlignHCenter)
        self.empty_reset=QPushButton("清除筛选条件")
        self.empty_reset.clicked.connect(self.clear_filters)
        layout.addWidget(self.empty_reset,0,Qt.AlignmentFlag.AlignHCenter)
        self.demo_button=QPushButton("体验示例素材库  →")
        self.demo_button.clicked.connect(self.load_demo)
        layout.addWidget(self.demo_button,0,Qt.AlignmentFlag.AlignHCenter)
        layout.addStretch()
        label=QLabel("原地管理     /     标签整理     /     空格预览     /     快速检索")
        label.setObjectName("muted")
        label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        layout.addWidget(label)
        layout.addSpacing(25)
        return widget

    def build_menus(self):
        def add(menu,title,callback,shortcut=None,ico=None):
            action=QAction(icon(ico) if ico else __import__('PySide6.QtGui',fromlist=['QIcon']).QIcon(),title,self)
            action.triggered.connect(callback)
            if shortcut:action.setShortcut(QKeySequence(shortcut))
            menu.addAction(action);return action
        menu=self.menuBar().addMenu('文件')
        self.open_library_action=add(menu,'打开素材库…',self.map_folder,'Ctrl+O','folder')
        self.open_library_action.setShortcuts([QKeySequence('Ctrl+O'),QKeySequence('Ctrl+Shift+O')])
        add(menu,'切换素材库',self.library_menu)
        add(menu,'在资源管理器打开当前库',self.reveal_library)
        add(menu,'关闭当前素材库',self.close_library)
        menu.addSeparator()
        add(menu,'导出所选素材副本…',self.export_copies,'Ctrl+Shift+E','export')
        add(menu,'导出当前库元数据…',self.backup)
        add(menu,'导出当前视图元数据…',self.export_current_metadata)
        add(menu,'导入元数据…',self.import_saved_metadata)
        menu.addSeparator()
        add(menu,'偏好设置',self.preferences,'Ctrl+,','settings')
        add(menu,'关闭窗口（隐藏到托盘）',self.close,'Ctrl+W')
        edit=self.menuBar().addMenu('编辑')
        self.undo_action=self.undo_group.createUndoAction(self,'撤销');self.undo_action.setShortcut(QKeySequence('Ctrl+Z'));edit.addAction(self.undo_action)
        self.redo_action=self.undo_group.createRedoAction(self,'重做');self.redo_action.setShortcut(QKeySequence('Ctrl+Y'));edit.addAction(self.redo_action)
        self.undo_action.triggered.disconnect();self.redo_action.triggered.disconnect()
        self.undo_action.triggered.connect(self.route_undo);self.redo_action.triggered.connect(self.route_redo)
        edit.addSeparator()
        add(edit,'全选',self.select_all,'Ctrl+A')
        add(edit,'复制原文件',self.copy_files,'Ctrl+C')
        add(edit,'粘贴',self.paste,'Ctrl+V')
        add(edit,'复制文件路径',self.copy_paths,'Ctrl+Shift+C')
        edit.addSeparator()
        add(edit,'编辑标签',self.edit_tags,'Ctrl+T','tag')
        add(edit,'重命名',self.rename_selection,'F2')
        add(edit,'移动到文件夹…',self.move_selection)
        self.remove_action=add(edit,'移出素材库 / 恢复',self.remove_or_restore,'Delete','trash')
        view=self.menuBar().addMenu('视图')
        add(view,'搜索当前库',self.focus_search,'Ctrl+F','search')
        add(view,'详情面板',self.toggle_inspector,None,'info')
        add(view,'清除筛选',self.clear_filters,'Ctrl+L')
        tools=self.menuBar().addMenu('素材库')
        add(tools,'重新扫描',self.scan_or_cancel,'F5','sync')
        add(tools,'查找当前库的重复素材',self.find_duplicates,None,'duplicate')
        add(tools,'保存为智能集合',self.save_collection,None,'pin')
        tools.addSeparator()
        add(tools,'重命名当前库',self.rename_current_library)
        add(tools,'重新定位库文件夹…',lambda:self.relink_mapping(self.active_library_id))
        add(tools,'从最近记录移除当前库',lambda:self.unmap(self.active_library_id))
        add(tools,'查看扫描详情',self.show_scan_report)
        help_menu=self.menuBar().addMenu('帮助')
        add(help_menu,'操作与快捷键',self.show_help)
        add(help_menu,'体验示例库',self.load_demo)
        add(help_menu,'关于Ripo',self.about)

    def build_shortcuts(self):
        self.keys=[]
        self.typing_keys=[]
        def bind(key,callback):
            shortcut=QShortcut(QKeySequence(key),self)
            shortcut.activated.connect(callback)
            self.keys.append(shortcut)
            if key in ["Return","F","Tab","Esc",*[str(n) for n in range(6)]]:self.typing_keys.append(shortcut)
        bind("Alt+Left",lambda:self.travel(-1))
        bind("Alt+Right",lambda:self.travel(1))
        bind("Return",self.open_external)
        bind("F",self.favorite_selection)
        for n in range(6):bind(str(n),lambda v=n:self.rate_selection(v))
        bind("Tab",self.tab_inspector)
        bind("Esc",self.escape)
        QApplication.instance().focusChanged.connect(self.focus_changed)

    def focus_changed(self,old,new):
        for shortcut in self.typing_keys:shortcut.setEnabled(not self.text_focus())
        self.remove_action.setEnabled(not self.text_focus())

    def focus_search(self):
        if self.preview_dialog:self.close_preview()
        self.search.setFocus()
        self.search.selectAll()

    def select_all(self):
        focus=QApplication.focusWidget()
        if self.text_focus() and hasattr(focus,"selectAll"):focus.selectAll()
        else:self.view.selectAll()

    def route_undo(self):
        self.inspector.flush()
        focus=QApplication.focusWidget()
        if self.text_focus() and hasattr(focus,"undo"):focus.undo()
        else:self.undo_stack.undo()

    def route_redo(self):
        focus=QApplication.focusWidget()
        if self.text_focus() and hasattr(focus,"redo"):focus.redo()
        else:self.undo_stack.redo()

    def text_focus(self):
        from PySide6.QtWidgets import QPlainTextEdit,QTextEdit
        focus=QApplication.focusWidget()
        return isinstance(focus,(QLineEdit,QPlainTextEdit,QTextEdit,QSpinBox))

    def tab_inspector(self):
        if self.view.hasFocus():self.toggle_inspector()
        else:self.focusNextChild()

    def escape(self):
        if self.quick_preview and self.quick_preview.isVisible():self.close_quick_preview()
        elif self.preview_dialog:self.close_preview()
        elif self.sheet.isVisible():self.sheet.dismiss();self.view.setFocus()
        elif self.search.hasFocus() and self.search.text():self.search.clear()
        else:
            self.view.clearSelection()
            self.view.setFocus()

    def apply_settings(self):
        self.delegate.crop=self.settings.value("crop",False,type=bool)
        auto=self.settings.value("auto_scan",True,type=bool)
        self.poll_timer.setInterval(self.settings.value("scan_interval",60,type=int)*1000)
        self.poll_timer.start() if auto else self.poll_timer.stop()
        self.view.viewport().update()

    def apply_search(self):
        if self.is_closed:return
        self.filters["query"]=self.search.text().strip()
        self.refresh()

    def filter_controls(self):
        if self.refreshing:return
        self.filters.update(kind=self.kind_combo.currentData(),rating=self.rating_combo.currentData(),sort=self.sort_combo.currentData())
        self.settings.setValue("sort",self.filters["sort"])
        self.refresh()

    def toggle_order(self):
        self.filters["ascending"]=not self.filters.get("ascending",False)
        self.settings.setValue("ascending",self.filters["ascending"])
        self.order_button.setText("↑" if self.filters["ascending"] else "↓")
        self.refresh()

    def sync_controls(self):
        self.refreshing=True
        self.search.setText(self.filters.get("query",""))
        self.kind_combo.setCurrentIndex(max(0,self.kind_combo.findData(self.filters.get("kind",""))))
        self.rating_combo.setCurrentIndex(max(0,self.rating_combo.findData(self.filters.get("rating",0))))
        self.sort_combo.setCurrentIndex(max(0,self.sort_combo.findData(self.filters.get("sort","added"))))
        self.order_button.setText("↑" if self.filters.get("ascending") else "↓")
        self.refreshing=False
        self.search_timer.stop()

    def clear_filters(self):
        for key in ("query","kind","rating","color","extension","min_width","tags","min_size","added_after"):
            self.filters.pop(key,None)
        self.sync_controls()
        self.refresh()

    def color_menu(self):
        menu=QMenu(self)
        action=menu.addAction("全部颜色")
        action.triggered.connect(lambda:self.set_color(""))
        for name,value in [("红色","#e05252"),("橙色","#df934b"),("黄色","#dfc25b"),("绿色","#5b9b6c"),("青色","#4dabb5"),("蓝色","#5183c6"),("紫色","#9475c8"),("粉色","#d292ad"),("黑色","#252525"),("白色","#eeeeee")]:
            pix=QPixmap(16,16);pix.fill(__import__('PySide6.QtGui',fromlist=['QColor']).QColor(value))
            action=menu.addAction(__import__('PySide6.QtGui',fromlist=['QIcon']).QIcon(pix),name)
            action.triggered.connect(lambda checked=False,v=value:self.set_color(v))
        menu.exec(self.color_button.mapToGlobal(self.color_button.rect().bottomLeft()))

    def set_color(self,value):
        self.filters["color"]=value
        self.refresh()

    def advanced_filters(self):
        dialog=QDialog(self);dialog.setWindowTitle('更多筛选')
        form=QFormLayout(dialog);ext=QLineEdit(self.filters.get('extension',''));ext.setPlaceholderText('png、psd、glb…')
        width=QSpinBox();width.setRange(0,100000);width.setSuffix(' px');width.setValue(self.filters.get('min_width',0))
        form.addRow('文件格式',ext);form.addRow('最小宽度（0 不限）',width)
        buttons=QDialogButtonBox(QDialogButtonBox.StandardButton.Apply|QDialogButtonBox.StandardButton.Cancel)
        buttons.button(QDialogButtonBox.StandardButton.Apply).clicked.connect(dialog.accept);buttons.rejected.connect(dialog.reject);form.addRow(buttons)
        def apply():self.filters.update(extension=ext.text().strip().lower().lstrip('.'),min_width=width.value());self.refresh()
        self.sheet.present(dialog,apply)

    def resize_cards(self,value):
        self.delegate.card_width=value
        self.size_label.setText(str(value))
        self.settings.setValue("card_width",value)
        self.view.doItemsLayout()

    def toggle_inspector(self):
        visible=not self.inspector.isVisible()
        self.inspector.setVisible(visible)
        self.fallback_controls.setVisible(not visible)
        self.inspector_toggle.setChecked(visible)
        if self.preview_dialog:self.toolbar.setVisible(not visible)

    def toggle_folder_hierarchy(self,checked):
        self.settings.setValue('folder_hierarchy',checked)
        if self.preview_dialog:self.close_preview()
        self.view.clearSelection();self.refresh()

    def toggle_pure_mode(self,checked):
        self.settings.setValue('pure_mode',checked)
        self.delegate.pure_mode=checked
        self.view.doItemsLayout();self.view.viewport().update()

    def toggle_hide_subfolders(self,checked):
        self.settings.setValue('hide_subfolders',checked)
        self.refresh()

    def selected_content_folders(self):
        return [self.model.rows[i] for i in sorted({index.row() for index in self.view.selectedIndexes()}) if self.model.rows[i].get('is_folder')]

    def open_content_folder(self,data):
        if data['root_id']!=self.active_library_id:return
        self.filters['folder']=data['folder'];self.filters['view']='all';self.nav_key=('folder',self.active_library_id,data['folder']);self.scope_title=Path(data['folder']).name
        self.view.clearSelection();self.refresh();self.record_history();self.view.setFocus()

    def selected_rows(self):
        return [self.model.rows[i] for i in sorted({x.row() for x in self.view.selectedIndexes()}) if not self.model.rows[i].get("is_folder")]

    def selected_ids(self):return [r["id"] for r in self.selected_rows()]

    def refresh(self,rebuild_navigation=True):
        if self.close_pending or self.is_closed:return
        if getattr(self,"name_editor",None):return
        if getattr(self,"inline_editor",None) and self.inline_editor.hasFocus():return
        ids=[self.model.rows[index.row()]["id"] for index in self.view.selectedIndexes()]
        current=self.view.currentIndex().data(ASSET_ROLE)
        current_id=current['id'] if current else None
        scroll=self.view.verticalScrollBar().value()
        self.filters['root_id']=self.active_library_id or -1
        eligible=self.filters.get('view','all')=='all' and not self.filters.get('tags') and self.nav_key[0] in ('folder','view')
        self.hierarchy_check.setEnabled(eligible)
        self.filters['direct_children']=bool(eligible and self.hierarchy_check.isChecked())
        self.hide_subfolders_check.setEnabled(self.filters['direct_children'])
        self.filters['hide_subfolders']=bool(self.filters['direct_children'] and self.hide_subfolders_check.isChecked())
        library=self.current_library()
        self.view.drop_target={'type':'folder','root_id':self.active_library_id,'folder':self.filters['folder'],'path':str(Path(library['path'])/self.filters['folder'])} if library and self.filters.get('folder') else {'type':'section','key':'folders'}
        self.refreshing=True;self.model.load(self.filters)
        for i,row in enumerate(self.model.rows):
            if row['id'] in ids:
                idx=self.model.index(i);self.view.selectionModel().select(idx,QItemSelectionModel.SelectionFlag.Select)
                if row['id']==current_id:self.view.selectionModel().setCurrentIndex(idx,QItemSelectionModel.SelectionFlag.NoUpdate)
        self.view.verticalScrollBar().setValue(scroll)
        if rebuild_navigation:self.rebuild_navigation()
        self._navigation_scope=(self.active_library_id,self.nav_key)
        self.refreshing=False
        library=self.current_library();self.library_card.set_library(library)
        self.setWindowTitle((library['name']+' · ' if library else '')+APP_NAME)
        self.heading.setText((library['name']+'  ›  ' if library else '')+self.scope_title)
        self.heading.setToolTip(self.heading.text())
        active=[]
        if self.filters.get('tags'):active.append('标签：'+'、'.join(self.filters['tags']))
        if self.filters.get('color'):active.append('颜色：'+self.filters['color'])
        if self.filters.get('extension'):active.append('格式：'+self.filters['extension'])
        if self.filters.get('min_width'):active.append('宽度 ≥ '+str(self.filters['min_width'])+' px')
        self.filter_summary.setText('  ·  '.join(active));self.filter_summary.hide()
        for button,key,title in [(self.tags_filter_button,'tags','标签'),(self.color_button,'color','颜色'),(self.dimensions_button,'min_width','尺寸'),(self.file_size_button,'min_size','文件大小'),(self.date_button,'added_after','日期')]:
            button.setText(title+(' •' if self.filters.get(key) else ''))
        self.clear_button.setVisible(any(self.filters.get(k) for k in ('query','kind','rating','color','extension','min_width','tags','min_size','added_after')))
        empty=not self.model.rows
        if not self.preview_dialog:self.center_stack.setCurrentWidget(self.empty if empty else self.view)
        else:self.preview_dialog.refresh_metadata()
        self.empty_map.setVisible(not library);self.demo_button.setVisible(not library)
        self.empty_reset.setVisible(bool(library))
        if not library:
            self.empty_title.setText('打开文件夹，进入素材库')
            self.empty_description.setText('一次专注一个素材库。文件留在原处，整理随手完成。')
        elif not Path(library['path']).is_dir():
            self.empty_title.setText('这个素材库暂时离线')
            self.empty_description.setText('连接原磁盘后将自动恢复。文件夹换位置了，可以在库菜单里重新定位。')
        elif self.filters.get('view')=='removed':
            self.empty_title.setText('没有已移出的素材');self.empty_description.setText('移出的素材会保留在这里，随时可以恢复。原文件不会被删除。')
        elif self.worker and self.worker.isRunning() and self.scanning_library_id==self.active_library_id:
            self.empty_title.setText('正在整理素材…');self.empty_description.setText('素材会陆续出现。你可以继续切换文件夹、搜索或浏览。')
        else:
            self.empty_title.setText('这里暂时没有素材');self.empty_description.setText('试试其他筛选条件，或把文件放进这个素材库的文件夹。')
        self.selection_changed()

    def selection_changed(self,*_):
        if self.refreshing:return
        rows=self.selected_rows()
        self.inspector.set_rows(rows)
        text=f"{len(self.model.rows):,} 个素材"
        if rows:text=f"已选择 {len(rows)} 个文件（{human_size(sum(r['size'] for r in rows))}）"
        folders=self.selected_content_folders()
        folder_count=sum(bool(row.get('is_folder')) for row in self.model.rows)
        if folders:text=f'已选择 {len(folders)} 个文件夹'+(f'、{len(rows)} 个文件' if rows else '')
        elif not rows and folder_count:text=f'{len(self.model.rows)-folder_count:,} 个文件 · {folder_count} 个文件夹'
        if folders and not rows:
            self.inspector.name.setText(folders[0]['name'] if len(folders)==1 else f'{len(folders)} 个文件夹')
            self.inspector.preview.setPixmap(icon('folder',folders[0].get('color',COLORS['muted']),64).pixmap(64,64))
            self.inspector.info['type'].setText('文件夹')
        self.count_label.setText(text)

    def rebuild_navigation(self):
        scope=(self.active_library_id,self.nav_key)
        scope_changed=getattr(self,'_navigation_scope',None)!=scope
        scroll=self.nav.verticalScrollBar().value()
        current=self.nav.currentItem()
        current_key=self.key_for_data(current.data(0,Qt.ItemDataRole.UserRole) or {}) if current else None
        selected_keys={self.key_for_data(item.data(0,Qt.ItemDataRole.UserRole) or {}) for item in self.nav.selectedItems()} if not scope_changed else set()
        selected_nodes=[]
        folder_colors={row['rel_path']:row['color'] for row in self.catalog.db.execute('SELECT rel_path,color FROM folder_settings WHERE root_id=?',(self.active_library_id or -1,))}
        expanded=set();collapsed=set()
        def remember(item):
            data=item.data(0,Qt.ItemDataRole.UserRole) or {}
            if item.isExpanded():expanded.add(str(self.key_for_data(data)))
            elif data.get('type')=='section' and item.childCount():collapsed.add(data.get('key'))
            for n in range(item.childCount()):remember(item.child(n))
        for i in range(self.nav.topLevelItemCount()):remember(self.nav.topLevelItem(i))
        self.nav.blockSignals(True)
        self.nav._folder_drop=None
        self.nav.clear()
        root_id=self.active_library_id
        if not root_id:
            self.nav.blockSignals(False);return
        counts=self.catalog.counts(root_id);target=None;current_node=None
        def make(parent,title,ico,data,count=None):
            nonlocal target,current_node
            item=QTreeWidgetItem(parent,[title,str(count) if count is not None else ''])
            color=folder_colors.get(data.get('folder'),COLORS['muted']) if data.get('type')=='folder' else COLORS['accent'] if data.get('type')=='tag' else COLORS['muted']
            item.setIcon(0,icon(ico,color))
            if self.key_for_data(data) in selected_keys:selected_nodes.append(item)
            item.setData(0,Qt.ItemDataRole.UserRole,data);item.setTextAlignment(1,Qt.AlignmentFlag.AlignRight|Qt.AlignmentFlag.AlignVCenter)
            item.setForeground(1,__import__('PySide6.QtGui',fromlist=['QColor']).QColor(COLORS['muted']))
            if self.key_for_data(data)==self.nav_key:target=item
            if self.key_for_data(data)==current_key:current_node=item
            item.setExpanded(str(self.key_for_data(data)) in expanded)
            return item
        for key,title,ico in [('all','全部素材','image'),('untagged','未分类','folder'),('tagmanager','标签管理','tag'),('removed','回收站','trash')]:
            make(self.nav,title,ico,{'type':'view','view':key},len(self.catalog.tags(root_id)) if key=='tagmanager' else counts.get(key,0))
        def section(title,key):
            item=QTreeWidgetItem(self.nav,[title,'']);item.setFlags(Qt.ItemFlag.ItemIsEnabled)
            item.setData(0,Qt.ItemDataRole.UserRole,{'type':'section','key':key});item.setForeground(0,__import__('PySide6.QtGui',fromlist=['QColor']).QColor(COLORS['muted']))
            font=item.font(0);font.setPointSize(8);font.setBold(True);item.setFont(0,font)
            item.setSizeHint(0,QSize(0,56));item.setExpanded(key not in collapsed);return item
        collections=section('智能文件夹','collections')
        for key,title,ico in [('recent','最近添加','clock'),('used','最近使用','clock'),('random','随机浏览','sync'),('highrating','高评分','star'),('favorites','我的收藏','heart'),('duplicates','重复文件','duplicate')]:
            make(collections,title,ico,{'type':'view','view':key},counts.get(key))
        for row in self.catalog.collections(root_id):make(collections,row['name'],'pin',{'type':'collection',**row})
        folders=section('文件夹','folders')
        library=self.current_library();nodes={'':folders}
        paths=self.catalog.folder_paths(root_id)
        collapsed_folders=set(self.settings.value(f'folder_tree/{root_id}/collapsed',[],type=list))
        branch_paths=set();folder_counts={}
        for rel in paths:
            parent=Path(rel).parent
            while parent.as_posix()!='.':
                branch_paths.add(parent.as_posix());parent=parent.parent
        for row in self.catalog.db.execute('SELECT rel_path FROM assets WHERE root_id=? AND hidden=0 AND missing=0',(root_id,)):
            parent=Path(row['rel_path']).parent
            while parent.as_posix()!='.':
                key=parent.as_posix();folder_counts[key]=folder_counts.get(key,0)+1;parent=parent.parent
        for rel in paths:
            parent=Path(rel).parent.as_posix();parent='' if parent=='.' else parent
            data={'type':'folder','root_id':root_id,'folder':rel,'path':str(Path(library['path'])/rel)}
            nodes[rel]=make(nodes.get(parent,folders),Path(rel).name,'folder',data,folder_counts.get(rel,0))
            if rel in branch_paths:nodes[rel].setExpanded(rel not in collapsed_folders)
        tags=section('标签','tags')
        for tag in self.catalog.tags(root_id):make(tags,tag['name'],'tag',{'type':'tag',**tag},tag['count'])
        focus_node=target if scope_changed else current_node or target
        if focus_node:self.nav.setCurrentItem(focus_node,0,QItemSelectionModel.SelectionFlag.NoUpdate)
        if target and scope_changed:
            target.setSelected(True);parent=target.parent()
            while parent:parent.setExpanded(True);parent=parent.parent()
        if selected_nodes:
            self.nav.clearSelection()
            for node in selected_nodes:node.setSelected(True)
        self.nav.fit_count_column()
        self.nav.doItemsLayout()
        if scope_changed and target:self.nav.scrollToItem(target,QAbstractItemView.ScrollHint.EnsureVisible)
        else:self.nav.verticalScrollBar().setValue(scroll)
        self._navigation_scope=scope
        self.nav.blockSignals(False)

    def save_folder_expansion(self,item):
        data=item.data(0,Qt.ItemDataRole.UserRole) or {}
        if data.get('type')!='folder':return
        key=f"folder_tree/{data['root_id']}/collapsed"
        collapsed=set(self.settings.value(key,[],type=list))
        if item.isExpanded():collapsed.discard(data['folder'])
        else:collapsed.add(data['folder'])
        self.settings.setValue(key,sorted(collapsed))

    @staticmethod
    def key_for_data(data):
        kind=data.get("type")
        if kind=="folder":return (kind,data["root_id"],data["folder"])
        if kind in {"tag","collection"}:return (kind,data["id"])
        if kind=="view":return (kind,data["view"])
        return ("section",data.get("key"))

    def navigate_item(self,item,column=0):
        data=item.data(0,Qt.ItemDataRole.UserRole)
        if not data or data['type']=='section':return
        if data.get('type')=='folder' and QApplication.keyboardModifiers() & (Qt.KeyboardModifier.ControlModifier|Qt.KeyboardModifier.ShiftModifier):
            self.count_label.setText(f'已选择 {len(self.selected_folder_data())} 个文件夹');return
        if data.get('view')=='tagmanager':
            self.tag_filter_menu();return
        if self.preview_dialog:self.close_preview()
        base={k:self.filters[k] for k in ('query','kind','rating','sort','ascending','color','extension','min_width','min_size','added_after') if k in self.filters}
        kind=data['type'];self.nav_key=self.key_for_data(data)
        if kind=='folder':base.update(view='all',folder=data['folder'])
        elif kind=='tag':base.update(view='all',tags=[data['name']])
        elif kind=='collection':base=dict(data['filters'])
        elif data.get('view')=='used':base.update(view='all',ids=self.settings.value('recent_assets',[],type=list))
        elif data.get('view')=='random':base.update(view='all',sort='random')
        elif data.get('view')=='highrating':base.update(view='all',rating=4)
        else:base['view']=data['view']
        base['root_id']=self.active_library_id;self.filters=base;self.scope_title=item.text(0)
        self.sync_controls();self.refresh(rebuild_navigation=False);self.record_history()
        if kind=='folder':self.nav.setFocus()
        else:self.view.setFocus()

    def record_history(self):
        state=(dict(self.filters),self.scope_title,self.nav_key)
        if self.history_index>=0 and self.history[self.history_index]==state:return
        self.history=self.history[:self.history_index+1]+[state]
        self.history_index=len(self.history)-1
        self.back_button.setEnabled(self.history_index>0)
        self.forward_button.setEnabled(False)

    def travel(self,step):
        new=self.history_index+step
        if not 0<=new<len(self.history):return
        self.history_index=new
        self.filters,self.scope_title,self.nav_key=self.history[new]
        self.filters=dict(self.filters)
        self.sync_controls();self.refresh()
        self.back_button.setEnabled(new>0)
        self.forward_button.setEnabled(new<len(self.history)-1)

    def edit_metadata(self,ids,field,value):
        if not ids or self.is_closed:return
        before=self.catalog.metadata_snapshot(ids)
        try:
            if field.startswith('tags_'):self.catalog.set_tags(ids,value,field[5:])
            else:self.catalog.update(ids,**{field:value})
            after=self.catalog.metadata_snapshot(ids)
            if before!=after:
                first=self.catalog.asset(ids[0]);stack=self.stack_for(first['root_id'])
                names={'favorite':'收藏','rating':'评分','note':'编辑备注','source':'编辑来源','hidden':'移出 / 恢复','tags_add':'添加标签','tags_remove':'移除标签','tags_replace':'替换标签'}
                stack.push(MetadataCommand(self.catalog,before,after,lambda:self.refresh_timer.start(),names.get(field,'编辑素材')))
        except Exception as exc:self.error(str(exc))

    def toggle_one_favorite(self,asset_id):
        row=self.catalog.asset(asset_id)
        self.edit_metadata([asset_id],"favorite",1-int(row["favorite"]))

    def favorite_selection(self):
        if self.text_focus():return
        rows=self.selected_rows()
        self.edit_metadata([r["id"] for r in rows],"favorite",0 if rows and all(r["favorite"] for r in rows) else 1)

    def rate_selection(self,value):
        if not self.text_focus():self.edit_metadata(self.selected_ids(),"rating",value)

    def edit_tags(self):
        rows=self.selected_rows()
        if not rows:return
        ids=[r['id'] for r in rows]
        dialog=TagDialog([t['name'] for t in self.catalog.tags(self.active_library_id)],len(rows),self)
        self.sheet.present(dialog,lambda:self.edit_metadata(ids,'tags_'+dialog.mode.currentData(),dialog.tags()))

    def remove_or_restore(self):
        if self.nav.hasFocus():
            self.confirm_delete_folders();return
        if self.text_focus():return
        folders=self.selected_content_folders()
        if folders:
            if self.selected_rows():self.notify('请分别选择文件或文件夹进行删除');return
            return self.confirm_delete_folders(folders)
        ids=self.selected_ids()
        if not ids:return
        restore=self.filters.get('view')=='removed';self.edit_metadata(ids,'hidden',0 if restore else 1)
        stack=self.undo_stack
        self.notify(f"已{'恢复' if restore else '移出'} {len(ids)} 个素材",action='撤销',callback=stack.undo)

    def ensure_idle(self):
        # Kept for extension compatibility. Source operations are queued, never blocked by a scanning dialog.
        return True

    def rename_selection(self):
        if self.preview_dialog:self.close_preview()
        if self.nav.hasFocus():return self.rename_navigation_selection()
        folders=self.selected_content_folders()
        if len(folders)==1 and not self.selected_rows():return self.rename_folder(folders[0],grid=True)
        rows=self.selected_rows()
        if not rows:return
        index=self.view.currentIndex()
        row=index.data(ASSET_ROLE) if index.isValid() else rows[0]
        if not index.isValid():index=self.model.index(next(i for i,r in enumerate(self.model.rows) if r['id']==row['id']))
        self.view.scrollTo(index)
        def anchor():
            rect=self.view.visualRect(index)
            title=self.delegate.title_rect(rect)
            return QRect(title.x(),title.y()-2,title.width(),26)
        def validate(name):
            new_name=name+Path(row['name']).suffix;validate_filename(new_name)
            path=self.catalog.path_for(row);target=path.with_name(new_name)
            if target.exists() and canonical(target)!=canonical(path):raise ValueError('已有同名文件，请换一个名称。')
        editor=self.start_name_edit(self.view.viewport(),anchor,Path(row['name']).stem,validate,lambda name:self.run_rename([(row['id'],name+Path(row['name']).suffix)],library_id=row['root_id']))
        self.view.verticalScrollBar().valueChanged.connect(editor.reposition)
        return editor

    def finish_inline_rename(self,commit):
        editor=getattr(self,'name_editor',None)
        if editor:editor.finish(commit)

    def run_rename(self,changes,record=True,library_id=None):
        library_id=library_id or self.active_library_id;changes=list(changes)
        def operation(catalog):
            old=[(i,catalog.asset(i)['name']) for i,name in changes]
            count=rename_many(catalog,changes)
            return {'count':count,'undo':old,'redo':changes}
        def done(result):
            stack=self.stack_for(library_id)
            if record and result['count']:
                stack.push(ActionCommand('重命名',lambda:self.run_rename(result['undo'],False,library_id),lambda:self.run_rename(result['redo'],False,library_id)))
            self.notify(f"已重命名 {result['count']} 个素材",action='撤销' if record and result['count'] else None,callback=stack.undo)
        self.run_file_task(operation,done,'重命名',library_id)

    def move_selection(self):
        folders=self.selected_content_folders()
        if folders:
            if self.selected_rows():self.notify('请分别选择文件或文件夹进行移动');return
            return self.choose_folder_move(folders)
        rows=self.selected_rows()
        if not rows:return
        ids=[r['id'] for r in rows]
        self.pick_directory('移动到当前库中的文件夹',lambda target:self.move_to(ids,target),self.current_library()['path'])

    def move_to(self,ids,target):
        rows=[self.catalog.asset(i) for i in ids]
        rows=[r for r in rows if r]
        if not rows:return
        changes=[(r['id'],str(Path(target)/r['name'])) for r in rows]
        self.run_move(changes,library_id=rows[0]['root_id'])

    def run_move(self,changes,record=True,library_id=None):
        library_id=library_id or self.active_library_id
        def done(result):
            stack=self.stack_for(library_id)
            if record and result['count']:stack.push(ActionCommand('移动素材',lambda:self.run_move(result['undo'],False,library_id),lambda:self.run_move(result['redo'],False,library_id)))
            message=f"已移动 {result['count']} 个素材"+(f"，{result['renamed']} 个重名文件已自动保留新名称" if result['renamed'] else '')
            self.notify(message,action='撤销' if record and result['count'] else None,callback=stack.undo)
        self.run_file_task(lambda catalog:move_many(catalog,changes,unique_names=record),done,'移动素材',library_id)

    def handle_internal_drop(self,ids,data):
        if data["type"]=="tag":self.edit_metadata(ids,"tags_add",[data["name"]])
        elif data["type"]=="folder":self.move_to(ids,data["path"])

    def map_folder(self):
        self.pick_directory('打开素材库',self.add_mapping)

    def add_mapping(self,folder):
        try:
            root_id,created=self.catalog.open_library(folder)
            self.settings.setValue('last_folder',str(folder))
            self.activate_library(root_id)
        except Exception as exc:self.error(str(exc))

    def map_dropped(self,paths,target_data=None):
        library=self.current_library()
        if not library:
            self.notify('先打开一个素材库，再把素材拖入这里');return
        if target_data and target_data.get('type')=='folder':target=target_data['path']
        else:target=str(Path(library['path'])/self.filters.get('folder',''))
        self.import_into_library(paths,target,library['id'])

    def import_into_library(self,paths,target,library_id,record=True):
        paths=list(paths)
        def done(result):
            if result['count'] and record:
                stack=self.stack_for(library_id)
                def undo():
                    self.run_file_task(lambda catalog:undo_import(catalog,result),lambda outcome:self.notify('已撤销添加'+('，保留了修改过的文件' if outcome['preserved'] else '')),'撤销添加',library_id)
                stack.push(ActionCommand('添加素材',undo,lambda:self.import_into_library(paths,target,library_id,False)))
                self.notify(f"已添加 {result['count']} 个素材",action='撤销',callback=stack.undo)
            elif result['count']:self.notify(f"已添加 {result['count']} 个素材")
            if library_id==self.active_library_id:
                self.pending_select_paths=[canonical(r['path']) for r in result['files']]+[canonical(p) for p in result['existing']]
                self.apply_pending_selection()
        self.run_file_task(lambda catalog:import_files(catalog,paths,target,library_id),done,'添加素材',library_id,cancellable=True)

    def scan_or_cancel(self):
        if self.worker and self.worker.isRunning():self.worker.cancel();self.status.setText("正在停止索引…")
        else:self.scan()

    def scan(self,hash_only=False):
        if self.close_pending or self.is_closed or not self.active_library_id:return
        if (self.worker and self.worker.isRunning()) or self.io_worker or self.task_queue:
            self.pending_scan=True
            if hash_only:self.pending_hash=True
            return
        self.pending_scan=False;self.pending_hash=False
        library_id=self.active_library_id;self.scanning_library_id=library_id
        self.worker=Indexer(self.data_dir,roots=[library_id],hash_only=hash_only,parent=self,lazy_thumbnails=True)
        self.worker.progress.connect(lambda name,n:self.status.setText(name) if self.active_library_id==library_id and not self.task_queue else None)
        self.worker.changed.connect(lambda:self.refresh_timer.start() if self.active_library_id==library_id and not self.refresh_timer.isActive() else None)
        self.worker.completed.connect(self.scan_completed);self.worker.finished.connect(self.scan_finished)
        self.scan_errors=[];self.status.setText('正在检查重复素材…' if hash_only else '正在更新素材…');self.sync_label.setText('正在同步')
        self.worker.start();self.update_busy()

    def auto_scan(self):
        if self.settings.value('auto_scan',True,type=bool) and not self.worker and not self.io_worker and not self.task_queue and not self.export_worker and not self.close_pending:self.scan()

    def scan_completed(self,result):
        if self.close_pending or self.scanning_library_id!=self.active_library_id:return
        self.scan_errors=result['errors'];self.directories=result['directories'] or self.directories
        if not result['cancelled']:self.seed_demo_metadata()
        self.refresh();self.apply_pending_selection();self.update_watcher()
        if not self.task_queue:
            self.status.setText('已暂停更新' if result['cancelled'] else '已同步'+(' · 部分文件暂时无法访问' if result['errors'] else ''))
        self.sync_label.setText('已同步 '+time.strftime('%H:%M') if not result['cancelled'] else '已暂停同步')
        if result['hash'] and not result['cancelled']:
            self.filters={'root_id':self.active_library_id,'view':'duplicates','sort':'size','ascending':False};self.scope_title='重复素材';self.nav_key=('view','duplicates');self.sync_controls();self.refresh();self.record_history()

    def scan_finished(self):
        if self.worker:self.worker.deleteLater()
        self.worker=None;self.update_busy()
        if self.close_pending:QTimer.singleShot(0,self.close)
        else:self.drain_tasks()

    def cancel_tasks(self):
        self.pending_scan=False;self.pending_hash=False
        if self.worker:self.worker.cancel()
        if self.export_worker:self.export_worker.cancelled=True
        if self.io_worker and self.io_worker.cancellable:self.io_worker.cancelled=True
        self.task_queue.clear();self.status.setText('已暂停，可继续浏览')

    def update_watcher(self):
        existing=self.watcher.directories()
        if existing:self.watcher.removePaths(existing)
        library=self.current_library()
        if library and self.settings.value('auto_scan',True,type=bool):
            base=Path(library['path']).resolve()
            paths=[p for p in self.directories if Path(p).is_dir() and Path(p).resolve().is_relative_to(base)][:1800]
            if base.is_dir() and str(base) not in paths:paths.insert(0,str(base))
            if paths:self.watcher.addPaths(paths)

    def find_duplicates(self):
        if not self.active_library_id:return
        if self.worker and self.worker.isRunning():self.worker.cancel();self.pending_hash=True;self.pending_scan=True
        else:self.scan(hash_only=True)

    def show_quick_preview(self,row):
        if self.preview_dialog:return
        if self.quick_preview is None:self.quick_preview=QuickImagePreview(self.centralWidget())
        thumbnail=self.data_dir/'thumbs'/row['thumb'] if row.get('thumb') else None
        self.quick_preview.show_image(self.catalog.path_for(row),thumbnail)
        QApplication.instance().installEventFilter(self)

    def close_quick_preview(self):
        self.view._middle_preview=False
        QApplication.instance().removeEventFilter(self)
        if self.quick_preview:self.quick_preview.release()

    def eventFilter(self,watched,event):
        from PySide6.QtCore import QEvent
        if self.quick_preview and self.quick_preview.isVisible():
            kind=event.type()
            if kind==QEvent.Type.MouseButtonRelease and event.button()==Qt.MouseButton.MiddleButton:
                self.close_quick_preview()
            elif kind==QEvent.Type.ApplicationDeactivate or kind==QEvent.Type.WindowDeactivate and watched is self:
                self.close_quick_preview()
            elif kind==QEvent.Type.KeyPress and event.key()==Qt.Key.Key_Escape:
                self.close_quick_preview();return True
            elif kind==QEvent.Type.Resize and watched is self.centralWidget():
                self.quick_preview.reposition()
        return super().eventFilter(watched,event)

    def hideEvent(self,event):
        if hasattr(self,'view'):self.close_quick_preview()
        super().hideEvent(event)

    def open_preview(self):
        self.close_quick_preview()
        if self.preview_dialog:
            self.close_preview();return
        if not self.model.rows:return
        row=self.view.currentIndex().data(ASSET_ROLE)
        if not row:
            self.view.setCurrentIndex(self.model.index(0));row=self.model.rows[0]
        self.preview_context={'ids':self.selected_ids(),'current':row['id'],'scroll':self.view.verticalScrollBar().value()}
        if row.get('is_folder'):return self.open_content_folder(row)
        assets=[r for r in self.model.rows if not r.get('is_folder')]
        position=next((i for i,r in enumerate(assets) if r['id']==row['id']),0)
        pane=PreviewDialog(self.catalog,assets,position,self.center_stack)
        self.preview_dialog=pane;self.center_stack.addWidget(pane)
        pane.currentChanged.connect(self.select_asset);pane.metadataRequested.connect(self.toggle_one_favorite);pane.exitRequested.connect(self.close_preview)
        self.sheet.dismiss();self.toolbar.setVisible(not self.inspector.isVisible());self.center_stack.setCurrentWidget(pane)
        self.select_asset(row['id']);pane.canvas.setFocus()

    def close_preview(self):
        pane=self.preview_dialog
        if not pane:return
        current_id=pane.row['id'];context=getattr(self,'preview_context',{})
        self.preview_dialog=None;pane.release();self.center_stack.removeWidget(pane);pane.hide();pane.deleteLater()
        self.toolbar.show()
        self.center_stack.setCurrentWidget(self.view if self.model.rows else self.empty)
        keep=context.get('ids',[]) if len(context.get('ids',[]))>1 else [current_id]
        self.view.clearSelection()
        for i,row in enumerate(self.model.rows):
            if row['id'] in keep:self.view.selectionModel().select(self.model.index(i),QItemSelectionModel.SelectionFlag.Select)
            if row['id']==current_id:self.view.selectionModel().setCurrentIndex(self.model.index(i),QItemSelectionModel.SelectionFlag.NoUpdate)
        if current_id==context.get('current'):self.view.verticalScrollBar().setValue(context.get('scroll',0))
        else:self.view.scrollTo(self.view.currentIndex())
        self.view.setFocus();self.apply_pending_selection();self.selection_changed()

    def preview_destroyed(self,dialog):
        if self.preview_dialog is dialog:self.preview_dialog=None

    def select_asset(self,asset_id):
        if self.preview_dialog:
            recent=[int(x) for x in self.settings.value('recent_assets',[],type=list) if str(x).isdigit() and int(x)!=asset_id]
            self.settings.setValue('recent_assets',[asset_id]+recent[:199])
        for i,row in enumerate(self.model.rows):
            if row["id"]==asset_id:
                self.view.setCurrentIndex(self.model.index(i))
                if not self.preview_dialog:self.view.scrollTo(self.model.index(i))
                break

    def open_external(self):
        if self.text_focus():return
        current=self.view.currentIndex().data(ASSET_ROLE)
        if current and current.get("is_folder"):return self.open_content_folder(current)
        rows=self.selected_rows();available=[self.catalog.path_for(r) for r in rows if self.catalog.path_for(r).is_file()]
        for n,p in enumerate(available):QTimer.singleShot(n*80,lambda file=p:QDesktopServices.openUrl(QUrl.fromLocalFile(str(file))))
        if rows and not available:self.notify('这些素材暂时离线，连接原文件夹后即可打开',level='error')

    def reveal_selection(self):
        rows=self.selected_rows()
        if rows:reveal_file(self.catalog.path_for(rows[0]))

    def copy_files(self):
        if self.text_focus():
            focus=QApplication.focusWidget()
            if hasattr(focus,"copy"):focus.copy()
            return
        if not self.selected_rows():return
        QApplication.clipboard().setMimeData(self.model.mimeData(self.view.selectedIndexes()))
        self.status.setText("已复制原文件引用，可粘贴到资源管理器或其他设计软件")

    def copy_paths(self):
        QApplication.clipboard().setText("\n".join(str(self.catalog.path_for(r)) for r in self.selected_rows()))

    def paste(self):
        if self.text_focus():
            focus=QApplication.focusWidget()
            if hasattr(focus,'paste'):focus.paste()
            return
        mime=QApplication.clipboard().mimeData()
        paths=[url.toLocalFile() for url in mime.urls() if url.isLocalFile()] if mime.hasUrls() else []
        if paths:self.map_dropped(paths)
        from .clipboard_import import clipboard_links
        links=clipboard_links(mime)
        items=[]
        if not paths and mime.hasImage() and len(links)<=1:
            image=QApplication.clipboard().image().copy()
            if not image.isNull():items=[{'image':image,'name':'剪贴板_'+time.strftime('%Y%m%d_%H%M%S'),'url':links[0] if links else ''}]
        if not items:items=[{'url':url} for url in links]
        if not items:
            if not paths:self.notify('剪贴板中没有图片或图片链接')
            return
        library=self.current_library()
        if not library:self.notify('先打开一个素材库，再粘贴图片');return
        target=Path(library['path'])/(self.filters.get('folder') or '')
        self.paste_images(items,str(target),library['id'])

    def paste_images(self,items,target,library_id,record=True):
        from .clipboard_import import import_clipboard_images
        def done(result):
            stack=self.stack_for(library_id)
            if record and result['count']:
                def undo():
                    self.run_file_task(lambda catalog:undo_import(catalog,result),lambda outcome:self.notify('已撤销粘贴'+('，保留了修改过的图片' if outcome['preserved'] else '')),'撤销粘贴',library_id)
                stack.push(ActionCommand('粘贴图片',undo,lambda:self.paste_images(items,target,library_id,False)))
            message=f"已粘贴 {result['count']} 张图片"
            if result['errors']:message+=f"，{len(result['errors'])} 张未能保存："+result['errors'][0]['error']
            self.notify(message,level='error' if result['errors'] else 'info',
                action='撤销' if record and result['count'] else None,callback=stack.undo)
            if library_id==self.active_library_id:
                self.pending_select_paths=[canonical(row['path']) for row in result['files']]
                self.apply_pending_selection()
        self.run_file_task(lambda catalog:import_clipboard_images(catalog,items,target,library_id),done,
                           '粘贴图片',library_id,cancellable=True,scan_after=False)

    def asset_menu(self,position):
        index=self.view.indexAt(position)
        if index.isValid() and not self.view.selectionModel().isSelected(index):self.view.setCurrentIndex(index)
        rows=self.selected_rows()
        folders=self.selected_content_folders()
        if folders and not rows:
            self.folder_actions_menu(folders,grid=True).exec(self.view.viewport().mapToGlobal(position));return
        menu=QMenu(self)
        def action(name,fn,ico=None):
            a=menu.addAction(icon(ico),name) if ico else menu.addAction(name)
            a.triggered.connect(fn)
        if rows:
            action("预览                         Space",self.open_preview,"image")
            action("用默认应用打开         Enter",self.open_external,"export")
            action("在文件夹中显示",self.reveal_selection,"folder")
            menu.addSeparator()
            action("取消收藏" if all(r["favorite"] for r in rows) else "加入收藏                     F",self.favorite_selection,"heart")
            rating=menu.addMenu("设置评分")
            for n in range(6):rating.addAction("清除评分" if n==0 else "★"*n,lambda v=n:self.rate_selection(v))
            action("编辑标签…              Ctrl+T",self.edit_tags,"tag")
            menu.addSeparator()
            action("复制原文件               Ctrl+C",self.copy_files)
            action("复制路径",self.copy_paths)
            action("重命名原文件                  F2",self.rename_selection)
            action("移动原文件…",self.move_selection)
            action("导出所选素材副本…",self.export_copies)
            menu.addSeparator()
            action("恢复到管理" if self.filters.get("view")=="removed" else "移出管理（保留原文件）",self.remove_or_restore,"undo" if self.filters.get("view")=="removed" else "trash")
        else:
            action("新建文件夹",self.create_folder,"folder")
            action("打开素材库…",self.map_folder,"folder")
            action("重新扫描",self.scan_or_cancel,"sync")
            action("清除筛选条件",self.clear_filters)
        menu.exec(self.view.viewport().mapToGlobal(position))

    def selected_folder_data(self):
        return [data for item in self.nav.selectedItems() if (data:=item.data(0,Qt.ItemDataRole.UserRole)) and data.get('type')=='folder' and data['root_id']==self.active_library_id]

    def folder_actions_menu(self,selected,grid=False):
        menu=QMenu(self);data=selected[0]
        if len(selected)==1:
            if grid:menu.addAction('打开文件夹',lambda:self.open_content_folder(data))
            menu.addAction('在资源管理器打开',lambda:QDesktopServices.openUrl(QUrl.fromLocalFile(data['path'])))
            menu.addAction('新建子文件夹',lambda:self.create_folder(data));menu.addAction('重命名 · F2',lambda:self.rename_folder(data,grid=grid))
        menu.addAction(f'移动 {len(selected)} 个文件夹…',lambda:self.choose_folder_move(selected))
        menu.addAction('上移',lambda:self.shift_folders(selected,-1))
        menu.addAction('下移',lambda:self.shift_folders(selected,1))
        colors=menu.addMenu('文件夹颜色')
        for title,color in [('默认',''),('红色','#ed6a6a'),('橙色','#e9a052'),('黄色','#dfc660'),('绿色','#77bc85'),('青色','#5ebdb9'),('蓝色','#659ee5'),('紫色','#ac8cda'),('粉色','#d98eb4')]:
            action=colors.addAction(icon('folder',color or COLORS['muted']),title);action.triggered.connect(lambda checked=False,color=color:self.set_folder_colors(selected,color))
        colors.addSeparator();colors.addAction('自定义颜色…',lambda:self.custom_folder_color(selected))
        menu.addSeparator();menu.addAction(f'删除 {len(selected)} 个文件夹…',lambda:self.confirm_delete_folders(selected));return menu

    def nav_menu(self,position):
        item=self.nav.itemAt(position);data=item.data(0,Qt.ItemDataRole.UserRole) if item else None
        menu=QMenu(self)
        if data and data['type']=='folder':
            if not item.isSelected():self.nav.clearSelection();item.setSelected(True)
            menu=self.folder_actions_menu(self.selected_folder_data())
        elif data and data['type']=='tag':
            menu.addAction('重命名标签',lambda:self.rename_tag(data));menu.addAction('删除标签',lambda:self.delete_tag(data))
        elif data and data['type']=='collection':menu.addAction('删除智能集合',lambda:self.delete_collection(data['id']))
        else:
            menu.addAction('新建文件夹',lambda:self.create_folder());menu.addAction('保存智能集合',self.save_collection);menu.addAction('打开当前库文件夹',self.reveal_library)
        menu.exec(self.nav.viewport().mapToGlobal(position))

    def set_folder_colors(self,selected,color):
        with self.catalog.db:
            for data in selected:
                if color:self.catalog.db.execute('INSERT OR REPLACE INTO folder_settings(root_id,rel_path,color) VALUES(?,?,?)',(data['root_id'],data['folder'],color))
                else:self.catalog.db.execute('DELETE FROM folder_settings WHERE root_id=? AND rel_path=?',(data['root_id'],data['folder']))
        self.refresh()

    def custom_folder_color(self,selected):
        dialog=QColorDialog(self);dialog.setWindowTitle('文件夹颜色');dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose);dialog.colorSelected.connect(lambda color:self.set_folder_colors(selected,color.name()));dialog.open();self.folder_color_dialog=dialog

    def choose_folder_move(self,selected):
        self.pick_directory('移动到当前素材库内的文件夹',lambda target:self.run_folder_move(selected,target),self.current_library()['path'])

    def drop_folders(self,selected,target):
        if any(data.get('root_id')!=self.active_library_id for data in selected):return
        placement=target.get('placement')
        if placement:
            parent=Path(target['folder']).parent
            paths=top_folders([d['folder'] for d in selected])
            if target['folder'] in paths:return
            if all(Path(rel).parent==parent for rel in paths):
                self.reorder_folders(paths,target['folder'],placement=='after');return
            path=str(Path(self.current_library()['path'])/parent)
            self.run_folder_move(selected,path,placement=(target['folder'],placement=='after'));return
        path=target.get('path') if target.get('type')=='folder' else self.current_library()['path']
        self.run_folder_move(selected,path)

    def reorder_folders(self,paths,anchor,after=False):
        root_id=self.active_library_id;before=self.catalog.folder_order(root_id)
        self.catalog.place_folders(root_id,paths,anchor,after)
        following=self.catalog.folder_order(root_id)
        if before==following:return
        def apply(positions):
            self.catalog.set_folder_order(root_id,positions)
            if self.active_library_id==root_id:self.refresh()
        self.stack_for(root_id).push(ActionCommand('调整文件夹顺序',lambda:apply(before),lambda:apply(following)))
        self.refresh()

    def shift_folders(self,selected,direction):
        paths=top_folders([d['folder'] for d in selected])
        if not paths or len({Path(rel).parent for rel in paths})!=1:return
        siblings=[rel for rel in self.catalog.folder_paths(self.active_library_id) if Path(rel).parent==Path(paths[0]).parent]
        ordered=[rel for rel in siblings if rel in paths]
        edge=siblings.index(ordered[0] if direction<0 else ordered[-1])+direction
        if 0<=edge<len(siblings):self.reorder_folders(ordered,siblings[edge],direction>0)

    def run_folder_move(self,selected,target=None,pairs=None,record=True,root_id=None,placement=None,order_state=None):
        root_id=root_id or self.active_library_id;paths=[data['folder'] for data in selected]
        before=self.catalog.folder_order(root_id)
        def done(result):
            if not result['count']:return
            mappings=result['pairs']
            if order_state is not None:self.catalog.set_folder_order(root_id,order_state)
            elif placement:self.catalog.place_folders(root_id,[new for old,new in mappings]+[p for p in paths if p not in dict(mappings)],*placement)
            following=self.catalog.folder_order(root_id)
            if root_id==self.active_library_id:
                scope=self.filters.get('folder','')
                for old,new in mappings:
                    if scope==old or scope.startswith(old+'/'):
                        self.filters['folder']=new+scope[len(old):];self.scope_title=Path(self.filters['folder']).name;self.nav_key=('folder',root_id,self.filters['folder']);break
            if record:
                self.stack_for(root_id).push(ActionCommand('移动文件夹',lambda:self.run_folder_move([],pairs=[(new,old) for old,new in mappings],record=False,root_id=root_id,order_state=before),lambda:self.run_folder_move([],pairs=mappings,record=False,root_id=root_id,order_state=following)))
            self.notify(f"已移动 {result['count']} 个文件夹")
        self.run_file_task(lambda catalog:move_folders(catalog,root_id,paths,target,pairs),done,'移动文件夹',root_id)

    def confirm_delete_folders(self,selected=None):
        selected=selected if selected is not None else self.selected_folder_data()
        if not selected:return
        root_id=selected[0]['root_id'];paths=top_folders([data['folder'] for data in selected]);library=next(r for r in self.catalog.roots() if r['id']==root_id)
        dialog=QMessageBox(QMessageBox.Icon.Warning,'删除文件夹',f'将 {len(paths)} 个文件夹及其中的全部文件移到系统回收站？',QMessageBox.StandardButton.Yes|QMessageBox.StandardButton.Cancel,self)
        dialog.setInformativeText('\n'.join(paths[:8])+('\n…' if len(paths)>8 else '')+'\n可从 Windows 回收站恢复。')
        dialog.setDefaultButton(QMessageBox.StandardButton.Cancel);dialog.button(QMessageBox.StandardButton.Yes).setText('移到回收站');dialog.button(QMessageBox.StandardButton.Cancel).setText('取消')
        def confirmed(result):
            if result!=QMessageBox.StandardButton.Yes:return
            def done(result):
                if self.active_library_id==root_id:
                    scope=self.filters.get('folder','')
                    if any(scope==rel or scope.startswith(rel+'/') for rel in paths):self.filters.pop('folder',None);self.scope_title='全部素材';self.nav_key=('view','all')
                self.notify(f"已将 {result['count']} 个文件夹移到系统回收站")
            self.run_file_task(lambda catalog:delete_folders(catalog,root_id,paths),done,'删除文件夹',root_id)
        dialog.finished.connect(confirmed);dialog.open();self.folder_delete_dialog=dialog

    def start_name_edit(self,parent,anchor,text,validator,apply):
        previous=getattr(self,'name_editor',None)
        if previous:previous.finish(False)
        editor=InlineNameEditor(parent,text,anchor,validator);self.name_editor=editor;self.inline_editor=editor
        editor.invalid.connect(lambda message:self.notify(message,level='error'))
        def finish(value=None):
            if getattr(self,'name_editor',None) is editor:self.name_editor=None;self.inline_editor=None
            try:
                if value is not None and value!=text:apply(value)
            except Exception as exc:self.error(str(exc))
            self.refresh_timer.start()
        editor.accepted.connect(finish);editor.cancelled.connect(finish)
        return editor

    def edit_navigation_name(self,data,validator,apply):
        key=self.key_for_data(data)
        def find(parent):
            for n in range(parent.childCount()):
                item=parent.child(n)
                if self.key_for_data(item.data(0,Qt.ItemDataRole.UserRole) or {})==key:return item
                result=find(item)
                if result:return result
        item=find(self.nav.invisibleRootItem())
        if not item:return
        parent=item.parent()
        while parent:parent.setExpanded(True);parent=parent.parent()
        self.nav.setCurrentItem(item);self.nav.scrollToItem(item)
        index=self.nav.indexFromItem(item,0)
        def anchor():
            option=QStyleOptionViewItem();option.initFrom(self.nav);self.nav.itemDelegate().initStyleOption(option,index);option.rect=self.nav.visualRect(index)
            rect=self.nav.style().subElementRect(QStyle.SubElement.SE_ItemViewItemText,option,self.nav)
            return QRect(rect.x(),option.rect.y()+2,max(60,option.rect.right()-rect.x()-3),option.rect.height()-4)
        editor=self.start_name_edit(self.nav.viewport(),anchor,item.text(0),validator,apply)
        self.nav.verticalScrollBar().valueChanged.connect(editor.reposition)
        return editor

    def rename_navigation_selection(self):
        item=self.nav.currentItem();data=item.data(0,Qt.ItemDataRole.UserRole) if item else None
        if not data:return
        if data.get('type')=='folder':self.rename_folder(data)
        elif data.get('type')=='tag':self.rename_tag(data)

    def create_folder(self,data=None):
        library=self.current_library()
        if not library:return
        library_id=library['id'];root_path=Path(library['path'])
        base=Path(data['path']) if data and data.get('type')=='folder' else root_path/self.filters.get('folder','')
        def operation(catalog):
            number=1
            while True:
                name='新建文件夹'+(' ('+str(number)+')' if number>1 else '')
                folder=base/name
                try:folder.mkdir();break
                except FileExistsError:number+=1
            relative=folder.relative_to(root_path).as_posix()
            with catalog.db:catalog.db.execute('INSERT OR IGNORE INTO folders(root_id,rel_path) VALUES(?,?)',(library_id,relative))
            return {'type':'folder','root_id':library_id,'folder':relative,'path':str(folder)}
        def created(result):
            if library_id!=self.active_library_id:return
            self.filters={'root_id':library_id,'view':'all','folder':result['folder'],'sort':self.filters.get('sort','added'),'ascending':self.filters.get('ascending',False)}
            self.nav_key=self.key_for_data(result);self.scope_title=Path(result['path']).name
            self.sync_controls();self.refresh();self.record_history();self.rename_folder(result)
        self.run_file_task(operation,created,'新建文件夹',library_id,scan_after=False)

    def rename_folder(self,data,grid=False):
        old=Path(data['path'])
        def validate(name):
            validate_filename(name)
            if old.with_name(name).exists() and canonical(old.with_name(name))!=canonical(old):raise ValueError('已有同名文件夹，请换一个名称。')
        apply=lambda name:self.run_folder_rename(data['root_id'],data['folder'],name)
        if grid:
            index=next((self.model.index(i) for i,row in enumerate(self.model.rows) if row.get('is_folder') and row['folder']==data['folder']),None)
            if index is None:return
            def anchor():
                rect=self.view.visualRect(index)
                title=self.delegate.title_rect(rect,True)
                return QRect(title.x(),title.y()-2,title.width(),26)
            editor=self.start_name_edit(self.view.viewport(),anchor,Path(data['folder']).name,validate,apply);self.view.verticalScrollBar().valueChanged.connect(editor.reposition);return editor
        return self.edit_navigation_name(data,validate,apply)

    def run_folder_rename(self,root_id,relative,new_name,record=True):
        def done(result):
            if not result.get('count'):return
            old,new=result['old'],result['new']
            if self.active_library_id==root_id:
                scope=self.filters.get('folder','')
                if scope==old or scope.startswith(old+'/'):
                    self.filters['folder']=new+scope[len(old):];self.scope_title=Path(self.filters['folder']).name;self.nav_key=('folder',root_id,self.filters['folder'])
            stack=self.stack_for(root_id)
            if record:stack.push(ActionCommand('重命名文件夹',lambda:self.run_folder_rename(root_id,new,Path(old).name,False),lambda:self.run_folder_rename(root_id,old,Path(new).name,False)))
            self.notify('文件夹已重命名',action='撤销' if record else None,callback=stack.undo)
        self.run_file_task(lambda catalog:rename_directory(catalog,root_id,relative,new_name),done,'重命名文件夹',root_id)

    def unmap(self,root_id):
        if not root_id:return
        self.catalog.archive_library(root_id)
        roots=self.catalog.roots()
        self.activate_library(roots[0]['id'] if roots else None)
        def restore():self.catalog.archive_library(root_id,False);self.activate_library(root_id)
        self.notify('已从最近记录移除，文件和整理信息都保留',action='撤销',callback=restore)

    def relink_mapping(self,root_id):
        if not root_id:return
        def chosen(folder):
            def operation(catalog):catalog.relink_root(root_id,folder);return root_id
            self.run_file_task(operation,lambda result:self.notify('已重新连接素材库'),'连接素材库',root_id)
        self.pick_directory('选择素材库的新位置',chosen)

    def rename_tag(self,data):
        library_id=self.active_library_id
        def validate(name):
            if not name.strip():raise ValueError('标签名称不能为空。')
            if any(t['id']!=data['id'] and t['name'].casefold()==name.strip().casefold() for t in self.catalog.tags(library_id)):raise ValueError('已有同名标签。')
        def apply(name):
            name=name.strip();ids=[r['id'] for r in self.library_rows(library_id) if data['name'] in r['tags']]
            before=self.catalog.metadata_snapshot(ids);self.catalog.rename_tag(data['id'],name,library_id);after=self.catalog.metadata_snapshot(ids)
            self.stack_for(library_id).push(MetadataCommand(self.catalog,before,after,lambda:self.refresh_timer.start(),'重命名标签'))
            if self.filters.get('tags')==[data['name']]:self.filters['tags']=[name];self.scope_title=name
            if self.nav_key==('tag',data['id']):
                tag=next((t for t in self.catalog.tags(library_id) if t['name']==name),None)
                if tag:self.nav_key=('tag',tag['id'])
            self.refresh()
        return self.edit_navigation_name(data,validate,apply)

    def delete_tag(self,data):
        library_id=self.active_library_id
        ids=[r['id'] for r in self.library_rows(library_id) if data['name'] in r['tags']]
        before=self.catalog.metadata_snapshot(ids);self.catalog.delete_tag(data['id'],library_id);after=self.catalog.metadata_snapshot(ids)
        stack=self.stack_for(library_id);stack.push(MetadataCommand(self.catalog,before,after,lambda:self.refresh_timer.start(),'删除标签'))
        if data['name'] in self.filters.get('tags',[]):self.filters['tags'].remove(data['name'])
        self.refresh();self.notify('已删除标签“'+data['name']+'”',action='撤销',callback=stack.undo)

    def save_collection(self):
        if not self.active_library_id:return
        library_id=self.active_library_id;filters=dict(self.filters)
        dialog=TextSheet('保存智能集合','保存当前筛选条件，素材会自动归集。',parent=self)
        def apply():self.catalog.save_collection(dialog.value(),filters,library_id);self.refresh();self.notify('智能集合已保存')
        self.sheet.present(dialog,apply)

    def delete_collection(self,collection_id):
        row=self.catalog.db.execute('SELECT * FROM collections WHERE id=?',(collection_id,)).fetchone()
        if not row:return
        row=dict(row);self.catalog.delete_collection(collection_id)
        def restore():
            with self.catalog.db:self.catalog.db.execute('INSERT OR REPLACE INTO collections(id,name,filters,library_id) VALUES(?,?,?,?)',(row['id'],row['name'],row['filters'],row['library_id']))
            self.refresh()
        def remove():self.catalog.delete_collection(collection_id);self.refresh()
        stack=self.undo_stack;stack.push(ActionCommand('删除智能集合',restore,remove));self.refresh();self.notify('已删除智能集合',action='撤销',callback=stack.undo)

    def export_current_metadata(self):
        rows=self.selected_rows() or [row for row in self.model.rows if not row.get("is_folder")]
        if not rows:self.notify('当前没有可以导出的素材');return
        ids=[r['id'] for r in rows];library_id=self.active_library_id
        def chosen(filename):
            def operation(catalog):
                records=[catalog.asset(i) for i in ids];export_metadata(catalog,[r for r in records if r],filename);return len(records)
            self.run_file_task(operation,lambda count:self.notify(f'已导出 {count} 项整理信息'),'导出整理信息',library_id,scan_after=False)
        self.pick_file('导出当前视图的整理信息',chosen,save=True,filename='素材整理.json',filters='JSON 元数据 (*.json);;CSV 表格 (*.csv)')

    def import_saved_metadata(self):
        if not self.active_library_id:return
        library_id=self.active_library_id
        def chosen(filename):
            def operation(catalog):
                before=catalog.metadata_snapshot([r['id'] for r in catalog.assets({'root_id':library_id})+catalog.assets({'root_id':library_id,'view':'removed'})])
                count,skipped=import_metadata(catalog,filename,library_id)
                after=catalog.metadata_snapshot([r['id'] for r in catalog.assets({'root_id':library_id})+catalog.assets({'root_id':library_id,'view':'removed'})])
                return count,skipped,before,after
            def done(result):
                count,skipped,before,after=result;stack=self.stack_for(library_id)
                if before!=after:stack.push(MetadataCommand(self.catalog,before,after,lambda:self.refresh_timer.start(),'导入整理信息'))
                self.notify(f'已恢复 {count} 项整理信息'+(f'，{skipped} 项不属于当前库' if skipped else ''),action='撤销' if before!=after else None,callback=stack.undo)
            self.run_file_task(operation,done,'导入整理信息',library_id,scan_after=False)
        self.pick_file('导入整理信息',chosen,filters='JSON 元数据 (*.json)')

    def backup(self):
        library=self.current_library()
        if not library:return
        library_id=library['id']
        def chosen(filename):
            def operation(catalog):
                rows=catalog.assets({'root_id':library_id})+catalog.assets({'root_id':library_id,'view':'removed'});export_metadata(catalog,rows,filename);return len(rows)
            self.run_file_task(operation,lambda count:self.notify(f'已备份当前库的 {count} 项整理信息，原文件保留在素材文件夹'),'备份当前库',library_id,scan_after=False)
        self.pick_file('备份当前库的整理信息',chosen,save=True,filename=library['name']+'_整理信息.json',filters='JSON 元数据 (*.json)')

    def export_copies(self):
        rows=self.selected_rows()
        if not rows:return
        if self.export_worker:self.notify('正在导出，可以继续浏览素材');return
        def chosen(target):
            plan=[];reserved=set();skipped=0
            for row in rows:
                src=self.catalog.path_for(row)
                if not src.is_file():skipped+=1;continue
                original=Path(target)/row['rel_path'];dst=original;n=2
                while dst.exists() or canonical(dst) in reserved:dst=original.with_name(original.stem[:210]+f' ({n})'+original.suffix);n+=1
                reserved.add(canonical(dst));plan.append((src,dst))
            if not plan:self.notify('所选素材暂时离线',level='error');return
            self.export_worker=ExportWorker(plan,self);self.export_worker.progress.connect(self.status.setText)
            self.export_worker.done.connect(lambda count,error:self.error(error) if error else self.notify(f'已导出 {count} 个副本'+(f'，跳过 {skipped} 个离线素材' if skipped else '')))
            self.export_worker.finished.connect(self.export_finished);self.update_busy();self.export_worker.start()
        self.pick_directory('将所选素材导出到',chosen)

    def export_finished(self):
        if self.export_worker:self.export_worker.deleteLater()
        self.export_worker=None;self.update_busy()
        if self.close_pending:QTimer.singleShot(0,self.close)
        else:self.drain_tasks()

    def preferences(self):
        dialog=PreferencesDialog(self.settings,self.data_dir,self)
        def apply():
            for key,value in [('theme',dialog.theme.currentData()),('auto_scan',dialog.auto.isChecked()),('scan_interval',dialog.interval.value()),('crop',dialog.crop.isChecked())]:self.settings.setValue(key,value)
            QApplication.instance().setStyleSheet(stylesheet(dialog.theme.currentData()=='light'));self.apply_settings();self.update_watcher();self.refresh()
        self.sheet.present(dialog,apply)

    def more_menu(self):
        menu=QMenu(self);menu.addAction('保存为智能集合',self.save_collection);menu.addAction('查找重复素材',self.find_duplicates);menu.addAction('导出当前视图',self.export_current_metadata);menu.addAction('操作与快捷键',self.show_help)
        menu.exec(__import__('PySide6.QtGui',fromlist=['QCursor']).QCursor.pos())

    def show_scan_report(self):
        self.sheet.present(InfoSheet('扫描详情','最近一次扫描没有需要处理的问题。' if not self.scan_errors else '\n\n'.join(self.scan_errors[:200]),self))

    def load_demo(self):
        from .demo import create_demo
        folder=create_demo(self.data_dir/'示例素材')
        existing=next((r for r in self.catalog.roots(include_archived=True) if canonical(r['path'])==canonical(folder)),None)
        if not existing:self.settings.setValue('demo_seed_pending',str(folder))
        self.add_mapping(str(folder));self.filters.update(sort='name',ascending=True);self.sync_controls();self.refresh()

    def seed_demo_metadata(self):
        pending=self.settings.value("demo_seed_pending","")
        if not pending:return
        root=next((r for r in self.catalog.roots() if canonical(r["path"])==canonical(pending)),None)
        if not root:return
        rows=self.catalog.assets({"root_id":root["id"],"sort":"name","ascending":True})
        if not rows:return
        for i,row in enumerate(rows):
            folder=row["rel_path"].split("/")[0]
            category={"01_Posters":"海报设计","02_Branding":"品牌视觉","03_Materials":"材质探索","04_Visual_Studies":"视觉实验"}.get(folder,"示例素材")
            if not row["tags"]:self.catalog.set_tags([row["id"]],[category,"灵感收集"])
            if i%4==0 and not row["rating"]:self.catalog.update([row["id"]],rating=4,favorite=1)
        self.catalog.save_collection("高评分灵感",{"view":"all","rating":4,"sort":"rating"},root["id"])
        self.catalog.save_collection("海报灵感",{"view":"all","tags":["海报设计"],"sort":"name","ascending":True},root["id"])
        self.settings.remove("demo_seed_pending")

    def show_help(self):
        self.sheet.present(InfoSheet('操作与快捷键',
        '一个文件夹就是一个素材库。左上角打开或切换库，左侧只整理当前库。\n\n'
        '点击选择；Ctrl 多选；Shift 连选；在空白处拖动框选。\n'
        'Space 预览；预览中左右键切换，滚轮缩放，拖动平移，双击切换适应 / 100%。\n'
        'F 收藏；0–5 评分；Ctrl+T 编辑标签；F2 原位重命名。\n'
        'Delete 移出 / 恢复；Ctrl+Z / Ctrl+Y 撤销 / 重做。\n'
        'Ctrl+F 搜索当前库；Ctrl+L 清除筛选。\n'
        'Ctrl+C 复制原文件；Ctrl+Shift+C 复制路径；Ctrl+V 粘贴。\n'
        'Ctrl+O 打开素材库；F5 重新扫描；Tab 切换详情面板。\n\n'
        '把素材拖到标签即可批量标记；拖到当前库的文件夹即可移动，完成后可以撤销。重名文件自动保留新名称。\n'
        '编辑面板不会锁住素材区。扫描、文件操作和导出都在后台进行。\n'
        '文件留在原文件夹；移出素材库只隐藏管理记录，可以随时恢复。',self))

    def about(self):
        self.sheet.present(InfoSheet('关于Ripo','Ripo 1.1\n\n让文件夹成为素材库。\n一次专注一个库，原文件留在原处。\n\nPySide6 · SQLite\n本地管理，不上传素材。',self))

    def error(self,message):
        self.notify(message,level='error')

    def enable_tray(self):
        if self.tray_icon:return
        QApplication.instance().setQuitOnLastWindowClosed(False)
        self.tray_icon=QSystemTrayIcon(self.windowIcon(),self)
        self.tray_icon.setToolTip(APP_NAME)
        self.tray_menu=QMenu(self)
        self.tray_menu.addAction('显示主窗口',self.restore_from_tray)
        self.tray_menu.addSeparator()
        self.tray_exit_action=self.tray_menu.addAction('退出',self.exit_from_tray)
        self.tray_icon.setContextMenu(self.tray_menu)
        self.tray_icon.activated.connect(self.tray_activated)
        QApplication.instance().aboutToQuit.connect(self.tray_icon.hide)
        self.tray_icon.show()

    def tray_activated(self,reason):
        if reason in (QSystemTrayIcon.ActivationReason.Trigger,QSystemTrayIcon.ActivationReason.DoubleClick):self.restore_from_tray()

    def restore_from_tray(self):
        if self.exit_requested or self.is_closed:return
        if self.isMinimized():self.showNormal()
        else:self.show()
        self.raise_();self.activateWindow()

    def exit_from_tray(self):
        if self.is_closed:return
        self.exit_requested=True
        self.close()

    def save_window_state(self):
        self.settings.setValue('geometry',self.saveGeometry());self.settings.setValue('splitter',self.splitter.saveState());self.settings.sync()

    def closeEvent(self,event):
        if self.is_closed:event.accept();return
        if getattr(self,'name_editor',None):self.name_editor.finish(False)
        self.inspector.flush();self.inspector.save_source()
        if self.tray_icon and not self.exit_requested:
            self.save_window_state();self.hide();event.ignore();return
        if self.worker or self.io_worker or self.export_worker:
            self.close_pending=True;self.task_queue.clear();self.pending_scan=False
            if self.worker:self.worker.cancel()
            if self.export_worker:self.export_worker.cancelled=True
            if self.io_worker and self.io_worker.cancellable:self.io_worker.cancelled=True
            self.hide();event.ignore();return
        self.poll_timer.stop();self.watch_timer.stop();self.refresh_timer.stop();self.search_timer.stop();self.inspector.note_timer.stop()
        if self.preview_dialog:self.preview_dialog.close()
        if self._file_dialog:self._file_dialog.close()
        self.save_window_state()
        if self.tray_icon:self.tray_icon.hide()
        self.is_closed=True;self.catalog.close();event.accept();self.closed.emit()

    def stack_for(self,library_id):
        if library_id not in self.undo_stacks:
            stack=QUndoStack(self);stack.setUndoLimit(100);self.undo_stacks[library_id]=stack;self.undo_group.addStack(stack)
        return self.undo_stacks[library_id]

    def current_library(self):
        return next((r for r in self.catalog.roots(include_archived=True) if r['id']==self.active_library_id),None)

    def library_rows(self,library_id=None):
        root_id=library_id or self.active_library_id
        return self.catalog.assets({'root_id':root_id or -1})+self.catalog.assets({'root_id':root_id or -1,'view':'removed'})

    def activate_library(self,root_id,scan=True):
        if root_id==self.active_library_id:
            self.apply_pending_selection();self.view.setFocus()
            if scan and root_id:self.request_scan()
            return
        self.inspector.flush();self.inspector.save_source()
        if getattr(self,'inline_editor',None):self.finish_inline_rename(False)
        if self.preview_dialog:self.preview_dialog.close()
        self.sheet.dismiss();self.active_library_id=root_id;self.settings.setValue('active_library',root_id or 0)
        self.undo_stack=self.stack_for(root_id);self.undo_group.setActiveStack(self.undo_stack)
        self.filters={'root_id':root_id or -1,'view':'all','sort':self.settings.value('sort','added'),'ascending':self.settings.value('ascending',False,type=bool)}
        self.scope_title='全部素材';self.nav_key=('view','all');self.history=[];self.history_index=-1;self.nav.clear()
        self.sync_controls();self.refresh();self.record_history();self.directories=[];self.update_watcher();self.view.setFocus()
        if self.worker:self.worker.cancel()
        self.pending_scan=bool(root_id and scan)
        if self.pending_scan:QTimer.singleShot(0,self.maybe_scan)

    def close_library(self):self.activate_library(None,scan=False)

    def library_menu(self):
        menu=QMenu(self)
        roots=self.catalog.roots()
        if roots:
            menu.addSection('最近打开')
            for root in roots:
                action=menu.addAction(icon('folder'),root['name']);action.setCheckable(True);action.setChecked(root['id']==self.active_library_id);action.setToolTip(root['path'])
                action.triggered.connect(lambda checked=False,r=root['id']:self.activate_library(r))
            menu.addSeparator()
        menu.addAction(icon('plus'),'打开文件夹作为素材库…',self.map_folder)
        if self.active_library_id:
            menu.addSeparator();menu.addAction('重命名当前库',self.rename_current_library);menu.addAction('在资源管理器打开',self.reveal_library);menu.addAction('关闭当前库',self.close_library)
        menu.setToolTipsVisible(True)
        menu.exec(self.library_card.mapToGlobal(self.library_card.rect().bottomLeft()))

    def reveal_library(self):
        library=self.current_library()
        if library:QDesktopServices.openUrl(QUrl.fromLocalFile(library['path']))

    def rename_current_library(self):
        if self.preview_dialog:self.close_preview()
        library=self.current_library()
        if not library:return
        def validate(name):
            if not name.strip():raise ValueError('素材库名称不能为空。')
        def apply(name):
            old=library['name'];new=name.strip();root_id=library['id'];self.catalog.rename_library(root_id,new)
            def set_name(value):self.catalog.rename_library(root_id,value);self.refresh()
            stack=self.stack_for(root_id);stack.push(ActionCommand('重命名素材库',lambda:set_name(old),lambda:set_name(new)));self.refresh()
        def anchor():
            rect=self.heading.geometry()
            return QRect(rect.x(),rect.y()+max(0,(rect.height()-28)//2),max(80,rect.width()),28)
        return self.start_name_edit(self.heading.parentWidget(),anchor,library['name'],validate,apply)

    def request_scan(self):
        if not self.active_library_id or self.close_pending:return
        self.pending_scan=True
        QTimer.singleShot(80,self.maybe_scan)

    def maybe_scan(self):
        if self.close_pending or self.is_closed:return
        if self.pending_scan and not self.worker and not self.io_worker and not self.task_queue:
            self.scan(hash_only=getattr(self,'pending_hash',False))

    def apply_pending_selection(self):
        if not self.pending_select_paths or self.preview_dialog:return
        matched=[]
        for i,row in enumerate(self.model.rows):
            if canonical(self.catalog.path_for(row)) in self.pending_select_paths:matched.append(i)
        if matched:
            self.view.clearSelection()
            for i in matched:self.view.selectionModel().select(self.model.index(i),QItemSelectionModel.SelectionFlag.Select)
            self.view.selectionModel().setCurrentIndex(self.model.index(matched[0]),QItemSelectionModel.SelectionFlag.NoUpdate)
            self.view.scrollTo(self.model.index(matched[0]));self.pending_select_paths=[]

    def notify(self,message,level='info',action=None,callback=None):
        if self.is_closed:return
        self.status.setText(message.replace('\n',' '))
        if hasattr(self,'notice') and not self.close_pending:self.notice.display(message,level,action,callback)

    def resizeEvent(self,event):
        super().resizeEvent(event)
        if hasattr(self,'notice'):self.notice.reposition()

    def pick_directory(self,title,callback,initial=None):
        library=self.current_library()
        directory=initial or (library['path'] if library else self.settings.value('last_folder',str(Path.home())))
        dialog=QFileDialog(self,title,directory);dialog.setOption(QFileDialog.Option.DontUseNativeDialog,True)
        dialog.setFileMode(QFileDialog.FileMode.Directory);dialog.setOption(QFileDialog.Option.ShowDirsOnly,True)
        dialog.setLabelText(QFileDialog.DialogLabel.Accept,'打开' if title=='打开素材库' else '选择')
        self.show_file_picker(dialog,callback)

    def pick_file(self,title,callback,save=False,filename='',filters='所有文件 (*)'):
        library=self.current_library();base=library['path'] if library else str(Path.home())
        value=Path(filename)
        directory=str(value.parent) if value.is_absolute() else base
        dialog=QFileDialog(self,title,directory);dialog.setOption(QFileDialog.Option.DontUseNativeDialog,True)
        dialog.setNameFilters(filters.split(';;'));dialog.setAcceptMode(QFileDialog.AcceptMode.AcceptSave if save else QFileDialog.AcceptMode.AcceptOpen)
        dialog.setFileMode(QFileDialog.FileMode.AnyFile if save else QFileDialog.FileMode.ExistingFile)
        if save:
            import re
            dialog.setOption(QFileDialog.Option.DontConfirmOverwrite,True)
            def suffix(name):
                match=re.search(r'\*\.(\w+)',name)
                if match:dialog.setDefaultSuffix(match.group(1))
            suffix(dialog.selectedNameFilter());dialog.filterSelected.connect(suffix)
        if filename:dialog.selectFile(value.name)
        def selected(path):
            target=Path(path)
            if save and target.exists():
                original=target;n=2
                while target.exists():target=original.with_name(original.stem+f' ({n})'+original.suffix);n+=1
            callback(str(target))
        self.show_file_picker(dialog,selected)

    def show_file_picker(self,dialog,callback):
        if self._file_dialog:self._file_dialog.close()
        self._file_dialog=dialog;dialog.setWindowModality(Qt.WindowModality.NonModal);dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        def accepted():
            files=dialog.selectedFiles()
            if files:
                try:callback(files[0])
                except Exception as exc:self.error(str(exc))
        dialog.accepted.connect(accepted)
        def destroyed():
            if self._file_dialog is dialog:self._file_dialog=None
        dialog.destroyed.connect(destroyed);dialog.show();dialog.raise_()

    def run_file_task(self,operation,success,label,library_id=None,scan_after=True,cancellable=False):
        if self.close_pending or self.is_closed:return
        self.task_queue.append((operation,success,label,library_id,scan_after,cancellable))
        if self.worker:self.worker.cancel()
        self.drain_tasks()

    def drain_tasks(self):
        if self.close_pending or self.is_closed:return
        if self.worker or self.io_worker or self.export_worker:return
        if not self.task_queue:self.maybe_scan();return
        operation,success,label,library_id,scan_after,cancellable=self.task_queue.pop(0)
        self.io_worker=FileTaskWorker(self.data_dir,operation,self);self.io_worker.cancellable=cancellable;self.io_worker.progress.connect(self.status.setText);self.status.setText('正在'+label+'…')
        def completed(result,error):
            if error:self.notify(self.friendly_error(error),level='error')
            elif isinstance(result,dict) and result.get('cancelled'):self.notify('已取消添加，原文件保持原样')
            else:
                try:
                    if success:success(result)
                except Exception as exc:self.error(str(exc))
                if scan_after and library_id==self.active_library_id:self.pending_scan=True
            self.refresh()
        self.io_worker.done.connect(completed);self.io_worker.finished.connect(self.file_task_finished);self.io_worker.start();self.update_busy()

    def file_task_finished(self):
        if self.io_worker:self.io_worker.deleteLater()
        self.io_worker=None;self.update_busy()
        if self.close_pending:QTimer.singleShot(0,self.close)
        else:QTimer.singleShot(0,self.drain_tasks)

    def update_busy(self):
        busy=bool(self.worker or self.io_worker or self.export_worker)
        self.progress.setVisible(busy);self.stop_button.setVisible(bool(self.worker or self.export_worker or (self.io_worker and self.io_worker.cancellable)))
        self.sync_button.setIcon(icon('sync'));self.sync_button.setToolTip('暂停同步' if self.worker else '重新同步 · F5')

    @staticmethod
    def friendly_error(message):
        if 'WinError 5' in message or 'WinError 32' in message or 'Permission denied' in message:return '文件正在被其他软件占用，或这个位置不可写。原文件已保留，可以稍后再试。'
        if 'database is locked' in message:return '整理信息正在更新。原文件已保留，可以继续浏览后再试。'
        return message
