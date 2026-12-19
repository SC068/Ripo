"""Exercise the production installer and native guard with isolated real file users."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

import pytest

from scripts.setup_installer_tools import ensure_compiler
from scripts.build_update_guard import ensure_update_guard

ROOT = Path(__file__).resolve().parents[1]
pytestmark = pytest.mark.skipif(os.name != 'nt', reason='Windows installer regression')


@pytest.fixture(scope='module')
def guard():
    return ensure_update_guard()


def invoke(guard, directory, report, close=False):
    result = subprocess.run([str(guard), '--close' if close else '--check', str(directory), str(report)],
                            capture_output=True, timeout=60, creationflags=subprocess.CREATE_NO_WINDOW)
    return result.returncode, report.read_text(encoding='utf-8')


def wait_ready(process, ready):
    deadline = time.monotonic() + 10
    while not ready.exists() and process.poll() is None and time.monotonic() < deadline:
        time.sleep(.05)
    assert ready.exists(), 'Isolated process did not acquire its test resource'


def finish(process):
    if process.poll() is None:
        process.terminate()
    process.wait(timeout=10)
    if process.stdin:
        process.stdin.close()


def test_production_installer_code_compiles(tmp_path):
    code = (ROOT / 'installer/ripo.iss').read_text(encoding='utf-8').split('[Code]\n', 1)[1]
    code = code.replace('#include "running_processes.iss"', f'#include "{ROOT / "installer/running_processes.iss"}"')
    messages = '\n'.join(f'{key}=Regression message' for key in
                        ('ApplicationRunning', 'ApplicationRunningUpdate', 'ForceClose', 'ForceCloseFailed', 'UnsafeDirectory'))
    source = tmp_path / 'harness.iss'
    source.write_text(f'''[Setup]
AppName=Ripo Installer Regression
AppVersion=1
DefaultDirName={{tmp}}\\RipoInstallerRegression
UsePreviousAppDir=no
CreateAppDir=no
Uninstallable=no
PrivilegesRequired=lowest
CloseApplications=no
OutputDir={tmp_path}
OutputBaseFilename=harness
[CustomMessages]
{messages}
[Code]
{code}
''', encoding='utf-8-sig')
    result = subprocess.run([str(ensure_compiler()), '/Qp', str(source)], cwd=ROOT,
                            capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
    assert result.returncode == 0, result.stdout + result.stderr


@pytest.mark.parametrize('venv', [False, True])
def test_external_python_loading_installed_pillow_is_detected_and_released(tmp_path, guard, venv):
    target = tmp_path / 'Ripo'
    target.mkdir()
    from PIL import _imaging
    module = target / Path(_imaging.__file__).name
    shutil.copyfile(_imaging.__file__, module)
    interpreter = sys._base_executable
    if venv:
        subprocess.run([interpreter, '-m', 'venv', '--without-pip', str(target / '.venv')], check=True, timeout=30)
        interpreter = target / '.venv/Scripts/python.exe'
    ready = tmp_path / 'ready'
    program = ('import ctypes,sys,time,os; from pathlib import Path; '
               'module=ctypes.WinDLL(sys.argv[1]); Path(sys.argv[2]).write_text(str(os.getpid())); time.sleep(120)')
    process = subprocess.Popen([str(interpreter), '-c', program, str(module), str(ready)],
                               creationflags=subprocess.CREATE_NO_WINDOW)
    # Another base interpreter, with exactly the same executable name, must survive.
    other = subprocess.Popen([sys._base_executable, '-c', 'import time; time.sleep(120)'],
                             creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        wait_ready(process, ready)
        actual_pid = int(ready.read_text())
        code, log = invoke(guard, target, tmp_path / 'check.log')
        assert code == 10 and f'blocker pid={actual_pid} ' in log
        assert 'terminate-confirmed-blocker' not in log and process.poll() is None
        code, log = invoke(guard, target, tmp_path / 'close.log', close=True)
        assert code == 0, log
        process.wait(timeout=10)
        assert other.poll() is None, 'Unrelated Python must survive'
        module.unlink()  # Real image-section lock must be gone, not just the parent Python PID.
        assert invoke(guard, target, tmp_path / 'after.log')[0] == 0
    finally:
        finish(process)
        finish(other)


def test_only_selected_installation_is_closed(tmp_path, guard):
    target, other, prefix = [tmp_path / name for name in ('Ripo', 'Unrelated', 'Ripo-other')]
    processes = []
    try:
        for directory, name in [(target, 'Ripo.exe'), (target / '.venv/Scripts', 'python.exe'),
                                (other, 'Ripo.exe'), (prefix, 'Ripo.exe')]:
            directory.mkdir(parents=True, exist_ok=True)
            image = directory / name
            shutil.copyfile(Path(os.environ['WINDIR']) / 'System32/cmd.exe', image)
            processes.append(subprocess.Popen([str(image), '/d', '/q'], stdin=subprocess.PIPE,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                             creationflags=subprocess.CREATE_NO_WINDOW))
        code, log = invoke(guard, target, tmp_path / 'check.log')
        assert code == 10, log
        assert all(p.poll() is None for p in processes)
        code, log = invoke(guard, target, tmp_path / 'close.log', close=True)
        assert code == 0, log
        assert all(p.wait(timeout=5) == 0 for p in processes[:2])
        assert all(p.poll() is None for p in processes[2:]), 'Other installations must survive'
    finally:
        for process in processes:
            finish(process)


def test_external_process_holding_a_non_module_file_is_released(tmp_path, guard):
    target = tmp_path / 'Ripo'; target.mkdir()
    resource = target / 'runtime.data'; resource.write_bytes(b'preserve')
    ready = tmp_path / 'ready'
    program = ('import ctypes,sys,time,os; from pathlib import Path; '
               'k=ctypes.WinDLL("kernel32",use_last_error=True); '
               'k.CreateFileW.argtypes=[ctypes.c_wchar_p,ctypes.c_ulong,ctypes.c_ulong,ctypes.c_void_p,ctypes.c_ulong,ctypes.c_ulong,ctypes.c_void_p]; '
               'k.CreateFileW.restype=ctypes.c_void_p; '
               'h=k.CreateFileW(sys.argv[1],0x80000000,0,None,3,0x80,None); '
               'assert h != ctypes.c_void_p(-1).value; Path(sys.argv[2]).write_text(str(os.getpid())); time.sleep(120)')
    process = subprocess.Popen([sys._base_executable, '-c', program, str(resource), str(ready)],
                               creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        wait_ready(process, ready)
        code, log = invoke(guard, target, tmp_path / 'check.log')
        assert code == 10 and f'blocker pid={process.pid} ' in log, log
        code, log = invoke(guard, target, tmp_path / 'close.log', close=True)
        assert code == 0, log
        assert process.wait(timeout=10) == 0
        assert resource.read_bytes() == b'preserve'
        resource.unlink()
    finally:
        finish(process)


def test_read_only_file_stops_before_replacement(tmp_path, guard):
    target = tmp_path / 'Ripo'; target.mkdir()
    file = target / 'locked.data'; file.write_bytes(b'original'); file.chmod(0o444)
    try:
        code, log = invoke(guard, target, tmp_path / 'close.log', close=True)
        assert code == 10 and 'file-not-replaceable' in log
        assert file.read_bytes() == b'original'
    finally:
        file.chmod(0o666)


def test_development_checkout_is_never_a_termination_target(tmp_path, guard):
    code, log = invoke(guard, ROOT, tmp_path / 'unsafe.log', close=True)
    assert code == 20 and 'Refusing to update a development checkout' in log
    assert 'terminate-confirmed-blocker' not in log
