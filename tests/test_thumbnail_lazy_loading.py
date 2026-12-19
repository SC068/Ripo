import threading
import time

from PIL import Image
from PySide6.QtCore import QTimer
from PySide6.QtTest import QTest

from foldera.config import data_directory
from foldera.models import AssetDelegate, AssetModel, AssetView, ThumbnailCache
from foldera.scanner import Indexer
from foldera.store import Catalog


def test_visible_thumbnails_load_in_background_and_skip_scrolled_away_items(tmp_path, app, monkeypatch):
    from foldera import scanner

    source=tmp_path/'images'
    source.mkdir()
    for i in range(100):
        Image.new('RGB',(100,80),'red').save(source/f'{i:03d}.png')
    data=data_directory(tmp_path/'data')
    catalog=Catalog(data)
    root_id=catalog.add_root(source)
    worker=Indexer(data,lazy_thumbnails=True)
    worker.run()
    assert len(catalog.assets())==100
    assert all((row['width'],row['height'])==(100,80) for row in catalog.assets())
    assert not list((data/'thumbs').iterdir())

    release=threading.Event()
    calls=[]
    original=scanner.image_metadata
    main_thread=threading.get_ident()

    def slow_metadata(path,destination,kind):
        calls.append((path.name,threading.get_ident()))
        assert release.wait(5)
        return original(path,destination,kind)

    monkeypatch.setattr(scanner,'image_metadata',slow_metadata)
    cache=ThumbnailCache(data)
    view=AssetView()
    model=AssetModel(catalog)
    view.setModel(model)
    delegate=AssetDelegate(cache,view)
    view.setItemDelegate(delegate)
    model.load({'root_id':root_id,'sort':'name','ascending':True})
    view.resize(650,400)
    heartbeat=[]
    timer=QTimer()
    timer.timeout.connect(lambda:heartbeat.append(True))
    timer.start(5)
    try:
        view.show()
        for _ in range(8):
            app.processEvents()
            time.sleep(.01)
        assert len(calls)==2  # Bounded decoding; opening never decodes the entire library.
        assert not cache.items  # Grey placeholders while worker threads are blocked.
        assert heartbeat  # The UI event loop continues while decoding is unfinished.
        assert all(thread_id!=main_thread for _,thread_id in calls)
        visible_indices=[i for i in range(model.rowCount())
                         if view.visualRect(model.index(i)).intersects(view.viewport().rect())]
        assert view._thumbnail_rows==set(visible_indices+list(range(max(visible_indices)+1,max(visible_indices)+31)))
        lines={}
        for i in visible_indices:lines.setdefault(view.visualRect(model.index(i)).top(),[]).append(i)
        expected=visible_indices
        assert {name for name,_ in calls}=={model.rows[i]['name'] for i in expected[:2]}
        queued=[task_row['name'] for task_row,_,_ in cache.pending.values()]
        assert queued[:len(expected)-2]==[model.rows[i]['name'] for i in expected[2:]]
        view.verticalScrollBar().setValue(view.verticalScrollBar().maximum()//2)
        QTest.qWait(30)
        visible={row['name'] for i,row in enumerate(model.rows)
                 if view.visualRect(model.index(i)).intersects(view.viewport().rect())}
        allowed={model.rows[i]['name'] for i in view._thumbnail_rows}
        assert len(allowed)==len(visible)+30
        first={name for name,_ in calls}
        release.set()
        deadline=time.monotonic()+5
        while (cache.active or cache.pending) and time.monotonic()<deadline:
            app.processEvents()
            time.sleep(.01)
        assert not cache.active and not cache.pending
        assert {name for name,_ in calls}<=first|allowed
        assert {name for name,_ in calls}>=allowed
        assert len(calls)<=len(visible)+32
        assert all(not pix.isNull() for pix in cache.items.values())
        assert sum(bool(row['thumb']) for row in catalog.assets())==len(calls)
        assert len(calls)==len({name for name,_ in calls})
    finally:
        release.set()
        timer.stop()
        cache.discard_pending()
        cache.pool.waitForDone(5000)
        app.processEvents()
        view.close()
        catalog.close()


def test_whole_rows_are_revealed_top_to_bottom_even_if_results_arrive_out_of_order(tmp_path,app):
    from PySide6.QtGui import QPixmap

    cache=ThumbnailCache(tmp_path)
    view=AssetView()
    model=AssetModel(None)
    model.rows=[dict(thumb=f'{i}.webp',kind='image') for i in range(6)]
    view.setModel(model)
    view._thumbnail_groups=[(0,{0,1,2},{'0.webp','1.webp','2.webp'}),
                            (100,{3,4,5},{'3.webp','4.webp','5.webp'})]
    pix=QPixmap(10,10)
    pix.fill()
    try:
        # A complete lower row and the leftmost upper card must remain grey.
        cache.items.update({name:pix for name in ['0.webp','3.webp','4.webp','5.webp']})
        cache._reveal_rows(view)
        assert view._thumbnail_revealed==set()
        assert cache.get_for(model.rows[0],model.index(0),view).isNull()
        assert cache.get_for(model.rows[3],model.index(3),view).isNull()
        cache.items['1.webp']=pix
        cache._reveal_rows(view)
        assert view._thumbnail_revealed==set()
        cache.items['2.webp']=pix
        cache._reveal_rows(view)
        assert view._thumbnail_revealed==set(range(6))
        assert all(not cache.get_for(row,model.index(i),view).isNull() for i,row in enumerate(model.rows))
        # A failed decode counts as complete so it cannot block rows below it.
        cache.items['2.webp']=QPixmap()
        cache._reveal_rows(view)
        assert view._thumbnail_revealed==set(range(6))
    finally:
        view.close()
