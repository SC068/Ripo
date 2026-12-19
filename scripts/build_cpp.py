"""Build and verify the C++/Qt migration modules; no packaging or deployment."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from contextlib import contextmanager
try:
    from .build_launcher import main as refresh_launcher
    from .setup_cpp_codecs import ensure_codecs
except ImportError:
    from build_launcher import main as refresh_launcher
    from setup_cpp_codecs import ensure_codecs

ROOT = Path(__file__).resolve().parents[1]


def source_revision():
    digest = hashlib.sha256()
    sources = sorted((ROOT / 'cpp/src').rglob('*')) + sorted((ROOT / 'cpp/resources').rglob('*'))
    sources += sorted((ROOT / 'cpp/third_party').rglob('*'))
    sources += sorted((ROOT / 'cpp/tests').rglob('*'))
    sources += [ROOT / 'launch.py', ROOT / 'main.py', ROOT / 'scripts/run_cpp.py', ROOT / 'scripts/build_launcher.py', ROOT / 'scripts/launcher.cs', ROOT / 'scripts/build_cpp.py', ROOT / 'scripts/check_ui_styles.py', ROOT / 'scripts/check_i18n.py', ROOT / 'scripts/generate_i18n.py', ROOT / 'cpp/CMakeLists.txt', ROOT / 'foldera/down.svg', ROOT / 'foldera/branch_closed.svg', ROOT / 'assets/app-icon.png', ROOT / 'assets/foldera.ico']
    for source in sources:
        if source.is_file():
            digest.update(source.relative_to(ROOT).as_posix().encode('utf-8'))
            digest.update(source.read_bytes())
    return digest.hexdigest()[:16]


@contextmanager
def build_output(build, revision):
    """Publish one build, discarding failed candidates and superseded binaries."""
    if not re.fullmatch(r'[0-9a-f]{16}', revision):
        raise ValueError('Invalid native build revision')
    directory = build / 'bin'
    directory.mkdir(parents=True, exist_ok=True)
    if directory.resolve().parent != build.resolve():
        raise RuntimeError('Refusing to use a redirected native build directory')
    output = directory / revision
    attempt = 1
    while output.exists():
        output = directory / (revision + '-' + str(attempt))
        attempt += 1
    try:
        yield output
    finally:
        try:
            state = json.loads((build / 'current.json').read_text(encoding='utf-8'))
            published = Path(state['library']).resolve().parent.parent == output.resolve()
        except (OSError, ValueError, KeyError, TypeError):
            published = False
        obsolete = list(directory.iterdir()) if published else [output]
        for candidate in obsolete:
            if published and candidate == output:
                continue
            if not candidate.exists():
                continue
            if not re.fullmatch(r'[0-9a-f]{16}(?:-[0-9]+)?', candidate.name):
                continue
            if candidate.is_symlink() or candidate.resolve() != directory.resolve() / candidate.name:
                raise RuntimeError('Refusing to remove a redirected native build: ' + str(candidate))
            shutil.rmtree(candidate)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--qt', type=Path, default=Path(os.environ.get('FOLDERA_QT_SDK', 'C:/Qt/6.10.3/msvc2022_64')))
    parser.add_argument('--test', action='store_true', help='Run C++ Qt tests after building')
    args = parser.parse_args(argv)
    if not (args.qt / 'lib/cmake/Qt6/Qt6Config.cmake').is_file():
        parser.error('Qt C++ SDK is missing; pass --qt <msvc2022_64 directory>')
    ensure_codecs()
    build = ROOT / 'build/cpp'
    revision = source_revision()
    with build_output(build, revision) as output:
        return compile_revision(args, build, revision, output)


def compile_revision(args, build, revision, output):
    commands = [
        ['cmake', '-S', str(ROOT / 'cpp'), '-B', str(build), '-G', 'Visual Studio 17 2022', '-A', 'x64',
         '-DCMAKE_PREFIX_PATH=' + str(args.qt), '-DFOLDERA_OUTPUT_DIR=' + str(output), '-DBUILD_TESTING=ON'],
        ['cmake', '--build', str(build), '--config', 'RelWithDebInfo', '--parallel', '4'],
    ]
    env = dict(os.environ)
    env['PATH'] = str(args.qt / 'bin') + os.pathsep + env.get('PATH', '')
    env['QT_QPA_PLATFORM'] = 'offscreen'
    env['QT_PLUGIN_PATH'] = str(args.qt / 'plugins')
    for command in commands:
        result = subprocess.run(command, cwd=ROOT, env=env)
        if result.returncode:
            if command[0] == 'ctest':
                report = build / 'native-core.log'
                if report.is_file():
                    print(report.read_text(encoding='utf-8', errors='replace'))
            return result.returncode
    if args.test:
        result = subprocess.run(['ctest', '--test-dir', str(build), '-C', 'RelWithDebInfo', '--output-on-failure'], cwd=ROOT, env=env)
        if result.returncode:
            return result.returncode
    if source_revision() != revision:
        print("Source or verification inputs changed during the build; rebuild before launching.")
        return 1
    refresh_launcher()
    # Keep loaded DLLs untouched; new processes load the new revision only.
    state = build / 'current.json'
    temporary = state.with_suffix('.tmp')
    temporary.write_text(json.dumps({'revision':revision, 'library':str(output / 'RelWithDebInfo/foldera_native.dll'), 'tested':args.test}, ensure_ascii=False, indent=2), encoding='utf-8')
    temporary.replace(state)
    print('Native C++ module:', output / 'RelWithDebInfo/foldera_native.dll')
    return 0


if __name__ == '__main__':
    sys.exit(main())
