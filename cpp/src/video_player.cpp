#include "video_player.h"
#include "ui_language.h"
#include "ui_theme.h"
#include <QtWidgets/QtWidgets>
#include <QtGui/QDesktopServices>
#include <QtMultimedia/QMediaPlayer>
#include <QtMultimedia/QAudioOutput>
#include <QtMultimedia/QVideoSink>
#include <QtMultimedia/QVideoFrame>
#include <QtMultimedia/QMediaMetaData>
#include <QtCore/QUrl>
#include <algorithm>

namespace Foldera {
namespace {
constexpr int TimelineSteps=1000000;
QString timecode(qint64 milliseconds) {
    const auto total=qMax<qint64>(0,milliseconds)/1000;
    const auto seconds=QString::number(total%60).rightJustified(2,'0');
    const auto minutes=QString::number((total/60)%60).rightJustified(total>=3600?2:1,'0');
    return (total>=3600?QString::number(total/3600)+':':QString())+minutes+':'+seconds;
}
void hintFor(QWidget* widget,const QString& text) {widget->setAccessibleName(text);widget->setProperty("uiHoverHint",text);}
}

class VideoSurface final:public QWidget {
public:
    QVideoFrame frame;
    bool audioOnly=false,showMusic=false;
    QImage cover;
    QString track,artist,album,format;
    std::function<void()> clicked;
    explicit VideoSurface(QWidget* parent):QWidget(parent) {
        setObjectName("videoSurface");setMinimumSize(0,100);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        setFocusPolicy(Qt::StrongFocus);setCursor(Qt::PointingHandCursor);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);QPainterPath clip;
        const auto radius=Theme::metric("video_radius");clip.addRoundedRect(QRectF(rect()),radius,radius);p.setClipPath(clip);
        p.fillRect(rect(),QColor(Theme::color(audioOnly?"canvas":"video_canvas")));
        if(audioOnly) {
            if(!showMusic)return;
            const int padding=Theme::metric("audio_padding"),gap=Theme::metric("audio_content_gap");
            const bool compact=height()<Theme::metric("audio_compact_threshold");
            const int titleHeight=QFontMetrics(Theme::font(compact?Theme::Font::Section:Theme::Font::Title)).height()+gap/4;
            const int lineHeight=QFontMetrics(Theme::font(Theme::Font::Body)).height()+gap/3;
            const int formatHeight=QFontMetrics(Theme::font(Theme::Font::Caption)).height()+gap/2;
            const int textHeight=titleHeight+lineHeight*(album.isEmpty()?1:2)+formatHeight;
            const int extent=compact?qMax(gap*2,qMin(Theme::metric("audio_compact_cover"),height()-padding*2)):
                qMax(gap*2,std::min({Theme::metric("audio_cover_max"),width()-padding*2,height()-textHeight-gap-padding}));
            const int total=extent+gap+textHeight;
            const QRectF art(compact?padding:(width()-extent)/2.,compact?(height()-extent)/2.:qMax(padding/2,(height()-total)/2),extent,extent);
            const auto artRadius=Theme::metric("audio_cover_radius");
            p.save();QPainterPath artClip;artClip.addRoundedRect(art,artRadius,artRadius);p.setClipPath(artClip);
            p.fillRect(art,QColor(Theme::color("card")));
            if(!cover.isNull()) {
                const auto scaled=cover.scaled(art.size().toSize(),Qt::KeepAspectRatioByExpanding,Qt::SmoothTransformation);
                p.drawImage(art.center()-QPointF(scaled.width()/2.,scaled.height()/2.),scaled);
            } else {
                p.setPen(QPen(QColor(Theme::color("line")),1));p.setBrush(Qt::NoBrush);
                for(const qreal ratio:{.82,.65,.48})p.drawEllipse(art.center(),extent*ratio/2,extent*ratio/2);
                const int symbol=qMax(gap,extent/4);
                const QRect note(qRound(art.center().x()-symbol/2.),qRound(art.center().y()-symbol/2.),symbol,symbol);
                p.fillRect(note.adjusted(-gap/3,-gap/3,gap/3,gap/3),QColor(Theme::color("card")));
                Theme::icon("audio",Theme::color("accent"),symbol).paint(&p,note);
            }
            p.restore();
            const int left=compact?qRound(art.right())+gap:padding;
            const int textWidth=qMax(1,width()-left-padding);
            int top=compact?(height()-textHeight)/2:qRound(art.bottom())+gap;
            auto line=[&](const QString& text,Theme::Font font,const char* ink,int lineHeight) {
                p.setFont(Theme::font(font));p.setPen(QColor(Theme::color(ink)));
                p.drawText(QRect(left,top,textWidth,lineHeight),compact?Qt::AlignLeft|Qt::AlignVCenter:Qt::AlignCenter,
                    p.fontMetrics().elidedText(text,Qt::ElideRight,textWidth));top+=lineHeight;
            };
            line(track,compact?Theme::Font::Section:Theme::Font::Title,"text",titleHeight);
            line(artist,Theme::Font::Body,"muted",lineHeight);
            if(!album.isEmpty())line(album,Theme::Font::Body,"muted",lineHeight);
            line(format,Theme::Font::Caption,"muted",formatHeight);
            return;
        }
        if(frame.isValid()) {QVideoFrame::PaintOptions options;options.aspectRatioMode=Qt::KeepAspectRatio;frame.paint(&p,rect(),options);}
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if(event->button()==Qt::LeftButton&&rect().contains(event->position().toPoint())) {setFocus(Qt::MouseFocusReason);if(clicked)clicked();event->accept();}
        else QWidget::mouseReleaseEvent(event);
    }
};

class VideoTimeline final:public QSlider {
    qint64 duration=0;
    QPoint hoverPoint;
    bool hovering=false;
    qreal buffered=0;
    QRectF rail() const {return QRectF(8,height()-14,qMax(1,width()-16),4);}
    int at(qreal x) const {const auto r=rail();return qRound(qBound(0.,(x-r.left())/r.width(),1.)*TimelineSteps);}
    void moveTo(QMouseEvent* event) {setSliderPosition(at(event->position().x()));}
public:
    explicit VideoTimeline(QWidget* parent):QSlider(Qt::Horizontal,parent) {
        setObjectName("videoTimeline");setRange(0,TimelineSteps);setFixedHeight(Theme::metric("video_timeline_height"));
        setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);setCursor(Qt::PointingHandCursor);
        hintFor(this,I18n::text("video.seek"));
    }
    void setDuration(qint64 value) {duration=value;setSingleStep(qMax(1,int(TimelineSteps*1000LL/qMax<qint64>(1,value))));update();}
    void setBuffered(qreal value) {buffered=value;update();}
    qint64 milliseconds() const {return qRound64(double(sliderPosition())/TimelineSteps*duration);}
    void setMilliseconds(qint64 value) {if(!isSliderDown())setValue(duration>0?qRound(double(value)/duration*TimelineSteps):0);}
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);const auto r=rail();
        const auto foreground=QColor(Theme::color(isEnabled()?"accent":"muted"));
        p.setPen(Qt::NoPen);p.setBrush(QColor(Theme::color("line")));p.drawRoundedRect(r,2,2);
        p.setBrush(QColor(Theme::color("button_line")));p.drawRoundedRect(QRectF(r.topLeft(),QSizeF(r.width()*buffered,r.height())),2,2);
        const qreal x=r.left()+r.width()*sliderPosition()/TimelineSteps;
        p.setBrush(foreground);p.drawRoundedRect(QRectF(r.topLeft(),QSizeF(qMax(0.,x-r.left()),r.height())),2,2);
        const auto radius=hovering||isSliderDown()||hasFocus()?7.:5.;
        p.drawEllipse(QPointF(x,r.center().y()),radius,radius);
        if(hasFocus()) {p.setBrush(Qt::NoBrush);p.setPen(QPen(QColor(Theme::color("focus")),1));p.drawRoundedRect(QRectF(rect()).adjusted(1,1,-1,-1),Theme::metric("radius"),Theme::metric("radius"));}
        if(hovering&&isEnabled()&&duration>0) {
            const auto text=timecode(qRound64(double(at(hoverPoint.x()))/TimelineSteps*duration));
            p.setFont(Theme::font(Theme::Font::Caption));const int w=p.fontMetrics().horizontalAdvance(text)+16;
            const QRectF bubble(qBound(1,hoverPoint.x()-w/2,qMax(1,width()-w-1)),1,w,22);
            p.setPen(QPen(QColor(Theme::color("line")),1));p.setBrush(QColor(Theme::color("panel")));p.drawRoundedRect(bubble,5,5);
            p.setPen(QColor(Theme::color("text")));p.drawText(bubble,Qt::AlignCenter,text);
        }
    }
    void mousePressEvent(QMouseEvent* event) override {
        if(event->button()!=Qt::LeftButton||!isEnabled()) {event->ignore();return;}
        setFocus(Qt::MouseFocusReason);setSliderDown(true);moveTo(event);event->accept();
    }
    void mouseMoveEvent(QMouseEvent* event) override {hoverPoint=event->position().toPoint();hovering=true;if(isSliderDown())moveTo(event);update();event->accept();}
    void mouseReleaseEvent(QMouseEvent* event) override {if(event->button()==Qt::LeftButton&&isSliderDown()) {moveTo(event);setSliderDown(false);event->accept();}else event->ignore();}
    void leaveEvent(QEvent* event) override {hovering=false;update();QSlider::leaveEvent(event);}
};

VideoPlayer::VideoPlayer(const QString& settingsPath,QWidget* parent):QWidget(parent),settings(settingsPath,QSettings::IniFormat) {
    setObjectName("videoPlayer");setMinimumWidth(0);setFocusPolicy(Qt::StrongFocus);
    media=new QMediaPlayer(this);media->setObjectName("videoMediaPlayer");audio=new QAudioOutput(this);audio->setObjectName("videoAudioOutput");
    sink=new QVideoSink(this);media->setAudioOutput(audio);media->setVideoSink(sink);
    auto* layout=new QVBoxLayout(this);layout->setSizeConstraint(QLayout::SetNoConstraint);layout->setContentsMargins(12,8,12,8);layout->setSpacing(10);
    auto* heading=new QHBoxLayout;heading->setSpacing(10);
    glyph=new QLabel;glyph->setPixmap(Theme::icon("video",Theme::color("accent"),20).pixmap(20,20));glyph->setFixedSize(24,24);heading->addWidget(glyph);
    title=new QLabel;title->setObjectName("videoTitle");title->setTextFormat(Qt::PlainText);title->setMinimumWidth(0);title->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);Theme::style(title,Theme::Role::Strong);heading->addWidget(title,1);
    status=new QLabel;status->setObjectName("videoStatus");Theme::style(status,Theme::Role::MediaStatus);heading->addWidget(status);layout->addLayout(heading);
    auto* close=Theme::tool("close",I18n::text("video.close"),this,[this]{emit exitRequested();});close->setObjectName("videoClose");hintFor(close,I18n::text("video.close"));heading->addWidget(close);
    surface=new VideoSurface(this);hintFor(surface,I18n::text("video.surface_hint"));surface->clicked=[this]{togglePlayback();};layout->addWidget(surface,1);
    centerPlay=Theme::tool("play",I18n::text("video.play"),surface,[this]{togglePlayback();});centerPlay->setObjectName("videoCenterPlay");Theme::style(centerPlay,Theme::Role::MediaOverlay);
    centerPlay->setFixedSize(Theme::metric("video_center_play_size"),Theme::metric("video_center_play_size"));centerPlay->setIconSize({32,32});Theme::setIcon(centerPlay,"play","overlay_text",32);
    errorPanel=new QWidget(surface);Theme::style(errorPanel,Theme::Role::Transparent);auto* errorLayout=new QVBoxLayout(errorPanel);errorLayout->setContentsMargins(20,16,20,16);errorLayout->setSpacing(12);
    message=new QLabel;message->setObjectName("videoMessage");message->setTextFormat(Qt::PlainText);message->setWordWrap(true);message->setAlignment(Qt::AlignCenter);Theme::style(message,Theme::Role::MediaMessage);errorLayout->addWidget(message);
    errorActions=new QBoxLayout(QBoxLayout::LeftToRight);retry=Theme::button(I18n::text("video.retry"));retry->setObjectName("videoRetry");external=Theme::button(I18n::text("video.external"));external->setObjectName("videoExternal");errorActions->addWidget(retry,0,Qt::AlignCenter);errorActions->addWidget(external,0,Qt::AlignCenter);errorLayout->addLayout(errorActions);
    connect(retry,&QPushButton::clicked,this,[this]{const auto path=source,name=title->text();open(path,name,audioOnly);});
    connect(external,&QPushButton::clicked,this,[this]{if(!source.isEmpty())QDesktopServices::openUrl(QUrl::fromLocalFile(source));});
    auto* dock=new QFrame;dock->setObjectName("videoControls");Theme::style(dock,Theme::Role::MediaControls);
    auto* dockLayout=new QVBoxLayout(dock);dockLayout->setSizeConstraint(QLayout::SetNoConstraint);dockLayout->setContentsMargins(14,0,14,12);dockLayout->setSpacing(6);timeline=new VideoTimeline(dock);dockLayout->addWidget(timeline);
    auto* controls=new QHBoxLayout;controls->setSpacing(8);
    auto tool=[&](const QString& icon,const char* id,const char* name,const std::function<void()>& action) {
        auto* button=Theme::tool(icon,I18n::text(id),dock,action);button->setObjectName(name);Theme::style(button,Theme::Role::CompactIcon);
        button->setFixedSize(Theme::metric("video_control_size"),Theme::metric("video_control_size"));hintFor(button,I18n::text(id));controls->addWidget(button);return button;
    };
    play=tool("play","video.play","videoPlay",[this]{togglePlayback();});Theme::style(play,Theme::Role::MediaPlay);
    play->setFixedSize(Theme::metric("video_play_size"),Theme::metric("video_play_size"));Theme::setIcon(play,"play","on_accent",21);
    rewind=tool("seek_back","video.backward","videoBackward",[this]{applyPosition(media->position()-5000);});
    forward=tool("seek_forward","video.forward","videoForward",[this]{applyPosition(media->position()+5000);});
    clock=new QLabel;clock->setObjectName("videoClock");Theme::style(clock,Theme::Role::Caption);clock->setMinimumWidth(88);controls->addWidget(clock);controls->addStretch();
    loopButton=tool("repeat","video.loop","videoLoop",[this] {
        media->setLoops(loopButton->isChecked()?QMediaPlayer::Infinite:QMediaPlayer::Once);settings.setValue("video/loop",loopButton->isChecked());
    });loopButton->setCheckable(true);loopButton->setChecked(settings.value("video/loop",false).toBool());media->setLoops(loopButton->isChecked()?QMediaPlayer::Infinite:QMediaPlayer::Once);
    speed=new QComboBox;speed->setObjectName("videoSpeed");hintFor(speed,I18n::text("video.speed"));speed->setFixedWidth(76);speed->setFixedHeight(32);
    for(const double rate:{0.25,0.5,0.75,1.,1.25,1.5,2.})speed->addItem(QString::number(rate,'g',3)+QChar(0x00d7),rate);
    const int rateIndex=speed->findData(settings.value("video/rate",1.).toDouble());speed->setCurrentIndex(rateIndex<0?3:rateIndex);media->setPlaybackRate(speed->currentData().toDouble());controls->addWidget(speed);
    connect(speed,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{const auto rate=speed->currentData().toDouble();media->setPlaybackRate(rate);settings.setValue("video/rate",rate);});
    mute=tool("volume","video.mute","videoMute",[this]{audio->setMuted(!audio->isMuted());settings.setValue("video/muted",audio->isMuted());});
    volume=new QSlider(Qt::Horizontal);volume->setObjectName("videoVolume");hintFor(volume,I18n::text("video.volume"));volume->setRange(0,100);volume->setFixedSize(76,28);volume->setValue(qBound(0,settings.value("video/volume",75).toInt(),100));audio->setVolume(volume->value()/100.f);audio->setMuted(settings.value("video/muted",false).toBool());controls->addWidget(volume);
    volumeText=new QLabel;volumeText->setObjectName("videoVolumeText");Theme::style(volumeText,Theme::Role::CaptionMuted);volumeText->setFixedWidth(34);controls->addWidget(volumeText);
    connect(volume,&QSlider::valueChanged,this,[this](int value){audio->setVolume(value/100.f);if(value>0&&!priming)audio->setMuted(false);settings.setValue("video/volume",value);if(!priming)settings.setValue("video/muted",audio->isMuted());});
    connect(audio,&QAudioOutput::volumeChanged,this,[this]{updateAudio();});connect(audio,&QAudioOutput::mutedChanged,this,[this]{updateAudio();});
    dockLayout->addLayout(controls);layout->addWidget(dock);
    subtitleChoice=new QComboBox;subtitleChoice->setObjectName("videoSubtitles");subtitleChoice->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);hintFor(subtitleChoice,I18n::text("video.subtitles"));subtitleChoice->hide();dockLayout->addWidget(subtitleChoice);
    connect(subtitleChoice,qOverload<int>(&QComboBox::activated),this,[this](int index){media->setActiveSubtitleTrack(subtitleChoice->itemData(index).toInt());});
    connect(media,&QMediaPlayer::tracksChanged,this,[this]{QSignalBlocker block(subtitleChoice);subtitleChoice->clear();subtitleChoice->addItem(I18n::text("video.subtitles_off"),-1);const auto tracks=media->subtitleTracks();for(int i=0;i<tracks.size();++i){auto label=tracks[i].stringValue(QMediaMetaData::Title);if(label.isEmpty())label=tracks[i].stringValue(QMediaMetaData::Language);if(label.isEmpty())label=I18n::text("video.subtitle_track").arg(i+1);subtitleChoice->addItem(label,i);}subtitleChoice->setVisible(!audioOnly&&!tracks.isEmpty());if(!tracks.isEmpty()){media->setActiveSubtitleTrack(0);subtitleChoice->setCurrentIndex(1);}});
    hint=new QLabel(I18n::text("video.keys"));hint->setObjectName("videoKeyboardHint");Theme::style(hint,Theme::Role::CaptionMuted);hint->setWordWrap(true);hint->setAlignment(Qt::AlignCenter);layout->addWidget(hint);
    connect(timeline,&QSlider::sliderPressed,this,[this]{seeking=true;resumeAfterSeek=desiredPlaying;media->pause();});
    connect(timeline,&QSlider::sliderMoved,this,[this]{updateTime(timeline->milliseconds());});
    connect(timeline,&QSlider::sliderReleased,this,[this]{seeking=false;applyPosition(timeline->milliseconds());if(resumeAfterSeek&&ready)media->play();updateState();});
    connect(timeline,&QSlider::valueChanged,this,[this]{if(timeline->hasFocus()&&!seeking&&ready)applyPosition(timeline->milliseconds());});
    connect(media,&QMediaPlayer::positionChanged,this,[this](qint64 position){if(!seeking) {QSignalBlocker block(timeline);timeline->setMilliseconds(position);updateTime(position);}});
    connect(media,&QMediaPlayer::durationChanged,this,[this](qint64 duration){timeline->setDuration(duration);updateTime(media->position());updateState();});
    connect(media,&QMediaPlayer::bufferProgressChanged,timeline,[this](float progress){timeline->setBuffered(progress);});
    connect(media,&QMediaPlayer::seekableChanged,this,[this]{updateState();});
    connect(media,&QMediaPlayer::metaDataChanged,this,&VideoPlayer::updateMetadata);
    connect(media,&QMediaPlayer::hasAudioChanged,this,[this](bool available){mute->setEnabled(available);volume->setEnabled(available);});
    connect(media,&QMediaPlayer::playbackStateChanged,this,[this]{updateState();});
    connect(media,&QMediaPlayer::errorOccurred,this,[this]{if(!source.isEmpty())fail();});
    connect(media,&QMediaPlayer::mediaStatusChanged,this,[this](QMediaPlayer::MediaStatus state) {
        if(source.isEmpty())return;
        if(state==QMediaPlayer::InvalidMedia) {fail();return;}
        if(state==QMediaPlayer::LoadedMedia) {
            if(audioOnly) {
                if(!media->hasAudio()) {fail();return;}
                priming=false;ready=true;deadline.stop();updateMetadata();
                audio->setMuted(settings.value("video/muted",false).toBool());
                if(desiredPlaying)media->play();
            } else {
                if(!media->hasVideo()) {fail();return;}
                if(priming)media->play();
            }
        }
        if(state==QMediaPlayer::EndOfMedia) {desiredPlaying=false;updateTime(media->duration());}
        updateState();
    });
    connect(sink,&QVideoSink::videoFrameChanged,this,[this](const QVideoFrame& frame) {
        if(source.isEmpty()||audioOnly||failed||!frame.isValid())return;
        surface->frame=frame;surface->update();
        if(priming) {priming=false;ready=true;deadline.stop();if(!desiredPlaying) {media->pause();media->setPosition(0);}audio->setMuted(settings.value("video/muted",false).toBool());updateState();}
    });
    deadline.setSingleShot(true);connect(&deadline,&QTimer::timeout,this,[this]{if(!ready)fail();});
    qApp->installEventFilter(this);updateAudio();updateTime(0);updateState();
}

VideoPlayer::~VideoPlayer() {release();qApp->removeEventFilter(this);}
void VideoPlayer::open(const QString& path,const QString& name,bool onlyAudio) {
    release();audioOnly=onlyAudio;surface->audioOnly=audioOnly;surface->track=QFileInfo(name).completeBaseName();surface->artist=I18n::text("audio.local_track");surface->format=QFileInfo(path).suffix().toUpper();
    glyph->setPixmap(Theme::icon(audioOnly?"audio":"video",Theme::color("accent"),20).pixmap(20,20));
    Theme::style(message,audioOnly?Theme::Role::BodyMuted:Theme::Role::MediaMessage);
    source=path;title->setText(name);title->setProperty("uiHoverHint",name);failed=false;priming=true;desiredPlaying=false;
    audio->setMuted(true);media->setSource(QUrl::fromLocalFile(path));deadline.start(12000);updateState();
}
void VideoPlayer::release() {
    source.clear();deadline.stop();ready=false;priming=false;desiredPlaying=false;seeking=false;failed=false;
    media->stop();media->setSource({});surface->frame={};surface->cover={};surface->track.clear();surface->artist.clear();surface->album.clear();surface->format.clear();surface->setAccessibleDescription({});surface->setProperty("uiHoverHint",{});surface->update();
    {QSignalBlocker block(timeline);timeline->setDuration(0);timeline->setValue(0);timeline->setBuffered(0);}
    updateTime(0);updateState();
}
void VideoPlayer::togglePlayback() {
    if(source.isEmpty()||failed)return;
    if(priming) {desiredPlaying=!desiredPlaying;updateState();return;}
    desiredPlaying=media->playbackState()!=QMediaPlayer::PlayingState;
    if(desiredPlaying) {if(media->mediaStatus()==QMediaPlayer::EndOfMedia||media->position()>=media->duration())media->setPosition(0);media->play();}
    else media->pause();updateState();
}
void VideoPlayer::applyPosition(qint64 position) {
    if(!ready||!media->isSeekable())return;
    const auto target=qBound<qint64>(0,position,media->duration());
    media->setPosition(target);updateTime(target);
    if(!seeking) {QSignalBlocker block(timeline);timeline->setMilliseconds(target);}
}
void VideoPlayer::updateMetadata() {
    if(!audioOnly||source.isEmpty())return;
    const auto data=media->metaData();
    const auto name=data.stringValue(QMediaMetaData::Title).trimmed();
    if(!name.isEmpty())surface->track=name;
    auto artist=data.stringValue(QMediaMetaData::ContributingArtist).trimmed();
    if(artist.isEmpty())artist=data.stringValue(QMediaMetaData::AlbumArtist).trimmed();
    surface->artist=artist.isEmpty()?I18n::text("audio.local_track"):artist;
    surface->album=data.stringValue(QMediaMetaData::AlbumTitle).trimmed();
    auto cover=data.value(QMediaMetaData::CoverArtImage).value<QImage>();
    if(cover.isNull())cover=data.value(QMediaMetaData::ThumbnailImage).value<QImage>();
    surface->cover=cover.isNull()?QImage():cover.scaled(720,720,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    QStringList format{QFileInfo(source).suffix().toUpper()};
    const auto bitrate=data.value(QMediaMetaData::AudioBitRate).toLongLong();
    if(bitrate>0)format.append(I18n::text("audio.bitrate").arg(qRound(bitrate/1000.)));
    surface->format=format.join(QStringLiteral(" · "));
    surface->setAccessibleDescription(QStringList{surface->track,surface->artist,surface->album,surface->format}.join(QStringLiteral("\n")));
    surface->setProperty("uiHoverHint",surface->accessibleDescription());
    surface->update();
}
void VideoPlayer::updateTime(qint64 position) {clock->setText(timecode(position)+QStringLiteral(" / ")+timecode(media->duration()));}
void VideoPlayer::updateAudio() {
    const bool silent=audio->isMuted()||audio->volume()<=0;
    Theme::setIcon(mute,silent?"muted_volume":"volume");
    hintFor(mute,I18n::text(silent?"video.unmute":"video.mute"));
    volumeText->setText(QString::number(qRound(audio->volume()*100))+QChar('%'));mute->setChecked(silent);
}
void VideoPlayer::fail() {
    failed=true;ready=false;priming=false;desiredPlaying=false;deadline.stop();media->stop();
    surface->frame={};surface->update();message->setAccessibleDescription(media->errorString());updateState();
}
void VideoPlayer::updateState() {
    const bool playing=ready&&media->playbackState()==QMediaPlayer::PlayingState;
    const bool buffering=playing&&(media->mediaStatus()==QMediaPlayer::StalledMedia||media->mediaStatus()==QMediaPlayer::BufferingMedia);
    const bool ended=ready&&media->mediaStatus()==QMediaPlayer::EndOfMedia;
    status->setText(I18n::text(failed?"video.error":priming?"video.loading":buffering?"video.buffering":ended?"video.ended":playing?"video.playing":"video.paused"));
    Theme::state(status,"playing",playing&&!buffering);Theme::state(status,"failed",failed);
    const auto label=I18n::text(ended?"video.replay":playing?"video.pause":"video.play");
    hintFor(play,label);hintFor(centerPlay,label);Theme::setIcon(play,playing?"pause":"play","on_accent",21);
    Theme::setIcon(centerPlay,ended?"replay":"play","overlay_text",32);
    play->setEnabled(ready);rewind->setEnabled(ready&&media->isSeekable());forward->setEnabled(rewind->isEnabled());timeline->setEnabled(rewind->isEnabled()&&media->duration()>0);
    surface->showMusic=ready;surface->update();
    centerPlay->setVisible(!audioOnly&&ready&&!playing&&!seeking);errorPanel->setVisible(failed||priming);
    message->setText(I18n::text(audioOnly?(failed?"audio.error_detail":"audio.loading_detail"):(failed?"video.error_detail":"video.loading_detail")));retry->setVisible(failed);external->setVisible(failed);
    if(errorPanel->isVisible()) {
        errorActions->setDirection(width()<560?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
        const int height=qMin(surface->height(),qMax(130,errorPanel->heightForWidth(surface->width())));
        errorPanel->setGeometry(0,qMax(0,(surface->height()-height)/2),surface->width(),height);errorPanel->raise();
    }
    centerPlay->move((surface->width()-centerPlay->width())/2,(surface->height()-centerPlay->height())/2);
}
bool VideoPlayer::handleKey(QKeyEvent* event) {
    if(event->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))return false;
    const auto key=event->key();if(event->modifiers().testFlag(Qt::ShiftModifier)&&(key==Qt::Key_Left||key==Qt::Key_Right))return false;
    if(key==Qt::Key_Space||key==Qt::Key_K) {if(!event->isAutoRepeat())togglePlayback();}
    else if(key==Qt::Key_Left)applyPosition(media->position()-5000);
    else if(key==Qt::Key_Right)applyPosition(media->position()+5000);
    else if(key==Qt::Key_Home)applyPosition(0);
    else if(key==Qt::Key_End)applyPosition(media->duration());
    else if(key==Qt::Key_M) {if(!event->isAutoRepeat())mute->click();}
    else if(key==Qt::Key_L) {if(!event->isAutoRepeat())loopButton->click();}
    else if(key==Qt::Key_Up)volume->setValue(qMin(100,volume->value()+5));
    else if(key==Qt::Key_Down)volume->setValue(qMax(0,volume->value()-5));
    else return false;event->accept();return true;
}
bool VideoPlayer::eventFilter(QObject* watched,QEvent* event) {
    auto* widget=qobject_cast<QWidget*>(watched);
    if(!isVisible()||source.isEmpty()||!widget||(widget!=this&&!isAncestorOf(widget)))return QWidget::eventFilter(watched,event);
    if(watched==surface&&event->type()==QEvent::Resize)updateState();
    if(event->type()==QEvent::KeyPress||event->type()==QEvent::ShortcutOverride) {
        auto* key=static_cast<QKeyEvent*>(event);
        if(qobject_cast<QComboBox*>(widget)||qobject_cast<QAbstractItemView*>(widget))return false;
        if(key->key()==Qt::Key_Space&&qobject_cast<QAbstractButton*>(widget))return false;
        const bool supported=QList<int>{Qt::Key_Space,Qt::Key_K,Qt::Key_M,Qt::Key_L,Qt::Key_Left,Qt::Key_Right,Qt::Key_Up,Qt::Key_Down,Qt::Key_Home,Qt::Key_End}.contains(key->key());
        if(supported&&!(key->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier|Qt::ShiftModifier))) {
            if(event->type()==QEvent::ShortcutOverride) {event->accept();return true;}
            return handleKey(key);
        }
    }
    return QWidget::eventFilter(watched,event);
}
void VideoPlayer::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);const bool wide=width()>=620;
    volume->setVisible(wide);volumeText->setVisible(wide);hint->setVisible(width()>=480);
    rewind->setVisible(width()>=560);forward->setVisible(width()>=560);loopButton->setVisible(width()>=480);updateState();
}
void VideoPlayer::hideEvent(QHideEvent* event) {
    if(!source.isEmpty()) {desiredPlaying=false;if(!priming)media->pause();}
    QWidget::hideEvent(event);
}
}
