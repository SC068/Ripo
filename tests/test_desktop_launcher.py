"""The desktop EXE must reuse built native behavior without hidden source builds."""
import json
from pathlib import Path
import subprocess
from types import SimpleNamespace

import pytest

from scripts import build_launcher, run_cpp


def build_state(root, revision='built'):
    binary = root / 'build/cpp/bin' / revision / 'foldera_native.dll'
    binary.parent.mkdir(parents=True, exist_ok=True)
    binary.write_bytes(b'native')
    binary.with_name('foldera_cpp.exe').write_bytes(b'app')
    state = {'revision': revision, 'library': str(binary), 'tested': True}
    manifest = root / 'build/cpp/current.json'
    manifest.write_text(json.dumps(state), encoding='utf-8')
    return manifest, state


@pytest.mark.parametrize("tested", [False, True])
def test_normal_launch_reuses_native_build_without_source_check(tmp_path, monkeypatch, tested):
    manifest, state = build_state(tmp_path)
    state['tested'] = tested
    manifest.write_text(json.dumps(state), encoding='utf-8')
    monkeypatch.setattr(run_cpp, 'ROOT', tmp_path)
    monkeypatch.setattr(run_cpp.sys, 'argv', ['launch.py', '--background', '--map', 'folder with spaces'])
    from scripts import build_cpp
    monkeypatch.setattr(build_cpp, 'source_revision', lambda: pytest.fail('Normal launch must not scan sources'))
    calls = []
    monkeypatch.setattr(run_cpp.subprocess, 'run', lambda command, **kwargs: calls.append((command, kwargs)) or SimpleNamespace(returncode=0))
    assert run_cpp.main() == 0
    assert len(calls) == 1
    assert calls[0][0] == [str(Path(state['library']).with_name('foldera_cpp.exe')), '--background', '--map', 'folder with spaces']
    assert calls[0][1]['cwd'] == tmp_path
    assert calls[0][1]['env']['QT_PLUGIN_PATH'].endswith('plugins')


def test_explicit_restart_rebuilds_changed_sources_then_runs_same_native_entry(tmp_path, monkeypatch):
    manifest, previous = build_state(tmp_path)
    monkeypatch.setattr(run_cpp, 'ROOT', tmp_path)
    monkeypatch.setattr(run_cpp.sys, 'argv', ['launch.py', '--restart'])
    from scripts import build_cpp
    monkeypatch.setattr(build_cpp, 'source_revision', lambda: 'new')
    calls = []
    def run(command, **kwargs):
        calls.append(command)
        if len(calls) == 1:
            assert command[-2:] == [str(tmp_path / 'scripts/build_cpp.py'), '--test']
            build_state(tmp_path, 'new')
        return SimpleNamespace(returncode=0)
    monkeypatch.setattr(run_cpp.subprocess, 'run', run)
    assert run_cpp.main() == 0
    assert len(calls) == 2
    assert calls[1] == [str(tmp_path / 'build/cpp/bin/new/foldera_cpp.exe'), '--restart']


@pytest.mark.parametrize('broken', ['json', 'missing-binary', 'missing-library'])
def test_unusable_build_state_is_not_silently_launched(tmp_path, broken):
    manifest, state = build_state(tmp_path)
    if broken == 'json':
        manifest.write_text('broken', encoding='utf-8')
    elif broken == 'missing-binary':
        Path(state['library']).with_name('foldera_cpp.exe').unlink()
    else:
        state.pop('library')
        manifest.write_text(json.dumps(state), encoding='utf-8')
    assert run_cpp.read_build_state(manifest) == {}


def test_launcher_update_is_published_only_after_successful_compile(tmp_path, monkeypatch):
    monkeypatch.setattr(build_launcher, 'ROOT', tmp_path)
    target = tmp_path / 'Ripo.exe'
    target.write_bytes(b'previous')
    def compile(command, **kwargs):
        assert target.read_bytes() == b'previous'
        output = Path(next(arg[5:] for arg in command if arg.startswith('/out:')))
        assert output != target
        output.write_bytes(b'current launcher')
    monkeypatch.setattr(build_launcher.subprocess, 'run', compile)
    build_launcher.main()
    assert target.read_bytes() == b'current launcher'
    def failed_compile(command, **kwargs):
        raise subprocess.CalledProcessError(1, command)
    monkeypatch.setattr(build_launcher.subprocess, 'run', failed_compile)
    with pytest.raises(subprocess.CalledProcessError):
        build_launcher.main()
    assert target.read_bytes() == b'current launcher'
