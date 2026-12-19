"""Exercise the native process through isolated catalogs and the shipped entry point."""
import hashlib
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import time

import pytest
from PySide6.QtNetwork import QLocalSocket

ROOT = Path(__file__).resolve().parents[1]


@pytest.fixture
def native_runtime():
    manifest = ROOT / 'build/cpp/current.json'
    if sys.platform != 'win32' or not manifest.is_file():
        pytest.skip('A tested Windows C++ build is required')
    state = json.loads(manifest.read_text(encoding='utf-8'))
    executable = Path(state['library']).with_name('foldera_cpp.exe')
    if not state.get('tested') or not executable.is_file():
        pytest.skip('A tested native executable is required')
    qt = Path(os.environ.get('FOLDERA_QT_SDK', 'C:/Qt/6.10.3/msvc2022_64'))
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen', QT_PLUGIN_PATH=str(qt / 'plugins'))
    env['PATH'] = str(qt / 'bin') + os.pathsep + env.get('PATH', '')
    return executable, env


def owner(data):
    try:
        return int((data / 'application.lock').read_text(encoding='utf-8').splitlines()[0])
    except (OSError, ValueError, IndexError):
        return None


def wait_for_owner(data, expected):
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        if owner(data) == expected:
            return
        time.sleep(.03)
    raise AssertionError('Native instance did not acquire its catalog lock')


def request(data, action):
    normalized = str(data.resolve()).replace('/', '\\').lower()
    channel = 'Foldera-' + hashlib.sha256(normalized.encode()).hexdigest()[:20]
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        connection = QLocalSocket()
        connection.connectToServer(channel)
        if connection.waitForConnected(100):
            connection.write(json.dumps({'action': action}).encode() + b'\n')
            connection.flush()
            assert connection.waitForReadyRead(2000), connection.errorString()
            reply = json.loads(bytes(connection.readAll()))
            connection.disconnectFromServer()
            assert reply['ok']
            return
        time.sleep(.03)
    raise AssertionError('Native activation channel did not become available')


def test_default_launcher_runs_native_demo(native_runtime, tmp_path):
    executable, env = native_runtime
    result = subprocess.run([sys.executable, str(ROOT / 'launch.py'), '--data-dir', str(tmp_path),
                             '--self-check', '--demo'], cwd=ROOT, env=env, timeout=45, capture_output=True)
    assert result.returncode == 0, result.stderr.decode(errors='replace')
    report = json.loads((tmp_path / 'self-check.json').read_text(encoding='utf-8'))
    assert report['runtime'] == 'cpp-qt'
    assert report['status'] == 'ok'
    assert report['catalog']['all'] == 22
    assert report['font_families'] > 0
    assert (tmp_path / 'startup.png').is_file()
    assert not (tmp_path / 'application.lock').exists()


def test_reuse_and_restart_only_affect_requested_catalog(native_runtime, tmp_path):
    executable, env = native_runtime
    data, other = tmp_path / 'one', tmp_path / 'other'
    processes = []
    def start(directory, *args):
        process = subprocess.Popen([str(executable), '--data-dir', str(directory), '--background', *args],
                                   env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        processes.append(process)
        return process
    try:
        first = start(data); independent = start(other)
        wait_for_owner(data, first.pid); wait_for_owner(other, independent.pid)
        second = start(data); assert second.wait(timeout=15) == 0
        assert first.poll() is None and owner(data) == first.pid
        replacement = start(data, '--restart')
        assert first.wait(timeout=20) == 0
        wait_for_owner(data, replacement.pid)
        assert independent.poll() is None and owner(other) == independent.pid
        request(data, 'restart'); assert replacement.wait(timeout=15) == 0
        request(other, 'restart'); assert independent.wait(timeout=15) == 0
        assert not (data / 'application.lock').exists()
    finally:
        for process in processes:
            if process.poll() is None:
                process.terminate(); process.wait(timeout=5)


def test_dead_lock_does_not_prevent_native_startup(native_runtime, tmp_path):
    executable, env = native_runtime
    (tmp_path / 'application.lock').write_text('2147483647\nfoldera_cpp\n' + socket.gethostname() + '\n', encoding='utf-8')
    result = subprocess.run([str(executable), '--data-dir', str(tmp_path), '--self-check', '--background'],
                            env=env, timeout=30, capture_output=True)
    assert result.returncode == 0, result.stderr.decode(errors='replace')
    assert json.loads((tmp_path / 'self-check.json').read_text(encoding='utf-8'))['runtime'] == 'cpp-qt'
