"""Image-only deployment keeps complete runtime packages and excludes media tooling."""
import importlib.metadata
from pathlib import Path

from scripts.package_runtime import runtime_dependency_files


def test_image_runtime_uses_complete_essentials_and_pillow():
    files=runtime_dependency_files()
    sources={source for source,_ in files}
    for name in ('PySide6-Essentials','shiboken6','Pillow'):
        distribution=importlib.metadata.distribution(name)
        expected={Path(distribution.locate_file(entry)).resolve() for entry in distribution.files
                  if '__pycache__' not in entry.parts and entry.suffix!='.pyc'}
        assert expected <= sources
    names={source.name.lower() for source in sources}
    assert 'qgif.dll' in names
    assert 'qtgui.pyd' in names
    binaries={source.name.lower() for source in sources if source.suffix.lower() in ('.dll','.exe','.pyd')}
    assert not any(any(marker in name for marker in ('ffmpeg','avcodec','avformat','qt6multimedia','qt6pdf','qtmultimedia','qtpdf')) for name in binaries)
    assert all('imageio_ffmpeg' not in str(path) and 'playwright' not in str(path) for _,path in files)
