#include "ui_language.h"
#include "preview_pane.h"
#include "image_preload.h"
#include "file_operations.h"
#include "ui_theme.h"
#include "media_metadata.h"
#include "video_player.h"
#include <QtWidgets/QtWidgets>
#include <QtCore/QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGui/QDesktopServices>

namespace Foldera {
namespace {
QThreadPool& imagePool() {static QThreadPool pool;static const bool configured=[] {pool.setMaxThreadCount(2);return true;}();Q_UNUSED(configured);return pool;}

}
PreviewPane::PreviewPane(Catalog& value,const Rows& items,int current,QWidget* parent):QWidget(parent),catalog(value),rows(items),position(current) {
    setObjectName("previewPane");setMinimumSize(0,0);auto* layout=new QVBoxLayout(this);layout->setContentsMargins(4,4,4,4);layout->setSpacing(4);
    stack=new QStackedWidget;layout->addWidget(stack,1);canvas=static_cast<QGraphicsView*>(foldera_canvas_create(this,Theme::color("canvas").toUtf8().constData()));canvas->setProperty("uiCanvas",true);stack->addWidget(canvas);canvas->viewport()->installEventFilter(this);
    canvas->viewport()->setMouseTracking(true);
    auto makeSide=[this](const QString& icon,const QString& name,const QString& label,int step,QPropertyAnimation*& animation) {
        auto* button=new QToolButton(canvas->viewport());button->setObjectName(name);button->setAccessibleName(label);
        Theme::setIcon(button,icon,"overlay_text",32);button->setIconSize(QSize(32,32));button->setFixedSize(48,64);button->setCursor(Qt::PointingHandCursor);button->setFocusPolicy(Qt::NoFocus);
        Theme::style(button,Theme::Role::PreviewArrow);
        auto* opacity=new QGraphicsOpacityEffect(button);opacity->setOpacity(0);button->setGraphicsEffect(opacity);button->setAttribute(Qt::WA_TransparentForMouseEvents,true);
        animation=new QPropertyAnimation(opacity,"opacity",button);animation->setDuration(150);animation->setEasingCurve(QEasingCurve::InOutCubic);
        button->setMouseTracking(true);button->installEventFilter(this);connect(button,&QToolButton::clicked,this,[this,step]{navigate(step);});return button;
    };
    sidePrevious=makeSide("back","previewSidePrevious",Foldera::I18n::text("ui.bcf200709dbc"),-1,previousFade);
    sideNext=makeSide("chevron","previewSideNext",Foldera::I18n::text("ui.dcd4eb027369"),1,nextFade);
    unsupported=new QWidget;auto* ul=new QVBoxLayout(unsupported);ul->addStretch();auto* symbol=new QLabel;symbol->setPixmap(Theme::icon("file",{},64).pixmap(64,64));symbol->setAlignment(Qt::AlignCenter);ul->addWidget(symbol);fallback=new QLabel;fallback->setAlignment(Qt::AlignCenter);fallback->setWordWrap(true);ul->addWidget(fallback);auto* external=Theme::button(Foldera::I18n::text("ui.1298d5ced763"));external->setObjectName("secondary");connect(external,&QPushButton::clicked,this,[this]{openExternal();});externalButton=external;ul->addWidget(external,0,Qt::AlignHCenter);recoverButton=Theme::button();recoverButton->setObjectName("previewRecoveryAction");connect(recoverButton,&QPushButton::clicked,this,[this]{if(QFileInfo(row.value("root_path").toString()).isDir())QDesktopServices::openUrl(QUrl::fromLocalFile(row.value("root_path").toString()));else emit relinkRequested();});ul->addWidget(recoverButton,0,Qt::AlignHCenter);ul->addStretch();stack->addWidget(unsupported);
    connect(canvas,SIGNAL(loadFailed(QString)),this,SLOT(imageFailed(QString)));
    video=new VideoPlayer(QDir(catalog.dataDirectory).filePath("./settings.ini"),this);stack->addWidget(video);
    connect(video,&VideoPlayer::exitRequested,this,&PreviewPane::exitRequested);
    auto* footer=new QFrame;footer->setObjectName("previewFooter");footer->setFixedHeight(34);auto* foot=new QHBoxLayout(footer);foot->setContentsMargins(8,3,6,3);foot->setSpacing(4);previousButton=Theme::tool("back",Foldera::I18n::text("ui.b88f02974ea0"),this,[this]{navigate(-1);});previousButton->setObjectName("previewPrevious");foot->addWidget(previousButton);positionLabel=new QLabel;positionLabel->setObjectName("previewPosition");foot->addWidget(positionLabel);nextButton=Theme::tool("chevron",Foldera::I18n::text("ui.f8baad25a051"),this,[this]{navigate(1);});nextButton->setObjectName("previewNext");foot->addWidget(nextButton);details=new QLabel;details->setObjectName("muted");details->setMinimumWidth(0);details->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);foot->addWidget(details,1);imageTools=new QWidget;auto* tools=new QHBoxLayout(imageTools);tools->setContentsMargins(0,0,0,0);tools->setSpacing(2);
    auto button=[&](const QString& label,const std::function<void()>& action){auto* b=Theme::button(label);b->setFixedHeight(26);b->setMinimumWidth(28);connect(b,&QPushButton::clicked,this,[action]{action();});tools->addWidget(b);};
    button(QString::fromUtf8("−"),[this]{command(2,1/1.2);});zoomLabel=new QLabel("100%");zoomLabel->setFixedWidth(44);zoomLabel->setAlignment(Qt::AlignCenter);tools->addWidget(zoomLabel);button("+",[this]{command(2,1.2);});button(QStringLiteral("100%"),[this]{command(1);});button(Foldera::I18n::text("ui.53c9aca4b68c"),[this]{command(0);});tools->addWidget(new QLabel(Foldera::I18n::text("ui.051836569928")));rotate=Theme::tool("rotate",Foldera::I18n::text("ui.e5106262bb85"),this,[this]{emit transformRequested(currentId(),0);});
    flipVertical=Theme::tool("flip_vertical",Foldera::I18n::text("ui.4248b894b2b3"),this,[this]{emit transformRequested(currentId(),1);});
    flipHorizontal=Theme::tool("flip_horizontal",Foldera::I18n::text("ui.0e02a4846155"),this,[this]{emit transformRequested(currentId(),2);});
    rotate->setObjectName("previewRotate");flipVertical->setObjectName("previewFlipVertical");flipHorizontal->setObjectName("previewFlipHorizontal");for(auto* tool:{rotate,flipVertical,flipHorizontal}) tools->addWidget(tool);connect(canvas,SIGNAL(zoomChanged(QString)),zoomLabel,SLOT(setText(QString)));foot->addWidget(imageTools);foot->addSpacing(6);
    layout->addWidget(footer);for(auto* b:footer->findChildren<QToolButton*>()) {b->setFixedSize(28,26);b->setIconSize(QSize(16,16));}if(!rows.isEmpty()) showCurrent();
}
PreviewPane::~PreviewPane() {release();}
void PreviewPane::command(int action,double factor) {foldera_canvas_command(canvas,action,factor,0);}
void PreviewPane::release() {++generation;if(decodeCancelled) decodeCancelled->store(true);foldera_canvas_clear(canvas);video->release();}
void PreviewPane::showCurrent() {
    release();row=catalog.asset(rows[position].value("id").toInteger());if(row.isEmpty()) row=rows[position];rows[position]=row;const auto path=catalog.pathFor(row);setTransformBusy(transformBusy);
    positionLabel->setText(QStringLiteral("%1 / %2").arg(position+1).arg(rows.size()));previousButton->setEnabled(position>0);nextButton->setEnabled(position+1<rows.size());const bool exists=QFileInfo(path).isFile();externalButton->setVisible(exists);recoverButton->setVisible(!exists);recoverButton->setText(QFileInfo(row.value("root_path").toString()).isDir()?Foldera::I18n::text("ui.57e43dca0ebb"):Foldera::I18n::text("ui.92ba986d3125"));
    details->setText(row.value("ext").toString().toUpper()+"   ·   "+Theme::humanSize(row.value("size").toInteger())+(row.value("width").toInt()?QString("   ·   %1 × %2").arg(row.value("width").toInt()).arg(row.value("height").toInt()):""));imageTools->hide();stack->setCurrentWidget(unsupported);const auto kind=row.value("kind").toString();fallback->setText(Foldera::I18n::text("ui.a11b0dd25539"));
    if(!QFileInfo(path).isFile()) fallback->setText((QFileInfo(row.value("root_path").toString()).isDir()?Foldera::I18n::text("ui.1fd384f747e2"):Foldera::I18n::text("ui.f62c89041d1e")));
    else if(kind=="image"||kind=="vector"||kind=="design") decodeImage(path,row.value("thumb").toString().isEmpty()?QString():QDir(catalog.dataDirectory).filePath("thumbs/"+row.value("thumb").toString()),QSize(row.value("width").toInt(),row.value("height").toInt()));
    else if(kind=="video"||kind=="audio") {stack->setCurrentWidget(video);video->open(path,row.value("name").toString(),kind=="audio");}
    positionSideNavigation();updateSideNavigation(hoveredSide);
    emit currentChanged(currentId());
}
void PreviewPane::decodeImage(const QString& path,const QString& thumbnail,QSize size) {

    const auto preload=preloadedImage(path);
    if(preload.has_value()) {
        foldera_canvas_prepare(canvas,path.toUtf8().constData(),preload->isFinished()?"":thumbnail.toUtf8().constData(),size.width(),size.height(),0);
        stack->setCurrentWidget(canvas);imageTools->show();
        if(preload->isFinished()) {auto image=preload->result();foldera_canvas_decoded(canvas,&image,"");return;}
        const auto current=generation;
        auto* watcher=new QFutureWatcher<QImage>(this);
        connect(watcher,&QFutureWatcher<QImage>::finished,this,[this,watcher,current,path,thumbnail,size] {
            auto image=watcher->result();watcher->deleteLater();
            if(current!=generation) return;
            if(image.isNull()) decodeImage(path,thumbnail,size);
            else foldera_canvas_decoded(canvas,&image,"");
        });
        watcher->setFuture(*preload);return;
    }
    foldera_canvas_prepare(canvas,path.toUtf8().constData(),thumbnail.toUtf8().constData(),size.width(),size.height(),0);stack->setCurrentWidget(canvas);imageTools->show();const auto current=generation;
    auto* watcher=new QFutureWatcher<QImage>(this);connect(watcher,&QFutureWatcher<QImage>::finished,this,[this,watcher,current]{const auto image=watcher->result();watcher->deleteLater();if(current!=generation) return;auto copy=image;foldera_canvas_decoded(canvas,&copy,"");});
    decodeCancelled=std::make_shared<std::atomic_bool>(false);const auto cancelled=decodeCancelled;
    watcher->setFuture(QtConcurrent::run(&imagePool(),[path,cancelled]{if(cancelled->load()) return QImage();auto* image=static_cast<QImage*>(foldera_read_image(path.toUtf8().constData(),14000,14000,1));auto copy=image?*image:QImage();if(image) foldera_image_destroy(image);if(copy.isNull()&&!cancelled->load()) {copy=readCompositePsd(path);if(copy.width()>10000||copy.height()>10000) copy=copy.scaled(10000,10000,Qt::KeepAspectRatio,Qt::SmoothTransformation);}return copy;}));
}
void PreviewPane::imageFailed(const QString& message) {fallback->setText(Foldera::I18n::text("ui.d2861c933892"));fallback->setAccessibleDescription(message);stack->setCurrentWidget(unsupported);imageTools->hide();}
void PreviewPane::navigate(int step) {const auto next=position+step;if(next>=0&&next<rows.size()) {position=next;showCurrent();}}
void PreviewPane::refreshMetadata() {auto latest=catalog.asset(currentId());if(!latest.isEmpty()) row=latest;}
void PreviewPane::setTransformBusy(bool busy) {transformBusy=busy;for(auto* button:{rotate,flipVertical,flipHorizontal}) button->setEnabled(!busy&&FileOperations::canTransformImage(row));}
void PreviewPane::openExternal() {const auto path=catalog.pathFor(row);if(QFileInfo::exists(path)) QDesktopServices::openUrl(QUrl::fromLocalFile(path));}
void PreviewPane::reveal() {const auto path=catalog.pathFor(row);if(!path.isEmpty()) QProcess::startDetached("explorer.exe",{"/select,",QDir::toNativeSeparators(path)});}
void PreviewPane::positionSideNavigation() {
    if(!sidePrevious||!sideNext) return;
    const auto area=canvas->viewport()->rect();const int inset=qMin(24,qMax(8,area.width()/40));
    sidePrevious->move(inset,(area.height()-sidePrevious->height())/2);
    sideNext->move(area.width()-inset-sideNext->width(),(area.height()-sideNext->height())/2);
    sidePrevious->raise();sideNext->raise();
}
void PreviewPane::updateSideNavigation(int side) {
    hoveredSide=side;
    const bool image=stack->currentWidget()==canvas;
    auto fade=[](QToolButton* button,QPropertyAnimation* animation,bool visible) {
        const double target=visible?1.:0.;button->setAttribute(Qt::WA_TransparentForMouseEvents,!visible);
        if(animation->state()==QAbstractAnimation::Running&&animation->endValue().toDouble()==target) return;
        auto* effect=static_cast<QGraphicsOpacityEffect*>(button->graphicsEffect());
        animation->stop();if(qFuzzyCompare(effect->opacity()+1,target+1)) return;
        animation->setStartValue(effect->opacity());animation->setEndValue(target);animation->start();
    };
    fade(sidePrevious,previousFade,image&&side<0&&position>0);
    fade(sideNext,nextFade,image&&side>0&&position+1<rows.size());
}
bool PreviewPane::eventFilter(QObject* watched,QEvent* event) {
    const bool viewport=watched==canvas->viewport();
    if(viewport&&event->type()==QEvent::Resize) positionSideNavigation();
    if(viewport||watched==sidePrevious||watched==sideNext) {
        if(event->type()==QEvent::MouseMove) {
            const auto point=static_cast<QWidget*>(watched)->mapTo(canvas->viewport(),static_cast<QMouseEvent*>(event)->position().toPoint());
            const int zone=qMin(96,canvas->viewport()->width()/4);
            updateSideNavigation(point.x()<zone?-1:point.x()>=canvas->viewport()->width()-zone?1:0);
        } else if(event->type()==QEvent::Enter&&!viewport) updateSideNavigation(watched==sidePrevious?-1:1);
        else if(event->type()==QEvent::Leave) {
            const auto point=canvas->viewport()->mapFromGlobal(QCursor::pos());
            if(!canvas->viewport()->rect().contains(point)) updateSideNavigation(0);
        }
    }
    // Keep right-click gestures out of QGraphicsView mouse/drag state.
    if(viewport&&(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick||event->type()==QEvent::MouseButtonRelease)&&static_cast<QMouseEvent*>(event)->button()==Qt::RightButton) {event->accept();return true;}
    // Finish dispatching the native context event before changing the viewport.
    if(event->type()==QEvent::ContextMenu&&watched==canvas->viewport()) {
        event->accept();QTimer::singleShot(0,this,[this]{emit exitRequested();});return true;
    }
    return QWidget::eventFilter(watched,event);
}
void PreviewPane::keyPressEvent(QKeyEvent* event) {
    const auto key=event->key();auto* focus=QApplication::focusWidget();const bool editable=qobject_cast<QLineEdit*>(focus)||qobject_cast<QAbstractSpinBox*>(focus)||(qobject_cast<QPlainTextEdit*>(focus)&&!static_cast<QPlainTextEdit*>(focus)->isReadOnly());
    if(editable&&key!=Qt::Key_Escape) {QWidget::keyPressEvent(event);return;}
    if(stack->currentWidget()==video&&video->handleKey(event))return;
    if(key==Qt::Key_Escape) emit exitRequested();else if(key==Qt::Key_Space) {emit exitRequested();}else if(key==Qt::Key_Right)navigate(1);else if(key==Qt::Key_Left)navigate(-1);else if(key==Qt::Key_Plus||key==Qt::Key_Equal)command(2,1.2);else if(key==Qt::Key_Minus)command(2,1/1.2);else {QWidget::keyPressEvent(event);return;}event->accept();
}
void PreviewPane::closeEvent(QCloseEvent* event) {release();emit exitRequested();event->accept();}
}
