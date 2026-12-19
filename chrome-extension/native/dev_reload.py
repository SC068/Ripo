"""Local unpacked-extension reload channel; no network listener."""
import json
import struct
import sys
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STATE = ROOT / '.chrome-extension-dev'


def read_json(path):
    try:
        return json.loads(path.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return {}


def write_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix('.tmp')
    temporary.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    temporary.replace(path)


def watch(revision):
    disconnected = threading.Event()

    def input_closed():
        try:
            while sys.stdin.buffer.read(1):
                pass
        finally:
            disconnected.set()

    threading.Thread(target=input_closed, daemon=True).start()
    acknowledged = None
    while not disconnected.is_set():
        request = read_json(STATE / 'request.json')
        requested = request.get('revision')
        if requested and requested != revision:
            message = {'action': 'development-reload', 'revision': requested}
        else:
            message = {'action': 'development-ready', 'revision': revision}
            if requested and acknowledged != requested:
                write_json(STATE / ('ack-' + str(__import__('os').getpid()) + '.json'),
                           {'revision': revision, 'source': str(ROOT / 'chrome-extension')})
                acknowledged = requested
        payload = json.dumps(message).encode('utf-8')
        try:
            sys.stdout.buffer.write(struct.pack('<I', len(payload)) + payload)
            sys.stdout.buffer.flush()
        except (OSError, ValueError):
            return
        if requested and requested != revision:
            return
        disconnected.wait(.5)
