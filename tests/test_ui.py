from pathlib import Path
import pytest
from PIL import Image
from PySide6.QtCore import Qt,QItemSelectionModel
from PySide6.QtTest import QTest
from foldera.config import data_directory
from foldera.window import MainWindow,ExportWorker
from foldera.scanner import Indexer
from foldera.preview import PreviewDialog
from foldera.operations import BatchRenameDialog


@pytest.fixture
def window(tmp_path,app):
    data=data_directory(tmp_path/'data')
    w=MainWindow(data)
    w.settings.setValue('auto_scan',False)
    w.poll_timer.stop()
    folder=tmp_path/'mapped'
    folder.mkdir()
    (folder/'empty').mkdir()
    for n in range(5):Image.new('RGB',(240+n*10,180),(40+n*30,70,120)).save(folder/f'asset_{n}.png')
    Image.new('RGB',(80,60),'white').save(folder/'note.png')
    library_id=w.catalog.add_root(folder)
    scan=Indexer(data);scan.run()
    w.activate_library(library_id,scan=False)
    w.filters={'root_id':library_id,'view':'all','sort':'name','ascending':True}
    w.sync_controls();w.refresh();w.resize(1440,940);w.show()
    app.processEvents();app.processEvents()
    yield w
    if w.worker:w.worker.cancel();w.worker.wait(10000)
    if w.io_worker:w.io_worker.wait(10000)
    if w.preview_dialog:w.preview_dialog.close()
    w.close()
    app.processEvents()


def test_keyboard_selection_and_typing_no_interference(window,app):
    w=window
    w.view.setFocus()
    w.view.setCurrentIndex(w.model.index(0))
    app.processEvents()
    QTest.keyClick(w.view,Qt.Key.Key_F)
    QTest.qWait(100)
    assert w.catalog.asset(w.model.rows[0]['id'])['favorite']==1
    QTest.keyClick(w.view,Qt.Key.Key_4)
    QTest.qWait(100)
    assert w.catalog.asset(w.model.rows[0]['id'])['rating']==4
    w.search.setFocus()
    QTest.keyClicks(w.search,'f123')
    assert w.search.text()=='f123'
    # Undo shortcuts must not consume letters or digits while typing.
    assert w.catalog.asset(w.model.rows[0]['id'])['rating']==4


def test_multiselect_metadata_undo_and_restore(window,app):
    w=window
    for n in [0,1]:w.view.selectionModel().select(w.model.index(n),QItemSelectionModel.SelectionFlag.Select)
    w.view.setFocus()
    ids=w.selected_ids()
    assert len(ids)==2
    w.edit_metadata(ids,'tags_add',['UI','reference'])
    QTest.qWait(100)
    assert len(w.selected_ids())==2
    assert all(w.catalog.asset(i)['tags']==['reference','UI'] for i in ids)
    w.undo_stack.undo();QTest.qWait(100)
    assert all(not w.catalog.asset(i)['tags'] for i in ids)
    w.undo_stack.redo();QTest.qWait(100)
    assert all(w.catalog.asset(i)['tags'] for i in ids)
    w.remove_or_restore();QTest.qWait(100)
    assert len(w.catalog.assets({'view':'removed'}))==2
    assert all(w.catalog.path_for(w.catalog.asset(i)).exists() for i in ids)
    w.undo_stack.undo();QTest.qWait(100)
    assert not w.catalog.assets({'view':'removed'})


def test_preview_zoom_navigation_and_favorite_undo(window,app):
    w=window
    w.view.setCurrentIndex(w.model.index(0));w.view.setFocus()
    w.open_preview();app.processEvents()
    p=w.preview_dialog
    assert p.stack.currentWidget() is p.canvas
    original=p.canvas.transform().m11()
    p.canvas.zoom(1.5)
    assert p.canvas.transform().m11()>original
    first=p.row['id']
    p.toggle_favorite()
    assert w.catalog.asset(first)['favorite']==1
    p.navigate(1)
    assert p.position==1 and w.view.currentIndex().data(Qt.ItemDataRole.UserRole+1)['id']==p.row['id']
    p.close();app.processEvents()
    w.undo_stack.undo();QTest.qWait(100)
    assert w.catalog.asset(first)['favorite']==0


def test_autosave_note_and_search(window,app):
    w=window
    w.view.setCurrentIndex(w.model.index(0))
    app.processEvents()
    asset_id=w.selected_ids()[0]
    w.inspector.note.setFocus()
    w.inspector.note.setPlainText('my f123 design note')
    QTest.qWait(850)
    assert w.catalog.asset(asset_id)['note']=='my f123 design note'
    w.search.setText('f123 design')
    QTest.qWait(300)
    assert len(w.model.rows)==1
    w.clear_filters()
    assert len(w.model.rows)==6


def test_grid_and_folder_tree_layout(window,app):
    w=window
    w.view.setCurrentIndex(w.model.index(0))
    app.processEvents();app.processEvents()
    assert w.inspector.form.parentWidget().width()<=w.inspector.width()
    assert w.inspector.preview.geometry().bottom()<w.inspector.name.parentWidget().height()
    assert w.view.viewMode()==w.view.ViewMode.IconMode
    assert w.view.isWrapping()
    root=w.catalog.roots()[0]
    assert 'empty' in w.catalog.folder_paths(root['id'])
    assert len(w.nav.findItems('empty',Qt.MatchFlag.MatchRecursive|Qt.MatchFlag.MatchExactly))==1


def test_batch_rename_dialog_has_real_preview(window):
    d=BatchRenameDialog(window.model.rows[:2],window)
    d.pattern.setText('Study_{n:03d}')
    assert [name for _,name in d.changes]==['Study_001.png','Study_002.png']
    d.pattern.setText('same')
    assert d.error.text()
    d.reject()


def test_image_export_worker(window,tmp_path):
    row=window.model.rows[0]
    src=window.catalog.path_for(row)
    dst=tmp_path/'export'/'copy.png'
    worker=ExportWorker([(src,dst)])
    results=[];worker.done.connect(lambda count,error:results.append((count,error)))
    worker.run()
    assert results==[(1,'')]
    assert dst.read_bytes()==src.read_bytes() and src.exists()
    worker=ExportWorker([(src,dst)])
    results=[];worker.done.connect(lambda count,error:results.append((count,error)))
    worker.run()
    assert results[0][1] and dst.read_bytes()==src.read_bytes()


def test_delete_key_edits_search_text(window,app):
    w=window
    w.view.setCurrentIndex(w.model.index(0))
    w.search.setFocus()
    w.search.setText('abc')
    w.search.setCursorPosition(1)
    app.processEvents()
    QTest.keyClick(w.search,Qt.Key.Key_Delete)
    assert w.search.text()=='ac'
    assert not w.catalog.assets({'view':'removed'})


def test_real_background_scan_and_graceful_shutdown(window,app):
    w=window
    root=Path(w.catalog.roots()[0]['path'])
    Image.new('RGB',(80,60),'white').save(root/'new.png')
    w.scan()
    for _ in range(400):
        QTest.qWait(20)
        if w.worker is None:break
    assert w.worker is None
    assert any(r['name']=='new.png' for r in w.model.rows)
    w.search.setText('pending delayed search')
    w.close()
    QTest.qWait(350)
    assert w.is_closed


@pytest.mark.parametrize('format',['gif','svg'])
def test_multiformat_preview(window,tmp_path,app,format):
    folder=Path(window.catalog.roots()[0]['path'])
    if format=='gif':
        p=folder/'animated.gif'
        Image.new('RGB',(100,100),'red').save(p,save_all=True,append_images=[Image.new('RGB',(100,100),'blue')],duration=80,loop=0)
    elif format=='svg':
        p=folder/'vector.svg'
        p.write_text('<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100"><circle cx="50" cy="50" r="40" fill="red"/></svg>')
    indexer=Indexer(window.data_dir);indexer.run()
    row=next(r for r in window.catalog.assets() if r['name']==p.name)
    preview=PreviewDialog(window.catalog,[row],parent=window)
    preview.show();app.processEvents()
    expected=preview.canvas
    assert preview.stack.currentWidget() is expected
    if format=='gif':
        for _ in range(100):
            if preview.canvas.movie is not None:break
            QTest.qWait(20)
        assert preview.canvas.movie is not None
    preview.close();app.processEvents()
