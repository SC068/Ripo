import pytest
from PIL import Image
from PySide6.QtCore import Qt
from PySide6.QtGui import QImage

from foldera.preview import ImageCanvas


@pytest.mark.parametrize('dimensions',[(3000,2000),(2000,3000),(400,300)])
@pytest.mark.parametrize('zoom_before_decode',[False,True])
def test_thumbnail_to_original_keeps_display_size(tmp_path,app,monkeypatch,dimensions,zoom_before_decode):
    from foldera import preview
    jobs=[]
    monkeypatch.setattr(preview._IMAGE_POOL,'start',jobs.append)
    source=tmp_path/'original.png'
    thumb=tmp_path/'thumb.webp'
    image=Image.new('RGB',dimensions,'red')
    image.save(source)
    image.thumbnail((720,720))
    image.save(thumb)
    canvas=ImageCanvas()
    canvas.resize(1400,1000)
    canvas.show()
    app.processEvents()
    try:
        canvas.load(source,thumb)
        app.processEvents()
        if zoom_before_decode:canvas.zoom(1.3)
        before=canvas.mapFromScene(canvas.item.sceneBoundingRect()).boundingRect()
        decoded=QImage(*dimensions,QImage.Format.Format_RGB32)
        decoded.fill(Qt.GlobalColor.red)
        canvas.decoded(jobs[-1].token,decoded,'')
        after=canvas.mapFromScene(canvas.item.sceneBoundingRect()).boundingRect()
        assert abs(before.width()-after.width())<=1
        assert abs(before.height()-after.height())<=1
        assert (before.center()-after.center()).manhattanLength()<=2
        assert canvas.fitted is not zoom_before_decode
    finally:
        canvas.clear()
        canvas.close()
