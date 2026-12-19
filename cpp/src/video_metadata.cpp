#include "media_metadata.h"
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtMultimedia/QMediaPlayer>
#include <QtMultimedia/QMediaMetaData>
#include <QtMultimedia/QVideoSink>
#include <QtMultimedia/QVideoFrame>

namespace Foldera {
VideoMetadata inspectVideo(const QString& source,bool poster) {
    // Runs in the existing metadata worker. Never wait for a decoder on the GUI thread.
    VideoMetadata result;QEventLoop loop;QMediaPlayer player;QVideoSink sink;QTimer deadline;
    deadline.setSingleShot(true);player.setVideoSink(&sink);
    QObject::connect(&deadline,&QTimer::timeout,&loop,&QEventLoop::quit);
    QObject::connect(&player,&QMediaPlayer::errorOccurred,&loop,&QEventLoop::quit);
    QObject::connect(&player,&QMediaPlayer::metaDataChanged,&loop,[&] {
        const auto size=player.metaData().value(QMediaMetaData::Resolution).toSize();
        if(size.isValid())result.size=size;
        if(player.duration()>0)result.duration=player.duration();
    });
    QObject::connect(&player,&QMediaPlayer::mediaStatusChanged,&loop,[&](QMediaPlayer::MediaStatus status) {
        if(status==QMediaPlayer::InvalidMedia) loop.quit();
        if(status!=QMediaPlayer::LoadedMedia) return;
        result.duration=player.duration();
        result.size=player.metaData().value(QMediaMetaData::Resolution).toSize();
        if(!poster||!player.hasVideo()) {loop.quit();return;}
        // Local videos use the first decoded frame, including an intentional black opening.
        player.play();
    });
    QObject::connect(&sink,&QVideoSink::videoFrameChanged,&loop,[&](const QVideoFrame& frame) {
        if(!frame.isValid()) return;
        result.poster=frame.toImage();if(!result.poster.isNull()) {result.size=result.poster.size();loop.quit();}
    });
    player.setSource(QUrl::fromLocalFile(source));deadline.start(6000);loop.exec();
    QObject::disconnect(&player,nullptr,&loop,nullptr);QObject::disconnect(&sink,nullptr,&loop,nullptr);
    player.stop();player.setSource({});
    if(!result.poster.isNull()) result.poster=result.poster.scaled(720,720,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    return result;
}
}
