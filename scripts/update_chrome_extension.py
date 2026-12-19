"""Update the unpacked extension directly from this checkout, then await its receipt."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import uuid

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'chrome-extension'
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


def validate_source():
    try:
        from .check_i18n import check
    except ImportError:
        from check_i18n import check
    issues = check()
    if issues:
        raise ValueError('Language validation failed:\n' + '\n'.join(issues))
    manifest = read_json(SOURCE / 'manifest.json')
    if manifest.get('manifest_version') != 3:
        raise ValueError('插件 manifest.json 无效，必须使用 Manifest V3。')
    resources = [manifest.get('background', {}).get('service_worker'),
                 manifest.get('action', {}).get('default_popup'), 'dev-reload.js',
                 'dev-update.html', 'dev-bootstrap.js']
    resources += list(manifest.get('icons', {}).values())
    for content in manifest.get('content_scripts', []):
        resources += content.get('js', []) + content.get('css', [])
    for name in filter(None, resources):
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or not path.is_file():
            raise ValueError('插件引用的文件不存在或越界：' + name)
    return manifest


def extension_id(manifest):
    digest = hashlib.sha256(base64.b64decode(manifest['key'], validate=True)).hexdigest()[:32]
    return ''.join(chr(ord('a') + int(value, 16)) for value in digest)


def source_installations(user_data, identity):
    found = []
    if not user_data.is_dir():
        return found
    for profile in user_data.iterdir():
        if not profile.is_dir():
            continue
        for filename in ['Preferences', 'Secure Preferences']:
            entry = read_json(profile / filename).get('extensions', {}).get('settings', {}).get(identity, {})
            if entry:
                found.append((profile.name, entry))
    return found


def wait_for_revision(revision, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for path in STATE.glob('ack-*.json'):
            receipt = read_json(path)
            if receipt.get('revision') == revision and Path(receipt.get('source', '')).resolve() == SOURCE.resolve():
                return True
        time.sleep(.2)
    return False


def main(argv=None):
    parser = argparse.ArgumentParser(description='从项目 chrome-extension 目录更新开发插件，等待新版启动回执。')
    parser.add_argument('browser', nargs='?', help='chrome.exe 完整路径；首次传入后保存')
    parser.add_argument('--browser', dest='browser_option', help='也可通过此参数传入 chrome.exe')
    parser.add_argument('--user-data-dir', type=Path, help='使用自定义 Chrome 用户数据目录时传入')
    parser.add_argument('--profile-directory', help='例如 Default 或 Profile 1')
    parser.add_argument('--timeout', type=float, default=30, help='等待更新回执秒数，默认 30')
    parser.add_argument('--check', action='store_true', help='仅检查源码和已保存的浏览器路径，不启动或更新')
    args = parser.parse_args(argv)
    settings = read_json(STATE / 'settings.json')
    browser = Path(args.browser_option or args.browser or settings.get('browser', ''))
    if not browser.is_file() or browser.name.lower() != 'chrome.exe':
        parser.error('请传入有效的 chrome.exe 完整路径。')
    manifest = validate_source()
    if args.check:
        print('源码检查通过：', SOURCE)
        print('浏览器：', browser.resolve())
        return 0
    if os.name != 'nt':
        parser.error('此脚本使用 Windows Chrome 本机连接，请在 Windows 运行。')
    user_data = args.user_data_dir or (Path(settings['user_data_dir']) if settings.get('user_data_dir') else None)
    profile = args.profile_directory or settings.get('profile_directory')
    write_json(STATE / 'settings.json', {'browser': str(browser.resolve()),
               'user_data_dir': str(user_data.resolve()) if user_data else None,
               'profile_directory': profile})
    # Register the host at this checkout, preserving the public key and extension ID.
    import install_chrome_extension
    install_chrome_extension.main()
    identity = extension_id(validate_source())
    default_data = Path(os.environ['LOCALAPPDATA']) / 'Google/Chrome/User Data'
    installations = source_installations(user_data or default_data, identity)
    matching = [(name, entry) for name, entry in installations
                if Path(entry.get('path', '')).is_absolute()
                and Path(entry['path']).resolve() == SOURCE.resolve()
                and entry.get('state', 1) == 1]
    if profile:
        matching = [(name, entry) for name, entry in matching if name == profile]
    revision = uuid.uuid4().hex
    revision_path = SOURCE / 'dev-revision.js'
    revision_path.write_text('// Generated by scripts/update_chrome_extension.py\n'
                             'globalThis.FOLDERA_DEV_REVISION = ' + json.dumps(revision) + ';\n', encoding='utf-8')
    write_json(STATE / 'request.json', {'revision': revision, 'source': str(SOURCE)})
    command = [str(browser.resolve())]
    if user_data:
        command.append('--user-data-dir=' + str(user_data.resolve()))
    if profile or matching:
        command.append('--profile-directory=' + (profile or matching[0][0]))
    if not matching:
        command.append('chrome://extensions/')
        print('首次设置：在打开的扩展管理页启用开发者模式，加载已解压的扩展，选择：', SOURCE, flush=True)
        print('若已有此插件，请确认来源目录为上述目录，并点击一次“重新加载”。', flush=True)
    subprocess.Popen(command, cwd=ROOT, creationflags=subprocess.CREATE_NO_WINDOW)
    print('正在等待插件加载当前源码…', flush=True)
    started = time.monotonic()
    ready = wait_for_revision(revision, min(3, args.timeout))
    if not ready and matching:
        # Bootstrap pre-watcher unpacked versions through a fresh local extension page.
        subprocess.Popen(command + ['chrome-extension://' + identity + '/dev-update.html?revision=' + revision],
                         cwd=ROOT, creationflags=subprocess.CREATE_NO_WINDOW)
    if not ready and not wait_for_revision(revision, max(0, args.timeout - (time.monotonic() - started))):
        print('未收到新版启动回执，更新未确认。请在 chrome://extensions 中加载上述源码目录；'
              '已有旧版时点击一次重新加载，再运行本脚本。', file=sys.stderr)
        return 1
    print('更新成功：', SOURCE)
    print('新版启动回执：', revision)
    print('已打开网页中的采集脚本需刷新该网页后生效；新打开网页直接使用新版。')
    return 0


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print('更新失败：' + str(error), file=sys.stderr)
        raise SystemExit(1)
