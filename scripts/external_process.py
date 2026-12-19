"""Launch system applications without leaking the frozen helper's DLL search path."""
import os
import subprocess
from contextlib import contextmanager


def system_environment():
    environment = dict(os.environ)
    for key in tuple(environment):
        if key.upper().startswith(('_PYI_', 'QT_', 'QML', 'PYTHON')) or key.upper() == '_MEIPASS2':
            environment.pop(key, None)
    return environment


@contextmanager
def system_dll_directory():
    if os.name != 'nt':
        yield
        return
    import ctypes
    from ctypes import wintypes
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.GetDllDirectoryW.argtypes = (wintypes.DWORD, wintypes.LPWSTR)
    kernel.GetDllDirectoryW.restype = wintypes.DWORD
    kernel.SetDllDirectoryW.argtypes = (wintypes.LPCWSTR,)
    kernel.SetDllDirectoryW.restype = wintypes.BOOL
    size = kernel.GetDllDirectoryW(0, None)
    buffer = ctypes.create_unicode_buffer(size + 1)
    kernel.GetDllDirectoryW(len(buffer), buffer)
    previous = buffer.value
    if not kernel.SetDllDirectoryW(None):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        yield
    finally:
        if not kernel.SetDllDirectoryW(previous or None):
            raise ctypes.WinError(ctypes.get_last_error())


def start_external(command, **options):
    options.setdefault('env', system_environment())
    with system_dll_directory():
        return subprocess.Popen(command, **options)
