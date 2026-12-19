"""Compare native Qt replacements to the existing behavior, without desktop capture."""
import random

import pytest
from PySide6.QtCore import Qt, QRect
from PySide6.QtGui import QImage, QPainter, QPixmap
from PySide6.QtWidgets import QStyle, QStyleOptionViewItem

from foldera.models import AssetModel, AssetView, AssetDelegate, ASSET_ROLE
from foldera.native import library


@pytest.fixture
def native_gallery(app):
    if library() is None:
        pytest.skip('Build the C++ migration module with scripts/build_cpp.py first')
    class Cache:
        def __init__(self):
            self.pix = QPixmap(120, 80)
            self.pix.fill('#6090be')
        def get(self, name):
            return self.pix if name else QPixmap()
    view = AssetView()
    model = AssetModel(None, view)
    view.setModel(model)
    delegate = AssetDelegate(Cache(), view)
    view.setItemDelegate(delegate)
    yield view, model, delegate
    view.close()
    view.deleteLater()
    app.processEvents()


def row(**changes):
    value = dict(id=1, root_id=1, root_path='D:/素材库', rel_path='原图.png', name='原图.png',
                 width=120, height=80, kind='image', thumb='image.webp', ext='png',
                 favorite=0, rating=0, missing=0, size=34, tags=['参考', 'UI'],
                 mtime_ns=1793212345678901200, added=1793212345.5, note='中文备注',
                 source='https://example.test/', palette=['#6090be'])
    value.update(changes)
    return value


def test_native_model_preserves_records_and_mime(native_gallery):
    _, model, _ = native_gallery
    assert model.native_backend
    model.beginResetModel()
    model.rows = [row()]
    model.endResetModel()
    assert model.index(0).data(ASSET_ROLE) == model.rows[0]
    mime = model.mimeData([model.index(0)])
    assert bytes(mime.data('application/x-foldera-assets')) == b'[1]'
    assert mime.urls()[0].toLocalFile().replace('\\', '/') == 'D:/素材库/原图.png'
    # Existing callers may populate a standalone model before installing it in a view.
    model.rows = [row(id=2), row(id=3)]
    assert model.rowCount() == 2
    assert model.index(1).data(ASSET_ROLE)['id'] == 3


@pytest.mark.parametrize('pure', [False, True])
def test_native_layout_matches_existing_algorithm(native_gallery, pure):
    view, model, delegate = native_gallery
    rng = random.Random(34)
    model.beginResetModel()
    model.rows = [row(id=i, width=rng.randrange(1, 4000), height=rng.randrange(1, 4000),
                      is_folder=i % 13 == 0) for i in range(1000)]
    model.endResetModel()
    native = delegate._native_gallery
    delegate.pure_mode = pure
    for width, zoom in [(240, 80), (760, 184), (1400, 320)]:
        view.resize(width, 700)
        delegate.card_width = zoom
        delegate._layout_key = None
        delegate.prepare_layout()
        actual = list(delegate._sizes)
        delegate._native_gallery = None
        delegate._layout_key = None
        delegate.prepare_layout()
        assert actual == delegate._sizes
        delegate._native_gallery = native


@pytest.mark.parametrize('kind,thumb', [('image','image.webp'), ('folder',''), ('font',''), ('video',''), ('text','')])
@pytest.mark.parametrize('pure', [False, True])
def test_native_paint_matches_existing_pixels(native_gallery, kind, thumb, pure):
    _, model, delegate = native_gallery
    model.beginResetModel()
    model.rows = [row(kind=kind, thumb=thumb, is_folder=kind=='folder', favorite=kind!='folder',
                      rating=3 if kind!='folder' else 0, missing=1,
                      preview_thumbs=['a.webp','b.webp','c.webp'] if kind=='folder' else [], color='#ff6600')]
    model.endResetModel()
    delegate.pure_mode = pure
    option = QStyleOptionViewItem()
    option.rect = QRect(0, 0, 230, 220)
    option.state = QStyle.StateFlag.State_Selected | QStyle.StateFlag.State_MouseOver
    native = delegate._native_gallery
    images = []
    for backend in (native, None):
        delegate._native_gallery = backend
        image = QImage(option.rect.size(), QImage.Format.Format_ARGB32_Premultiplied)
        image.fill('#242628')
        painter = QPainter(image)
        delegate.paint(painter, option, model.index(0))
        painter.end()
        images.append(image)
    delegate._native_gallery = native
    assert images[0] == images[1], 'C++ rendering changed the existing gallery appearance'


def test_native_scan_reuses_python_catalog_and_preserves_external_rename(tmp_path, app, monkeypatch):
    from PIL import Image
    from foldera import native
    from foldera.config import data_directory
    from foldera.scanner import Indexer
    from foldera.store import Catalog
    if library() is None:
        pytest.skip('Native module is not built')
    source = tmp_path / '原素材'
    source.mkdir()
    Image.new('RGB', (300, 200), '#6090be').save(source / '旧图.png')
    data = data_directory(tmp_path / 'data')
    with monkeypatch.context() as legacy:
        legacy.setattr(native, 'library', lambda: None)
        catalog = Catalog(data)
        root = catalog.add_root(source)
        worker = Indexer(data)
        worker.run()
        row = catalog.assets()[0]
        catalog.update([row['id']], rating=4, favorite=1, note='保留备注')
        catalog.set_tags([row['id']], ['保留标签'])
        catalog.close()
    # The C++ scanner must understand Python's exact Windows file identity and nanoseconds.
    (source / '旧图.png').rename(source / '新图.png')
    results = []
    worker = Indexer(data)
    worker.completed.connect(results.append)
    worker.run()
    assert not results[0]['errors']
    catalog = Catalog(data)
    try:
        rows = catalog.assets({'root_id': root})
        assert len(rows) == 1
        assert rows[0]['id'] == row['id'] and rows[0]['name'] == '新图.png'
        assert rows[0]['rating'] == 4 and rows[0]['favorite'] == 1
        assert rows[0]['note'] == '保留备注' and rows[0]['tags'] == ['保留标签']
        assert rows[0]['mtime_ns'] == row['mtime_ns']
    finally:
        catalog.close()


def test_native_database_rollback_backup_and_thread_boundary(tmp_path, app):
    import sqlite3
    import threading
    from foldera.native import Database
    if library() is None:
        pytest.skip('Native module is not built')
    path = tmp_path / '事务.sqlite3'
    database = Database(path)
    try:
        database.execute('CREATE TABLE values_ (id INTEGER PRIMARY KEY, name TEXT UNIQUE)')
        with database:
            database.execute('INSERT INTO values_ VALUES(?,?)', (1, '中文'))
        with pytest.raises(sqlite3.IntegrityError):
            with database:
                database.execute('INSERT INTO values_ VALUES(?,?)', (2, '新值'))
                database.execute('INSERT INTO values_ VALUES(?,?)', (3, '中文'))
        assert database.execute('SELECT COUNT(*) FROM values_').fetchone()[0] == 1
        failures = []
        def other_thread():
            try:database.execute('SELECT * FROM values_')
            except sqlite3.ProgrammingError:failures.append(True)
        worker = threading.Thread(target=other_thread)
        worker.start();worker.join(3)
        assert failures == [True]
        destination = tmp_path / 'backup.sqlite3'
        destination.write_bytes(b'old backup')
        database.backup(destination)
        with sqlite3.connect(destination) as copy:
            assert copy.execute('SELECT name FROM values_').fetchone()[0] == '中文'
        assert not list(tmp_path.glob('.foldera-backup-*'))
    finally:
        database.close()


def test_native_indexer_reports_catalog_open_failure_once(tmp_path, app, monkeypatch):
    import sqlite3
    from foldera import scanner
    if library() is None:
        pytest.skip('Native module is not built')
    def offline(*args, **kwargs):
        raise sqlite3.OperationalError('catalog unavailable')
    monkeypatch.setattr(scanner, 'Catalog', offline)
    worker = scanner.Indexer(tmp_path)
    completed = []
    worker.completed.connect(completed.append)
    worker.run()
    assert len(completed) == 1
    assert completed[0]['errors'] == ['catalog unavailable']
