"""Verify public distributions and safely replace previous build artifacts."""
import hashlib
import json
from pathlib import Path
import pytest
from scripts import build_installer, package_windows, package_publish


def write_json(path,value):
    path.parent.mkdir(parents=True,exist_ok=True);path.write_text(json.dumps(value),encoding='utf-8')


@pytest.fixture
def payload(tmp_path):
    write_json(tmp_path/'ripo-package.json',{'license':'MIT','revision':'current','tested':True})
    write_json(tmp_path/'package-parity.json',{'status':'passed','shared_startup':{'status':'ok'}})
    for name in ('LICENSE','NOTICE'):
        (tmp_path/name).write_bytes((build_installer.ROOT/name).read_bytes())
    build_installer.verify_release(tmp_path)
    return tmp_path


def test_installer_rejects_lost_attribution(payload):
    (payload/'LICENSE').write_text('MIT')
    with pytest.raises(RuntimeError,match='attribution'):build_installer.verify_release(payload)


def test_failed_startup_cannot_be_published(payload):
    write_json(payload/'package-parity.json',{'status':'passed','shared_startup':{'status':'failed'}})
    with pytest.raises(RuntimeError,match='startup'):build_installer.verify_release(payload)


@pytest.mark.parametrize('name',['private.key','signing.pfx','.chrome-extension-dev/amo-signing.json'])
def test_installer_rejects_developer_secrets(payload,name):
    write_json(payload/name,{})
    with pytest.raises(RuntimeError,match='private'):build_installer.verify_release(payload)


def test_default_entry_uses_tested_native_and_builds_exe(tmp_path,monkeypatch):
    root=tmp_path/'workspace';root.mkdir();output=root/'dist/Ripo'
    write_json(root/'build/cpp/current.json',{'revision':'current','tested':True})
    monkeypatch.setattr(package_windows,'ROOT',root);monkeypatch.setattr(package_windows,'source_revision',lambda:'current')
    calls=[]
    monkeypatch.setattr(package_windows.subprocess,'run',lambda args,**kw:calls.append(('run',args)))
    monkeypatch.setattr(package_windows,'check_destination',lambda path,workspace:Path(path))
    def deploy(path,state):
        path.mkdir();calls.append(('deploy',state))
    monkeypatch.setattr(package_windows,'deploy',deploy)
    def installer(payload,directory):
        result=directory/'Ripo-Setup.exe';result.write_bytes(b'test');calls.append(('installer',payload));return result
    monkeypatch.setattr(package_windows,'build_installer',installer)
    monkeypatch.setattr(package_windows,'publish',lambda payload,exe,destination,workspace:calls.append(('publish',destination,exe.name)))
    assert package_windows.main([])==0
    assert calls[-1]==('publish',output,'Ripo-Setup.exe')
    assert [call[0] for call in calls]==['deploy','installer','publish']


def test_publication_preserves_user_changes_and_source_directories(tmp_path,monkeypatch):
    workspace=tmp_path/'workspace';workspace.mkdir();output=workspace/'dist/Ripo';output.mkdir(parents=True)
    monkeypatch.setattr(package_publish,'assert_not_running',lambda path:None)
    (output/'Ripo.exe').write_bytes(b'app');write_json(output/'ripo-package.json',{})
    expected={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in output.iterdir()}
    write_json(output/'package-files.json',expected)
    assert package_publish.check_destination(output,workspace)==output
    (output/'user-note.txt').write_text('keep me')
    with pytest.raises(RuntimeError,match='user changes'):package_publish.check_destination(output,workspace)
    assert (output/'user-note.txt').read_text()=='keep me'
    with pytest.raises(RuntimeError,match='Choose an output'):package_publish.check_destination(workspace/'cpp',workspace)


def test_publication_rolls_back_when_one_artifact_cannot_be_promoted(tmp_path,monkeypatch):
    workspace=tmp_path/'workspace';workspace.mkdir();output=workspace/'dist/Ripo';output.mkdir(parents=True)
    (output/'old.txt').write_text('old')
    stage=tmp_path/'stage';stage.mkdir();(stage/'new.txt').write_text('new')
    installer=tmp_path/'Ripo-Setup.exe';installer.write_bytes(b'new')
    installer.with_suffix('.verification.json').write_text('{}')
    monkeypatch.setattr(package_publish,'check_destination',lambda target,root:Path(target))
    original=Path.rename
    def rename(path,target):
        if path==installer:raise PermissionError('simulated locked installer')
        return original(path,target)
    monkeypatch.setattr(Path,'rename',rename)
    with pytest.raises(PermissionError):package_publish.publish(stage,installer,output,workspace)
    assert (output/'old.txt').read_text()=='old'
    assert not (output/'new.txt').exists()
