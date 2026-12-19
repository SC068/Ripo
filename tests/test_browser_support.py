"""Browser conversion and installation result boundaries, without touching profiles."""
import importlib.util
import json
from pathlib import Path
import sys
import time
import hashlib
import re
import shutil
import zipfile
import pytest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import browser_support as support


def test_firefox_signed_package_matches_current_code_and_stable_identity():
    from firefox_extension import payload, verify
    target = support.prepare('firefox')
    assert target.suffix == '.xpi' and target == verify(ROOT)
    with zipfile.ZipFile(target) as archive:
        manifest = json.loads(archive.read('manifest.json'))
        assert manifest['browser_specific_settings']['gecko']['id'] == support.FIREFOX_ID
        assert 'service_worker' not in manifest['background'] and 'key' not in manifest
        assert manifest == json.loads(payload(support.SOURCE)['manifest.json'])
        for name in ('background.js', 'content.js', 'popup.js', 'artwork-resolver.js'):
            assert archive.read(name) == (support.SOURCE / name).read_bytes()
        assert 'META-INF/cose.sig' in archive.namelist()
    assert support.prepare('edge') == support.SOURCE == support.prepare('chrome')


def test_firefox_rejects_missing_tampered_or_unsigned_package(tmp_path, monkeypatch):
    from firefox_extension import ARTIFACT, PROVENANCE, verify
    monkeypatch.setattr(support, 'ROOT', tmp_path)
    with pytest.raises(ValueError):support.prepare('firefox')
    package = tmp_path / ARTIFACT
    package.parent.mkdir(parents=True)
    shutil.copy2(ROOT / ARTIFACT, package)
    shutil.copy2(ROOT / PROVENANCE, tmp_path / PROVENANCE)
    assert verify(tmp_path, support.SOURCE) == package
    package.write_bytes(package.read_bytes() + b'tampered')
    with pytest.raises(ValueError):verify(tmp_path, support.SOURCE)
    with zipfile.ZipFile(ROOT / ARTIFACT) as signed, zipfile.ZipFile(package, 'w') as unsigned:
        for name in signed.namelist():
            if not name.startswith('META-INF/'):unsigned.writestr(name, signed.read(name))
    record = json.loads((tmp_path / PROVENANCE).read_text())
    record['sha256'] = hashlib.sha256(package.read_bytes()).hexdigest()
    (tmp_path / PROVENANCE).write_text(json.dumps(record))
    with pytest.raises(ValueError):verify(tmp_path, support.SOURCE)


def test_firefox_rejects_signed_package_after_runtime_source_changes(tmp_path):
    from firefox_extension import payload, verify
    for name, data in payload(support.SOURCE).items():
        target = tmp_path / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    (tmp_path / 'manifest.json').write_bytes((support.SOURCE / 'manifest.json').read_bytes())
    assert verify(ROOT, tmp_path).is_file()
    revision = tmp_path / 'dev-revision.js'
    original = revision.read_bytes()
    revision.write_bytes(re.sub(rb'"[0-9a-f]{32}"', b'"' + b'0' * 32 + b'"', original))
    assert verify(ROOT, tmp_path).is_file()
    revision.write_bytes(revision.read_bytes() + b'\n// extra runtime code\n')
    with pytest.raises(ValueError):verify(ROOT, tmp_path)
    revision.write_bytes(original)
    (tmp_path / 'background.js').write_bytes((tmp_path / 'background.js').read_bytes() + b'\n// runtime changed\n')
    with pytest.raises(ValueError):verify(ROOT, tmp_path)


def test_install_prepares_integration_and_shows_manual_steps_without_launch(tmp_path, monkeypatch):
    import install_chrome_extension
    monkeypatch.setattr(support, 'STATE', tmp_path / 'state')
    monkeypatch.setattr(install_chrome_extension, 'main', lambda browser: None)
    commands = []
    monkeypatch.setattr(support.subprocess, 'Popen', lambda command, **kw: commands.append(command))
    events = []
    monkeypatch.setattr(support, 'emit', lambda **event: events.append(event))
    assert support.install('edge', timeout=0) == 0
    assert commands == []
    assert [e['state'] for e in events] == ['ready']
    assert events[0]['directory'] == str(support.SOURCE)
    assert not (support.STATE / 'setup-edge.json').exists()


def test_native_receipt_requires_expected_extension_and_fresh_request(tmp_path, monkeypatch):
    native = ROOT / 'chrome-extension/native'
    sys.path.insert(0, str(native))
    spec = importlib.util.spec_from_file_location('support_native_host', native / 'native_host.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    import dev_reload
    monkeypatch.setattr(dev_reload, 'STATE', tmp_path)
    request = tmp_path / 'setup-firefox.json'
    request.write_text(json.dumps({'token': 'fresh', 'after': time.time()}))
    assert not module.acknowledge_browser({'browser': 'firefox', 'extensionId': 'another-addon'})
    assert not (tmp_path / 'setup-ack-firefox.json').exists()
    assert module.acknowledge_browser({'browser': 'firefox', 'extensionId': support.FIREFOX_ID})
    assert json.loads((tmp_path / 'setup-ack-firefox.json').read_text()) == {'token': 'fresh'}
    (tmp_path / 'setup-ack-firefox.json').unlink()
    request.write_text(json.dumps({'token': 'old', 'after': time.time() - 500}))
    module.acknowledge_browser({'browser': 'firefox', 'extensionId': support.FIREFOX_ID})
    assert not (tmp_path / 'setup-ack-firefox.json').exists()


def test_connection_check_never_installs_or_opens_browser(tmp_path, monkeypatch):
    import install_chrome_extension
    monkeypatch.setattr(support, 'STATE', tmp_path / 'state')
    def forbidden(*args, **kwargs):
        raise AssertionError('connection check must not install or launch')
    monkeypatch.setattr(install_chrome_extension, 'main', forbidden)
    monkeypatch.setattr(support.subprocess, 'Popen', forbidden)
    monkeypatch.setattr(support, 'emit', lambda **value: None)
    assert support.install('chrome', timeout=0, check_only=True) == 2


def test_firefox_host_registration_does_not_rewrite_signed_source(tmp_path, monkeypatch):
    import install_chrome_extension as installer
    extension = tmp_path / 'chrome-extension'
    native = extension / 'native'
    native.mkdir(parents=True)
    (native / 'host.cs').write_text('source')
    (native / 'foldera-chrome-host.exe').write_bytes(b'existing host')
    manifest = extension / 'manifest.json'
    original = b'{"key":"unchanged", "version":"1.0.1"} '
    manifest.write_bytes(original)
    monkeypatch.setattr(installer, 'ROOT', tmp_path)
    monkeypatch.setattr(installer, 'EXTENSION', extension)
    monkeypatch.setattr(installer, 'NATIVE', native)
    class Key:
        def __enter__(self):return self
        def __exit__(self, *args):return False
    writes = []
    monkeypatch.setattr(installer.winreg, 'CreateKeyEx', lambda *args, **kwargs:Key())
    monkeypatch.setattr(installer.winreg, 'SetValueEx', lambda *args:writes.append(args))
    monkeypatch.setattr(installer, 'public_key', lambda *args:pytest.fail('Firefox must not modify Chrome identity'))
    from PIL import Image
    monkeypatch.setattr(Image, 'open', lambda *args:pytest.fail('Firefox must not regenerate signed icons'))
    installer.main('firefox')
    assert manifest.read_bytes() == original
    host = json.loads((native / 'com.foldera.collector.firefox.json').read_text(encoding='utf-8'))
    assert host['allowed_extensions'] == [support.FIREFOX_ID]
    assert 'allowed_origins' not in host and len(writes) == 1
    assert not (extension / 'extension-id.txt').exists()


@pytest.mark.parametrize('browser', ['chrome', 'edge'])
def test_live_native_connection_answers_check_without_status_change(tmp_path, monkeypatch, browser):
    """A check arriving just after a status push must not wait for its heartbeat."""
    from io import BytesIO
    from types import SimpleNamespace
    native = ROOT / 'chrome-extension/native'
    sys.path.insert(0, str(native))
    spec = importlib.util.spec_from_file_location('check_watch_native_host', native / 'native_host.py')
    host = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(host)
    import dev_reload
    monkeypatch.setattr(dev_reload, 'STATE', tmp_path)
    identity = (support.SOURCE / 'extension-id.txt').read_text().strip()
    request = tmp_path / ('setup-' + browser + '.json')
    receipt = tmp_path / ('setup-ack-' + browser + '.json')
    calls = []

    class Connection:
        polls = 0
        def is_set(self):return self.polls >= 2
        def wait(self, seconds):
            if self.polls == 0:
                request.write_text(json.dumps({'token': 'new-check', 'after': time.time()}))
            self.polls += 1

    def status(message):
        calls.append(message)
        if len(calls) == 2:
            # The reply is available before a possibly slow status query completes.
            assert json.loads(receipt.read_text()) == {'token': 'new-check'}
        return {'ok': True, 'library': None}

    output = BytesIO()
    monkeypatch.setattr(host.threading, 'Event', Connection)
    monkeypatch.setattr(host.threading, 'Thread', lambda **kwargs: SimpleNamespace(start=lambda: None))
    monkeypatch.setattr(host.time, 'monotonic', lambda: 100.0)
    monkeypatch.setattr(host, 'bridge', status)
    with monkeypatch.context() as context:
        context.setattr(host.sys, 'stdout', SimpleNamespace(buffer=output))
        host.watch_status({'browser': browser, 'extensionId': identity})
    assert len(calls) == 2
    assert json.loads(receipt.read_text()) == {'token': 'new-check'}
    # Only one snapshot was needed; the second iteration still answered the check.
    import struct
    size = struct.unpack('<I', output.getvalue()[:4])[0]
    assert len(output.getvalue()) == size + 4
