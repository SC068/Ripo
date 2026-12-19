"""Chrome native messaging -> current-user Qt named pipe. No network listener."""
import base64
from io import BytesIO
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import time
import uuid
import threading
from urllib.parse import unquote, urlsplit
from urllib.request import Request, urlopen
from urllib.error import HTTPError, URLError
import xml.etree.ElementTree as ET

from PIL import Image
from PySide6.QtCore import QCoreApplication
from PySide6.QtNetwork import QLocalSocket

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
from scripts.i18n_runtime import text as i18n_text, set_locale as i18n_set_locale
LIMIT = 32 * 1024 * 1024
SERVER = 'FolderaBrowserBridge-v1'


class ImageDownloadError(ValueError):
    code = 'download_failed'


def bridge(message):
    socket = QLocalSocket()
    socket.connectToServer(SERVER)
    if not socket.waitForConnected(800):
        raise ConnectionError(i18n_text("python.1d5c2cc2a327"))
    try:
        socket.write((json.dumps(message, ensure_ascii=False) + '\n').encode('utf-8'))
        if socket.bytesToWrite() and not socket.waitForBytesWritten(2000):
            raise ConnectionError(i18n_text("python.0351ff615833"))
        data = bytearray()
        deadline = time.monotonic() + 8
        while b'\n' not in data:
            if time.monotonic() > deadline:
                raise ConnectionError(i18n_text("python.a5283e015278"))
            if not socket.bytesAvailable() and not socket.waitForReadyRead(1000):
                if socket.state() == QLocalSocket.LocalSocketState.UnconnectedState:
                    raise ConnectionError(i18n_text("python.48fc86ef252b"))
                continue
            data.extend(bytes(socket.readAll()))
            if len(data) > 4 * 1024 * 1024:
                raise ValueError(i18n_text("python.bfdf79cf11e5"))
        response = json.loads(data.split(b'\n', 1)[0])
        if response.get('language'):
            i18n_set_locale(response['language'])
        if not response.get('ok'):
            raise ValueError(response.get('error', i18n_text("python.1e75a633c2c5")))
        return response
    finally:
        socket.abort()


def completed_receipt(reply):
    deadline = time.monotonic() + 120
    while reply.get('queued'):
        if time.monotonic() >= deadline:
            raise ValueError(i18n_text("python.3d5cf63c2c2a"))
        time.sleep(.15)
        reply = bridge({'action':'files-status','ticket':reply['ticket']})
    if not reply.get('indexed'):
        failures = reply.get('failed') or [{}]
        raise ValueError(failures[0].get('error', i18n_text("python.8315a138bf3a")))
    return reply

def status():
    try:
        return bridge({'action': 'status', 'current_only': True})
    except ConnectionError:
        subprocess.Popen([str(ROOT / '.venv/Scripts/pythonw.exe'), str(ROOT / 'launch.py'), '--background'],
                         cwd=ROOT, creationflags=subprocess.CREATE_NO_WINDOW)
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            time.sleep(0.25)
            try:
                return bridge({'action': 'status', 'current_only': True})
            except ConnectionError:
                pass
        raise ConnectionError(i18n_text("python.1b067396daf8"))


def read_image(image):
    data = image.get('data')
    if data:
        if not isinstance(data, str) or len(data) > 45 * 1024 * 1024:
            raise ValueError(i18n_text("python.d278f3d759b2"))
        header, encoded = data.split(',', 1)
        if not header.startswith('data:') or not header.endswith(';base64'):
            raise ValueError(i18n_text("python.7992a68b3105"))
        content = base64.b64decode(encoded, validate=True)
    else:
        url = str(image.get('src', ''))
        if urlsplit(url).scheme not in ('http', 'https'):
            raise ValueError(i18n_text("python.8afb2d127948"))
        headers = {'User-Agent': 'Mozilla/5.0 Chrome/130.0.0.0 Safari/537.36'}
        referrer = str(image.get('pageUrl', ''))
        if urlsplit(referrer).scheme in ('http', 'https'):
            headers['Referer'] = referrer.replace('\r', '').replace('\n', '')[:16384]
        try:
            with urlopen(Request(url, headers=headers), timeout=25) as response:
                content = response.read(LIMIT + 1)
        except HTTPError as error:
            if error.code in (401, 403):
                raise ImageDownloadError(i18n_text("python.http_denied",error.code)) from error
            if error.code == 404:
                raise ImageDownloadError(i18n_text("python.46f44a2b771f")) from error
            raise ImageDownloadError(i18n_text("python.http_failed",error.code)) from error
        except (URLError, TimeoutError) as error:
            raise ImageDownloadError(i18n_text("python.c4c358d05441")) from error
    if not content or len(content) > LIMIT:
        raise ValueError(i18n_text("python.5f025ab59a28"))
    return content


def image_extension(content):
    try:
        with Image.open(BytesIO(content)) as image:
            extension = {'JPEG': 'jpg', 'PNG': 'png', 'GIF': 'gif', 'WEBP': 'webp',
                         'AVIF': 'avif', 'BMP': 'bmp', 'TIFF': 'tiff', 'ICO': 'ico'}.get(image.format)
            image.verify()
        if extension:
            return extension
    except (OSError, ValueError, SyntaxError):
        pass
    if b'<!DOCTYPE' not in content.upper() and b'<!ENTITY' not in content.upper():
        try:
            svg = ET.fromstring(content)
            if svg.tag in ('svg', '{http://www.w3.org/2000/svg}svg'):
                return 'svg'
        except ET.ParseError:
            pass
    raise ValueError(i18n_text("python.be9b2d4db1fd"))


def safe_stem(image):
    source = str(image.get('src', ''))
    name = Path(unquote(urlsplit(source).path)).name if source.startswith(('http:', 'https:')) else ''
    name = re.sub(r'\.(?:png|jpe?g|gif|webp|avif|bmp|tiff?|svg|ico)$', '', name, flags=re.I)
    name = name or str(image.get('title', '')) or i18n_text("python.d1e1f85b8511")
    name = re.sub(r'[<>:"/\\|?*\x00-\x1f]', '_', name)[:100].strip(' .') or i18n_text("python.d1e1f85b8511")
    if re.match(r'^(?:con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\.|$)', name, re.I):
        name = i18n_text("python.771d51be3589") + name
    return name


def acknowledge_browser(message):
    browser = message.get('browser')
    if browser not in ('chrome', 'edge', 'firefox'):
        return False
    identity = ('collector@foldera.local' if browser == 'firefox' else
                (ROOT / 'chrome-extension/extension-id.txt').read_text(encoding='ascii').strip())
    if message.get('extensionId') != identity:
        return False
    from dev_reload import read_json, STATE
    request = read_json(STATE / ('setup-' + browser + '.json'))
    if request.get('token') and 0 <= time.time() - request.get('after', 0) < 180:
        receipt = STATE / ('setup-ack-' + browser + '.json')
        if read_json(receipt).get('token') == request['token']:
            return True
        temporary = receipt.with_suffix('.' + uuid.uuid4().hex + '.tmp')
        temporary.write_text(json.dumps({'token': request['token']}), encoding='utf-8')
        temporary.replace(receipt)
    return True


def watch_status(message=None):
    """Keep a small current-directory snapshot warm outside the drag interaction."""
    disconnected = threading.Event()
    def input_closed():
        try:
            while sys.stdin.buffer.read(1):pass
        finally:disconnected.set()
    threading.Thread(target=input_closed,daemon=True).start()
    previous = None
    heartbeat = 0
    while not disconnected.is_set():
        # A setup challenge proves this browser's native connection is alive.
        # Answer before the status query, independently of its 15-second heartbeat.
        acknowledge_browser(message or {})
        try:
            state=bridge({'action':'status','current_only':True})
        except Exception:
            state={'ok':False,'library':None,'error':i18n_text("python.f6ac6b78091e")}
        if state!=previous or time.monotonic()-heartbeat>=15:
            payload=json.dumps({'action':'folder-status','status':state},ensure_ascii=False).encode('utf-8')
            try:
                sys.stdout.buffer.write(struct.pack('<I',len(payload))+payload);sys.stdout.buffer.flush()
            except (OSError,ValueError):return
            previous=state;heartbeat=time.monotonic()
        disconnected.wait(.4)


def save(message):
    image = message.get('image')
    if not isinstance(image, dict):
        raise ValueError(i18n_text("python.3e4982237dbd"))
    # Finish downloading before selecting a destination: the user may switch libraries meanwhile.
    content = read_image(image)
    try:
        extension = image_extension(content)
    except ValueError as error:
        raise ImageDownloadError(str(error)) from error
    state = status()
    library = state.get('library')
    if not library:
        raise ValueError(i18n_text("python.7e1a8bdff251"))
    if library['id'] != message.get('libraryId') and not (message.get('currentFolder') is True and message.get('libraryId') is None):
        raise ValueError(i18n_text("python.3b841e460cc1"))
    base = Path(library['path']).resolve()
    relative = state.get('current_folder','') if message.get('currentFolder') is True else message.get('folder', '')
    if not isinstance(relative, str) or Path(relative).is_absolute():
        raise ValueError(i18n_text("python.f216cb62a202"))
    destination = (base / relative).resolve()
    managed = bool(library.get('managed'))
    if not destination.is_relative_to(base) or (not managed and not destination.is_dir()):
        raise ValueError(i18n_text("python.598b9113416a"))
    if managed:
        state_with_folders = bridge({'action':'status'})
        allowed = {entry['relative'] for entry in state_with_folders.get('folders', [])}
        if relative and relative not in allowed:
            raise ValueError(i18n_text("python.6b428bbfe444"))
        inbox = base / '.inbox'
        inbox.mkdir(exist_ok=True)
        saved = inbox / (uuid.uuid4().hex + '.' + extension)
        saved.write_bytes(content)
        name = safe_stem(image) + '.' + extension
        logical = (relative.rstrip('/') + '/' if relative else '') + name
        reply = bridge({'action':'files-added','library_id':library['id'],
                        'files':[{'path':str(saved),'logical':logical,
                                  'url':str(image.get('pageUrl',''))[:16384],
                                  'title':str(image.get('title',''))[:2000]}]})
        if not reply.get('queued') and not reply.get('indexed'):
            saved.unlink(missing_ok=True)
            raise ValueError(i18n_text("python.d257a1fb3da3"))
        try:
            reply = completed_receipt(reply)
        except (ConnectionError, ValueError) as error:
            recovery = i18n_text("python.recovery_copy", saved) if saved.exists() else i18n_text("python.cf5194f61ea1")
            raise ValueError(str(error) + '\n' + recovery) from error
        files = reply.get('files') or []
        if not files or not files[0].get('path'):
            raise ValueError(i18n_text("python.4e24480fe3c5"))
        return {'ok':True,'path':files[0]['path'],'name':name,'folder':Path(relative).name or library.get('name',''),
                'indexed':True,'libraryId':library['id'],'relative':relative}
    stem = safe_stem(image)
    for number in range(1, 10000):
        name = stem + ('' if number == 1 else f' ({number})') + '.' + extension
        saved = destination / name
        try:
            file = saved.open('xb')
        except FileExistsError:
            continue
        try:
            with file:
                file.write(content)
        except BaseException:
            saved.unlink(missing_ok=True)
            raise
        break
    else:
        raise ValueError(i18n_text("python.7474b7364e5a"))
    page = str(image.get('pageUrl', ''))[:16384]
    try:
        Path(str(saved) + ':Zone.Identifier').write_text(
            '[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=' + page.replace('\r', '').replace('\n', '') + '\r\n', encoding='utf-8')
    except OSError:
        pass
    reply = completed_receipt(bridge({'action': 'files-added', 'library_id': library['id'], 'files': [{'path': str(saved), 'url': page,
                        'title': str(image.get('title', ''))[:2000]}]}))
    return {'ok': True, 'path': str(saved), 'name': name, 'folder': destination.name, 'indexed': True,
            'libraryId':library['id'],'relative':relative}


def bili_download(message):
    current = status()
    library = current.get('library') or {}
    if not current.get('ok') or not library or message.get('libraryId') != library.get('id'):
        raise ValueError(i18n_text('bili.target_missing'))
    url = message.get('url')
    folder = message.get('folder', '')
    if not isinstance(url, str) or len(url) > 16384 or not isinstance(folder, str) or len(folder) > 4096:
        raise ValueError(i18n_text('bili.invalid_url'))
    reply = bridge({'action': 'bili-download', 'library_id': library['id'], 'folder': folder, 'url': url})
    return dict(reply, libraryId=library['id'], relative=folder)


def xhs_download(message):
    current = status()
    library = current.get('library') or {}
    if not current.get('ok') or not library or message.get('libraryId') != library.get('id'):
        raise ValueError(i18n_text('bili.target_missing'))
    note, folder = message.get('note'), message.get('folder', '')
    if not isinstance(note, dict) or len(json.dumps(note)) > 128 * 1024 or not isinstance(folder, str) or len(folder) > 4096:
        raise ValueError(i18n_text('xhs.invalid'))
    reply = bridge({'action': 'xhs-download', 'library_id': library['id'], 'folder': folder, 'note': note})
    return dict(reply, libraryId=library['id'], relative=folder)


def read_exact(stream, size):
    chunks = bytearray()
    while len(chunks) < size:
        part = stream.read(size - len(chunks))
        if not part:
            raise EOFError(i18n_text("python.db86f11fbc29"))
        chunks.extend(part)
    return bytes(chunks)


def main():
    if os.name == 'nt':
        import msvcrt
        msvcrt.setmode(sys.stdin.fileno(), os.O_BINARY)
        msvcrt.setmode(sys.stdout.fileno(), os.O_BINARY)
    app = QCoreApplication([])
    try:
        size = struct.unpack('<I', read_exact(sys.stdin.buffer, 4))[0]
        if size > 46 * 1024 * 1024:
            raise ValueError(i18n_text("python.8174a6ba159e"))
        message = json.loads(read_exact(sys.stdin.buffer, size))
        if message.get('action') == 'watch-status':
            watch_status(message)
            return
        if message.get('action') == 'development-watch':
            from dev_reload import watch
            watch(message.get('revision'))
            return
        if message.get('action') == 'browser-ready':
            response = {'ok': acknowledge_browser(message)}
        elif message.get('action') == 'development-bootstrap':
            from dev_reload import read_json, STATE
            request = read_json(STATE / 'request.json')
            response = {'ok': bool(request.get('revision') and request['revision'] == message.get('revision'))}
        elif message.get('action') == 'status':
            response = status()
        elif message.get('action') == 'xhs-download':
            response = xhs_download(message)
        elif message.get('action') == 'bili-download':
            response = bili_download(message)
        elif message.get('action') == 'save':
            response = save(message)
        else:
            raise ValueError(i18n_text("python.85dade959621"))
    except Exception as error:
        response = {'ok': False, 'error': str(error)}
        if isinstance(error, ImageDownloadError):
            response['code'] = error.code
    payload = json.dumps(response, ensure_ascii=False).encode('utf-8')
    if len(payload) >= 1024 * 1024:
        payload = json.dumps({'ok': False, 'error': i18n_text("python.657dfedd5657")}, ensure_ascii=False).encode('utf-8')
    sys.stdout.buffer.write(struct.pack('<I', len(payload)) + payload)
    sys.stdout.buffer.flush()


if __name__ == '__main__':
    main()
