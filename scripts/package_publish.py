"""Publish only verified generated output; preserve running copies and user-modified files."""
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import tempfile


def reparse(path):
    return bool(getattr(path.lstat(),'st_file_attributes',0)&0x400)


def digest(path):
    result=hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda:stream.read(1024*1024),b''):result.update(block)
    return result.hexdigest()


def generated_files(directory):
    if reparse(directory):raise RuntimeError('Refusing a linked output directory: '+str(directory))
    files={}
    for base,directories,names in os.walk(directory,followlinks=False):
        for name in directories+names:
            path=Path(base)/name
            if reparse(path):raise RuntimeError('Refusing linked package content: '+str(path))
        for name in names:
            path=Path(base)/name;files[path.relative_to(directory).as_posix()]=path
    return files


def assert_not_running(directory):
    if os.name!='nt':return
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    psapi=ctypes.WinDLL('psapi',use_last_error=True)
    kernel.OpenProcess.argtypes=(wintypes.DWORD,wintypes.BOOL,wintypes.DWORD);kernel.OpenProcess.restype=wintypes.HANDLE
    kernel.CloseHandle.argtypes=(wintypes.HANDLE,)
    kernel.QueryFullProcessImageNameW.argtypes=(wintypes.HANDLE,wintypes.DWORD,wintypes.LPWSTR,ctypes.POINTER(wintypes.DWORD))
    psapi.EnumProcesses.argtypes=(ctypes.POINTER(wintypes.DWORD),wintypes.DWORD,ctypes.POINTER(wintypes.DWORD))
    pids=(wintypes.DWORD*16384)();count=wintypes.DWORD()
    if not psapi.EnumProcesses(pids,ctypes.sizeof(pids),ctypes.byref(count)) or count.value>=ctypes.sizeof(pids):
        raise RuntimeError('Cannot verify that the output application is closed')
    for pid in pids[:count.value//ctypes.sizeof(wintypes.DWORD)]:
        process=kernel.OpenProcess(0x1000,False,pid)
        if not process:continue
        try:
            name=ctypes.create_unicode_buffer(32768);length=wintypes.DWORD(len(name))
            if kernel.QueryFullProcessImageNameW(process,0,name,ctypes.byref(length)) and Path(name.value).resolve().is_relative_to(directory):
                raise RuntimeError('Output is running; close it from its tray menu before updating: '+str(directory))
        finally:kernel.CloseHandle(process)


def check_destination(destination,workspace):
    raw=Path(destination).absolute();workspace=Path(workspace).resolve()
    for part in (raw,*raw.parents):
        if part.exists() and reparse(part):raise RuntimeError('Refusing linked output paths: '+str(raw))
    destination=raw.resolve()
    if workspace.is_relative_to(destination) or (destination.is_relative_to(workspace) and not destination.is_relative_to(workspace/'dist')) or destination==workspace/'dist':
        raise RuntimeError('Choose an output subdirectory of dist or a separate external directory')
    if destination.exists():
        if not destination.is_dir():raise RuntimeError('Output must be a directory')
        assert_not_running(destination)
        files=generated_files(destination)
        if files:
            manifest=destination/'package-files.json'
            if not manifest.is_file() or not (destination/'ripo-package.json').is_file():raise RuntimeError('Refusing to replace an unmanaged directory')
            expected=json.loads(manifest.read_text(encoding='utf-8'))
            if set(files)!=set(expected)|{'package-files.json'} or any(digest(files[name])!=value for name,value in expected.items()):
                raise RuntimeError('Output contains user changes or extra files; it was preserved')
    archive=destination.parent/'Ripo-Setup.exe';report=archive.with_suffix('.verification.json')
    if archive.exists():
        if reparse(archive) or not report.is_file() or reparse(report) or json.loads(report.read_text(encoding='utf-8')).get('sha256')!=digest(archive):
            raise RuntimeError('Refusing to overwrite an unknown or modified installer')
    elif report.exists():raise RuntimeError('An orphaned verification report occupies the output path')
    return destination


def publish(staged,archive,destination,workspace):
    destination=check_destination(destination,workspace)
    # Check immediately before promotion, too. All new artifacts have already
    # passed startup, parity and installer compilation in the staging area.
    targets=[(Path(staged),destination),(Path(archive),destination.parent/'Ripo-Setup.exe'),(Path(archive).with_suffix('.verification.json'),destination.parent/'Ripo-Setup.verification.json')]
    backup=Path(tempfile.mkdtemp(prefix='.ripo-previous-',dir=destination.parent)).resolve()
    if not backup.is_relative_to(destination.parent.resolve()):raise RuntimeError('Unsafe backup path')
    moved=[];installed=[];cleanup=False
    try:
        for source,target in targets:
            if target.exists():
                saved=backup/target.name;target.rename(saved);moved.append((saved,target))
            source.rename(target);installed.append((target,source))
        cleanup=True
    except BaseException:
        for target,source in reversed(installed):target.rename(source)
        for saved,target in reversed(moved):saved.rename(target)
        cleanup=True
        raise
    finally:
        # This newly-created directory is the only recursive deletion target.
        if not backup.is_relative_to(destination.parent.resolve()) or reparse(backup):raise RuntimeError('Unsafe generated backup directory')
        if cleanup:shutil.rmtree(backup)
