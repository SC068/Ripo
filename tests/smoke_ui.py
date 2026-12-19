import os,sys,tempfile,time
os.environ['QT_QPA_PLATFORM']='offscreen'
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from PySide6.QtWidgets import QApplication
from PySide6.QtCore import QTimer
from foldera.config import data_directory
from foldera.demo import create_demo
from foldera.scanner import Indexer
from foldera.window import MainWindow
app=QApplication([])
app.setStyle('Fusion')
from PySide6.QtGui import QFontDatabase
for f in ['msyh.ttc','msyhbd.ttc','segoeui.ttf','segoeuib.ttf','georgia.ttf']:
    QFontDatabase.addApplicationFont('C:/Windows/Fonts/'+f)
data=data_directory(sys.argv[1])
w=MainWindow(data)
w.poll_timer.stop()
w.settings.setValue('auto_scan',False)
folder=create_demo(data/'demo')
if not w.catalog.roots():w.catalog.add_root(folder)
indexer=Indexer(data)
indexer.run()
print('COUNT',len(w.catalog.assets()),flush=True)
for i,row in enumerate(w.catalog.assets()):
    w.catalog.set_tags([row['id']],[['排版探索','视觉设计','灵感收集'][i%3],row['kind']])
    if i%4==0:w.catalog.update([row['id']],favorite=1,rating=4)
w.activate_library(w.catalog.roots()[0]['id'],scan=False)
w.filters={'root_id':w.active_library_id,'view':'all','sort':'name','ascending':True}
w.sync_controls()
w.refresh()
w.resize(1510,960)
w.show()
app.processEvents()
w.view.setCurrentIndex(w.model.index(2))
app.processEvents()
app.processEvents()
w.grab().save(sys.argv[2])
print('WINDOW_OK',flush=True)
w.open_preview()
app.processEvents()
if w.preview_dialog:
    w.grab().save(sys.argv[2].replace('.png','_preview.png'))
    w.preview_dialog.close()
    app.processEvents()
print('PREVIEW_OK',flush=True)
w.close()
print('DONE',flush=True)
