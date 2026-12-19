"""Application paths. User originals are never stored here."""
import os
from pathlib import Path

APP_NAME = "Ripo"
IMAGE_EXTS = {"jpg", "jpeg", "png", "webp", "gif", "bmp", "tif", "tiff", "ico", "avif", "heic", "heif", "tga", "dds"}
VECTOR_EXTS = {"svg", "svgz"}
DESIGN_EXTS = {"psd", "psb"}
KIND_NAMES = {"image": "图片", "vector": "矢量", "design": "设计源文件"}
IGNORE_DIRS = {".git", ".svn", ".venv", "venv", "node_modules", "__pycache__", "$RECYCLE.BIN", "System Volume Information", ".foldera"}
IGNORE_FILES = {"desktop.ini", "Thumbs.db", ".DS_Store"}

def kind_for(extension):
    ext = extension.lower().lstrip(".")
    for name, extensions in [("image", IMAGE_EXTS), ("vector", VECTOR_EXTS), ("design", DESIGN_EXTS)]:
        if ext in extensions:
            return name
    return ""

def data_directory(override=None):
    base = Path(override or os.environ.get("FOLDERA_DATA_DIR") or Path(os.environ.get("APPDATA", str(Path.home()))) / "Foldera")
    base.mkdir(parents=True, exist_ok=True)
    (base / "thumbs").mkdir(exist_ok=True)
    return base

def human_size(size):
    size = float(size or 0)
    for suffix in ["B", "KB", "MB", "GB", "TB"]:
        if size < 1024 or suffix == "TB":
            return f"{size:.0f} {suffix}" if suffix == "B" else f"{size:.1f} {suffix}"
        size /= 1024

def canonical(value):
    return os.path.normcase(os.path.realpath(os.path.abspath(value)))
