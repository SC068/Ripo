import json
import sys
import subprocess
import time

import pytest
from PySide6.QtCore import QLockFile
from PySide6.QtTest import QTest

import launch
from foldera.single_instance import acquire_or_activate,create_server
from test_ux import ux


def reopen_from_second_process(data,background=False):
    code='''
import sys
from pathlib import Path
from PySide6.QtCore import QCoreApplication,QLockFile
from foldera.single_instance import acquire_or_activate
app=QCoreApplication([])
data=Path(sys.argv[1])
lock=QLockFile(str(data/'application.lock'))
print(acquire_or_activate(lock,data,background=sys.argv[2]=='True'))
'''
    process=subprocess.Popen([sys.executable,'-c',code,str(data),str(background)],
                             stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    deadline=time.monotonic()+15
    while process.poll() is None and time.monotonic()<deadline:QTest.qWait(20)
    if process.poll() is None:process.kill()
    output,error=process.communicate(timeout=2)
    assert process.returncode==0,error.decode(errors='replace')
    assert output.strip()==b'False'


def test_reopen_restores_same_tray_window_and_preserves_scope(ux,app):
    window,folder,temporary=ux
    window.enable_tray();window.view.setCurrentIndex(window.model.index(1))
    previous_library=window.active_library_id;previous_selection=window.selected_ids()
    server=create_server(window,window.data_dir,window)
    first=QLockFile(str(window.data_dir/'application.lock'));assert first.tryLock(0)
    try:
        window.close();assert not window.isVisible() and not window.is_closed
        reopen_from_second_process(window.data_dir)
        QTest.qWait(30)
        assert window.isVisible() and not window.is_closed
        assert window.active_library_id==previous_library
        assert window.selected_ids()==previous_selection
        assert first.isLocked()
    finally:
        server.close();first.unlock();window.exit_from_tray()


def test_background_connection_leaves_existing_window_in_tray(ux,app):
    window,folder,temporary=ux;window.enable_tray()
    server=create_server(window,window.data_dir,window)
    first=QLockFile(str(window.data_dir/'application.lock'));assert first.tryLock(0)
    try:
        window.close();reopen_from_second_process(window.data_dir,background=True)
        QTest.qWait(30)
        assert not window.isVisible() and not window.is_closed
    finally:
        server.close();first.unlock();window.exit_from_tray()


def test_unresponsive_existing_lock_reports_failure(tmp_path):
    first=QLockFile(str(tmp_path/'application.lock'));assert first.tryLock(0)
    second=QLockFile(str(tmp_path/'application.lock'))
    try:
        with pytest.raises(RuntimeError,match='无法响应'):
            acquire_or_activate(second,tmp_path,timeout=.01)
        assert first.isLocked()
    finally:first.unlock()


@pytest.mark.parametrize('restart',[False,True])
def test_launcher_only_replaces_processes_when_explicitly_requested(tmp_path,monkeypatch,restart):
    data=tmp_path/'data';data.mkdir()
    record=tmp_path/'last-launch.json';record.write_text('{"pid":42}',encoding='utf-8')
    calls=[]
    def replace():
        assert restart,'Normal double-click must never terminate the existing application'
        calls.append('restart');return [123]
    monkeypatch.setattr(launch,'ROOT',tmp_path)
    monkeypatch.setattr(launch,'replace_old_processes',replace)
    monkeypatch.setattr(launch.os,'chdir',lambda path:None)
    monkeypatch.setattr(sys,'path',list(sys.path))
    monkeypatch.setattr(sys,'argv',['launch.py','--data-dir',str(data)]+(['--restart'] if restart else []))
    monkeypatch.setenv('FOLDERA_LAUNCH_REPLACED','[]')
    def run(path,run_name):
        assert ('--restart' in sys.argv)==restart  # Forward safe restart to the native instance.
        assert run_name=='__main__'
    monkeypatch.setattr(launch.runpy,'run_path',run)
    assert launch.main()==0
    assert calls==(['restart'] if restart else [])
    assert json.loads(launch.os.environ['FOLDERA_LAUNCH_REPLACED'])==([123] if restart else [])
    assert json.loads(record.read_text(encoding='utf-8'))=={'pid':42}
