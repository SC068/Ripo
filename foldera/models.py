import json
import hashlib
import weakref
from collections import OrderedDict
from pathlib import Path
from PySide6.QtCore import QAbstractListModel, QModelIndex, QPersistentModelIndex, Qt, QSize, QRect, QRectF, QPoint, Signal, QMimeData, QUrl, QObject, QRunnable, QThreadPool, QTimer, Slot
from PySide6.QtGui import QColor, QPainter, QPen, QPixmap, QFont, QDrag, QImage
from PySide6.QtWidgets import QListView, QStyledItemDelegate, QStyle, QStyleOptionViewItem, QAbstractItemView, QTreeWidget
from .theme import COLORS, icon
from .config import human_size, KIND_NAMES

ASSET_ROLE=Qt.ItemDataRole.UserRole+1
MIME="application/x-foldera-assets"
FOLDER_MIME="application/x-foldera-folders"

class AssetModel(QAbstractListModel):
    def __new__(cls,catalog,parent=None):
        from .native import create_model
        native=create_model(catalog,parent,cls)
        return native if native is not None else super().__new__(cls)

    def __init__(self,catalog,parent=None):
        super().__init__(parent)
        self.catalog=catalog
        self.rows=[]

    def rowCount(self,parent=QModelIndex()):
        return 0 if parent.isValid() else len(self.rows)

    def data(self,index,role=Qt.ItemDataRole.DisplayRole):
        if not index.isValid() or index.row()>=len(self.rows):
            return None
        row=self.rows[index.row()]
        if role==ASSET_ROLE:
            return row
        if role==Qt.ItemDataRole.DisplayRole:
            return row["name"]
        if role==Qt.ItemDataRole.ToolTipRole and row.get('is_folder'):return row['name']+'\n'+row['path']
        if role==Qt.ItemDataRole.ToolTipRole:
            return row["name"]+"\n"+str(self.catalog.path_for(row))+"\n"+human_size(row["size"])+(f" · {row['width']} × {row['height']}" if row["width"] else "")
        return None

    def flags(self,index):
        return Qt.ItemFlag.ItemIsEnabled|Qt.ItemFlag.ItemIsSelectable|Qt.ItemFlag.ItemIsDragEnabled if index.isValid() else Qt.ItemFlag.NoItemFlags

    def load(self,filters):
        self.beginResetModel()
        self.rows=self.catalog.assets(filters)
        if filters.get('direct_children') and not filters.get('hide_subfolders'):
            root_id=filters['root_id'];root=next((r for r in self.catalog.roots() if r['id']==root_id),None)
            if root:
                parent=filters.get('folder','').strip('/');paths=self.catalog.folder_paths(root_id)
                colors={r['rel_path']:r['color'] for r in self.catalog.db.execute('SELECT rel_path,color FROM folder_settings WHERE root_id=?',(root_id,))}
                folders=[]
                for rel in paths:
                    direct_parent=Path(rel).parent.as_posix();direct_parent='' if direct_parent=='.' else direct_parent
                    if direct_parent!=parent:continue
                    name=Path(rel).name
                    if filters.get('query') and not all(word.casefold() in name.casefold() for word in filters['query'].split()):continue
                    prefix=rel+'/'
                    previews=[row['thumb'] for row in self.catalog.db.execute('''SELECT thumb FROM assets
                        WHERE root_id=? AND hidden=0 AND missing=0 AND thumb<>'' AND kind IN ('image','vector')
                        AND substr(rel_path,1,?)=?
                        ORDER BY instr(substr(rel_path,?),'/')>0,name COLLATE NOCASE,id LIMIT 3''',
                        (root_id,len(prefix),prefix,len(prefix)+1))]
                    folders.append(dict(id=f'folder:{root_id}:{rel}',is_folder=True,type='folder',kind='folder',root_id=root_id,root_path=root['path'],folder=rel,rel_path=rel,path=str(Path(root['path'])/rel),name=name,ext='',width=0,height=0,size=0,thumb='',preview_thumbs=previews,favorite=0,rating=0,missing=0,tags=[],note='',source='',palette=[],color=colors.get(rel,COLORS['muted'])))
                self.rows=folders+self.rows
        self.endResetModel()

    def mimeTypes(self):
        return [MIME,"text/uri-list"]

    def mimeData(self,indexes):
        mime=QMimeData()
        rows=[self.rows[i] for i in sorted(set(x.row() for x in indexes))]
        folders=[r for r in rows if r.get('is_folder')]
        if folders:
            if len(folders)!=len(rows):return mime
            mime.setData(FOLDER_MIME,json.dumps(folders).encode());return mime
        mime.setData(MIME,json.dumps([r['id'] for r in rows]).encode())
        mime.setUrls([QUrl.fromLocalFile(str(self.catalog.path_for(r))) for r in rows])
        return mime

    def supportedDragActions(self):
        return Qt.DropAction.CopyAction


class _ThumbnailSignals(QObject):
    loaded=Signal(str,object)


class _ThumbnailTask(QRunnable):
    def __init__(self,directory,name,row=None):
        super().__init__()
        self.directory=directory
        self.name=name
        self.row=row
        self.signals=_ThumbnailSignals()

    def run(self):
        image=QImage()
        try:
            destination=self.directory/self.name
            if self.row and not destination.is_file():
                from .scanner import image_metadata
                row=self.row
                width,height,palette,thumb=image_metadata(Path(row['source_path']),destination,row['kind'])
                if thumb:
                    import sqlite3
                    connection=sqlite3.connect(str(self.directory.parent/'catalog.sqlite3'),timeout=.2)
                    try:
                        rgb=tuple(int(palette[0][i:i+2],16) for i in (1,3,5)) if palette else (-1,-1,-1)
                        with connection:
                            connection.execute('UPDATE assets SET width=?,height=?,palette=?,red=?,green=?,blue=?,thumb=? WHERE id=? AND mtime_ns=? AND size=?',
                                (width,height,json.dumps(palette),*rgb,thumb,row['id'],row['mtime_ns'],row['size']))
                    except sqlite3.OperationalError:
                        pass
                    finally:
                        connection.close()
            image=QImage(str(destination))
        except Exception:
            # Unreadable files keep their placeholder; a refresh can retry them.
            pass
        self.signals.loaded.emit(self.name,image)


class ThumbnailCache(QObject):
    ready=Signal()

    def __init__(self,data_dir):
        super().__init__()
        self.directory=Path(data_dir)/"thumbs"
        self.items=OrderedDict()
        self.pending=OrderedDict()
        self.active={}
        self.pool=QThreadPool(self)
        self.pool.setMaxThreadCount(2)
        self.timer=QTimer(self)
        self.timer.setSingleShot(True)
        self.timer.timeout.connect(self._pump)

    def get(self,name):
        return self._request(name)

    @staticmethod
    def thumbnail_name(row):
        if row.get('thumb'):return row['thumb']
        if row.get('kind') in {'image','design','vector'} and not row.get('missing'):
            return hashlib.sha256(f"{row['root_id']}/{row['rel_path']}/{row['mtime_ns']}/{row['size']}".encode()).hexdigest()+'.webp'
        return ''

    def get_for(self,row,index,view,name=None,reveal=True):
        source=None
        if name is None:
            name=row.get('thumb','')
            if not name and row.get('kind') in {'image','design','vector'} and not row.get('missing'):
                name=self.thumbnail_name(row)
                source=dict(row,source_path=str(view.model().catalog.path_for(row)))
        pix=self._request(name,source,QPersistentModelIndex(index),weakref.ref(view))
        if reveal and index.row() not in getattr(view,'_thumbnail_revealed',set()):return QPixmap()
        return pix

    def _request(self,name,row=None,index=None,view=None):
        if not name:return QPixmap()
        if name in self.items:
            self.items.move_to_end(name)
            return self.items[name]
        if name not in self.active:
            self.pending[name]=(row,index,view)
            if not self.timer.isActive():self.timer.start(0)
        return QPixmap()

    @Slot()
    def _pump(self):
        while self.pending and len(self.active)<2:
            name,(row,index,reference)=self.pending.popitem(last=False)
            if index is not None:
                view=reference()
                if view is None or not index.isValid() or not view.isVisible():continue
                if index.row() not in getattr(view,'_thumbnail_rows',set()):continue
            task=_ThumbnailTask(self.directory,name,row)
            task.signals.loaded.connect(self._loaded)
            self.active[name]=task
            self.pool.start(task)

    @Slot(str,object)
    def _loaded(self,name,image):
        self.active.pop(name,None)
        self.items[name]=QPixmap.fromImage(image) if not image.isNull() else QPixmap()
        self.items.move_to_end(name)
        while len(self.items)>240:self.items.popitem(last=False)
        self.ready.emit()
        self._pump()

    def schedule_view(self,view):
        model=view.model()
        if model is None:return
        viewport=view.viewport().rect()
        key=(id(model.rows),view.verticalScrollBar().value(),viewport.width(),viewport.height(),
             view.itemDelegate().card_width,view.itemDelegate().pure_mode)
        if key==getattr(view,'_thumbnail_plan_key',None):
            self._reveal_rows(view)
            return
        view._thumbnail_plan_key=key
        self.discard_pending()
        # visualRect follows model order vertically; find the first visible row
        # without walking all the items above the viewport on every scroll.
        low,high=0,model.rowCount()
        while low<high:
            middle=(low+high)//2
            if view.visualRect(model.index(middle)).bottom()<viewport.top():low=middle+1
            else:high=middle
        visible=[]
        next_row=low
        while next_row<model.rowCount():
            rect=view.visualRect(model.index(next_row))
            if rect.top()>viewport.bottom():break
            if rect.intersects(viewport):visible.append((next_row,rect))
            next_row+=1
        upcoming=[]
        while next_row<model.rowCount() and len(upcoming)<30:
            row=model.rows[next_row]
            if not row.get('is_folder') and row.get('kind') in {'image','design','vector'}:
                upcoming.append((next_row,view.visualRect(model.index(next_row))))
            next_row+=1
        view._thumbnail_rows={i for i,_ in visible+upcoming}

        # Request horizontal bands in top-to-bottom order, then prefetch.
        view._thumbnail_groups=[]
        for i,rect in visible+upcoming:
            index=model.index(i)
            row=model.rows[i]
            names=set(row.get('preview_thumbs',[]))
            name=self.thumbnail_name(row)
            if name:names.add(name)
            if not view._thumbnail_groups or view._thumbnail_groups[-1][0]!=rect.top():
                view._thumbnail_groups.append((rect.top(),set(),set()))
            view._thumbnail_groups[-1][1].add(i)
            view._thumbnail_groups[-1][2].update(names)
            self.get_for(row,index,view,reveal=False)
            for name in row.get('preview_thumbs',[]):self.get_for(row,index,view,name,reveal=False)
        self._reveal_rows(view)

    def _reveal_rows(self,view):
        # Publish an entire band together; an early result in its leftmost card
        # must not appear before the rest of that band or a band above it.
        revealed=set()
        for _,indices,names in getattr(view,'_thumbnail_groups',[]):
            if not names.issubset(self.items):break
            revealed.update(indices)
        view._thumbnail_revealed=revealed

    def discard_pending(self):
        self.pending.clear()

    def clear(self):
        self.items.clear()
        self.discard_pending()


class AssetDelegate(QStyledItemDelegate):
    favoriteClicked=Signal(int)
    def __init__(self,cache,parent=None):
        super().__init__(parent)
        self.cache=cache
        if isinstance(cache,ThumbnailCache):cache.ready.connect(parent.viewport().update)
        self.card_width=184
        self.pure_mode=False
        self.crop=False
        self._layout_key=None
        self._sizes=[]
        from .native import gallery
        self._native_gallery=gallery(self)

    def prepare_layout(self):
        view=self.parent();model=view.model()
        rows=model.rows if model is not None else []
        # IconMode reserves one extra frame width when wrapping variable-size items.
        width=max(1,view.viewport().width()-view.frameWidth())
        key=(width,self.card_width,id(rows),len(rows),self.pure_mode)
        if key==self._layout_key:return
        self._layout_key=key
        if self._native_gallery is not None:
            self._sizes=self._native_gallery.layout(self,width)
            return
        self._sizes=[QSize() for _ in rows]
        target=max(40,self.card_width*.75)
        gap=12
        ratios=[]
        for row in rows:
            w,h=row.get('width',0),row.get('height',0)
            ratios.append(w/h if w and h and not row.get('is_folder') else 4/3)
        start=0
        while start<len(rows):
            end=start;total=0
            while end<len(rows):
                candidate=total+ratios[end]
                height=max(1,width-gap*(end-start+1))/candidate
                if end>start and height<target:
                    previous=max(1,width-gap*(end-start))/total
                    if abs(previous-target)<abs(height-target):break
                total=candidate;end+=1
                if height<=target:break
            count=end-start
            height=max(1,(width-count*gap)/total)
            # A short final row stays at the chosen thumbnail size.
            if end==len(rows):height=min(target,height)
            image_height=max(1,round(height))
            remaining=width
            for offset,i in enumerate(range(start,end)):
                item_width=max(gap+1,round(ratios[i]*height)+gap)
                if offset==count-1 and height!=target:item_width=max(gap+1,remaining)
                item_width=min(width,item_width)
                caption=12 if self.pure_mode and not rows[i].get('is_folder') else 62
                self._sizes[i]=QSize(item_width,image_height+caption)
                remaining-=item_width
            start=end

    def sizeHint(self, option, index):
        self.prepare_layout()
        return self._sizes[index.row()] if 0 <= index.row() < len(self._sizes) else QSize(self.card_width, int(self.card_width * 0.75) + 62)

    def image_rect(self, rect, is_folder=False):
        caption = 12 if self.pure_mode and (not is_folder) else 62
        return QRect(rect.x() + 6, rect.y() + 6, max(1, rect.width() - 12), max(1, rect.height() - caption))

    def title_rect(self, rect, is_folder=False):
        image = self.image_rect(rect, is_folder)
        if self.pure_mode and (not is_folder):
            return QRect(image.x(), image.bottom() - 22, image.width(), 22)
        return QRect(image.x(), image.bottom() + 8, image.width(), 20)

    def paint_folder_previews(self, p, rect, pictures, color):
        from PySide6.QtGui import QPainterPath
        area = QRectF(rect).adjusted(4, 4, -4, -4)
        width = area.width() * 0.76
        height = area.height() * 0.74
        radius = 5
        layers = [(2, 0.055, -0.065, 8), (1, -0.045, -0.035, -6), (0, 0, 0.055, 0)]
        for (number, dx, dy, angle) in layers:
            if number >= len(pictures):
                continue
            p.save()
            p.translate(area.center().x() + dx * area.width(), area.center().y() + dy * area.height())
            p.rotate(angle)
            paper = QRectF(-width / 2, -height / 2, width, height)
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor(0, 0, 0, 75))
            p.drawRoundedRect(paper.translated(1, 3), radius, radius)
            p.setPen(QPen(QColor('#70747d'), 1))
            p.setBrush(QColor(COLORS['card']))
            p.drawRoundedRect(paper, radius, radius)
            image = paper.adjusted(2, 2, -2, -2)
            clip = QPainterPath()
            clip.addRoundedRect(image, max(1, radius - 1), max(1, radius - 1))
            p.setClipPath(clip)
            pix = pictures[number].scaled(image.size().toSize(), Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation)
            p.drawPixmap(round(image.center().x() - pix.width() / 2), round(image.center().y() - pix.height() / 2), pix)
            p.restore()
        size = 24
        badge = QRect(rect.right() - size - 5, rect.bottom() - size - 4, size + 2, size + 2)
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QColor(COLORS['card']))
        p.drawRoundedRect(badge.adjusted(-3, -3, 3, 3), 4, 4)
        icon('folder', color, size).paint(p, badge)

    def paint(self, p, option, index):
        if self._native_gallery is not None:
            self._native_gallery.paint(self, p, option, index)
            return
        row = index.data(ASSET_ROLE)
        if not row:
            return
        c = COLORS
        p.save()
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        selected = bool(option.state & QStyle.StateFlag.State_Selected)
        hovered = bool(option.state & QStyle.StateFlag.State_MouseOver)
        rect = option.rect.adjusted(4, 4, -4, -4)
        p.setPen(QPen(QColor(c['accent'] if selected else c['line'] if hovered else c['bg']), 1))
        p.setBrush(QColor(c['selected'] if selected else c['hover'] if hovered else c['bg']))
        image_rect = self.image_rect(option.rect, row.get('is_folder', False))
        title_rect = self.title_rect(option.rect, row.get('is_folder', False))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QColor(c['card']))
        p.drawRoundedRect(image_rect, 5, 5)
        pix = self.cache.get_for(row, index, self.parent()) if isinstance(self.cache, ThumbnailCache) else self.cache.get(row['thumb'])
        previews = []
        if row.get('is_folder'):
            for name in row.get('preview_thumbs', []):
                picture = self.cache.get_for(row, index, self.parent(), name) if isinstance(self.cache, ThumbnailCache) else self.cache.get(name)
                if not picture.isNull():
                    previews.append(picture)
        if previews:
            self.paint_folder_previews(p, image_rect, previews, row.get('color', c['muted']))
        elif not pix.isNull():
            p.save()
            from PySide6.QtGui import QPainterPath
            clip = QPainterPath()
            clip.addRoundedRect(QRectF(image_rect), 5, 5)
            p.setClipPath(clip)
            mode = Qt.AspectRatioMode.KeepAspectRatio
            scaled = pix.scaled(image_rect.size(), mode, Qt.TransformationMode.SmoothTransformation)
            p.drawPixmap(image_rect.center().x() - scaled.width() // 2, image_rect.center().y() - scaled.height() // 2, scaled)
            p.restore()
        elif row.get('kind') not in {'image', 'vector', 'design'}:
            kind_icon = 'folder' if row.get('is_folder') else 'file'
            extent = 42
            icon(kind_icon, row.get('color', c['muted']), extent).paint(p, QRect(image_rect.center().x() - extent // 2, image_rect.center().y() - extent // 2, extent, extent))
            if not row.get('is_folder'):
                p.setPen(QColor(c['muted']))
                p.setFont(QFont('Segoe UI', 9))
                p.drawText(image_rect.adjusted(0, 52, 0, 0), Qt.AlignmentFlag.AlignCenter, True)
        if selected:
            p.setPen(QPen(QColor(c['accent']), 3))
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.drawRoundedRect(image_rect.adjusted(-2, -2, 2, 2), 6, 6)
        p.setFont(QFont('Microsoft YaHei UI', 9))
        p.setPen(QColor(c['text']))
        show_caption = not self.pure_mode or row.get('is_folder')
        if show_caption:
            p.drawText(title_rect, Qt.AlignmentFlag.AlignVCenter, p.fontMetrics().elidedText(row['name'] if row.get('is_folder') else Path(row['name']).stem, Qt.TextElideMode.ElideMiddle, title_rect.width()))
        p.setPen(QColor(c['muted']))
        p.setFont(QFont('Segoe UI', 8))
        meta = (f"{row['width']} × {row['height']}" if row['width'] else row['ext'].upper()) + '  ' + row['ext'].upper()
        if row.get('is_folder'):
            meta = '文件夹'
        if show_caption:
            p.drawText(QRect(title_rect.x(), title_rect.bottom() + 1, title_rect.width(), 17), Qt.AlignmentFlag.AlignVCenter, meta)
        if not row.get('is_folder') and (row['favorite'] or hovered):
            badge = QRect(image_rect.right() - 29, image_rect.top() + 7, 23, 23)
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor('#b0232630'))
            p.drawRoundedRect(badge, 6, 6)
            icon('heart', '#efb456' if row['favorite'] else '#d3d5df', 15).paint(p, badge.adjusted(4, 4, -4, -4))
        if row['rating']:
            p.setFont(QFont('Segoe UI', 8))
            p.setPen(QColor('#efb456'))
            p.drawText(QRect(image_rect.x() + 8, image_rect.y() + 7, 75, 18), Qt.AlignmentFlag.AlignLeft, '★' * row['rating'])
        if row['missing']:
            icon('warning', '#eda875', 18).paint(p, QRect(image_rect.x() + 7, image_rect.bottom() - 25, 18, 18))
        p.restore()

    def editorEvent(self, event, model, option, index):
        from PySide6.QtCore import QEvent
        if index.data(ASSET_ROLE).get('is_folder'):
            return False
        if event.type() == QEvent.Type.MouseButtonRelease and event.button() == Qt.MouseButton.LeftButton:
            rect = option.rect.adjusted(4, 4, -4, -4)
            image = self.image_rect(option.rect)
            badge = QRect(image.right() - 29, image.top() + 7, 23, 23)
            if badge.contains(event.pos()):
                self.favoriteClicked.emit(index.data(ASSET_ROLE)['id'])
                return True
        return False


class AssetView(QListView):
    quickPreviewRequested=Signal(dict)
    quickPreviewFinished=Signal()
    foldersDropped=Signal(list,dict)
    assetsDropped=Signal(list,dict)
    externalFolderDrop=Signal(list,dict)
    previewRequested=Signal()
    externalDrop=Signal(list)
    zoomRequested=Signal(int)
    def __init__(self,parent=None):
        super().__init__(parent)
        self.setViewMode(QListView.ViewMode.IconMode)
        self.setResizeMode(QListView.ResizeMode.Adjust)
        self.setMovement(QListView.Movement.Static)
        self.setSelectionMode(QAbstractItemView.SelectionMode.ExtendedSelection)
        self.setSelectionRectVisible(True)
        self.setUniformItemSizes(False)
        self.setSpacing(0)
        self.setMouseTracking(True)
        self.setDragEnabled(True)
        self.setAcceptDrops(True)
        self.setDropIndicatorShown(True)
        self.setDragDropMode(QAbstractItemView.DragDropMode.DragDrop)
        self.setEditTriggers(QAbstractItemView.EditTrigger.NoEditTriggers)
        self.setVerticalScrollMode(QAbstractItemView.ScrollMode.ScrollPerPixel)
        # Justified rows can get taller as the viewport gets wider. An automatic
        # scrollbar can therefore hide/show forever at the overflow threshold.
        # Keep its gutter reserved so layout width never depends on overflow.
        self.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOn)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
        self.setStyleSheet("QListView { padding: 10px; }")
        self._folder_drop_point=None
        self._middle_preview=False
        self._thumbnail_plan_key=None
        self._thumbnail_rows=set()

    def scrollContentsBy(self,dx,dy):
        delegate=self.itemDelegate()
        if isinstance(delegate,AssetDelegate) and isinstance(delegate.cache,ThumbnailCache):
            delegate.cache.discard_pending()
            self._thumbnail_plan_key=None
        super().scrollContentsBy(dx,dy)
        # Repaint the entire visible area so every grey placeholder is requeued.
        self.viewport().update()

    def mousePressEvent(self,event):
        if event.button()==Qt.MouseButton.MiddleButton:
            row=self.indexAt(event.position().toPoint()).data(ASSET_ROLE)
            if row and not row.get('is_folder') and row.get('kind') in {'image','vector','design'}:
                self._middle_preview=True
                self.quickPreviewRequested.emit(row)
            event.accept();return
        super().mousePressEvent(event)

    def mouseMoveEvent(self,event):
        if self._middle_preview:
            event.accept();return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self,event):
        if event.button()==Qt.MouseButton.MiddleButton:
            self._middle_preview=False;self.quickPreviewFinished.emit();event.accept();return
        super().mouseReleaseEvent(event)

    def paintEvent(self, event):
        delegate = self.itemDelegate()
        if isinstance(delegate, AssetDelegate) and isinstance(delegate.cache, ThumbnailCache):
            delegate.cache.schedule_view(self)
        super().paintEvent(event)
        point = self._folder_drop_point
        if point is None:
            return
        index = self.indexAt(point)
        if not index.isValid() or not self.drop_folder_at(point):
            return
        rect = self.visualRect(index).adjusted(3, 3, -3, -3)
        target = self.folder_drop_target(point)
        painter = QPainter(self.viewport())
        painter.setPen(QPen(QColor(COLORS['accent']), 2))
        if target.get('placement'):
            x = rect.left() if target['placement'] == 'before' else rect.right()
            painter.drawLine(x, rect.top(), x, rect.bottom())
        else:
            painter.drawRect(rect)
        painter.end()

    def dragLeaveEvent(self,event):
        self._folder_drop_point=None;self.viewport().update();super().dragLeaveEvent(event)

    def doItemsLayout(self):
        self._thumbnail_plan_key = None
        delegate = self.itemDelegate()
        if isinstance(delegate, AssetDelegate):
            delegate._layout_key = None
            delegate.prepare_layout()
        super().doItemsLayout()

    def resizeEvent(self,event):
        super().resizeEvent(event)
        self.doItemsLayout()

    def keyPressEvent(self,event):
        if event.key()==Qt.Key.Key_Space and not event.modifiers():
            self.previewRequested.emit()
            event.accept()
        else:
            super().keyPressEvent(event)

    def wheelEvent(self,event):
        if self._middle_preview:
            event.accept();return
        if event.modifiers() & Qt.KeyboardModifier.ControlModifier:
            self.zoomRequested.emit(12 if event.angleDelta().y()>0 else -12)
            event.accept()
        elif event.pixelDelta().y():
            bar=self.verticalScrollBar()
            bar.setValue(bar.value()-event.pixelDelta().y())
            event.accept()
        elif event.angleDelta().y():
            index=self.indexAt(QPoint(0,0))
            if not index.isValid() and self.model() is not None:index=self.model().index(0)
            height=self.visualRect(index).height() if index.isValid() else 64
            distance=round(event.angleDelta().y()/120*max(1,height)*1.5)
            bar=self.verticalScrollBar()
            bar.setValue(bar.value()-distance)
            event.accept()
        else:
            super().wheelEvent(event)

    def startDrag(self,actions):
        drag=QDrag(self)
        mime=self.model().mimeData(self.selectedIndexes())
        drag.setMimeData(mime)
        folder=mime.hasFormat(FOLDER_MIME)
        drag.setPixmap(icon("folder" if folder else "file",size=40).pixmap(40,40))
        drag.exec(Qt.DropAction.MoveAction if folder else Qt.DropAction.CopyAction)

    def drop_folder_at(self,point):
        row=self.indexAt(point).data(ASSET_ROLE)
        return row if row and row.get('is_folder') else None

    def folder_drop_target(self, point):
        row = self.drop_folder_at(point)
        if not row:
            return getattr(self, 'drop_target', {'type': 'section', 'key': 'folders'})
        rect = self.visualRect(self.indexAt(point))
        coordinate = point.x()
        start = rect.left()
        extent = rect.width()
        if coordinate - start < extent * 0.22:
            return dict(row, placement='before')
        if coordinate - start > extent * 0.78:
            return dict(row, placement='after')
        return row

    def dragEnterEvent(self,event):
        mime=event.mimeData()
        if mime.hasFormat(FOLDER_MIME) or mime.hasFormat(MIME) or mime.hasUrls():event.acceptProposedAction()
        else:event.ignore()

    def dragMoveEvent(self,event):
        self._folder_drop_point=event.position().toPoint() if event.mimeData().hasFormat(FOLDER_MIME) else None
        self.viewport().update()
        if event.mimeData().hasFormat(MIME) and not self.drop_folder_at(event.position().toPoint()):event.ignore()
        else:self.dragEnterEvent(event)

    def dropEvent(self,event):
        self._folder_drop_point=None;self.viewport().update()
        mime=event.mimeData();folder=self.drop_folder_at(event.position().toPoint())
        if mime.hasFormat(FOLDER_MIME):
            self.foldersDropped.emit(json.loads(bytes(mime.data(FOLDER_MIME))),self.folder_drop_target(event.position().toPoint()));event.acceptProposedAction()
        elif mime.hasFormat(MIME) and folder:
            self.assetsDropped.emit(json.loads(bytes(mime.data(MIME))),folder);event.acceptProposedAction()
        elif mime.hasUrls() and not mime.hasFormat(MIME):
            paths=[u.toLocalFile() for u in mime.urls() if u.isLocalFile()]
            if folder:self.externalFolderDrop.emit(paths,folder)
            else:self.externalDrop.emit(paths)
            event.acceptProposedAction()
        else:event.ignore()


class NavigationCountDelegate(QStyledItemDelegate):
    def paint(self,painter,option,index):
        padded=QStyleOptionViewItem(option)
        padded.rect=padded.rect.adjusted(4,0,-14,0)
        super().paint(painter,padded,index)


class NavigationTree(QTreeWidget):
    foldersDropped=Signal(list,dict)
    assetsDropped=Signal(list,dict)
    externalDrop=Signal(list,object)
    def __init__(self,parent=None):
        super().__init__(parent)
        self.setObjectName('navigationTree')
        self.setMouseTracking(True)
        self._hovered_index=QPersistentModelIndex()
        self.setItemDelegateForColumn(1,NavigationCountDelegate(self))
        self.setHeaderHidden(True)
        self.setIndentation(15)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
        self.setAcceptDrops(True)
        self.setDropIndicatorShown(True)
        self.setSelectionMode(QAbstractItemView.SelectionMode.ExtendedSelection)
        self.setDragEnabled(True)
        self.setDragDropMode(QAbstractItemView.DragDropMode.DragDrop)
        self._folder_drop=None

    def fit_count_column(self):
        self.ensurePolished()
        width=64
        def measure(parent):
            nonlocal width
            for i in range(parent.childCount()):
                item=parent.child(i)
                width=max(width,self.fontMetrics().horizontalAdvance(item.text(1))+30)
                measure(item)
        measure(self.invisibleRootItem())
        self.setColumnWidth(1,width)

    def drawRow(self,painter,option,index):
        selected=self.selectionModel().isRowSelected(index.row(),index.parent())
        hovered=self._hovered_index==index.siblingAtColumn(0)
        if selected or hovered:
            painter.fillRect(QRect(0,option.rect.top(),self.viewport().width(),option.rect.height()),QColor(COLORS['selected' if selected else 'hover']))
        super().drawRow(painter,option,index)

    def mouseMoveEvent(self,event):
        index=self.indexAt(event.position().toPoint()).siblingAtColumn(0)
        if index.isValid() and not index.flags() & Qt.ItemFlag.ItemIsSelectable:index=QModelIndex()
        hovered=QPersistentModelIndex(index)
        if hovered!=self._hovered_index:
            self._hovered_index=hovered;self.viewport().update()
        super().mouseMoveEvent(event)

    def leaveEvent(self,event):
        self._hovered_index=QPersistentModelIndex();self.viewport().update()
        super().leaveEvent(event)

    def folder_drop_target(self,point):
        item=self.itemAt(point);data=item.data(0,Qt.ItemDataRole.UserRole) if item else None
        if not data or (data.get('type')!='folder' and data.get('key')!='folders'):return None
        if data.get('type')=='folder':
            rect=self.visualItemRect(item);margin=max(4,rect.height()//4)
            if point.y()<rect.top()+margin:return dict(data,placement='before')
            if point.y()>rect.bottom()-margin:return dict(data,placement='after')
        return data

    def paintEvent(self,event):
        super().paintEvent(event)
        if not self._folder_drop:return
        item,target=self._folder_drop
        rect=self.visualItemRect(item)
        painter=QPainter(self.viewport());painter.setPen(QPen(QColor(COLORS['accent']),2))
        if target.get('placement'):
            y=rect.top() if target['placement']=='before' else rect.bottom()
            painter.drawLine(rect.left(),y,rect.right(),y)
        else:painter.drawRect(rect.adjusted(1,1,-1,-1))
        painter.end()

    def dragLeaveEvent(self,event):
        self._folder_drop=None;self.viewport().update();super().dragLeaveEvent(event)

    def mousePressEvent(self,event):
        item=self.itemAt(event.position().toPoint())
        if event.button()==Qt.MouseButton.RightButton and item and item.isSelected():event.accept();return
        super().mousePressEvent(event)

    def startDrag(self,actions):
        data=[item.data(0,Qt.ItemDataRole.UserRole) for item in self.selectedItems()]
        data=[d for d in data if d and d.get('type')=='folder']
        if not data:return
        mime=QMimeData();mime.setData(FOLDER_MIME,json.dumps(data).encode());drag=QDrag(self);drag.setMimeData(mime);drag.setPixmap(icon('folder',size=32).pixmap(32,32));drag.exec(Qt.DropAction.MoveAction)

    def dragEnterEvent(self,event):
        if event.mimeData().hasFormat(FOLDER_MIME) or event.mimeData().hasFormat(MIME) or event.mimeData().hasUrls():event.acceptProposedAction()

    def dragMoveEvent(self,event):
        item=self.itemAt(event.position().toPoint());data=item.data(0,Qt.ItemDataRole.UserRole) if item else None
        if event.mimeData().hasFormat(FOLDER_MIME):
            target=self.folder_drop_target(event.position().toPoint())
            self._folder_drop=(item,target) if target else None;self.viewport().update()
            if target:event.acceptProposedAction()
            else:event.ignore()
        elif event.mimeData().hasFormat(MIME) and (not data or data.get('type') not in {'folder','tag'}):event.ignore()
        else:event.acceptProposedAction()

    def dropEvent(self,event):
        item=self.itemAt(event.position().toPoint());data=item.data(0,Qt.ItemDataRole.UserRole) if item else None
        self._folder_drop=None;self.viewport().update()
        if event.mimeData().hasFormat(FOLDER_MIME) and data and (data.get('type')=='folder' or data.get('key')=='folders'):
            self.foldersDropped.emit(json.loads(bytes(event.mimeData().data(FOLDER_MIME))),self.folder_drop_target(event.position().toPoint()));event.acceptProposedAction()
        elif event.mimeData().hasFormat(MIME) and data and data.get('type') in {'folder','tag'}:
            self.assetsDropped.emit(json.loads(bytes(event.mimeData().data(MIME))),data);event.acceptProposedAction()
        elif event.mimeData().hasUrls() and not event.mimeData().hasFormat(MIME):
            self.externalDrop.emit([u.toLocalFile() for u in event.mimeData().urls() if u.isLocalFile()],data);event.acceptProposedAction()
        else:event.ignore()
