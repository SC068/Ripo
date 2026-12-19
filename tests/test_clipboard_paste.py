from io import BytesIO
import threading
import time

import pytest
from PIL import Image
from PySide6.QtCore import QMimeData,QUrl,Qt
from PySide6.QtGui import QImage,QColor
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication

from foldera import clipboard_import as paste
from foldera.operations import TaskCancelled
from test_ux import ux,wait_idle


@pytest.fixture(autouse=True)
def clear_clipboard(app):
    yield
    QApplication.clipboard().clear()


@pytest.fixture
def web_images(monkeypatch):
    stream=BytesIO();Image.new('RGBA',(80,120),(20,90,160,100)).save(stream,'PNG')
    content=stream.getvalue();requests=[]
    class Response(BytesIO):
        headers={}
    def open_image(request,timeout):
        requests.append((request.full_url,threading.get_ident()))
        if 'bad' in request.full_url:return Response(b'<html>login required</html>')
        return Response(content)
    monkeypatch.setattr(paste,'urlopen',open_image)
    return requests,content


def test_ctrl_v_saves_clipboard_pixels_directly_to_current_folder(ux,app,monkeypatch):
    window,base,temporary=ux;root=window.active_library_id
    monkeypatch.setattr(window,'pick_file',lambda *a,**k:pytest.fail('Paste must not open a save picker'))
    window.filters['folder']='Editorial';window.refresh()
    image=QImage(47,29,QImage.Format.Format_ARGB32);image.fill(QColor(10,20,30,90))
    QApplication.clipboard().setImage(image)
    window.view.setFocus();QTest.keyClick(window.view,Qt.Key.Key_V,Qt.KeyboardModifier.ControlModifier)
    wait_idle(window)
    files=list((base/'Editorial').glob('剪贴板_*.png'))
    assert len(files)==1
    with Image.open(files[0]) as saved:
        assert saved.size==(47,29) and saved.getpixel((0,0))[3]==90
    assert window.active_library_id==root and window.filters['folder']=='Editorial'
    row=next(row for row in window.catalog.assets({'root_id':root}) if row['name']==files[0].name)
    assert row['width']==47 and row['height']==29
    window.undo_stack.undo();wait_idle(window);assert not files[0].exists()
    window.undo_stack.redo();wait_idle(window);assert files[0].exists()


def test_ctrl_v_downloads_multiple_text_links_and_keeps_sources(ux,app,web_images):
    window,base,temporary=ux;root=window.active_library_id
    clipboard=QMimeData();clipboard.setText('https://example.test/one.png\nhttps://example.test/two\nhttps://example.test/one.png')
    QApplication.clipboard().setMimeData(clipboard)
    window.view.setFocus();QTest.keyClick(window.view,Qt.Key.Key_V,Qt.KeyboardModifier.ControlModifier)
    wait_idle(window)
    assert (base/'one.png').exists() and (base/'two.png').exists()
    rows=[row for row in window.catalog.assets({'root_id':root}) if row['source']]
    assert {row['source'] for row in rows}=={'https://example.test/one.png','https://example.test/two'}
    assert len(rows)==2 and window.active_library_id==root
    assert all(thread!=threading.get_ident() for url,thread in web_images[0])


def test_uri_list_download_keeps_original_and_reports_partial_failure(ux,web_images,monkeypatch):
    window,base,temporary=ux
    original=base/'one.png';original.write_bytes(b'preserve existing original')
    mime=QMimeData();mime.setUrls([QUrl('https://example.test/one.png'),QUrl('https://example.test/bad.png')])
    QApplication.clipboard().setMimeData(mime);window.view.setFocus()
    messages=[];notify=window.notify
    monkeypatch.setattr(window,'notify',lambda text,**kwargs:(messages.append(text),notify(text,**kwargs)))
    window.paste();wait_idle(window)
    assert original.read_bytes()==b'preserve existing original'
    assert (base/'one (2).png').exists() and not (base/'bad.png').exists()
    assert any('1 张未能保存' in text for text in messages)


def test_pasting_links_in_text_field_only_pastes_text(ux,web_images):
    window,base,temporary=ux
    text='https://example.test/one.png\nhttps://example.test/two.png'
    QApplication.clipboard().setText(text)
    window.view.setCurrentIndex(window.model.index(0));QApplication.processEvents()
    window.inspector.note.setFocus();window.paste()
    assert window.inspector.note.toPlainText()==text
    assert not web_images[0] and not window.io_worker


def test_clipboard_collects_multiple_html_images_and_text_formats():
    mime=QMimeData()
    mime.setHtml('<p><img src="https://example.test/a.png?x=1&amp;y=2"><img src="https://example.test/b.png"></p>')
    mime.setText("'https://example.test/c.png',https://example.test/d.png，https://example.test/b.png")
    assert paste.clipboard_links(mime)==['https://example.test/a.png?x=1&y=2','https://example.test/b.png',
                                         'https://example.test/c.png','https://example.test/d.png']


def test_non_ascii_url_download_is_encoded_without_changing_recorded_source(ux,web_images):
    window,base,temporary=ux
    url='https://example.test/图片.png?名称=参考'
    QApplication.clipboard().setText(url);window.view.setFocus();window.paste();wait_idle(window)
    assert (base/'图片.png').exists()
    assert all(ord(c)<128 for c in web_images[0][0][0])
    assert any(row['source']==url for row in window.catalog.assets({'root_id':window.active_library_id}))


def test_cancelled_batch_removes_only_images_it_created(ux,web_images,monkeypatch):
    window,base,temporary=ux;catalog=window.catalog;root=window.active_library_id
    cancelled=[False];index=paste.index_image
    def indexed(*args):index(*args);cancelled[0]=True
    monkeypatch.setattr(paste,'index_image',indexed)
    monkeypatch.setattr(catalog,'cancel_requested',lambda:cancelled[0],raising=False)
    with pytest.raises(TaskCancelled):
        paste.import_clipboard_images(catalog,[{'url':'https://example.test/one.png'},
            {'url':'https://example.test/two.png'}],base,root)
    assert not (base/'one.png').exists() and not (base/'two.png').exists()
    assert len(list(base.glob('asset*.png')))==4
    assert not any(row['source'] for row in catalog.assets({'root_id':root}))


def test_local_image_file_clipboard_keeps_original_and_does_not_duplicate_pixels(ux):
    window,base,temporary=ux
    source=temporary/'local.png';Image.new('RGB',(25,40),'red').save(source)
    mime=QMimeData();mime.setUrls([QUrl.fromLocalFile(str(source))]);mime.setImageData(QImage(str(source)))
    QApplication.clipboard().setMimeData(mime);window.view.setFocus();window.paste();wait_idle(window)
    assert source.exists() and (base/'local.png').exists()
    assert not list(base.glob('剪贴板_*.png'))


def test_library_switch_during_download_keeps_original_destination(ux,web_images,monkeypatch):
    window,base,temporary=ux;first=window.active_library_id
    started=threading.Event();release=threading.Event();download=paste.download_image
    def blocked(url,cancel):
        started.set()
        assert release.wait(5)
        return download(url,cancel)
    monkeypatch.setattr(paste,'download_image',blocked)
    QApplication.clipboard().setText('https://example.test/one.png')
    window.view.setFocus();window.paste()
    deadline=time.monotonic()+3
    while not started.is_set() and time.monotonic()<deadline:QTest.qWait(10)
    assert started.is_set()
    other=temporary/'Other library';other.mkdir()
    try:
        second,_=window.catalog.open_library(other);window.activate_library(second,scan=False)
    finally:release.set()
    wait_idle(window)
    assert window.active_library_id==second
    assert (base/'one.png').exists() and not (other/'one.png').exists()
    assert any(row['source']=='https://example.test/one.png' for row in window.catalog.assets({'root_id':first}))
