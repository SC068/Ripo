"""Build/register the local Chrome native host for this user's unpacked extension."""
import base64
import hashlib
import json
import os
from pathlib import Path
import subprocess
import winreg
import xml.etree.ElementTree as ET

try:
    from .firefox_extension import FIREFOX_ID
except ImportError:
    from firefox_extension import FIREFOX_ID

ROOT = Path(__file__).resolve().parent.parent
EXTENSION = ROOT / 'chrome-extension'
NATIVE = EXTENSION / 'native'
HOST = 'com.foldera.collector'


def der(tag, data):
    size = len(data)
    length = bytes([size]) if size < 128 else bytes([0x80 | ((size.bit_length() + 7) // 8)]) + size.to_bytes((size.bit_length() + 7) // 8, 'big')
    return bytes([tag]) + length + data


def public_key(executable):
    xml = ET.fromstring(subprocess.check_output([str(executable), '--public-key']))
    values = []
    for name in ['Modulus', 'Exponent']:
        value = base64.b64decode(xml.findtext(name)).lstrip(b'\0')
        if value[0] & 0x80:
            value = b'\0' + value
        values.append(der(2, value))
    rsa = der(0x30, b''.join(values))
    algorithm = bytes.fromhex('300d06092a864886f70d0101010500')
    return base64.b64encode(der(0x30, algorithm + der(3, b'\0' + rsa))).decode('ascii')


def ensure_host():
    """Build the helper without registering or launching a browser."""
    compiler = Path(os.environ.get('WINDIR', 'C:/Windows')) / 'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
    if not compiler.exists():
        compiler = compiler.parent.parent.parent / 'Framework/v4.0.30319/csc.exe'
    executable = NATIVE / 'foldera-chrome-host.exe'
    if not executable.exists() or (NATIVE / 'host.cs').stat().st_mtime > executable.stat().st_mtime:
        subprocess.run([str(compiler), '/nologo', '/target:exe', '/platform:anycpu', '/optimize+',
                        '/out:' + str(executable), str(NATIVE / 'host.cs')], check=True, cwd=ROOT)
    return executable


def main(browser='chrome'):
    if browser not in ('chrome', 'edge', 'firefox'):
        raise ValueError('Unsupported browser')
    executable = ensure_host()
    extension_id = FIREFOX_ID
    if browser != 'firefox':
        manifest_path = EXTENSION / 'manifest.json'
        manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
        if not manifest.get('key'):
            manifest['key'] = public_key(executable)
        digest = hashlib.sha256(base64.b64decode(manifest['key'])).hexdigest()[:32]
        extension_id = ''.join(chr(ord('a') + int(c, 16)) for c in digest)
        manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    host_path = NATIVE / (HOST + ('.firefox' if browser == 'firefox' else '') + '.json')
    host_path.write_text(json.dumps({'name': HOST, 'description': 'Ripo 图片收集本机连接',
        'path': str(executable), 'type': 'stdio',
        **({'allowed_extensions': [FIREFOX_ID]} if browser == 'firefox' else
           {'allowed_origins': ['chrome-extension://' + extension_id + '/']})}, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    vendor = {'chrome': 'Google\\Chrome', 'edge': 'Microsoft\\Edge', 'firefox': 'Mozilla'}[browser]
    key_path = 'Software\\' + vendor + '\\NativeMessagingHosts\\' + HOST
    with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER, key_path, access=winreg.KEY_SET_VALUE) as key:
        winreg.SetValueEx(key, '', 0, winreg.REG_SZ, str(host_path))
    if browser != 'firefox':
        (EXTENSION / 'extension-id.txt').write_text(extension_id + '\n', encoding='ascii')
    print(browser.title() + ' native host registered for current user.')
    print('Extension ID:', extension_id)
    if browser != 'firefox':
        print('Load unpacked:', str(EXTENSION))


if __name__ == '__main__':
    main()
