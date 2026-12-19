"""Temporary ABI adapter for modules migrated to C++/Qt.

No user data is migrated or duplicated. Qt objects stay in the same process and
use the exact same Qt runtime as the existing interface. The Python interface
remains available until the complete C++ application passes parity checks.
"""
import ctypes
import json
import logging
import os
from pathlib import Path
from types import MethodType

import PySide6
import shiboken6
from PySide6.QtCore import QAbstractListModel, QSize, qVersion

ROOT = Path(__file__).resolve().parents[1]
_library = None
_dll_directory = None
_error = None


def _json(value):
    return json.dumps(value, ensure_ascii=False, separators=(',', ':')).encode('utf-8')


def library():
    global _library, _dll_directory, _error
    if _library is not None:
        return _library
    if _error is not None or os.environ.get('FOLDERA_NATIVE') == '0':
        return None
    path = ROOT / 'build/cpp/RelWithDebInfo/foldera_native.dll'
    state = ROOT / 'build/cpp/current.json'
    if state.is_file():
        try:
            path = Path(json.loads(state.read_text(encoding='utf-8'))['library']).resolve()
            if not path.is_relative_to((ROOT / 'build/cpp').resolve()):
                raise ValueError('Native library path outside the build directory')
        except (OSError,ValueError,KeyError,TypeError) as exc:
            _error = str(exc)
            return None
    if not path.is_file():
        _error = 'C++ module has not been built'
        return None
    try:
        _dll_directory = os.add_dll_directory(str(Path(PySide6.__file__).parent))
        dll = ctypes.CDLL(str(path))
        pointer, integer, text = ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p
        signatures = {
            'foldera_abi_version': (integer, []),
            'foldera_qt_version': (text, []),
            'foldera_free': (None, [pointer]),
            'foldera_scan_create': (pointer, []),
            'foldera_scan_cancel': (None, [pointer]),
            'foldera_scan_destroy': (None, [pointer]),
            'foldera_database_open': (pointer, [text, integer]),
            'foldera_database_close': (None, [pointer]),
            'foldera_database_call': (pointer, [pointer, text]),
            'foldera_catalog_call': (pointer, [pointer, text, text]),
            'foldera_model_create': (pointer, []),
            'foldera_model_destroy': (None, [pointer]),
            'foldera_model_update': (integer, [pointer, integer, text]),
            'foldera_model_begin': (None, [pointer]),
            'foldera_model_end': (integer, [pointer, text]),
            'foldera_gallery_create': (pointer, []),
            'foldera_gallery_destroy': (None, [pointer]),
            'foldera_gallery_configure': (integer, [pointer, text]),
            'foldera_gallery_layout': (integer, [pointer, integer, integer, integer, ctypes.POINTER(integer), integer]),
            'foldera_gallery_paint': (None, [pointer, pointer, pointer, integer, pointer, ctypes.POINTER(pointer), integer]),
            'foldera_instance_acquire': (integer, [pointer,text,text,text,integer,integer]),
            'foldera_instance_notify': (integer, [text,text,text,integer]),
            'foldera_canvas_create': (pointer, [pointer, text]),
            'foldera_canvas_destroy': (None, [pointer]),
            'foldera_canvas_item': (pointer, [pointer]),
            'foldera_canvas_movie': (pointer, [pointer]),
            'foldera_canvas_state': (integer, [pointer]),
            'foldera_canvas_clear': (None, [pointer]),
            'foldera_canvas_prepare': (None, [pointer, text, text, integer, integer, integer]),
            'foldera_canvas_decoded': (None, [pointer, pointer, text]),
            'foldera_canvas_command': (None, [pointer, integer, ctypes.c_double, integer]),
            'foldera_read_image': (pointer, [text, integer, integer, integer]),
            'foldera_image_destroy': (None, [pointer]),
        }
        for name, (result, arguments) in signatures.items():
            function = getattr(dll, name)
            function.restype, function.argtypes = result, arguments
        if dll.foldera_abi_version() != 1 or dll.foldera_qt_version().decode() != qVersion():
            raise RuntimeError('C++ module ABI/Qt runtime version does not match')
        _library = dll
        return dll
    except (OSError, RuntimeError, AttributeError) as exc:
        _error = str(exc)
        logging.warning('Native Qt module unavailable: %s', exc)
        return None


def status():
    dll = library()
    return {'enabled': dll is not None, 'qt': qVersion(), 'error': _error}


def pointer(obj):
    return shiboken6.getCppPointer(obj)[0]


def create_model(catalog, parent, implementation):
    dll = library()
    if dll is None:
        return None
    address = dll.foldera_model_create()
    model = shiboken6.wrapInstance(address, QAbstractListModel)
    model.setParent(parent)
    if parent is None:
        import weakref
        finalizer=weakref.finalize(model,dll.foldera_model_destroy,address)
        model.destroyed.connect(lambda *_: finalizer.detach())
    model.catalog = catalog
    model.rows = []
    model.native_backend = True
    model.native_revision = 0

    state = {"rows": (id(model.rows), len(model.rows)), "resetting": False}
    native_index, native_count = model.index, model.rowCount

    def sync(self):
        key = (id(self.rows), len(self.rows))
        if not state["resetting"] and key != state["rows"]:
            begin(self)
            end(self)

    def index(self, *args):
        sync(self)
        return native_index(*args)

    def count(self, *args):
        sync(self)
        return native_count(*args)

    def begin(self):
        state["resetting"] = True
        dll.foldera_model_begin(address)

    def end(self):
        # Serialize before ending the reset, preserving 64-bit timestamps exactly.
        for i, value in enumerate(self.rows):
            tracked = _TrackedRow(value)
            def changed(record=tracked, position=i):
                if position<len(self.rows) and self.rows[position] is record:
                    if not dll.foldera_model_update(address,position,_json(record)):
                        raise ValueError("Invalid native model record update")
                    self.native_revision += 1
            tracked._changed = changed
            self.rows[i] = tracked
        encoded = _json(self.rows)
        if not dll.foldera_model_end(address, encoded):
            raise ValueError('Invalid native model records')
        state['rows'] = (id(self.rows), len(self.rows))
        state['resetting'] = False

    model.index = MethodType(index, model)
    model.rowCount = MethodType(count, model)
    model.beginResetModel = MethodType(begin, model)
    model.endResetModel = MethodType(end, model)
    def load(self, filters):
        if not getattr(catalog, 'native_catalog', False):
            return implementation.load(self, filters)
        from .theme import COLORS
        rows = catalog._native_catalog_call('display_rows', filters=filters, folder_color=COLORS['muted'])
        self.beginResetModel()
        self.rows = rows
        self.endResetModel()

    model.load = MethodType(load, model)
    return model


class Gallery:
    def __init__(self, delegate):
        self.dll = library()
        self.address = self.dll.foldera_gallery_create()
        self.rows_key = None
        self.config_key = None
        # QObject destruction occurs on the GUI thread before QApplication dies.
        dll, address = self.dll, self.address
        delegate.destroyed.connect(lambda *_: dll.foldera_gallery_destroy(address))

    def configure(self, delegate):
        from .theme import COLORS, PATHS
        rows = delegate.parent().model().rows
        rows_key = (id(rows), len(rows), getattr(delegate.parent().model(), "native_revision", 0))
        config_key = (delegate.pure_mode, delegate.crop, tuple(COLORS.items()))
        if rows_key == self.rows_key and config_key == self.config_key:
            return
        config = dict(pure_mode=delegate.pure_mode, crop=delegate.crop)
        if rows_key != self.rows_key:
            config['rows'] = rows
        if config_key != self.config_key:
            config.update(colors=COLORS, paths=PATHS)
        if not self.dll.foldera_gallery_configure(self.address, _json(config)):
            raise ValueError('Invalid native gallery configuration')
        self.rows_key, self.config_key = rows_key, config_key

    def layout(self, delegate, width):
        self.configure(delegate)
        count = len(delegate.parent().model().rows)
        if not count:
            return []
        output = (ctypes.c_int * (count * 2))()
        actual = self.dll.foldera_gallery_layout(self.address, width, delegate.card_width, delegate.pure_mode, output, len(output))
        if actual != count:
            raise RuntimeError('Native layout record count mismatch')
        return [QSize(output[i*2], output[i*2+1]) for i in range(count)]

    def paint(self, delegate, painter, option, index):
        self.configure(delegate)
        from .models import ThumbnailCache, ASSET_ROLE
        row = delegate.parent().model().rows[index.row()]
        if not row:
            return
        cache, view = delegate.cache, delegate.parent()
        pix = cache.get_for(row, index, view) if isinstance(cache, ThumbnailCache) else cache.get(row['thumb'])
        pictures = []
        if row.get('is_folder'):
            for name in row.get('preview_thumbs', []):
                picture = cache.get_for(row, index, view, name) if isinstance(cache, ThumbnailCache) else cache.get(name)
                if not picture.isNull():
                    pictures.append(picture)
        addresses = (ctypes.c_void_p * len(pictures))(*(pointer(pixmap) for pixmap in pictures))
        self.dll.foldera_gallery_paint(self.address, pointer(painter), pointer(option), index.row(), pointer(pix), addresses, len(pictures))


def gallery(delegate):
    return Gallery(delegate) if library() else None


class NativeRow:
    """The keyed and positional row interface used by the existing catalog."""
    __slots__ = ('_columns', '_values')

    def __init__(self, columns, values):
        self._columns, self._values = columns, values

    def keys(self):
        return self._columns

    def __len__(self):
        return len(self._values)

    def __iter__(self):
        return iter(self._values)

    def __getitem__(self, key):
        if isinstance(key, str):
            try:
                key = self._columns.index(key)
            except ValueError:
                try:
                    key = [name.casefold() for name in self._columns].index(key.casefold())
                except ValueError:
                    raise IndexError('No item with that key') from None
        return self._values[key]


class NativeCursor:
    def __init__(self, result):
        self._rows = [NativeRow(result.get('columns', []), values) for values in result.get('rows', [])]
        self._offset = 0
        self.rowcount = result.get('rowcount', -1)
        self.lastrowid = result.get('lastrowid')

    def fetchone(self):
        if self._offset >= len(self._rows):
            return None
        result = self._rows[self._offset]
        self._offset += 1
        return result

    def fetchall(self):
        rows = self._rows[self._offset:]
        self._offset = len(self._rows)
        return rows

    def __iter__(self):
        while (row := self.fetchone()) is not None:
            yield row


class Database:
    native_backend = True
    row_factory = None

    def __init__(self, path, timeout=30):
        self._dll = library()
        self._trace = None
        self._address = self._dll.foldera_database_open(str(path).encode('utf-8'), int(timeout * 1000))
        try:
            self._call('transaction')  # Fail at open rather than on the first write.
        except Exception:
            self.close()
            raise

    def _call(self, action, **values):
        import sqlite3
        if not self._address:
            raise sqlite3.ProgrammingError('Cannot operate on a closed database')
        data = self._dll.foldera_database_call(self._address, _json(dict(action=action, **values)))
        if not data:
            raise MemoryError('Native database response allocation failed')
        try:
            result = json.loads(ctypes.string_at(data))
        finally:
            self._dll.foldera_free(data)
        if not result.get('ok'):
            error_type = getattr(sqlite3, result.get('type', 'OperationalError'), sqlite3.OperationalError)
            raise error_type(result.get('error', 'Native database operation failed'))
        return result

    @property
    def in_transaction(self):
        return self._call('transaction')['in_transaction']

    def set_trace_callback(self, callback):
        self._trace = callback

    def execute(self, sql, parameters=()):
        if self._trace:
            try:self._trace(sql)
            except Exception:pass
        return NativeCursor(self._call('execute', sql=sql, parameters=list(parameters)))

    def executemany(self, sql, parameters):
        return NativeCursor(self._call('executemany', sql=sql, parameters=[list(row) for row in parameters]))

    def executescript(self, sql):
        return NativeCursor(self._call('executescript', sql=sql))

    def commit(self):
        self._call('commit')

    def rollback(self):
        self._call('rollback')

    def backup(self, destination):
        self._call('backup', destination=str(destination))

    def close(self):
        if self._address:
            self._dll.foldera_database_close(self._address)
            self._address = None

    def __enter__(self):
        return self

    def __exit__(self, kind, value, traceback):
        if kind:
            self.rollback()
        else:
            self.commit()


def database(path, timeout=30):
    return Database(path, timeout) if library() else None


def bind_catalog(catalog):
    """Route completed catalog business methods to the same native service used
    by the standalone application. Keep the SQL handle for unmigrated callers.
    """
    if not getattr(catalog.db, 'native_backend', False):
        return

    def call(method, **values):
        import sqlite3
        if not catalog.db._address:
            raise sqlite3.ProgrammingError('Cannot operate on a closed database')
        raw = catalog.db._dll.foldera_catalog_call(
            catalog.db._address, str(catalog.data_dir).encode('utf-8'),
            _json(dict(method=method, **values)))
        if not raw:
            raise MemoryError('Native catalog response allocation failed')
        try:
            result = json.loads(ctypes.string_at(raw))
        finally:
            catalog.db._dll.foldera_free(raw)
        if not result.get('ok'):
            message = result.get('error', 'Native catalog operation failed')
            if 'constraint failed' in message.lower():
                raise sqlite3.IntegrityError(message)
            raise ValueError(message)
        return result.get('value')

    call('initialize')

    methods = {
        'roots': lambda include_archived=False: call('roots', archived=include_archived),
        'open_library': lambda path: (lambda r: (r['id'], r['created']))(call('open_library', path=str(path))),
        'add_root': lambda path: call('add_root', path=str(path)),
        'archive_library': lambda root_id, archived=True: call('archive_library', root_id=root_id, archived=archived),
        'rename_library': lambda root_id, name: call('rename_library', root_id=root_id, name=name),
        'relink_root': lambda root_id, path: call('relink_root', root_id=root_id, path=str(path)),
        'remove_root': lambda root_id: call('remove_root', root_id=root_id),
        'path_for': lambda row: (lambda path: Path(path) if path else None)(call('path_for', row=dict(row) if row else {})),
        'assets': lambda filters=None: call('assets', filters=filters or {}),
        'asset': lambda asset_id: call('asset', id=asset_id),
        'update': lambda ids, **changes: call('update', ids=list(ids), changes=changes),
        'metadata_snapshot': lambda ids: call('metadata_snapshot', ids=list(ids)),
        'restore_metadata': lambda snapshot: call('restore_metadata', snapshot=snapshot),
        '_set_tags': lambda asset_id, names: call('_set_tags', id=asset_id, names=list(names)),
        'set_tags': lambda ids, names, mode='replace': call('set_tags', ids=list(ids), names=list(names), mode=mode),
        'tags': lambda root_id=None: call('tags', root_id=root_id),
        'rename_tag': lambda tag_id, name, root_id=None: call('rename_tag', id=tag_id, name=name, root_id=root_id),
        'delete_tag': lambda tag_id, root_id=None: call('delete_tag', id=tag_id, root_id=root_id),
        'folder_paths': lambda root_id: call('folder_paths', root_id=root_id),
        'folder_order': lambda root_id: call('folder_order', root_id=root_id),
        'set_folder_order': lambda root_id, positions: call('set_folder_order', root_id=root_id, positions=positions),
        'place_folders': lambda root_id, paths, anchor, after=False: call('place_folders', root_id=root_id, paths=list(paths), anchor=anchor, after=after),
        'counts': lambda root_id=None: call('counts', root_id=root_id),
        'collections': lambda root_id=None: call('collections', root_id=root_id),
        'save_collection': lambda name, filters, root_id=None: call('save_collection', name=name, filters=filters, root_id=root_id),
        'delete_collection': lambda collection_id: call('delete_collection', id=collection_id),
        'backup': lambda destination: call('backup', destination=str(destination)),
    }
    catalog.__dict__.update(methods)
    catalog._native_catalog_call = call
    catalog.native_catalog = True


_SCAN_EVENT = ctypes.CFUNCTYPE(None, ctypes.c_int, ctypes.c_char_p, ctypes.c_void_p)
_SCAN_METADATA = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_void_p)


def run_scan(indexer):
    """Run the native indexer in the existing QThread, retaining its Qt signals.

    Image format decoding keeps the existing codec adapter during the migration
    so PSD/PDF/EXIF handling and extracted palettes do not change.
    """
    import threading
    from . import scanner
    dll = library()
    if dll is None:
        return None
    dll.foldera_scan_run.restype = ctypes.c_void_p
    dll.foldera_scan_run.argtypes = [ctypes.c_void_p, ctypes.c_char_p, _SCAN_EVENT, _SCAN_METADATA, ctypes.c_void_p]
    address = dll.foldera_scan_create()
    buffers, callback_errors = {}, []
    guard = threading.Lock()

    @_SCAN_EVENT
    def event(kind, encoded, _):
        try:
            value = json.loads(encoded)
            if kind == 1:
                indexer.progress.emit(value['message'], value['count'])
            elif kind == 2:
                indexer.changed.emit()
        except Exception as exc:
            callback_errors.append(str(exc))

    @_SCAN_METADATA
    def metadata(source, destination, kind, lazy, _):
        try:
            function = scanner.image_dimensions if lazy else scanner.image_metadata
            width, height, palette, thumb = function(Path(source.decode('utf-8')), Path(destination.decode('utf-8')), kind.decode('utf-8'))
            result = dict(width=width, height=height, palette=palette, thumb=thumb)
        except Exception as exc:
            result = dict(error=str(exc))
        buffer = ctypes.create_string_buffer(_json(result))
        buffers[threading.get_ident()] = buffer
        return ctypes.addressof(buffer)

    def cancel():
        with guard:
            if state['running']:
                dll.foldera_scan_cancel(address)

    state = dict(running=True)
    indexer._native_cancel = cancel
    if indexer.cancelled:
        cancel()
    try:
        encoded = _json(dict(data=str(indexer.data_dir), roots=indexer.root_ids or [], hash=indexer.hash_only, lazy=indexer.lazy_thumbnails))
        data = dll.foldera_scan_run(address, encoded, event, metadata, None)
        if not data:
            raise MemoryError('Native indexer response allocation failed')
        try:
            result = json.loads(ctypes.string_at(data))
        finally:
            dll.foldera_free(data)
        result['errors'].extend(callback_errors)
        return result
    finally:
        with guard:
            state['running'] = False
            indexer._native_cancel = None
            dll.foldera_scan_destroy(address)


def create_canvas(parent=None):
    from PySide6.QtCore import QObject, Signal, SIGNAL
    from PySide6.QtGui import QMovie
    from PySide6.QtWidgets import QGraphicsView, QGraphicsPixmapItem
    from .theme import COLORS
    dll = library()
    if dll is None:
        return None
    address = dll.foldera_canvas_create(pointer(parent) if parent else None, COLORS['canvas'].encode())
    view = shiboken6.wrapInstance(address, QGraphicsView)
    if parent is None:
        import weakref
        finalizer=weakref.finalize(view,dll.foldera_canvas_destroy,address)
        view.destroyed.connect(lambda *_: finalizer.detach())
    class Signals(QObject):
        zoomChanged = Signal(str)
        loadFailed = Signal(str)
    signals = Signals(view)
    view.item = shiboken6.wrapInstance(dll.foldera_canvas_item(address), QGraphicsPixmapItem)
    view.scene_ = view.scene()
    view.jobs = {}
    view.generation = 0
    view.path = None
    view.fitted = True
    view.allow_upscale = False
    view.rotation = 0
    view.movie = None
    view.native_backend = True
    view.zoomChanged = signals.zoomChanged
    view.loadFailed = signals.loadFailed

    def sync():
        state = dll.foldera_canvas_state(address)
        view.fitted, view.rotation = bool(state & 1), state >> 8
        movie = dll.foldera_canvas_movie(address)
        view.movie = shiboken6.wrapInstance(movie, QMovie) if movie else None

    def notify(text):
        sync()
        signals.zoomChanged.emit(text)

    QObject.connect(view, SIGNAL('zoomChanged(QString)'), notify)
    QObject.connect(view, SIGNAL('loadFailed(QString)'), signals.loadFailed.emit)

    def clear():
        view.generation += 1
        for job in view.jobs.values():
            job.cancelled = True
        dll.foldera_canvas_clear(address)
        sync()

    def decoded(token, image, error):
        view.jobs.pop(token, None)
        if token != view.generation:
            return
        dll.foldera_canvas_decoded(address, pointer(image), error.encode('utf-8'))
        sync()

    def load(path, thumbnail=None, source_size=None):
        from .preview import ImageDecodeJob, _IMAGE_POOL
        clear()
        view.path = Path(path)
        width, height = source_size or (0, 0)
        dll.foldera_canvas_prepare(address, str(path).encode('utf-8'), str(thumbnail or '').encode('utf-8'), width, height, view.allow_upscale)
        token = view.generation
        job = ImageDecodeJob(path, token)
        view.jobs[token] = job
        job.signals.loaded.connect(decoded)
        _IMAGE_POOL.start(job)
        return True

    def command(code, factor=1):
        dll.foldera_canvas_command(address, code, factor, view.allow_upscale)
        sync()

    view.clear = clear
    view.load = load
    view.decoded = decoded
    view.fit_image = lambda: command(0)
    view.actual_size = lambda: command(1)
    view.zoom = lambda factor: command(2, factor)
    view.rotate_image = lambda: command(3)
    view._notify = lambda: command(4)
    return view


def read_image(path, max_width=14000, max_height=14000):
    from PySide6.QtGui import QImage
    dll = library()
    if dll is None:
        return None
    address = dll.foldera_read_image(str(path).encode('utf-8'), max_width, max_height, 1)
    try:
        return shiboken6.wrapInstance(address, QImage).copy()
    finally:
        dll.foldera_image_destroy(address)


_REQUEST = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p)


def create_server(parent, name, handler):
    from PySide6.QtNetwork import QLocalServer
    dll = library()
    if dll is None:
        return None
    state = {}

    @_REQUEST
    def receive(encoded, _):
        try:
            result = handler(json.loads(encoded))
        except Exception as exc:
            result = {'ok': False, 'error': str(exc)}
        state['buffer'] = ctypes.create_string_buffer(_json(result))
        return ctypes.addressof(state['buffer'])

    dll.foldera_server_create.restype = ctypes.c_void_p
    dll.foldera_server_create.argtypes = [ctypes.c_void_p, ctypes.c_char_p, _REQUEST, ctypes.c_void_p]
    address = dll.foldera_server_create(pointer(parent), name.encode('utf-8'), receive, None)
    server = shiboken6.wrapInstance(address, QLocalServer)
    server._native_handler = receive
    server._native_state = state
    return server


class _TrackedRow(dict):
    _changed = None

    def __setitem__(self, key, value):
        super().__setitem__(key, value)
        if self._changed:self._changed()

    def __delitem__(self, key):
        super().__delitem__(key)
        if self._changed:self._changed()

    def update(self, *args, **kwargs):
        super().update(*args, **kwargs)
        if self._changed:self._changed()

    def pop(self, *args):
        value = super().pop(*args)
        if self._changed:self._changed()
        return value

    def clear(self):
        super().clear()
        if self._changed:self._changed()


def acquire_instance(lock, channel, data, mapping, background, timeout):
    dll = library()
    if dll is None:
        return None
    result = dll.foldera_instance_acquire(pointer(lock), channel.encode('utf-8'), str(data).encode('utf-8'), str(mapping or '').encode('utf-8'), background, int(timeout * 1000))
    if result < 0:
        raise RuntimeError('Ripo正在启动或暂时无法响应，请稍后再次打开。')
    return bool(result)


def notify_instance(channel, data, mapping, background):
    dll = library()
    if dll is None:
        return None
    return bool(dll.foldera_instance_notify(channel.encode('utf-8'), str(data).encode('utf-8'), str(mapping or '').encode('utf-8'), background))
