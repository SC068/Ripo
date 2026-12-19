"""Reset local test state by moving it to a recoverable sibling backup."""
import os
from pathlib import Path
import sys
from datetime import datetime
from uuid import uuid4
try:
    from .i18n_runtime import text as i18n_text, locale as i18n_locale, set_locale as i18n_set_locale
except ImportError:
    from i18n_runtime import text as i18n_text, locale as i18n_locale, set_locale as i18n_set_locale


def process_running(pid):
    if pid <= 0:
        return False
    import ctypes
    from ctypes import wintypes
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.GetExitCodeProcess.argtypes = (wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD))
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
    handle = kernel.OpenProcess(0x1000, False, pid)
    if not handle:
        return ctypes.get_last_error() != 87  # Access denied is not proof that the owner exited.
    try:
        status = wintypes.DWORD()
        return not kernel.GetExitCodeProcess(handle, ctypes.byref(status)) or status.value == 259
    finally:
        kernel.CloseHandle(handle)


def reset_directory(directory, is_running=process_running):
    directory = Path(directory).absolute()
    try:
        reparse = getattr(directory.lstat(), 'st_file_attributes', 0) & 0x400
    except FileNotFoundError:
        reparse = False
    if directory.is_symlink() or reparse:
        raise ValueError(i18n_text('settings.reset.unsafe'))
    resolved = directory.resolve()
    protected = {Path.home().resolve(), Path(directory.anchor).resolve()}
    for key in ('WINDIR', 'APPDATA', 'LOCALAPPDATA', 'USERPROFILE'):
        if os.environ.get(key):protected.add(Path(os.environ[key]).resolve())
    if resolved in protected or not directory.name:
        raise ValueError(i18n_text('settings.reset.unsafe'))
    if not directory.exists():
        return None
    if not directory.is_dir():
        raise ValueError(i18n_text('settings.reset.unsafe'))
    if any((directory / name).exists() for name in ('library.json', 'ripo-package.json', '.git')) or not any((directory / name).is_file() for name in ('settings.ini', 'catalog.sqlite3', 'application.lock')):
        raise ValueError(i18n_text('settings.reset.unsafe'))
    lock = directory / 'application.lock'
    if lock.exists():
        try:
            pid = int(lock.read_text(encoding='utf-8').splitlines()[0])
        except (OSError, ValueError, IndexError):
            raise ValueError(i18n_text('settings.reset.running'))
        if is_running(pid):
            raise ValueError(i18n_text('settings.reset.running'))
    backup = directory.with_name(directory.name + '.backup-' + datetime.now().strftime('%Y%m%d-%H%M%S') + '-' + uuid4().hex[:8])
    directory.rename(backup)
    return backup


def main():
    i18n_set_locale(i18n_locale())
    directory = Path(os.environ.get('FOLDERA_DATA_DIR') or Path(os.environ['APPDATA']) / 'Foldera')
    print(i18n_text('settings.reset.title'))
    try:
        backup = reset_directory(directory)
    except (OSError, ValueError) as error:
        print(i18n_text('settings.reset.failed', error))
        return 1
    print(i18n_text('settings.reset.done') if backup else i18n_text('settings.reset.empty'))
    if backup:
        print(i18n_text('settings.reset.backup', backup))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
