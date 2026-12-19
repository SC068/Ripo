import os,sys
os.environ['QT_QPA_PLATFORM']='offscreen'
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import pytest
from PySide6.QtWidgets import QApplication
from PySide6.QtGui import QFontDatabase

@pytest.fixture(scope='session',autouse=True)
def app():
    application=QApplication.instance() or QApplication([])
    application.setStyle('Fusion')
    for name in ['msyh.ttc','msyhbd.ttc','segoeui.ttf','segoeuib.ttf']:
        QFontDatabase.addApplicationFont('C:/Windows/Fonts/'+name)
    yield application
