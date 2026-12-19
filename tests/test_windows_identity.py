import ctypes
from ctypes import wintypes
import sys

import pytest
from PySide6.QtGui import QIcon

from foldera.windows_identity import APP_ID,ICON_PATH,PROPVARIANT,configure_process
from test_ux import ux


@pytest.mark.skipif(sys.platform!='win32',reason='Windows taskbar identity')
def test_source_process_uses_foldera_identity():
    configure_process()
    shell=ctypes.WinDLL('shell32')
    shell.GetCurrentProcessExplicitAppUserModelID.argtypes=[ctypes.POINTER(ctypes.c_void_p)]
    shell.GetCurrentProcessExplicitAppUserModelID.restype=ctypes.c_long
    value=ctypes.c_void_p()
    assert shell.GetCurrentProcessExplicitAppUserModelID(ctypes.byref(value))==0
    try:assert ctypes.wstring_at(value)==APP_ID
    finally:
        ole=ctypes.WinDLL('ole32');ole.CoTaskMemFree.argtypes=[ctypes.c_void_p];ole.CoTaskMemFree(value)
    assert ctypes.sizeof(PROPVARIANT)==(24 if ctypes.sizeof(ctypes.c_void_p)==8 else 16)


def test_window_and_tray_use_exe_icon(ux):
    window,folder,temporary=ux
    expected=QIcon(str(ICON_PATH)).pixmap(32,32).toImage()
    assert not expected.isNull()
    assert window.windowIcon().pixmap(32,32).toImage()==expected
    window.enable_tray()
    assert window.tray_icon.icon().pixmap(32,32).toImage()==expected
    window.exit_from_tray()
