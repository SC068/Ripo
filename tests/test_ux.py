"""Regression checks for the exact library / drag / preview workflow."""
import time
from pathlib import Path
import pytest
from PIL import Image
from PySide6.QtCore import Qt,QMimeData,QUrl,QPointF
from PySide6.QtGui import QDropEvent
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication,QMessageBox
from foldera.config import data_directory
from foldera.window import MainWindow
from foldera.scanner import Indexer
from foldera.operations import import_files,undo_import,TaskCancelled


def wait_idle(w,timeout=10000):
    limit=time.monotonic()+timeout/1000
    while time.monotonic()<limit:
        QTest.qWait(20)
        if not w.worker and not w.io_worker and not w.task_queue and not w.pending_scan:return
    raise AssertionError('background operation did not finish')


@pytest.fixture
def ux(tmp_path,app,monkeypatch):
    # Routine interactions must never call an acknowledgement or confirmation dialog.
    def forbidden(*args,**kwargs):raise AssertionError('unexpected blocking message box')
    for name in ['warning','information','question','critical']:monkeypatch.setattr(QMessageBox,name,forbidden)
    data=data_directory(tmp_path/'data');w=MainWindow(data);w.settings.setValue('auto_scan',False);w.poll_timer.stop()
    folder=tmp_path/'My Library';folder.mkdir();(folder/'Editorial').mkdir()
    for i in range(4):Image.new('RGB',(320,240),'#6b5080').save(folder/f'asset{i}.png')
    root_id,_=w.catalog.open_library(folder);Indexer(data,roots=[root_id]).run();w.activate_library(root_id,scan=False)
    w.filters.update(sort='name',ascending=True);w.sync_controls();w.refresh();w.show();app.processEvents();app.processEvents()
    yield w,folder,tmp_path
    w.settings.setValue('auto_scan',False);w.task_queue.clear();w.pending_scan=False
    if w.worker:w.worker.cancel();w.worker.wait(10000)
    if w.io_worker:w.io_worker.cancelled=True;w.io_worker.wait(10000)
    app.processEvents();w.close();app.processEvents()


def test_open_same_library_preserves_scope_without_warning(ux):
    w,folder,tmp=ux
    w.filters['folder']='Editorial';w.scope_title='Editorial';w.nav_key=('folder',w.active_library_id,'Editorial');w.refresh()
    previous=w.active_library_id;w.add_mapping(str(folder));wait_idle(w)
    assert w.active_library_id==previous and len(w.catalog.roots())==1
    assert w.filters['folder']=='Editorial'
    assert QApplication.activeModalWidget() is None


def test_library_switch_isolates_every_scope(ux):
    w,folder,tmp=ux
    first=w.active_library_id;row=w.model.rows[0]
    w.catalog.set_tags([row['id']],['Only A']);w.catalog.update([row['id']],favorite=1)
    w.catalog.save_collection('Collection A',{'root_id':first,'view':'favorites'},first)
    other=tmp/'Another Library';other.mkdir();Image.new('RGB',(50,50),'red').save(other/'b.png')
    second,_=w.catalog.open_library(other);Indexer(w.data_dir,roots=[second]).run();w.activate_library(second,scan=False)
    assert len(w.model.rows)==1 and w.model.rows[0]['name']=='b.png'
    assert w.catalog.counts(second)['favorites']==0
    assert not w.catalog.tags(second) and not w.catalog.collections(second)
    names=[i.text(0) for i in w.nav.findItems('Only A',Qt.MatchFlag.MatchRecursive|Qt.MatchFlag.MatchExactly)]
    assert not names
    assert not w.nav.findItems('My Library',Qt.MatchFlag.MatchRecursive|Qt.MatchFlag.MatchExactly)
    w.activate_library(first,scan=False)
    assert len(w.model.rows)==4 and w.catalog.counts(first)['favorites']==1
    assert [t['name'] for t in w.catalog.tags(first)]==['Only A']


def test_drop_from_desktop_adds_to_current_library_never_switches(ux):
    w,folder,tmp=ux;library_id=w.active_library_id
    desktop=tmp/'Desktop';desktop.mkdir();source=desktop/'outside.png';Image.new('RGB',(100,100),'blue').save(source)
    mime=QMimeData();mime.setUrls([QUrl.fromLocalFile(str(source))])
    event=QDropEvent(QPointF(20,20),Qt.DropAction.CopyAction,mime,Qt.MouseButton.LeftButton,Qt.KeyboardModifier.NoModifier)
    w.view.dropEvent(event);wait_idle(w)
    assert w.active_library_id==library_id
    assert source.exists() and (folder/'outside.png').exists()
    assert len(w.catalog.roots())==1
    assert any(r['name']=='outside.png' for r in w.model.rows)
    assert QApplication.activeModalWidget() is None


def test_drop_into_folder_imports_there_without_navigation(ux):
    w,folder,tmp=ux;source=tmp/'poster.png';Image.new('RGB',(100,100),'red').save(source)
    root_id=w.active_library_id
    w.map_dropped([str(source)],{'type':'folder','path':str(folder/'Editorial'),'root_id':root_id,'folder':'Editorial'})
    wait_idle(w)
    assert (folder/'Editorial'/'poster.png').exists() and source.exists()
    assert w.active_library_id==root_id and not w.filters.get('folder')


def test_duplicate_drop_keeps_both_without_prompt(ux):
    w,folder,tmp=ux;source=tmp/'asset0.png';Image.new('RGB',(60,60),'yellow').save(source)
    old=(folder/'asset0.png').read_bytes();w.map_dropped([str(source)]);wait_idle(w)
    assert (folder/'asset0.png').read_bytes()==old
    assert (folder/'asset0 (2).png').exists() and source.exists()


def test_dropped_folder_is_content_not_a_new_library(ux):
    w,folder,tmp=ux;source=tmp/'Inspiration';source.mkdir();(source/'Nested').mkdir()
    (source/'Nested'/'readme.txt').write_text('reference')
    root_id=w.active_library_id;w.map_dropped([str(source)]);wait_idle(w)
    assert w.active_library_id==root_id and len(w.catalog.roots())==1
    assert (folder/'Inspiration'/'Nested'/'readme.txt').read_text()=='reference'
    assert (source/'Nested'/'readme.txt').exists()


def test_import_can_be_undone_and_redone(ux):
    w,folder,tmp=ux;source=tmp/'new.png';Image.new('RGB',(70,70),'green').save(source)
    w.map_dropped([str(source)]);wait_idle(w)
    assert (folder/'new.png').exists()
    w.undo_stack.undo();wait_idle(w)
    assert not (folder/'new.png').exists() and source.exists()
    w.undo_stack.redo();wait_idle(w)
    assert (folder/'new.png').exists() and source.exists()


def test_preview_is_inside_main_window_and_returns_to_grid(ux,app):
    w,folder,tmp=ux;w.view.setCurrentIndex(w.model.index(1));w.view.setFocus()
    before={id(x) for x in app.topLevelWidgets() if x.isVisible()};ids=w.selected_ids();scroll=w.view.verticalScrollBar().value()
    w.open_preview();QTest.qWait(80)
    pane=w.preview_dialog
    assert pane and not pane.isWindow() and pane.parentWidget() is w.center_stack
    assert w.center_stack.currentWidget() is pane and w.nav.isVisible() and w.inspector.isVisible()
    assert {id(x) for x in app.topLevelWidgets() if x.isVisible()}==before
    assert QApplication.activeModalWidget() is None
    QTest.keyClick(pane.canvas,Qt.Key.Key_Escape);app.processEvents()
    assert w.preview_dialog is None and w.center_stack.currentWidget() is w.view
    assert w.selected_ids()==ids and w.view.verticalScrollBar().value()==scroll


def test_preview_next_changes_inspector_in_place(ux,app):
    w,folder,tmp=ux;w.view.setCurrentIndex(w.model.index(0));w.open_preview();pane=w.preview_dialog
    pane.navigate(1);app.processEvents()
    assert pane.row['id']==w.selected_ids()[0]==w.inspector.rows[0]['id']
    assert w.center_stack.currentWidget() is pane and not pane.isWindow()
    w.close_preview()


def test_tag_editor_is_nonmodal_workspace_sheet(ux,app):
    w,folder,tmp=ux;w.view.setCurrentIndex(w.model.index(0));w.edit_tags();app.processEvents()
    assert w.sheet.isVisible() and not w.sheet.dialog.isWindow()
    assert QApplication.activeModalWidget() is None and w.view.isEnabled()
    w.view.setCurrentIndex(w.model.index(2));assert w.selected_ids()[0]==w.model.rows[2]['id']
    w.sheet.dismiss()


def test_f2_rename_is_inline_and_undoable(ux,app):
    w,folder,tmp=ux;w.view.setCurrentIndex(w.model.index(0));w.view.setFocus();w.rename_selection();app.processEvents()
    assert w.inline_editor and not w.inline_editor.isWindow()
    w.inline_editor.setText('Renamed');QTest.keyClick(w.inline_editor,Qt.Key.Key_Return);wait_idle(w)
    assert (folder/'Renamed.png').exists() and not (folder/'asset0.png').exists()
    w.undo_stack.undo();wait_idle(w)
    assert (folder/'asset0.png').exists()


def test_move_during_scan_is_queued_without_blocking(ux,app):
    w,folder,tmp=ux;w.view.setCurrentIndex(w.model.index(0));asset_id=w.selected_ids()[0]
    w.scan();start=time.monotonic();w.move_to([asset_id],str(folder/'Editorial'))
    assert time.monotonic()-start<.3
    w.search.setFocus();QTest.keyClicks(w.search,'working');assert w.search.text()=='working'
    wait_idle(w);assert (folder/'Editorial'/'asset0.png').exists()
    assert QApplication.activeModalWidget() is None


def test_tag_rename_does_not_change_other_library(ux):
    w,folder,tmp=ux;first=w.active_library_id;a=w.model.rows[0]
    other=tmp/'B';other.mkdir();(other/'b.txt').write_text('b')
    second,_=w.catalog.open_library(other);Indexer(w.data_dir,roots=[second]).run();b=w.catalog.assets({'root_id':second})[0]
    w.catalog.set_tags([a['id'],b['id']],['shared'])
    tag=w.catalog.tags(first)[0];w.catalog.rename_tag(tag['id'],'renamed',first)
    assert w.catalog.asset(a['id'])['tags']==['renamed']
    assert w.catalog.asset(b['id'])['tags']==['shared']
