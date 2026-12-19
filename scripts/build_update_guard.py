"""Build the standalone x64 installer guard without loading the application's runtime."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def ensure_update_guard():
    build = ROOT / 'build/installer-guard'
    subprocess.run(['cmake', '-S', str(ROOT / 'installer'), '-B', str(build),
                    '-G', 'Visual Studio 17 2022', '-A', 'x64'], cwd=ROOT, check=True)
    subprocess.run(['cmake', '--build', str(build), '--config', 'Release',
                    '--target', 'ripo_update_guard', '--parallel', '2'], cwd=ROOT, check=True)
    executable = build / 'Release/ripo_update_guard.exe'
    if not executable.is_file():
        raise RuntimeError('The standalone installer update guard was not built')
    return executable


if __name__ == '__main__':
    print(ensure_update_guard())
