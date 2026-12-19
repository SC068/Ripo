"""Fetch the pinned native AVIF dependency, verifying npm SHA-512 integrity."""
import base64
import hashlib
import io
import json
from pathlib import Path
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
VERSION = '1.3.4'
URL = 'https://registry.npmjs.org/@img/sharp-libvips-win32-x64/-/sharp-libvips-win32-x64-1.3.4.tgz'
INTEGRITY = '7q6lQ6O26YHPLJfF7kMpuE5ZB0Yht898FXlYEUBCLgc0ffmLvJpZ/jYq1FyjTRCDmgc/t7GYQySEfGgh7+b8VA=='

def ensure_codecs():
    target = ROOT / 'build/cpp/deps/vips'
    receipt = target / 'provenance.json'
    if receipt.is_file() and (target / 'libvips-42.dll').is_file():
        state = json.loads(receipt.read_text(encoding='utf-8'))
        dll_hash = hashlib.sha256((target / 'libvips-42.dll').read_bytes()).hexdigest()
        if state.get('dll_sha256') == dll_hash and state.get('integrity') == 'sha512-' + INTEGRITY:
            return
    print('Fetching native AVIF decoder', VERSION, flush=True)
    with urllib.request.urlopen(URL, timeout=90) as response:
        blob = response.read()
    if base64.b64encode(hashlib.sha512(blob).digest()).decode() != INTEGRITY:
        raise RuntimeError('Native codec integrity mismatch')
    target.mkdir(parents=True, exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(blob), mode='r:gz') as archive:
        for member in archive.getmembers():
            if member.isfile() and (member.name.endswith('.dll') or 'license' in member.name.lower() or member.name.endswith('versions.json')):
                (target / Path(member.name).name).write_bytes(archive.extractfile(member).read())
    state = dict(package='@img/sharp-libvips-win32-x64', version=VERSION, url=URL, integrity='sha512-' + INTEGRITY,
                 dll_sha256=hashlib.sha256((target / 'libvips-42.dll').read_bytes()).hexdigest())
    receipt.write_text(json.dumps(state, indent=2), encoding='utf-8')

if __name__ == '__main__':
    ensure_codecs()
