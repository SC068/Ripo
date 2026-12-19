"""Prepare browser integrations from the one Chrome source; never edit browser profiles."""
import argparse
import json
from pathlib import Path
import subprocess
import time
import uuid

try:
    from .i18n_runtime import text as i18n_text
    from .firefox_extension import ARTIFACT, FIREFOX_ID, verify
except ImportError:
    from i18n_runtime import text as i18n_text
    from firefox_extension import ARTIFACT, FIREFOX_ID, verify

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'chrome-extension'
STATE = ROOT / '.chrome-extension-dev'
BROWSERS = ('chrome', 'edge', 'firefox')


def prepare(browser):
    return verify(ROOT) if browser == 'firefox' else SOURCE


def emit(**value):
    print(json.dumps(value, ensure_ascii=True), flush=True)


def install(browser, timeout=90, check_only=False):
    if not check_only:
        extension = prepare(browser)
        import install_chrome_extension
        install_chrome_extension.main(browser)
        emit(state='ready', browser=browser, directory=str(extension),
             instructions=i18n_text("python.d6e0ae79c1c6"))
        return 0
    extension = SOURCE if browser != 'firefox' else ROOT / ARTIFACT
    STATE.mkdir(exist_ok=True)
    token = uuid.uuid4().hex
    request = STATE / ('setup-' + browser + '.json')
    request.write_text(json.dumps({'token': token, 'after': time.time()}), encoding='utf-8')
    instructions = i18n_text("python.f335287dc360")
    emit(state='waiting', browser=browser, directory=str(extension), instructions=instructions)
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            receipt = json.loads((STATE / ('setup-ack-' + browser + '.json')).read_text(encoding='utf-8'))
            if receipt.get('token') == token:
                emit(state='connected', browser=browser, directory=str(extension),
                     instructions=i18n_text("python.3d62ec5b5859"))
                return 0
        except (OSError, ValueError):
            pass
        time.sleep(.3)
    emit(state='pending', browser=browser, directory=str(extension),
         instructions=i18n_text("python.068a7ecf1700"))
    return 2


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('browser', choices=BROWSERS)
    parser.add_argument('--timeout', type=float, default=90)
    parser.add_argument('--check-connection', action='store_true')
    args = parser.parse_args()
    try:
        return install(args.browser, min(args.timeout, 18) if args.check_connection else args.timeout, args.check_connection)
    except ValueError as error:
        emit(state='error', instructions=str(error))
        return 1
    except (OSError, subprocess.SubprocessError):
        emit(state='error', instructions=i18n_text("python.3ec74f86f22b"))
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
