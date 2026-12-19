"""Update only existing shortcuts that target this project's EXE."""
import ctypes
from ctypes import wintypes
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from foldera.windows_identity import APP_ID, GUID, PROPERTY_STORE_ID, check, method, set_properties


def main():
    ole = ctypes.OleDLL('ole32')
    ole.CoInitializeEx.argtypes = [ctypes.c_void_p, wintypes.DWORD]
    ole.CoInitializeEx(None, 2)
    ole.CoCreateInstance.argtypes = [ctypes.POINTER(GUID), ctypes.c_void_p, wintypes.DWORD,
                                   ctypes.POINTER(GUID), ctypes.POINTER(ctypes.c_void_p)]
    folder = Path(os.environ['APPDATA']) / 'Microsoft/Internet Explorer/Quick Launch/User Pinned/TaskBar'
    folders = [folder, Path(os.environ['USERPROFILE']) / 'Desktop',
               Path(os.environ['APPDATA']) / 'Microsoft/Windows/Start Menu/Programs',
               Path(os.environ.get('PUBLIC', 'C:/Users/Public')) / 'Desktop',
               Path(os.environ['PROGRAMDATA']) / 'Microsoft/Windows/Start Menu/Programs']
    repaired = 0
    try:
        for path in [p for directory in folders for p in directory.rglob('*.lnk')]:
            link, persist, store = ctypes.c_void_p(), ctypes.c_void_p(), ctypes.c_void_p()
            try:
                ole.CoCreateInstance(ctypes.byref(GUID('00021401-0000-0000-c000-000000000046')), None, 1,
                                     ctypes.byref(GUID('000214f9-0000-0000-c000-000000000046')), ctypes.byref(link))
                query = method(link, 0, ctypes.c_long, ctypes.POINTER(GUID), ctypes.POINTER(ctypes.c_void_p))
                check(query(link, ctypes.byref(GUID('0000010b-0000-0000-c000-000000000046')), ctypes.byref(persist)))
                check(method(persist, 5, ctypes.c_long, wintypes.LPCWSTR, wintypes.DWORD)(persist, str(path), 0))
                target = ctypes.create_unicode_buffer(32768)
                check(method(link, 3, ctypes.c_long, wintypes.LPWSTR, ctypes.c_int, ctypes.c_void_p,
                             wintypes.DWORD)(link, target, len(target), None, 4))
                if Path(target.value).resolve() not in {(ROOT / 'Ripo.exe').resolve(), (ROOT / ('\u6620\u96c6' + '.exe')).resolve()}:continue
                check(method(persist, 5, ctypes.c_long, wintypes.LPCWSTR, wintypes.DWORD)(persist, str(path), 2))
                backup = ROOT / 'build/taskbar-link-backups' / path.name
                backup.parent.mkdir(parents=True, exist_ok=True)
                if not backup.exists():shutil.copy2(path, backup)
                check(method(link, 20, ctypes.c_long, wintypes.LPCWSTR)(link, str(ROOT / 'Ripo.exe')))
                check(method(link, 7, ctypes.c_long, wintypes.LPCWSTR)(link, 'Ripo'))
                check(query(link, ctypes.byref(GUID(PROPERTY_STORE_ID)), ctypes.byref(store)))
                set_properties(store, {2: subprocess.list2cmdline([str(ROOT / 'Ripo.exe')]),
                                       3: str(ROOT / 'Ripo.exe') + ',0', 4: 'Ripo', 5: APP_ID})
                check(method(link, 17, ctypes.c_long, wintypes.LPCWSTR, ctypes.c_int)(link, str(ROOT / 'Ripo.exe'), 0))
                check(method(persist, 6, ctypes.c_long, wintypes.LPCWSTR, wintypes.BOOL)(persist, str(path), True))
                if '\u6620\u96c6' in path.stem or 'Foldera' in path.stem:
                    renamed = path.with_name('Ripo.lnk')
                    suffix = 2
                    while renamed.exists() and renamed != path:
                        renamed = path.with_name(f'Ripo ({suffix}).lnk')
                        suffix += 1
                    path.rename(renamed)
                    path = renamed
                shell = ctypes.WinDLL('shell32')
                shell.SHChangeNotify.argtypes = [ctypes.c_long, wintypes.UINT, ctypes.c_void_p, ctypes.c_void_p]
                shell.SHChangeNotify(0x2000, 0x0005, ctypes.cast(ctypes.c_wchar_p(str(path)), ctypes.c_void_p), None)
                repaired += 1
            finally:
                for pointer in [store, persist, link]:
                    if pointer:method(pointer, 2, wintypes.ULONG)(pointer)
    finally:
        ole.CoUninitialize()
    print('Matching Ripo shortcuts updated:', repaired)


if __name__ == '__main__':
    main()
