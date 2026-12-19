"""Chrome collection must preserve originals, library scope and source metadata."""
import base64
from importlib.util import module_from_spec, spec_from_file_location
from io import BytesIO
from pathlib import Path

from PIL import Image
import pytest

from foldera.browser_bridge import BrowserBridge
from test_ux import ux, wait_idle

spec = spec_from_file_location('foldera_chrome_host', Path(__file__).resolve().parents[1] / 'chrome-extension/native/native_host.py')
host = module_from_spec(spec)
spec.loader.exec_module(host)


@pytest.fixture
def collector(ux, monkeypatch):
    window, base, temporary = ux
    bridge = BrowserBridge(window)
    monkeypatch.setattr(host, 'bridge', bridge.handle)
    monkeypatch.setattr(host, 'status', lambda: bridge.handle({'action': 'status'}))
    output = BytesIO()
    Image.new('RGB', (16, 16), 'red').save(output, format='PNG')
    request = {'action': 'save', 'libraryId': window.active_library_id, 'folder': 'Editorial',
               'image': {'src': 'https://images.example.test/original.png',
                         'data': 'data:image/png;base64,' + base64.b64encode(output.getvalue()).decode(),
                         'pageUrl': 'https://example.test/art', 'title': 'Art reference'}}
    yield window, base, temporary, request
    bridge.server.close()


def test_save_keeps_library_scope_and_records_source(collector):
    window, base, temporary, request = collector
    previous = window.active_library_id
    result = host.save(request)
    wait_idle(window)
    assert result['ok'] and result['indexed']
    assert (base / 'Editorial/original.png').exists()
    assert window.active_library_id == previous and not window.filters.get('folder')
    row = next(row for row in window.catalog.assets({'root_id': previous}) if row['name'] == 'original.png')
    assert row['source'] == request['image']['pageUrl']
    assert row['note'] == request['image']['title']


def test_duplicate_collection_preserves_both_files(collector):
    window, base, temporary, request = collector
    existing = base / 'Editorial/original.png'
    existing.write_bytes(b'original must survive')
    result = host.save(request)
    wait_idle(window)
    assert result['name'] == 'original (2).png'
    assert existing.read_bytes() == b'original must survive'
    with Image.open(base / 'Editorial/original (2).png') as image:
        assert image.size == (16, 16)


@pytest.mark.parametrize('folder', ['..', '../outside', 'C:/Windows'])
def test_save_rejects_paths_outside_current_library(collector, folder):
    window, base, temporary, request = collector
    request['folder'] = folder
    with pytest.raises(ValueError, match='目标文件夹'):
        host.save(request)
    assert not (base / 'Editorial/original.png').exists()


def test_save_rejects_changed_library(collector):
    window, base, temporary, request = collector
    request['libraryId'] += 1
    with pytest.raises(ValueError, match='素材库已改变'):
        host.save(request)
    assert not (base / 'Editorial/original.png').exists()


def test_save_rejects_html_response(collector):
    window, base, temporary, request = collector
    request['image']['data'] = 'data:image/png;base64,' + base64.b64encode(b'<html>login required</html>').decode()
    with pytest.raises(ValueError, match='不是有效图片'):
        host.save(request)
    assert not (base / 'Editorial/original.png').exists()


def test_current_folder_drop_resolves_live_directory_without_cached_library(collector):
    window,base,temporary,request=collector
    window.filters['folder']='Editorial'
    request.pop('libraryId');request['folder']='';request['currentFolder']=True
    result=host.save(request)
    wait_idle(window)
    assert (base/'Editorial/original.png').exists()
    assert result['relative']=='Editorial' and result['libraryId']==window.active_library_id


def test_status_watch_pushes_current_only_snapshot(monkeypatch):
    import json,struct
    from types import SimpleNamespace
    output=BytesIO();requests=[]
    class StopAfterOne:
        stopped=False
        def is_set(self):return self.stopped
        def wait(self,seconds):self.stopped=True
    monkeypatch.setattr(host.threading,'Event',StopAfterOne)
    monkeypatch.setattr(host.threading,'Thread',lambda **kwargs:SimpleNamespace(start=lambda:None))
    monkeypatch.setattr(host,'bridge',lambda message:requests.append(message) or {'ok':True,'current_folder':'Editorial','folders':[]})
    with monkeypatch.context() as context:
        context.setattr(host.sys,'stdout',SimpleNamespace(buffer=output))
        host.watch_status()
    raw=output.getvalue();size=struct.unpack('<I',raw[:4])[0]
    response=json.loads(raw[4:4+size])
    assert requests==[{'action':'status','current_only':True}]
    assert response['action']=='folder-status' and response['status']['current_folder']=='Editorial'


def test_status_exposes_current_folder(collector):
    window, base, temporary, request = collector
    window.filters['folder'] = 'Editorial'
    state = host.status()
    assert state['current_folder'] == 'Editorial'
    assert state['library']['id'] == window.active_library_id


@pytest.mark.parametrize('status,expected', [(403, '完成登录或验证'), (404, '地址已失效')])
def test_download_http_errors_have_actionable_messages(monkeypatch, status, expected):
    from urllib.error import HTTPError
    def blocked(*args, **kwargs):
        raise HTTPError('https://cdna.artstation.com/image.jpg', status, 'Forbidden', {}, None)
    monkeypatch.setattr(host, 'urlopen', blocked)
    with pytest.raises(host.ImageDownloadError, match=expected) as caught:
        host.read_image({'src':'https://cdna.artstation.com/image.jpg','pageUrl':'https://www.artstation.com/artwork/abc'})
    assert caught.value.code == 'download_failed'


def test_bili_download_only_forwards_url_and_captured_target(monkeypatch):
    calls = []
    monkeypatch.setattr(host, 'status', lambda: {'ok': True, 'library': {'id': 12}})
    monkeypatch.setattr(host, 'bridge', lambda message: calls.append(message) or {'ok': True, 'queued': True, 'ticket': 'video'})
    result = host.bili_download({'url': 'https://www.bilibili.com/video/BV1xx411c7mD?p=2', 'libraryId': 12, 'folder': 'Films'})
    assert result['queued'] and result['relative'] == 'Films'
    assert calls == [{'action': 'bili-download', 'library_id': 12, 'folder': 'Films', 'url': 'https://www.bilibili.com/video/BV1xx411c7mD?p=2'}]
    with pytest.raises(ValueError):
        host.bili_download({'url': 'https://www.bilibili.com/video/BV1xx411c7mD', 'libraryId': 13, 'folder': ''})
    assert len(calls) == 1
