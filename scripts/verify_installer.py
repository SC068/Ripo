"""Run real silent install/update/uninstall checks, restoring this user's registration and shortcuts."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import winreg
import uuid
try:
    from .build_installer import APP_ID
except ImportError:
    from build_installer import APP_ID

ROOT=Path(__file__).resolve().parents[1]
REGISTRY=r'Software\Microsoft\Windows\CurrentVersion\Uninstall'+'\\'+APP_ID+'_is1'
VIEW=winreg.KEY_WOW64_64KEY


def digest(path):
    result=hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda:stream.read(1024*1024),b''):result.update(block)
    return result.hexdigest()


def registry_snapshot(path):
    try:key=winreg.OpenKey(winreg.HKEY_CURRENT_USER,path,0,winreg.KEY_READ|VIEW)
    except FileNotFoundError:return None
    with key:
        children,values,_=winreg.QueryInfoKey(key)
        return {'values':[winreg.EnumValue(key,i) for i in range(values)],'children':{winreg.EnumKey(key,i):registry_snapshot(path+'\\'+winreg.EnumKey(key,i)) for i in range(children)}}


def registry_remove(path):
    try:key=winreg.OpenKey(winreg.HKEY_CURRENT_USER,path,0,winreg.KEY_READ|VIEW)
    except FileNotFoundError:return
    with key:children=[winreg.EnumKey(key,i) for i in range(winreg.QueryInfoKey(key)[0])]
    for child in children:registry_remove(path+'\\'+child)
    winreg.DeleteKeyEx(winreg.HKEY_CURRENT_USER,path,VIEW)


def registry_restore(path,snapshot):
    if snapshot is None:return
    with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER,path,0,winreg.KEY_WRITE|VIEW) as key:
        for name,value,kind in snapshot['values']:winreg.SetValueEx(key,name,0,kind,value)
    for name,child in snapshot['children'].items():registry_restore(path+'\\'+name,child)


def shell_directory(identifier):
    buffer=ctypes.create_unicode_buffer(32768)
    if ctypes.windll.shell32.SHGetFolderPathW(None,identifier,None,0,buffer)!=0:raise RuntimeError('Cannot locate shortcut directory')
    return Path(buffer.value)


def location():
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER,REGISTRY,0,winreg.KEY_READ|VIEW) as key:
        return Path(winreg.QueryValueEx(key,'InstallLocation')[0]).resolve()


def shortcut_paths(path):
    class GUID(ctypes.Structure):
        _fields_=[('data1',ctypes.c_ulong),('data2',ctypes.c_ushort),('data3',ctypes.c_ushort),('data4',ctypes.c_ubyte*8)]
    def guid(value):return GUID.from_buffer_copy(uuid.UUID(value).bytes_le)
    ole=ctypes.WinDLL('ole32');ole.CoInitialize.argtypes=[ctypes.c_void_p]
    ole.CoCreateInstance.argtypes=[ctypes.POINTER(GUID),ctypes.c_void_p,ctypes.c_ulong,ctypes.POINTER(GUID),ctypes.POINTER(ctypes.c_void_p)]
    initialized=ole.CoInitialize(None)>=0
    pointer=ctypes.c_void_p();persist=ctypes.c_void_p()
    def method(obj,index,arguments):
        table=ctypes.cast(obj,ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        return ctypes.WINFUNCTYPE(ctypes.c_long,ctypes.c_void_p,*arguments)(table[index])
    def require(status):
        if status<0:raise OSError('Cannot read the Windows shortcut: '+hex(status&0xffffffff))
    try:
        require(ole.CoCreateInstance(ctypes.byref(guid('00021401-0000-0000-c000-000000000046')),None,1,ctypes.byref(guid('000214f9-0000-0000-c000-000000000046')),ctypes.byref(pointer)))
        require(method(pointer,0,[ctypes.POINTER(GUID),ctypes.POINTER(ctypes.c_void_p)])(pointer,ctypes.byref(guid('0000010b-0000-0000-c000-000000000046')),ctypes.byref(persist)))
        require(method(persist,5,[ctypes.c_wchar_p,ctypes.c_ulong])(persist,str(path),0))
        target=ctypes.create_unicode_buffer(32768);working=ctypes.create_unicode_buffer(32768)
        require(method(pointer,3,[ctypes.c_wchar_p,ctypes.c_int,ctypes.c_void_p,ctypes.c_ulong])(pointer,target,len(target),None,4))
        require(method(pointer,8,[ctypes.c_wchar_p,ctypes.c_int])(pointer,working,len(working)))
        return Path(target.value).resolve(),Path(working.value).resolve()
    finally:
        if persist:method(persist,2,[])(persist)
        if pointer:method(pointer,2,[])(pointer)
        if initialized:ole.CoUninitialize()


def wait_for_uninstaller_log(path):
    if not path.exists():return
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.CreateFileW.argtypes=[ctypes.c_wchar_p,ctypes.c_ulong,ctypes.c_ulong,ctypes.c_void_p,ctypes.c_ulong,ctypes.c_ulong,ctypes.c_void_p]
    kernel.CreateFileW.restype=ctypes.c_void_p;kernel.CloseHandle.argtypes=[ctypes.c_void_p]
    deadline=time.monotonic()+10
    while True:
        handle=kernel.CreateFileW(str(path),0x80000000,0,None,3,0x80,None)
        if handle!=ctypes.c_void_p(-1).value:
            kernel.CloseHandle(handle);return
        if time.monotonic()>=deadline:raise RuntimeError('The test uninstaller has not finished closing its log')
        time.sleep(.05)


def verify(installer,payload):
    installer,payload=Path(installer).resolve(),Path(payload).resolve()
    original_registry=registry_snapshot(REGISTRY)
    env=dict(os.environ);env['APPDATA']=str(shell_directory(0x1a));env['QT_QPA_PLATFORM']='offscreen';env['PYTHONDONTWRITEBYTECODE']='1'
    for name in tuple(env):
        if name.upper().startswith(('QT_PLUGIN','QT_QPA_PLATFORM_PLUGIN','PYTHONPATH','PYTHONHOME','FOLDERA_')):env.pop(name)
    env['PATH']=os.environ['WINDIR']+'/System32;'+os.environ['WINDIR']
    desktop=shell_directory(0x10)/'Ripo.lnk';start=shell_directory(2)/'Ripo.lnk'
    outcomes={}
    with tempfile.TemporaryDirectory(prefix='ripo-installer-check-',dir=ROOT/'build') as temporary:
        temporary=Path(temporary);installed=temporary/'安装位置 Ripo';shortcut_backups={}
        sentinel=Path(env['APPDATA'])/'Foldera'/('installer-preserve-'+temporary.name+'.txt')
        for index,shortcut in enumerate((desktop,start)):
            if shortcut.exists():
                backup=temporary/('shortcut-'+str(index)+'.lnk');shutil.copy2(shortcut,backup);shortcut_backups[shortcut]=backup
            else:shortcut_backups[shortcut]=None
        sentinel.parent.mkdir(parents=True,exist_ok=True);sentinel.write_bytes(b'preserve-appdata')
        process=None
        def setup(name,*arguments,expect=0):
            result=subprocess.run([str(installer),'/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/LOG='+str(temporary/(name+'.log')),*arguments],env=env,capture_output=True,timeout=180)
            if result.returncode!=expect:
                raise RuntimeError('Installer '+name+' returned '+str(result.returncode)+'; log: '+str(temporary/(name+'.log')))
        try:
            setup('first-install','/DIR='+str(installed))
            if location()!=installed.resolve():raise RuntimeError('Installation directory was not registered')
            if not desktop.is_file():raise RuntimeError('Desktop shortcut was not created')
            target,working=shortcut_paths(desktop)
            if target!=installed/'Ripo.exe' or working!=installed:raise RuntimeError('Desktop shortcut points to the wrong directory: '+str(target)+'; '+str(working))
            outcomes['fresh_install_and_desktop_shortcut']='passed'
            # Keep this probe separate from the user's application and catalog.
            process=subprocess.Popen([str(installed/'Ripo.exe'),'--background','--data-dir',str(temporary/'probe-profile')],cwd=installed,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,creationflags=subprocess.CREATE_NO_WINDOW)
            time.sleep(2)
            if process.poll() is not None:raise RuntimeError('Installed application exited before running-update check')
            # Keep both a packaged Python and an external base Python loading the installed Pillow.
            # This reproduces .venv redirectors and loaded .pyd files, rather than just a renamed EXE.
            import sys
            workers=[]
            try:
                pillow=next((installed/'.venv/Lib/site-packages/PIL').glob('_imaging.*.pyd'))
                for index,interpreter in enumerate((installed/'.venv/Scripts/python.exe',Path(sys._base_executable))):
                    ready=temporary/('python-ready-'+str(index))
                    worker=subprocess.Popen([str(interpreter),'-c',
                        'import ctypes,sys,time; from pathlib import Path; module=ctypes.WinDLL(sys.argv[1]); Path(sys.argv[2]).touch(); time.sleep(180)',
                        str(pillow),str(ready)],cwd=installed,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,
                        creationflags=subprocess.CREATE_NO_WINDOW)
                    workers.append(worker)
                    deadline=time.monotonic()+10
                    while not ready.exists() and worker.poll() is None and time.monotonic()<deadline:time.sleep(.05)
                    if not ready.exists():raise RuntimeError('Installed Pillow lock probe did not start')
                main_pid=process.pid
                setup('running-update')
                process.communicate(timeout=15);process=None
                for worker in workers:worker.communicate(timeout=15)
                log=(temporary/'running-update.log').read_text(encoding='utf-8-sig',errors='replace')
                if 'graceful-exit-request pid='+str(main_pid) not in log:
                    raise RuntimeError('Running Ripo did not receive its normal shutdown request')
                if 'terminate-confirmed-blocker pid='+str(main_pid) in log:
                    raise RuntimeError('Responsive Ripo was forced closed instead of shutting down normally')
                outcomes['running_application_graceful_shutdown_and_update']='passed'
                outcomes['packaged_and_external_python_pillow_locks_released']='passed'
            finally:
                for worker in workers:
                    if worker.poll() is None:worker.terminate()
                    worker.communicate(timeout=15)
            (installed/'settings.ini').write_bytes(b'user-owned-config')
            material=installed/'user-materials/original.keep';material.parent.mkdir();material.write_bytes(b'user-material')
            obsolete=installed/'obsolete-program.dll';obsolete.write_bytes(b'old-software-file')
            changed=installed/'user-modified-old.dll';changed.write_bytes(b'original-software-file')
            ownership=installed/'.ripo-installed-files.txt'
            with ownership.open('a',encoding='utf-8') as stream:
                for path in (obsolete,changed):stream.write(digest(path)+'|'+path.name+'\n')
            changed.write_bytes(b'user-modified-content')
            (installed/'launch.py').write_bytes(b'outdated-software')
            # No /DIR here: the real production installer must discover its prior install.
            setup('remembered-directory-update')
            if location()!=installed.resolve() or digest(installed/'launch.py')!=digest(payload/'launch.py'):raise RuntimeError('Remembered-directory update did not replace software')
            if (installed/'settings.ini').read_bytes()!=b'user-owned-config' or material.read_bytes()!=b'user-material':raise RuntimeError('Update changed user-owned files')
            if obsolete.exists() or changed.read_bytes()!=b'user-modified-content':raise RuntimeError('Obsolete file cleanup did not preserve user modifications')
            if sentinel.read_bytes()!=b'preserve-appdata':raise RuntimeError('Update changed application data')
            outcomes['remembered_directory_and_data_preserving_update']='passed'
            outcomes['obsolete_owned_files_only']='passed'
            expected=json.loads((payload/'package-files.json').read_text(encoding='utf-8'))
            expected['package-files.json']=digest(payload/'package-files.json')
            for name,expected_hash in expected.items():
                if digest(installed/name)!=expected_hash:raise RuntimeError('Installed payload differs: '+name)
            outcomes['installed_payload_matches_verified_source']=len(expected)
            health=temporary/'installed-health'
            result=subprocess.run([str(installed/'.venv/Scripts/python.exe'),str(installed/'launch.py'),'--self-check','--data-dir',str(health)],cwd=installed,env=env,capture_output=True,timeout=30)
            if result.returncode or json.loads((health/'self-check.json').read_text(encoding='utf-8')).get('status')!='ok':raise RuntimeError('Installed shared startup failed')
            outcomes['installed_startup']='passed'
            result=subprocess.run([str(installed/'unins000.exe'),'/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/LOG='+str(temporary/'uninstall.log')],capture_output=True,timeout=60)
            if result.returncode:raise RuntimeError('Uninstall returned '+str(result.returncode))
            wait_for_uninstaller_log(temporary/'uninstall.log')
            if material.read_bytes()!=b'user-material' or (installed/'settings.ini').read_bytes()!=b'user-owned-config' or sentinel.read_bytes()!=b'preserve-appdata':raise RuntimeError('Uninstall did not preserve user data')
            outcomes['uninstall_preserves_user_data']='passed'
        finally:
            if process is not None and process.poll() is None:process.terminate();process.communicate(timeout=15)
            uninstaller=installed/'unins000.exe'
            if uninstaller.exists():subprocess.run([str(uninstaller),'/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART'],capture_output=True,timeout=60)
            wait_for_uninstaller_log(temporary/'uninstall.log')
            registry_remove(REGISTRY);registry_restore(REGISTRY,original_registry)
            for shortcut,backup in shortcut_backups.items():
                if backup is None:shortcut.unlink(missing_ok=True)
                else:shortcut.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(backup,shortcut)
            sentinel.unlink(missing_ok=True)
            # Preserve diagnostic logs outside the temporary install tree.
            diagnostics=ROOT/'build/installer-verification-logs';diagnostics.mkdir(exist_ok=True)
            for log in temporary.glob('*.log'):shutil.copy2(log,diagnostics/log.name)
    report={'status':'passed','installer_sha256':digest(installer),'checks':outcomes,'previous_registration_and_shortcuts_restored':True}
    return report


def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('installer',type=Path);parser.add_argument('payload',type=Path)
    args=parser.parse_args();report=verify(args.installer,args.payload)
    (ROOT/'build/installer-behavior-verification.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(report,indent=2))


if __name__=='__main__':main()
