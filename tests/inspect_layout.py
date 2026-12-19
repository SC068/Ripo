import os,sys
os.environ['QT_QPA_PLATFORM']='offscreen'
from PySide6.QtWidgets import QApplication,QWidget
from PySide6.QtGui import QFontDatabase
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from foldera.window import MainWindow
app=QApplication([])
for f in ['msyh.ttc','msyhbd.ttc','segoeui.ttf','segoeuib.ttf']:QFontDatabase.addApplicationFont('C:/Windows/Fonts/'+f)
w=MainWindow(Path(sys.argv[1]));w.settings.setValue('auto_scan',False);w.poll_timer.stop();w.show();app.processEvents()
w.view.setCurrentIndex(w.model.index(2));app.processEvents()
i=w.inspector
print('INSPECTOR',i.geometry(),i.sizeHint(),i.minimumSizeHint())
for n in range(i.form.count()):
 item=i.form.itemAt(n)
 obj=item.widget()
 print(n,type(obj).__name__ if obj else 'LAYOUT',obj.text()[:20] if hasattr(obj,'text') else '', item.geometry(),item.sizeHint(),item.minimumSize())
print('parent',i.form.parentWidget().geometry(),i.form.parentWidget().minimumSizeHint())
w.close()
