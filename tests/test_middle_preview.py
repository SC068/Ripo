from PySide6.QtCore import Qt,QEvent
from PySide6.QtGui import QImage
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication
from test_ux import ux


def point(w,index):
    w.view.scrollTo(w.model.index(index))
    return w.view.visualRect(w.model.index(index)).center()


def test_hold_middle_previews_hovered_image_inside_window_without_changing_browse_state(ux,app):
    w,base,tmp=ux
    w.view.setCurrentIndex(w.model.index(0))
    selected=w.selected_ids();scroll=w.view.verticalScrollBar().value()
    windows={id(widget) for widget in app.topLevelWidgets() if widget.isVisible()}
    QTest.mousePress(w.view.viewport(),Qt.MouseButton.MiddleButton,pos=point(w,1))
    pane=w.quick_preview
    assert pane and pane.isVisible() and not pane.isWindow()
    assert pane.canvas.path==w.catalog.path_for(w.model.rows[1])
    assert .70<pane.width()/pane.parentWidget().width()<.74
    assert .76<pane.height()/pane.parentWidget().height()<.80
    assert w.preview_dialog is None and w.center_stack.currentWidget() is w.view
    assert w.selected_ids()==selected
    assert {id(widget) for widget in app.topLevelWidgets() if widget.isVisible()}==windows
    # Releasing over another part of the window must also dismiss the overlay.
    QTest.mouseRelease(w.nav.viewport(),Qt.MouseButton.MiddleButton)
    assert not pane.isVisible() and not w.view._middle_preview
    assert w.selected_ids()==selected and w.view.verticalScrollBar().value()==scroll


def test_middle_preview_cancels_stale_decode_and_resizes_with_window(ux,app,monkeypatch):
    from foldera import preview
    jobs=[]
    monkeypatch.setattr(preview._IMAGE_POOL,'start',lambda job:jobs.append(job))
    w,base,tmp=ux
    QTest.mousePress(w.view.viewport(),Qt.MouseButton.MiddleButton,pos=point(w,0))
    first=jobs[-1];pane=w.quick_preview
    QTest.mouseRelease(w.view.viewport(),Qt.MouseButton.MiddleButton,pos=point(w,0))
    assert first.cancelled
    QTest.mousePress(w.view.viewport(),Qt.MouseButton.MiddleButton,pos=point(w,1))
    thumbnail_key=pane.canvas.item.pixmap().cacheKey()
    image=QImage(320,240,QImage.Format.Format_RGB32);image.fill(Qt.GlobalColor.red)
    first.signals.loaded.emit(first.token,image,'');app.processEvents()
    assert pane.canvas.item.pixmap().cacheKey()==thumbnail_key
    current=jobs[-1];current.signals.loaded.emit(current.token,image,'');app.processEvents()
    assert not pane.canvas.item.pixmap().isNull() and pane.canvas.transform().m11()>1
    w.resize(w.width()+100,w.height()+80);app.processEvents()
    assert abs(pane.geometry().center().x()-pane.parentWidget().rect().center().x())<=1
    assert abs(pane.width()-round(pane.parentWidget().width()*.72))<=1
    QApplication.sendEvent(w,QEvent(QEvent.Type.WindowDeactivate))
    assert not pane.isVisible()
    QTest.mouseRelease(w.view.viewport(),Qt.MouseButton.MiddleButton)


def test_middle_ignores_folders_and_non_images_and_escape_or_hide_dismisses(ux,app):
    w,base,tmp=ux
    w.hierarchy_check.setChecked(True);w.refresh();app.processEvents()
    folder=next(i for i,row in enumerate(w.model.rows) if row.get('is_folder'))
    QTest.mouseClick(w.view.viewport(),Qt.MouseButton.MiddleButton,pos=point(w,folder))
    assert w.quick_preview is None
    asset=next(i for i,row in enumerate(w.model.rows) if not row.get('is_folder'))
    w.model.rows[asset]['kind']='text'
    QTest.mouseClick(w.view.viewport(),Qt.MouseButton.MiddleButton,pos=point(w,asset))
    assert w.quick_preview is None
    w.model.rows[asset]['kind']='image'
    QTest.mousePress(w.view.viewport(),Qt.MouseButton.MiddleButton,pos=point(w,asset))
    QTest.keyClick(w.view,Qt.Key.Key_Escape)
    assert not w.quick_preview.isVisible()
    QTest.mouseRelease(w.view.viewport(),Qt.MouseButton.MiddleButton)
    QTest.mousePress(w.view.viewport(),Qt.MouseButton.MiddleButton,pos=point(w,asset))
    w.hide();w.show();app.processEvents()
    assert not w.quick_preview.isVisible()
    QTest.mouseRelease(w.view.viewport(),Qt.MouseButton.MiddleButton)
