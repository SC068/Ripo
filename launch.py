"""Source launcher: activate the running app; replace it only with --restart."""
import base64
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import subprocess
import sys
import traceback

from scripts.i18n_runtime import text as i18n_text
ROOT=Path(__file__).resolve().parent
KERNEL=ctypes.WinDLL('kernel32',use_last_error=True)
KERNEL.OpenProcess.argtypes=[wintypes.DWORD,wintypes.BOOL,wintypes.DWORD]
KERNEL.OpenProcess.restype=wintypes.HANDLE
KERNEL.CloseHandle.argtypes=[wintypes.HANDLE]
KERNEL.WaitForSingleObject.argtypes=[wintypes.HANDLE,wintypes.DWORD]
KERNEL.TerminateProcess.argtypes=[wintypes.HANDLE,wintypes.UINT]
KERNEL.GetProcessTimes.argtypes=[wintypes.HANDLE,ctypes.POINTER(wintypes.FILETIME),ctypes.POINTER(wintypes.FILETIME),ctypes.POINTER(wintypes.FILETIME),ctypes.POINTER(wintypes.FILETIME)]
KERNEL.CreateMutexW.argtypes=[ctypes.c_void_p,wintypes.BOOL,wintypes.LPCWSTR]
KERNEL.CreateMutexW.restype=wintypes.HANDLE
KERNEL.ReleaseMutex.argtypes=[wintypes.HANDLE]


def normalized(value):
    return re.sub(r'/+','/',str(value or '').replace('\\','/')).casefold()


def processes():
    script="""[Console]::OutputEncoding=[System.Text.UTF8Encoding]::new($false)
Get-CimInstance Win32_Process -Filter \"Name='python.exe' OR Name='pythonw.exe'\" | Select-Object ProcessId,ParentProcessId,CommandLine,@{Name='Created';Expression={$_.CreationDate.ToUniversalTime().ToFileTimeUtc()}} | ConvertTo-Json -Compress
"""
    encoded=base64.b64encode(script.encode('utf-16le')).decode('ascii')
    powershell=Path(os.environ.get('WINDIR','C:/Windows'))/'System32/WindowsPowerShell/v1.0/powershell.exe'
    result=subprocess.run([str(powershell),'-NoProfile','-NonInteractive','-EncodedCommand',encoded],capture_output=True,encoding='utf-8-sig',errors='replace',creationflags=subprocess.CREATE_NO_WINDOW,timeout=12)
    if result.returncode:raise RuntimeError(i18n_text("python.933f78a673c8")+result.stderr.strip())
    rows=json.loads(result.stdout.strip() or '[]')
    return rows if isinstance(rows,list) else [rows]


def created_time(handle):
    creation,exit_time,kernel,user=(wintypes.FILETIME() for _ in range(4))
    if not KERNEL.GetProcessTimes(handle,ctypes.byref(creation),ctypes.byref(exit_time),ctypes.byref(kernel),ctypes.byref(user)):return 0
    return (creation.dwHighDateTime<<32)|creation.dwLowDateTime


def replace_old_processes():
    # Only the lock owner for the requested catalog may be replaced. Native
    # instances handle their own graceful shutdown through the local channel.
    try:owner=int((data_path(sys.argv[1:])/'application.lock').read_text(encoding='utf-8').splitlines()[0])
    except (OSError,ValueError,IndexError):return []
    rows=processes();by_id={r['ProcessId']:r for r in rows}
    mine=os.getpid();ancestors={mine};parent=os.getppid()
    while parent and parent not in ancestors:
        ancestors.add(parent);parent=by_id.get(parent,{}).get('ParentProcessId',0)
    handle=KERNEL.OpenProcess(0x1000|0x100000,False,mine)
    try:started=created_time(handle)
    finally:
        if handle:KERNEL.CloseHandle(handle)
    root=normalized(ROOT)
    killed=[]
    for row in rows:
        pid=row['ProcessId'];cmd=normalized(row.get('CommandLine'))
        belongs=(root+'/main.py' in cmd or root+'/launch.py' in cmd or (root+'/.venv/scripts/' in cmd and re.search(r'(?:^|[ /"\x27])(?:main|launch)\.py(?:[ "\x27]|$)',cmd)))
        if not belongs or pid in ancestors or pid!=owner:continue
        process=KERNEL.OpenProcess(0x0001|0x1000|0x100000,False,pid)
        if not process:continue
        try:
            # A newer double-click wins. Never let an older launcher kill a newer one.
            timestamp=created_time(process)
            if started and timestamp>=started:continue
            if KERNEL.TerminateProcess(process,0):
                if KERNEL.WaitForSingleObject(process,5000)!=0:raise RuntimeError(i18n_text("python.3eef29a0c572"))
                killed.append(pid)
            elif KERNEL.WaitForSingleObject(process,3000)!=0:
                fallback=subprocess.run(['taskkill.exe','/F','/PID',str(pid)],capture_output=True,creationflags=subprocess.CREATE_NO_WINDOW)
                if fallback.returncode and KERNEL.WaitForSingleObject(process,1000)!=0:continue
        finally:KERNEL.CloseHandle(process)
    return killed


def data_path(arguments):
    if '--data-dir' in arguments:
        i=arguments.index('--data-dir')
        if i+1<len(arguments):return Path(arguments[i+1])
    return Path(os.environ.get('FOLDERA_DATA_DIR') or Path(os.environ['APPDATA'])/'Foldera')


def remove_dead_lock(data):
    lock=data/'application.lock'
    if not lock.exists():return
    try:pid=int(lock.read_text(encoding='utf-8').splitlines()[0])
    except (ValueError,IndexError,OSError):return
    handle=KERNEL.OpenProcess(0x100000,False,pid)
    try:alive=bool(handle and KERNEL.WaitForSingleObject(handle,0)==0x102)
    finally:
        if handle:KERNEL.CloseHandle(handle)
    if not alive:lock.unlink(missing_ok=True)


def main():
    if '--show-error' in sys.argv:
        print((ROOT/'launch-error.log').read_text(encoding='utf-8'));input("\n"+i18n_text("python.enter_to_close"));return 1
    # Use a real Windows application-data location even if the invoking environment omitted APPDATA.
    if not os.environ.get('APPDATA'):os.environ['APPDATA']=str(Path.home()/'AppData'/'Roaming')
    arguments=sys.argv[1:]
    restart='--restart' in arguments
    if restart:arguments=[argument for argument in arguments if argument!='--restart']
    mutex=KERNEL.CreateMutexW(None,False,'Local\\FolderaLaunch-'+hashlib.sha256(normalized(ROOT).encode()).hexdigest()[:24])
    if not mutex:raise ctypes.WinError(ctypes.get_last_error())
    locked=False
    try:
        if KERNEL.WaitForSingleObject(mutex,15000) not in (0,0x80):raise RuntimeError(i18n_text("python.40b16b15a44d"))
        locked=True;killed=replace_old_processes() if restart else [];data=data_path(arguments);data.mkdir(parents=True,exist_ok=True);remove_dead_lock(data)
        os.environ['FOLDERA_LAUNCH_REPLACED']=json.dumps(killed)
    finally:
        if locked:KERNEL.ReleaseMutex(mutex)
        KERNEL.CloseHandle(mutex)
    os.chdir(ROOT);sys.path.insert(0,str(ROOT));sys.argv=[str(ROOT/'main.py'),*arguments,*(['--restart'] if restart else [])]
    runpy.run_path(str(ROOT/'main.py'),run_name='__main__')
    return 0


if __name__=='__main__':
    try:raise SystemExit(main())
    except SystemExit:raise
    except Exception:
        (ROOT/'launch-error.log').write_text(traceback.format_exc(),encoding='utf-8')
        if sys.executable.lower().endswith('pythonw.exe'):
            console=Path(sys.executable).with_name('python.exe')
            subprocess.Popen([str(console),str(ROOT/'launch.py'),'--show-error'],creationflags=subprocess.CREATE_NEW_CONSOLE)
        else:traceback.print_exc()
        raise SystemExit(1)
