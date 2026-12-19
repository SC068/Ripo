"""Local development update receipts must prove the current source was loaded."""
import importlib.util
import json
from pathlib import Path
import queue
import struct
import subprocess
import sys
import threading

import pytest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('chrome_updater', ROOT / 'scripts/update_chrome_extension.py')
updater = importlib.util.module_from_spec(spec)
spec.loader.exec_module(updater)


def test_source_is_complete_and_id_stays_stable():
    manifest = updater.validate_source()
    assert updater.extension_id(manifest) == (ROOT / 'chrome-extension/extension-id.txt').read_text().strip()


def test_receipt_rejects_old_revision_and_other_source(tmp_path, monkeypatch):
    monkeypatch.setattr(updater, 'STATE', tmp_path)
    updater.write_json(tmp_path / 'ack-1.json', {'revision': 'old', 'source': str(updater.SOURCE)})
    updater.write_json(tmp_path / 'ack-2.json', {'revision': 'new', 'source': str(tmp_path)})
    assert not updater.wait_for_revision('new', .01)
    updater.write_json(tmp_path / 'ack-3.json', {'revision': 'new', 'source': str(updater.SOURCE)})
    assert updater.wait_for_revision('new', .1)


def test_profile_scan_is_read_only_and_handles_secure_preferences(tmp_path):
    profile = tmp_path / 'Profile 1'
    identity = updater.extension_id(updater.validate_source())
    file = profile / 'Secure Preferences'
    updater.write_json(file, {'extensions': {'settings': {identity: {'path': str(updater.SOURCE), 'state': 1}}}})
    before = file.read_bytes()
    assert updater.source_installations(tmp_path, identity)[0][0] == 'Profile 1'
    assert file.read_bytes() == before


def test_native_watcher_receipts_then_requests_reload(tmp_path):
    updater.write_json(tmp_path / 'request.json', {'revision': 'first'})
    code = ('from pathlib import Path; import dev_reload; '
            'dev_reload.STATE=Path(' + repr(str(tmp_path)) + '); dev_reload.watch("first")')
    process = subprocess.Popen([sys.executable, '-u', '-c', code], cwd=ROOT / 'chrome-extension/native',
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    messages = queue.Queue()

    def receive():
        while True:
            size = process.stdout.read(4)
            if len(size) != 4:
                return
            messages.put(json.loads(process.stdout.read(struct.unpack('<I', size)[0])))

    reader = threading.Thread(target=receive, daemon=True)
    reader.start()
    try:
        assert messages.get(timeout=5)['action'] == 'development-ready'
        receipts = list(tmp_path.glob('ack-*.json'))
        assert len(receipts) == 1 and updater.read_json(receipts[0])['revision'] == 'first'
        updater.write_json(tmp_path / 'request.json', {'revision': 'second'})
        message = messages.get(timeout=5)
        assert message == {'action': 'development-reload', 'revision': 'second'}
        process.wait(timeout=5)
        assert updater.read_json(receipts[0])['revision'] == 'first'
    finally:
        if process.poll() is None:
            process.kill()
        process.communicate(timeout=5)
        reader.join(timeout=2)
