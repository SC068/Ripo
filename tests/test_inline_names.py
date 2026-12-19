"""User-facing creation and naming must happen at the visible name."""
from pathlib import Path
from PySide6.QtCore import Qt
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication
from test_ux import ux,wait_idle


def editor(w):
    edit=w.name_editor
    assert edit and edit.isVisible() and not edit.isWindow()
    assert not w.sheet.isVisible()
    assert QApplication.activeModalWidget() is None
    return edit


def commit(w,text):
    edit=editor(w);edit.setText(text);QTest.keyClick(edit,Qt.Key.Key_Return);wait_idle(w)
    QTest.qWait(80)


def test_create_then_name_at_tree_row_and_rename_nested(ux,app):
    w,folder,tmp=ux
    w.create_folder();wait_idle(w)
    edit=editor(w)
    assert (folder/'新建文件夹').is_dir()
    assert edit.parentWidget() is w.nav.viewport()
    assert edit.selectedText()=='新建文件夹'
    assert w.filters['folder']=='新建文件夹'
    item=w.nav.currentItem();rect=w.nav.visualItemRect(item)
    assert rect.contains(edit.geometry().center())
    w.refresh();assert w.name_editor is edit and edit.hasFocus()
    commit(w,'设计参考')
    assert (folder/'设计参考').is_dir() and not (folder/'新建文件夹').exists()
    assert w.filters['folder']=='设计参考'
    data=w.nav.currentItem().data(0,Qt.ItemDataRole.UserRole)
    w.create_folder(data);wait_idle(w);commit(w,'子文件夹')
    assert (folder/'设计参考'/'子文件夹').is_dir()
    w.undo_stack.undo();wait_idle(w)
    assert (folder/'设计参考'/'新建文件夹').is_dir()


def test_escape_keeps_created_folder_and_duplicate_default_is_unique(ux,app):
    w,folder,tmp=ux
    w.create_folder();wait_idle(w);QTest.keyClick(editor(w),Qt.Key.Key_Escape);QTest.qWait(80)
    assert (folder/'新建文件夹').is_dir() and w.name_editor is None
    w.filters.pop('folder');w.create_folder();wait_idle(w)
    assert editor(w).text()=='新建文件夹 (2)'
    QTest.keyClick(w.name_editor,Qt.Key.Key_Escape)
    assert (folder/'新建文件夹 (2)').is_dir()


def test_invalid_folder_name_stays_inline_and_f2_renames_folder(ux,app):
    w,folder,tmp=ux
    item=w.nav.findItems('Editorial',Qt.MatchFlag.MatchRecursive|Qt.MatchFlag.MatchExactly)[0]
    w.nav.setCurrentItem(item);w.nav.setFocus();w.rename_selection()
    edit=editor(w);edit.setText('bad/name');QTest.keyClick(edit,Qt.Key.Key_Return)
    assert w.name_editor is edit and edit.isVisible() and (folder/'Editorial').is_dir()
    commit(w,'Renamed folder')
    assert (folder/'Renamed folder').is_dir()


def test_asset_tag_and_library_names_are_inline(ux,app):
    w,folder,tmp=ux
    w.view.setCurrentIndex(w.model.index(0));w.view.setFocus();w.rename_selection();commit(w,'Poster')
    assert (folder/'Poster.png').is_file()
    w.undo_stack.undo();wait_idle(w);QTest.qWait(80)
    assert (folder/'asset0.png').is_file()
    row=w.catalog.assets({'root_id':w.active_library_id})[0];w.catalog.set_tags([row['id']],['Old tag']);w.refresh()
    tag=w.catalog.tags(w.active_library_id)[0];w.rename_tag({'type':'tag',**tag});commit(w,'New tag')
    assert w.catalog.asset(row['id'])['tags']==['New tag']
    w.rename_current_library();assert editor(w).parentWidget() is w.heading.parentWidget();commit(w,'设计素材库')
    assert w.current_library()['name']=='设计素材库'


def test_multiselect_renames_current_asset_in_place_and_focus_out_commits(ux,app):
    w,folder,tmp=ux
    w.select_all();w.view.setFocus();w.rename_selection()
    edit=editor(w);row=w.view.currentIndex().data(Qt.ItemDataRole.UserRole+1)
    edit.setText('Current');w.search.setFocus();wait_idle(w);QTest.qWait(80)
    assert (folder/('Current'+Path(row['name']).suffix)).is_file()
    assert w.name_editor is None
