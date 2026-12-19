"""Shared Firefox payload and pinned Mozilla-signed artifact verification."""
import hashlib
import json
import re
from pathlib import Path
import zipfile

try:
    from .i18n_runtime import text as i18n_text
except ImportError:
    from i18n_runtime import text as i18n_text

FIREFOX_ID = 'collector@foldera.local'
ARTIFACT = Path('assets/browser-extensions/ripo-firefox.xpi')
PROVENANCE = ARTIFACT.with_suffix('.json')


def payload(source):
    source = Path(source).resolve()
    manifest = json.loads((source / 'manifest.json').read_text(encoding='utf-8'))
    manifest.pop('key', None)
    manifest['background'] = {'scripts': ['dev-revision.js', 'i18n.js', 'xiaohongshu.js', 'bilibili-links.js', 'design-links.js',
                                        'artwork-resolver.js', 'background.js']}
    manifest['browser_specific_settings'] = {'gecko': {'id': FIREFOX_ID, 'strict_min_version': '128.0',
                                                       'data_collection_permissions': {'required': ['none']}}}
    names = {'background.js', 'xiaohongshu.js', 'bilibili-links.js', 'i18n.js', 'dev-revision.js', 'design-links.js', 'artwork-resolver.js',
             manifest['action']['default_popup'], 'popup.js'}
    names.update(manifest['icons'].values())
    for content in manifest.get('content_scripts', []):
        names.update(content.get('js', []))
        names.update(content.get('css', []))
    names.update(p.relative_to(source).as_posix() for p in (source / '_locales').rglob('*') if p.is_file())
    result = {'manifest.json': (json.dumps(manifest, ensure_ascii=False, indent=2) + '\n').encode('utf-8')}
    for name in names:
        file = (source / name).resolve()
        if not file.is_relative_to(source):
            raise ValueError(i18n_text('python.6e83c3d60ce0'))
        result[name] = file.read_bytes()
    return result


def verify(root, source=None):
    root = Path(root)
    package = root / ARTIFACT
    provenance = root / PROVENANCE
    if not package.is_file() or not provenance.is_file():
        raise ValueError(i18n_text('python.firefox_package_missing'))
    try:
        record = json.loads(provenance.read_text(encoding='utf-8'))
        if record['id'] != FIREFOX_ID or hashlib.sha256(package.read_bytes()).hexdigest() != record['sha256']:
            raise ValueError('artifact identity or digest')
        expected = payload(source or root / 'chrome-extension')
        with zipfile.ZipFile(package) as archive:
            names = [i.filename for i in archive.infolist() if not i.is_dir()]
            if len(names) != len(set(names)):
                raise ValueError('duplicate archive entries')
            signatures = {n for n in names if n.startswith('META-INF/')}
            if not ('META-INF/cose.sig' in signatures or {'META-INF/mozilla.rsa', 'META-INF/mozilla.sf', 'META-INF/manifest.mf'} <= signatures):
                raise ValueError('missing Mozilla signature')
            if set(names) - signatures != set(expected):
                raise ValueError('unexpected archive payload')
            manifest = json.loads(archive.read('manifest.json'))
            if manifest != json.loads(expected['manifest.json']) or manifest['version'] != record['version']:
                raise ValueError('manifest differs from current sources')
            for name, data in expected.items():
                # This generated identifier is unused in the Firefox background;
                # only Chrome development reloads consume it. Never ignore runtime code.
                if name == 'manifest.json':
                    continue
                actual = archive.read(name)
                if name == 'dev-revision.js':
                    pattern = rb'(globalThis\.FOLDERA_DEV_REVISION\s*=\s*)"[0-9a-f]{32}"'
                    actual = re.sub(pattern, rb'\1"LOCAL_REVISION"', actual)
                    data = re.sub(pattern, rb'\1"LOCAL_REVISION"', data)
                if actual != data:
                    raise ValueError('payload differs from current sources')
    except (OSError, ValueError, KeyError, TypeError, zipfile.BadZipFile) as error:
        raise ValueError(i18n_text('python.firefox_package_invalid')) from error
    return package
