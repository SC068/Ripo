from threading import Barrier, Lock

from PIL import Image
from PySide6.QtCore import Qt

from foldera.config import data_directory
from foldera.scanner import Indexer
from foldera.store import Catalog


def test_new_images_publish_early_process_in_parallel_and_reuse_cache(tmp_path, monkeypatch):
    from foldera import scanner

    source = tmp_path / 'images'
    source.mkdir()
    for i in range(9):
        Image.new('RGB', (100 + i, 80 + i), (i * 20, 40, 100)).save(source / f'{i}.png')
    data = data_directory(tmp_path / 'data')
    catalog = Catalog(data)
    catalog.add_root(source)
    worker = Indexer(data)
    snapshots = []
    worker.changed.connect(lambda: snapshots.append(catalog.assets()), Qt.ConnectionType.DirectConnection)
    original = scanner.image_metadata
    barrier = Barrier(2)
    lock = Lock()
    active = peak = calls = 0

    def metadata(path, destination, kind):
        nonlocal active, peak, calls
        with lock:
            calls += 1
            first = calls == 1
            active += 1
            peak = max(peak, active)
        try:
            if not first:
                barrier.wait(timeout=5)
            return original(path, destination, kind)
        finally:
            with lock:
                active -= 1

    monkeypatch.setattr(scanner, 'image_metadata', metadata)
    results = []
    worker.completed.connect(results.append)
    try:
        worker.run()
        assert not results[0]['errors']
        assert peak == 2
        assert len(snapshots[0]) == 1  # Committed and visible through a separate connection.
        rows = catalog.assets()
        assert len(rows) == 9
        for row in rows:
            number = int(row['name'].split('.')[0])
            assert (row['width'], row['height']) == (100 + number, 80 + number)
            assert (data / 'thumbs' / row['thumb']).is_file()
        calls_before = calls
        again = Indexer(data)
        repeated = []
        again.completed.connect(repeated.append)
        again.run()
        assert not repeated[0]['errors']
        assert repeated[0]['updated'] == 0
        assert calls == calls_before
    finally:
        catalog.close()
