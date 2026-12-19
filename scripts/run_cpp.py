"""Launch the built native application; Python performs bootstrap only."""
import json
import os
from pathlib import Path
import subprocess
import sys
import time
from contextlib import contextmanager

try:
    from .i18n_runtime import text as i18n_text
except ImportError:
    from i18n_runtime import text as i18n_text

ROOT = Path(__file__).resolve().parents[1]


@contextmanager
def build_lock(directory):
    directory.mkdir(parents=True, exist_ok=True)
    with (directory / 'source-build.lock').open('a+b') as handle:
        handle.seek(0);handle.write(b'0');handle.flush();handle.seek(0)
        import msvcrt
        deadline = time.monotonic() + 600
        while True:
            try:
                msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
                break
            except OSError:
                if time.monotonic() >= deadline:
                    raise RuntimeError(i18n_text("python.03c24e4d41bb"))
                time.sleep(.1)
        try:
            yield
        finally:
            handle.seek(0);msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)


def read_build_state(manifest):
    try:
        state = json.loads(manifest.read_text(encoding='utf-8'))
        binary = Path(state['library'])
        if state.get('revision') and binary.is_file() and binary.with_name('foldera_cpp.exe').is_file():
            return state
    except (OSError, ValueError, KeyError, TypeError):
        pass
    return {}


def main():
    if (ROOT / 'ripo-package.json').is_file():
        try:
            from .external_process import start_external
        except ImportError:
            from external_process import start_external
        return start_external([str(ROOT / 'Ripo.exe'), *sys.argv[1:]], cwd=ROOT).wait()
    manifest = ROOT / 'build/cpp/current.json'
    try:
        from .build_cpp import source_revision
    except ImportError:
        from build_cpp import source_revision
    restart = '--restart' in sys.argv[1:]
    state = read_build_state(manifest)
    # Normal launches use the same built native application as distribution.
    # Only an explicit source restart rebuilds a valid native revision.
    if not state or (restart and state.get('revision') != source_revision()):
        with build_lock(manifest.parent):
            state = read_build_state(manifest)
            if not state or (restart and state.get('revision') != source_revision()):
                with (manifest.parent / 'auto-build.log').open('w', encoding='utf-8') as output:
                    # Give build tools and Python tracebacks console-runtime handles,
                    # while CREATE_NO_WINDOW keeps double-click launches windowless.
                    python = Path(sys.executable)
                    if python.name.lower() == 'pythonw.exe':
                        python = python.with_name('python.exe')
                    result = subprocess.run([str(python), str(ROOT / 'scripts/build_cpp.py'), '--test'], cwd=ROOT,
                                            stdout=output, stderr=subprocess.STDOUT,
                                            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
                if result.returncode:
                    raise RuntimeError(i18n_text("python.86db798c197c"))
            state = read_build_state(manifest)
    if not state:
        raise SystemExit(i18n_text('python.native_build_required'))
    executable = Path(state['library']).with_name('foldera_cpp.exe')
    if not executable.is_file():
        raise SystemExit(i18n_text("python.native_build_required"))
    qt = Path(os.environ.get('FOLDERA_QT_SDK', 'C:/Qt/6.10.3/msvc2022_64'))
    env = dict(os.environ)
    env['PATH'] = str(qt / 'bin') + os.pathsep + env.get('PATH', '')
    env['QT_PLUGIN_PATH'] = str(qt / 'plugins')
    return subprocess.run([str(executable), *sys.argv[1:]], cwd=ROOT, env=env).returncode


if __name__ == '__main__':
    raise SystemExit(main())
