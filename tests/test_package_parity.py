"""Deployment must reuse source entry points and reject stale or modified copies."""
import hashlib,json,sys
import pytest
from scripts import run_cpp,external_process,verify_package_parity


def test_packaged_source_entry_forwards_all_native_arguments(tmp_path,monkeypatch):
    (tmp_path/'ripo-package.json').write_text('{}');(tmp_path/'Ripo.exe').touch()
    monkeypatch.setattr(run_cpp,'ROOT',tmp_path)
    arguments=['launch.py','--restart','--background','--data-dir',str(tmp_path/'profile with spaces')]
    monkeypatch.setattr(sys,'argv',arguments)
    calls=[]
    class Process:
        def wait(self):return 7
    monkeypatch.setattr(external_process,'start_external',lambda command,**options:(calls.append((command,options)) or Process()))
    assert run_cpp.main()==7
    assert calls==[([str(tmp_path/'Ripo.exe'),*arguments[1:]],{'cwd':tmp_path})]


def test_parity_gate_rejects_a_modified_copy_before_launch(tmp_path,monkeypatch):
    original=verify_package_parity.ROOT/'main.py'
    entry={'base':'repo','path':'main.py','sha256':hashlib.sha256(original.read_bytes()).hexdigest()}
    (tmp_path/'package-sources.json').write_text(json.dumps({'main.py':entry}));(tmp_path/'main.py').write_text('modified')
    monkeypatch.setattr(sys,'argv',['verify_package_parity.py',str(tmp_path)])
    with pytest.raises(RuntimeError,match='Source/package mismatch'):verify_package_parity.main()


def test_development_windowless_launcher_uses_console_python_for_build_logs(tmp_path,monkeypatch):
    from contextlib import nullcontext
    from scripts import build_cpp
    build=tmp_path/'build/cpp';build.mkdir(parents=True)
    executable=build/'foldera_cpp.exe';executable.touch()
    manifest=build/'current.json';manifest.write_text(json.dumps({'revision':'current','library':str(build/'foldera_native.dll'),'tested':False}))
    monkeypatch.setattr(run_cpp,'ROOT',tmp_path)
    monkeypatch.setattr(run_cpp,'build_lock',lambda path:nullcontext())
    monkeypatch.setattr(build_cpp,'source_revision',lambda:'current')
    monkeypatch.setattr(sys,'executable',str(tmp_path/'pythonw.exe'))
    monkeypatch.setattr(sys,'argv',['launch.py'])
    calls=[]
    def run(command,**options):
        calls.append((command,options))
        if '--test' in command:
            options['stdout'].write('build diagnostics captured')
            (build/'foldera_native.dll').touch()
            manifest.write_text(json.dumps({'revision':'current','library':str(build/'foldera_native.dll'),'tested':True}))
        return type('Result',(),{'returncode':0})()
    monkeypatch.setattr(run_cpp.subprocess,'run',run)
    assert run_cpp.main()==0
    assert calls[0][0][0]==str(tmp_path/'python.exe')
    assert calls[0][1]['stderr']==run_cpp.subprocess.STDOUT
    assert (build/'auto-build.log').read_text()=='build diagnostics captured'
    assert calls[1][0]==[str(executable)]
