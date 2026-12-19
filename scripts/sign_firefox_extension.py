"""Build, lint and obtain an unlisted Mozilla signature without exposing credentials."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from firefox_extension import ARTIFACT, FIREFOX_ID, PROVENANCE, payload, verify
from i18n_runtime import text as i18n_text

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / 'build/firefox-signing-tools/node_modules/web-ext/bin/web-ext.js'


def publish(package, root=ROOT):
    """Adopt only a successful Mozilla signing response, then verify its full payload."""
    root = Path(root)
    package = Path(package)
    version = json.loads((root / 'chrome-extension/manifest.json').read_text(encoding='utf-8'))['version']
    record = {'id': FIREFOX_ID, 'version': version, 'distribution': 'unlisted',
              'signing_tool': 'web-ext@9.4.0', 'sha256': hashlib.sha256(package.read_bytes()).hexdigest()}
    with tempfile.TemporaryDirectory(prefix='ripo-firefox-') as temporary:
        check = Path(temporary)
        (check / ARTIFACT).parent.mkdir(parents=True)
        shutil.copy2(package, check / ARTIFACT)
        (check / PROVENANCE).write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')
        verify(check, root / 'chrome-extension')
        for relative in (ARTIFACT, PROVENANCE):
            destination = root / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            pending = destination.with_suffix(destination.suffix + '.tmp')
            shutil.copy2(check / relative, pending)
            os.replace(pending, destination)
    return verify(root)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prepare-only', action='store_true')
    parser.add_argument('--credentials', type=Path, default=ROOT / '.chrome-extension-dev/amo-signing.json')
    parser.add_argument('--approval-timeout', type=int, default=900000)
    args = parser.parse_args()
    node = shutil.which('node')
    if not node or not TOOL.is_file():
        raise ValueError(i18n_text('python.firefox_sign_tool_missing'))
    files = payload(ROOT / 'chrome-extension')
    manifest = json.loads(files['manifest.json'])
    version = manifest['version']
    digest = hashlib.sha256()
    for name, data in sorted(files.items()):
        digest.update(name.encode());digest.update(data)
    stage = ROOT / 'build/firefox-signing' / version / digest.hexdigest()[:16]
    source = stage / 'source'
    for name, data in files.items():
        target = source / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    subprocess.run([node, str(TOOL), 'lint', '--source-dir', str(source), '--no-input'], cwd=ROOT, check=True)
    if args.prepare_only:
        print(source)
        return 0
    try:
        current = verify(ROOT)
    except ValueError:
        if (ROOT / PROVENANCE).is_file() and json.loads((ROOT / PROVENANCE).read_text(encoding='utf-8'))['version'] == version:
            raise ValueError(i18n_text('python.firefox_sign_version_required'))
    else:
        print(current)
        return 0
    try:
        credentials = json.loads(args.credentials.read_text(encoding='utf-8-sig'))
        issuer = credentials['api_key'].strip();secret = credentials['api_secret'].strip()
        if not issuer or not secret:raise ValueError('empty credentials')
    except (OSError, ValueError, KeyError, TypeError):
        raise ValueError(i18n_text('python.firefox_sign_credentials_missing')) from None
    environment = dict(os.environ)
    environment['WEB_EXT_API_KEY'] = issuer;environment['WEB_EXT_API_SECRET'] = secret
    signed = stage / 'signed'
    command = [node, '--dns-result-order=ipv4first', str(ROOT / 'scripts/mozilla_signing_cli.mjs'), 'sign',
               '--channel', 'unlisted', '--source-dir', str(source), '--artifacts-dir', str(signed),
               '--approval-timeout', str(args.approval_timeout), '--no-input']
    with (stage / 'signing.log').open('w', encoding='utf-8') as log:
        process = subprocess.Popen(command, cwd=ROOT, env=environment, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True, encoding='utf-8', errors='replace',
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        for line in process.stdout:
            safe = line.replace(issuer, '[REDACTED]').replace(secret, '[REDACTED]')
            log.write(safe);log.flush();print(safe, end='', flush=True)
        code = process.wait()
    packages = list(signed.glob('*.xpi'))
    if code or len(packages) != 1:
        raise ValueError(i18n_text('python.firefox_sign_failed'))
    print(publish(packages[0]))
    return 0


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        raise SystemExit(str(error))
