"""Exercise the actual Qt layout, hit testing and resize behavior."""
from collections import defaultdict

import pytest
from PySide6.QtCore import Qt, QPoint
from PySide6.QtGui import QPixmap
from PySide6.QtTest import QTest,QSignalSpy

from foldera.models import AssetModel,AssetView,AssetDelegate


class EmptyCache:
    def get(self,name):return QPixmap()


@pytest.fixture
def gallery(app):
    view=AssetView();model=AssetModel(None);delegate=AssetDelegate(EmptyCache(),view)
    view.setModel(model);view.setItemDelegate(delegate)
    dimensions=[(1920,1080),(1600,1200),(1000,1600),(1200,1200),(2400,1000),(900,1500)]*4
    model.beginResetModel()
    model.rows=[dict(id=i,name=f'image-{i}.png',width=w,height=h,kind='image',thumb='',
                     ext='png',favorite=0,rating=0,missing=0,size=0,tags=[])
                for i,(w,h) in enumerate(dimensions)]
    model.endResetModel()
    view.resize(900,600);view.show();app.processEvents()
    yield view,model,delegate
    view.close();app.processEvents()


@pytest.mark.parametrize('width,zoom',[(520,120),(780,180),(1100,240)])
def test_gallery_preserves_ratios_and_justifies_rows(gallery,app,width,zoom):
    view,model,delegate=gallery
    view.resize(width,600);delegate.card_width=zoom;view.doItemsLayout();app.processEvents()
    lines=defaultdict(list)
    for i,row in enumerate(model.rows):
        rect=view.visualRect(model.index(i));image=delegate.image_rect(rect)
        lines[rect.y()].append(rect)
        assert abs(image.width()-image.height()*row['width']/row['height'])<=3
        assert rect.left()>=0 and rect.right()<view.viewport().width()
    assert len({rect.width() for rect in lines[min(lines)]})>1
    right_edges=[]
    for top,rects in sorted(lines.items()):
        assert len({rect.height() for rect in rects})==1
        assert rects[0].x()==0
        for left,right in zip(rects,rects[1:]):assert left.right()+1==right.left()
        right_edges.append(rects[-1].right())
    assert max(right_edges[:-1])-min(right_edges[:-1])<=1


def test_justified_hit_testing_multiselect_and_favorite(gallery,app):
    view,model,delegate=gallery
    first,second=model.index(0),model.index(1)
    for index in [first,second]:assert view.indexAt(view.visualRect(index).center())==index
    QTest.mouseClick(view.viewport(),Qt.MouseButton.LeftButton,Qt.KeyboardModifier.NoModifier,view.visualRect(first).center())
    QTest.mouseClick(view.viewport(),Qt.MouseButton.LeftButton,Qt.KeyboardModifier.ControlModifier,view.visualRect(second).center())
    assert {index.row() for index in view.selectedIndexes()}=={0,1}
    spy=QSignalSpy(delegate.favoriteClicked)
    image=delegate.image_rect(view.visualRect(first))
    QTest.mouseClick(view.viewport(),Qt.MouseButton.LeftButton,Qt.KeyboardModifier.NoModifier,QPoint(image.right()-18,image.top()+18))
    assert spy.count()==1 and spy.at(0)[0]==0
    preview=QSignalSpy(view.previewRequested)
    view.setFocus();QTest.keyClick(view,Qt.Key.Key_Space)
    assert preview.count()==1


def test_overflow_keeps_layout_width_stable(gallery,app):
    view,model,delegate=gallery
    rows=model.rows
    view.resize(520,350)
    widths=[];overflow=[]
    for count in (1,len(rows),0,len(rows)):
        model.beginResetModel();model.rows=rows[:count];model.endResetModel()
        for _ in range(6):app.processEvents()
        widths.append(view.viewport().width())
        overflow.append(view.verticalScrollBar().maximum()>0)
    assert overflow==[False,True,False,True]
    assert len(set(widths))==1


@pytest.mark.parametrize('width',[400,520,780])
def test_layout_settles_near_scrollbar_threshold(gallery,app,width):
    view,model,delegate=gallery
    view.resize(width,600);view.doItemsLayout();app.processEvents()
    view.verticalScrollBar().setValue(0)
    content_height=view.visualRect(model.index(len(model.rows)-1)).bottom()+1
    margins=view.height()-view.viewport().height()
    for delta in (-2,0,2):
        view.resize(width,content_height+margins+delta)
        for _ in range(6):app.processEvents()
        snapshots=[]
        for _ in range(12):
            app.processEvents()
            snapshots.append((view.viewport().width(),view.verticalScrollBar().maximum(),
                              tuple((view.visualRect(model.index(i)).x(),view.visualRect(model.index(i)).y(),
                                     view.visualRect(model.index(i)).width(),view.visualRect(model.index(i)).height())
                                    for i in range(len(model.rows)))))
        assert len(set(snapshots))==1
