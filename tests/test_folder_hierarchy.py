from pathlib import Path
from PySide6.QtCore import Qt,QItemSelectionModel
from PySide6.QtTest import QTest
from PIL import Image
from foldera.scanner import Indexer
from test_ux import ux,wait_idle


def prepare(w,base):
    (base/'Editorial'/'Nested').mkdir()
    (base/'Empty').mkdir()
    Image.new('RGB',(30,30),'red').save(base/'Editorial'/'direct.png')
    Image.new('RGB',(30,30),'blue').save(base/'Editorial'/'Nested'/'deep.png')
    Indexer(w.data_dir,roots=[w.active_library_id]).run()
    w.refresh();w.hierarchy_check.setChecked(True)


def test_toggle_displays_direct_files_and_folder_cards_only(ux,app):
    w,base,tmp=ux;prepare(w,base)
    assert {r['name'] for r in w.model.rows}=={'Editorial','Empty','asset0.png','asset1.png','asset2.png','asset3.png'}
    folder=next(r for r in w.model.rows if r['name']=='Editorial');w.open_content_folder(folder)
    assert {r['name'] for r in w.model.rows}=={'Nested','direct.png'}
    assert w.settings.value('folder_hierarchy',False,type=bool)
    w.hierarchy_check.setChecked(False)
    assert {r['name'] for r in w.model.rows}=={'direct.png','deep.png'}
    w.hierarchy_check.setChecked(True);assert {r['name'] for r in w.model.rows}=={'Nested','direct.png'}


def test_folder_doubleclick_enters_empty_directory_and_back_works(ux,app):
    w,base,tmp=ux;prepare(w,base)
    index=next(w.model.index(i) for i,r in enumerate(w.model.rows) if r['name']=='Empty')
    w.view.setCurrentIndex(index);w.open_preview();assert w.filters['folder']=='Empty' and w.preview_dialog is None
    assert not w.model.rows and w.center_stack.currentWidget() is w.empty
    w.travel(-1);assert any(r['name']=='Editorial' for r in w.model.rows)


def test_folder_selection_does_not_enter_asset_metadata_or_preview(ux,app):
    w,base,tmp=ux;prepare(w,base)
    index=next(w.model.index(i) for i,r in enumerate(w.model.rows) if r.get('is_folder'))
    w.view.setCurrentIndex(index);app.processEvents();assert not w.selected_rows() and not w.selected_ids()
    assert '文件夹' in w.count_label.text()
    asset=next(w.model.index(i) for i,r in enumerate(w.model.rows) if not r.get('is_folder'));w.view.setCurrentIndex(asset);w.open_preview()
    assert w.preview_dialog and all(not r.get('is_folder') for r in w.preview_dialog.rows)
    assert len(w.preview_dialog.rows)==4;w.close_preview()


def test_folder_card_inline_rename_colors_and_drag_payload(ux,app):
    w,base,tmp=ux;prepare(w,base)
    index=next(w.model.index(i) for i,r in enumerate(w.model.rows) if r['name']=='Editorial');row=index.data(Qt.ItemDataRole.UserRole+1)
    w.set_folder_colors([row],'#ed6a6a');index=next(w.model.index(i) for i,r in enumerate(w.model.rows) if r['name']=='Editorial')
    assert index.data(Qt.ItemDataRole.UserRole+1)['color']=='#ed6a6a'
    mime=w.model.mimeData([index]);assert mime.hasFormat('application/x-foldera-folders') and not mime.hasFormat('application/x-foldera-assets')
    w.view.setCurrentIndex(index);w.view.setFocus();edit=w.rename_selection();assert edit.parentWidget() is w.view.viewport()
    edit.setText('Renamed');QTest.keyClick(edit,Qt.Key.Key_Return);wait_idle(w)
    assert (base/'Renamed'/'Nested'/'deep.png').is_file()


def test_smart_views_stay_flat_and_grid_renders_folder_cards(ux,app):
    w,base,tmp=ux;prepare(w,base);w.grab()
    w.filters['view']='favorites';w.refresh();assert not any(r.get('is_folder') for r in w.model.rows)
    assert not w.hierarchy_check.isEnabled()


def test_hide_subfolders_requires_hierarchy_and_keeps_direct_images(ux,app):
    w,base,tmp=ux
    w.hierarchy_check.setChecked(False)
    assert not w.hide_subfolders_check.isEnabled()
    prepare(w,base)
    assert w.hide_subfolders_check.isEnabled()
    folder=next(r for r in w.model.rows if r['name']=='Editorial');w.open_content_folder(folder)
    w.hide_subfolders_check.setChecked(True)
    assert {r['name'] for r in w.model.rows}=={'direct.png'}
    assert w.filters['folder']=='Editorial' and w.settings.value('hide_subfolders',False,type=bool)
    w.hierarchy_check.setChecked(False)
    assert not w.hide_subfolders_check.isEnabled() and not w.filters['hide_subfolders']
    assert {r['name'] for r in w.model.rows}=={'direct.png','deep.png'}
    w.hierarchy_check.setChecked(True)
    assert w.hide_subfolders_check.isEnabled() and w.filters['hide_subfolders']
    assert {r['name'] for r in w.model.rows}=={'direct.png'}


def test_pure_mode_removes_caption_space_and_preserves_folder_names_and_selection(ux,app):
    w,base,tmp=ux;prepare(w,base)
    index=next(w.model.index(i) for i,row in enumerate(w.model.rows) if not row.get('is_folder'))
    w.view.setCurrentIndex(index);app.processEvents()
    selected=w.selected_ids();old_height=w.view.visualRect(index).height()
    w.pure_check.setChecked(True);app.processEvents()
    assert w.delegate.pure_mode and w.settings.value('pure_mode',False,type=bool)
    assert w.selected_ids()==selected
    assert w.view.visualRect(index).height()==old_height-50
    assert any(row.get('is_folder') for row in w.model.rows)
    w.view.grab()
    w.pure_check.setChecked(False);app.processEvents()
    assert w.view.visualRect(index).height()==old_height


def test_entering_folder_card_and_history_sync_sidebar_selection(ux,app):
    w,base,tmp=ux;prepare(w,base)
    parent=w.nav.findItems('Editorial',Qt.MatchFlag.MatchRecursive|Qt.MatchFlag.MatchExactly)[0]
    w.nav.setCurrentItem(parent);w.navigate_item(parent)
    nested=next(row for row in w.model.rows if row.get('is_folder'))
    w.open_content_folder(nested);app.processEvents()
    assert [data['folder'] for data in w.selected_folder_data()]==['Editorial/Nested']
    assert w.nav.currentItem().text(0)=='Nested'
    w.travel(-1);app.processEvents()
    assert [data['folder'] for data in w.selected_folder_data()]==['Editorial']
    w.travel(1);app.processEvents()
    assert [data['folder'] for data in w.selected_folder_data()]==['Editorial/Nested']
    w.refresh();app.processEvents()
    assert [data['folder'] for data in w.selected_folder_data()]==['Editorial/Nested']


def test_refresh_keeps_manually_scrolled_sidebar_even_when_active_item_is_above(ux,app):
    w,base,tmp=ux
    with w.catalog.db:
        w.catalog.db.executemany('INSERT INTO folders(root_id,rel_path) VALUES(?,?)',[(w.active_library_id,f'Folder{i:03}') for i in range(70)])
    w.refresh();app.processEvents()
    bar=w.nav.verticalScrollBar();bar.setValue(bar.maximum()//2)
    app.processEvents();position=bar.value()
    assert position>0
    for _ in range(2):
        w.refresh();app.processEvents();QTest.qWait(30)
        assert bar.value()==position
