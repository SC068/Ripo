from PySide6.QtCore import Qt,QPoint
from PySide6.QtTest import QTest
from test_ux import ux


def test_preview_title_and_blank_space_drag_but_buttons_still_click(ux,app):
    w,folder,tmp=ux
    w.view.setCurrentIndex(w.model.index(0));w.open_preview();app.processEvents()
    pane=w.preview_dialog;moves=[]
    class Handle:
        def startSystemMove(self):moves.append(True);return True
    original=w.windowHandle;w.windowHandle=lambda:Handle()
    try:
        QTest.mouseClick(pane.title_bar,Qt.MouseButton.LeftButton,pos=QPoint(pane.title_bar.width()//2,15))
        assert len(moves)==1
        QTest.mouseClick(pane.title,Qt.MouseButton.LeftButton)
        assert len(moves)==2
        QTest.mouseClick(pane.counter,Qt.MouseButton.LeftButton)
        assert len(moves)==3
        old=w.catalog.asset(pane.row['id'])['favorite']
        QTest.mouseClick(pane.favorite,Qt.MouseButton.LeftButton)
        assert len(moves)==3
        assert w.catalog.asset(pane.row['id'])['favorite']!=old
    finally:w.windowHandle=original
    w.close_preview()
