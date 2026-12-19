import shutil
from pathlib import Path
import pytest
from PySide6.QtCore import Qt
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QMessageBox
from test_ux import ux,wait_idle
from foldera.folder_ops import move_folders,delete_folders
from foldera.operations import rename_directory


def setup_folders(w,base):
    for rel in ['A','A/Child','B','C','Target']:
        (base/rel).mkdir(exist_ok=True,parents=True)
        with w.catalog.db:w.catalog.db.execute('INSERT OR IGNORE INTO folders(root_id,rel_path) VALUES(?,?)',(w.active_library_id,rel))
    w.refresh()
    return {rel:w.nav.findItems(Path(rel).name,Qt.MatchFlag.MatchRecursive|Qt.MatchFlag.MatchExactly)[0] for rel in ['A','A/Child','B','C','Target']}


def data(w,rel):return {'type':'folder','root_id':w.active_library_id,'folder':rel,'path':str(Path(w.current_library()['path'])/rel)}


def test_shift_ctrl_and_refresh_preserve_folder_selection(ux,app):
    w,base,tmp=ux;items=setup_folders(w,base)
    def click(item,modifier=Qt.KeyboardModifier.NoModifier):
        w.nav.scrollToItem(item);QTest.mouseClick(w.nav.viewport(),Qt.MouseButton.LeftButton,modifier,w.nav.visualItemRect(item).center())
    click(items['A']);click(items['C'],Qt.KeyboardModifier.ShiftModifier)
    assert {d['folder'] for d in w.selected_folder_data()}=={'A','A/Child','B','C'}
    click(items['B'],Qt.KeyboardModifier.ControlModifier)
    assert {d['folder'] for d in w.selected_folder_data()}=={'A','A/Child','C'}
    w.refresh();assert {d['folder'] for d in w.selected_folder_data()}=={'A','A/Child','C'}


def test_move_parent_child_once_preserves_asset_tags_color_and_undo(ux):
    w,base,tmp=ux;setup_folders(w,base)
    asset=w.model.rows[0];w.catalog.set_tags([asset['id']],['Keep']);source=base/asset['name'];source.rename(base/'A'/'Child'/source.name)
    with w.catalog.db:w.catalog.db.execute('UPDATE assets SET rel_path=? WHERE id=?',('A/Child/'+source.name,asset['id']))
    w.set_folder_colors([data(w,'A'),data(w,'A/Child')],'#ed6a6a')
    w.run_folder_move([data(w,'A'),data(w,'A/Child')],str(base/'Target'));wait_idle(w)
    assert not (base/'A').exists() and (base/'Target/A/Child'/source.name).exists()
    assert w.catalog.asset(asset['id'])['tags']==['Keep']
    assert w.catalog.asset(asset['id'])['rel_path']=='Target/A/Child/'+source.name
    assert dict(w.catalog.db.execute('SELECT rel_path,color FROM folder_settings'))=={'Target/A':'#ed6a6a','Target/A/Child':'#ed6a6a'}
    w.undo_stack.undo();wait_idle(w);assert (base/'A/Child'/source.name).exists()


def test_reject_nested_target_and_collision_before_moving(ux):
    w,base,tmp=ux;setup_folders(w,base)
    with pytest.raises(ValueError):move_folders(w.catalog,w.active_library_id,['A'],base/'A/Child')
    (base/'Target/A').mkdir()
    with pytest.raises(ValueError):move_folders(w.catalog,w.active_library_id,['B','A'],base/'Target')
    assert (base/'B').is_dir() and not (base/'Target/B').exists()


def test_delete_requires_confirmation_cancel_is_safe(ux,app,monkeypatch):
    w,base,tmp=ux;setup_folders(w,base);calls=[]
    def recycle(paths):
        calls.append(paths)
        for path in paths:shutil.move(str(path),str(tmp/('recycled-'+Path(path).name)))
    monkeypatch.setattr('foldera.folder_ops.recycle_paths',recycle)
    w.confirm_delete_folders([data(w,'A'),data(w,'A/Child')]);app.processEvents()
    assert not calls and w.folder_delete_dialog.isVisible()
    w.folder_delete_dialog.button(QMessageBox.StandardButton.Cancel).click();app.processEvents();assert (base/'A').exists() and not calls
    w.confirm_delete_folders([data(w,'A'),data(w,'A/Child')]);w.folder_delete_dialog.button(QMessageBox.StandardButton.Yes).click();wait_idle(w)
    assert len(calls)==1 and len(calls[0])==1 and not (base/'A').exists()
    assert not any(p=='A' or p.startswith('A/') for p in w.catalog.folder_paths(w.active_library_id))


def test_color_follows_rename_and_can_reset(ux):
    w,base,tmp=ux;setup_folders(w,base);w.set_folder_colors([data(w,'A'),data(w,'A/Child')],'#659ee5')
    rename_directory(w.catalog,w.active_library_id,'A','Renamed')
    assert dict(w.catalog.db.execute('SELECT rel_path,color FROM folder_settings'))=={'Renamed':'#659ee5','Renamed/Child':'#659ee5'}
    w.set_folder_colors([data(w,'Renamed')],'');assert w.catalog.db.execute('SELECT COUNT(*) FROM folder_settings').fetchone()[0]==1


def root_order(w):
    return [rel for rel in w.catalog.folder_paths(w.active_library_id) if '/' not in rel]


def test_folder_order_persists_and_matches_tree_and_content(ux):
    from foldera.store import Catalog
    w,base,tmp=ux;setup_folders(w,base)
    w.drop_folders([data(w,'C'),data(w,'B')],dict(data(w,'A'),placement='before'))
    assert root_order(w)==['B','C','A','Editorial','Target']
    w.hierarchy_check.setChecked(True);w.refresh()
    assert [row['folder'] for row in w.model.rows if row.get('is_folder')]==root_order(w)
    item=w.nav.findItems('B',Qt.MatchFlag.MatchRecursive|Qt.MatchFlag.MatchExactly)[0]
    assert [item.parent().child(i).text(0) for i in range(item.parent().childCount())]==root_order(w)
    other=Catalog(w.data_dir)
    try:assert other.folder_paths(w.active_library_id)==w.catalog.folder_paths(w.active_library_id)
    finally:other.close()
    w.undo_stack.undo();assert root_order(w)==['A','B','C','Editorial','Target']
    w.undo_stack.redo();assert root_order(w)[:3]==['B','C','A']
    rename_directory(w.catalog,w.active_library_id,'B','Z')
    assert root_order(w)[:3]==['Z','C','A']


def test_drag_between_parents_moves_and_orders_with_undo(ux):
    w,base,tmp=ux;setup_folders(w,base)
    w.drop_folders([data(w,'B')],dict(data(w,'A/Child'),placement='before'));wait_idle(w)
    assert (base/'A/B').is_dir() and not (base/'B').exists()
    assert [p for p in w.catalog.folder_paths(w.active_library_id) if Path(p).parent==Path('A')]==['A/B','A/Child']
    w.undo_stack.undo();wait_idle(w)
    assert (base/'B').is_dir() and root_order(w)==['A','B','C','Editorial','Target']
    w.undo_stack.redo();wait_idle(w)
    assert [p for p in w.catalog.folder_paths(w.active_library_id) if Path(p).parent==Path('A')]==['A/B','A/Child']


def test_tree_drop_edges_reorder_center_moves_and_menu_shifts(ux,app):
    import json
    from PySide6.QtCore import QPoint,QPointF,QMimeData
    from PySide6.QtGui import QDropEvent
    from foldera.models import FOLDER_MIME
    w,base,tmp=ux;items=setup_folders(w,base)
    item=items['B'];w.nav.scrollToItem(item);app.processEvents();rect=w.nav.visualItemRect(item)
    assert w.nav.folder_drop_target(QPoint(rect.center().x(),rect.top()+1))['placement']=='before'
    assert 'placement' not in w.nav.folder_drop_target(rect.center())
    assert w.nav.folder_drop_target(QPoint(rect.center().x(),rect.bottom()-1))['placement']=='after'
    mime=QMimeData();mime.setData(FOLDER_MIME,json.dumps([data(w,'C')]).encode())
    event=QDropEvent(QPointF(rect.center().x(),rect.top()+1),Qt.DropAction.MoveAction,mime,Qt.MouseButton.LeftButton,Qt.KeyboardModifier.NoModifier)
    w.nav.dropEvent(event)
    assert event.isAccepted() and root_order(w)[:3]==['A','C','B']
    w.undo_stack.undo()
    w.shift_folders([data(w,'C')],-1);assert root_order(w)[:3]==['A','C','B']
