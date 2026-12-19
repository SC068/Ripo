"""Give the source process the same Windows identity as the EXE entry point."""
import ctypes
from ctypes import wintypes
import logging
from pathlib import Path
import subprocess
import sys
import uuid

ROOT = Path(__file__).resolve().parent.parent
APP_ID = 'Foldera.Yingji.Desktop'
ICON_PATH = ROOT / 'assets/foldera.ico'


class GUID(ctypes.Structure):
    _fields_ = [('data', ctypes.c_ubyte * 16)]

    def __init__(self, value):
        super().__init__()
        ctypes.memmove(ctypes.byref(self), uuid.UUID(value).bytes_le, 16)


class PROPERTYKEY(ctypes.Structure):
    _fields_ = [('fmtid', GUID), ('pid', wintypes.DWORD)]


class CountedPointer(ctypes.Structure):
    _fields_ = [('count', wintypes.ULONG), ('pointer', ctypes.c_void_p)]


class VariantValue(ctypes.Union):
    _fields_ = [('text', wintypes.LPWSTR), ('counted', CountedPointer), ('integer', ctypes.c_longlong)]


class PROPVARIANT(ctypes.Structure):
    _anonymous_ = ('value',)
    _fields_ = [('vt', wintypes.WORD), ('reserved1', wintypes.WORD),
                ('reserved2', wintypes.WORD), ('reserved3', wintypes.WORD), ('value', VariantValue)]


PROPERTY_STORE_ID = '886d8eeb-8cf2-4446-8d02-cdba1dbdcf99'
APP_MODEL_KEY = '9f4c2855-9f79-4b39-a8d0-e1d42de1d5f3'


def check(result):
    if result < 0:
        raise OSError(f'Windows shell HRESULT 0x{result & 0xffffffff:08x}')


def method(pointer, index, result, *arguments):
    table = ctypes.cast(pointer, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
    return ctypes.WINFUNCTYPE(result, ctypes.c_void_p, *arguments)(table[index])


def set_properties(store, properties):
    setter = method(store, 6, ctypes.c_long, ctypes.POINTER(PROPERTYKEY), ctypes.POINTER(PROPVARIANT))
    for number, text in properties.items():
        key = PROPERTYKEY(GUID(APP_MODEL_KEY), number)
        value = PROPVARIANT()
        value.vt = 31  # VT_LPWSTR; SetValue copies this string.
        value.text = text
        check(setter(store, ctypes.byref(key), ctypes.byref(value)))
    check(method(store, 7, ctypes.c_long)(store))


def configure_process():
    if sys.platform != 'win32':return
    shell = ctypes.WinDLL('shell32')
    shell.SetCurrentProcessExplicitAppUserModelID.argtypes = [wintypes.LPCWSTR]
    shell.SetCurrentProcessExplicitAppUserModelID.restype = ctypes.c_long
    check(shell.SetCurrentProcessExplicitAppUserModelID(APP_ID))


def configure_window(hwnd):
    if sys.platform != 'win32':return
    store = ctypes.c_void_p()
    shell = ctypes.WinDLL('shell32')
    shell.SHGetPropertyStoreForWindow.argtypes = [wintypes.HWND, ctypes.POINTER(GUID), ctypes.POINTER(ctypes.c_void_p)]
    shell.SHGetPropertyStoreForWindow.restype = ctypes.c_long
    try:
        check(shell.SHGetPropertyStoreForWindow(hwnd, ctypes.byref(GUID(PROPERTY_STORE_ID)), ctypes.byref(store)))
        set_properties(store, {
            5: APP_ID,
            2: subprocess.list2cmdline([str(ROOT / 'Ripo.exe')]),
            3: str(ROOT / 'Ripo.exe') + ',0',
            4: 'Ripo',
        })
    except OSError:
        logging.exception('Could not set Windows taskbar identity')
    finally:
        if store:method(store, 2, wintypes.ULONG)(store)
