from PySide6.QtWidgets import QSystemTrayIcon
from PySide6.QtTest import QSignalSpy
from test_ux import ux


def test_close_hides_and_tray_click_restores_without_exit(ux,app):
    w,folder,tmp=ux;w.enable_tray();closed=QSignalSpy(w.closed)
    assert w.tray_icon.isVisible() and not app.quitOnLastWindowClosed()
    w.close();app.processEvents()
    assert not w.isVisible() and not w.is_closed and not w.close_pending and closed.count()==0
    assert w.catalog.roots()
    w.tray_icon.activated.emit(QSystemTrayIcon.ActivationReason.Trigger);app.processEvents()
    assert w.isVisible() and not w.is_closed
    w.showMaximized();w.close();w.restore_from_tray();app.processEvents();assert w.isMaximized()
    w.exit_from_tray();assert w.is_closed and not w.tray_icon.isVisible() and closed.count()==1


def test_only_tray_exit_stops_background_work(ux,app):
    w,folder,tmp=ux;w.enable_tray()
    class Worker:
        cancelled=False
        def cancel(self):self.cancelled=True
    task=Worker();w.worker=task
    w.close();assert not task.cancelled and not w.close_pending and not w.exit_requested
    w.restore_from_tray();w.tray_exit_action.trigger()
    assert task.cancelled and w.close_pending and w.exit_requested and not w.is_closed
    w.worker=None;w.close();assert w.is_closed and not w.tray_icon.isVisible()


def test_app_menu_has_no_exit_action(ux):
    w,folder,tmp=ux
    actions=[a for menu in w.menuBar().actions() for a in menu.menu().actions()]
    assert not any(a.text()=='退出' for a in actions)
    assert not any(a.shortcut().toString()=='Ctrl+Q' for a in actions)
