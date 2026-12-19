#pragma once
#include "native.h"
#include <QtWidgets/QWidget>
#include <QtCore/QSettings>
#include <QtCore/QTimer>

class QMediaPlayer;
class QAudioOutput;
class QVideoSink;
class QLabel;
class QToolButton;
class QPushButton;
class QComboBox;
class QSlider;
class QBoxLayout;
namespace Foldera {
class VideoSurface;
class VideoTimeline;
class FOLDERA_API VideoPlayer final:public QWidget {
    Q_OBJECT
    QSettings settings;
    QMediaPlayer* media;
    QAudioOutput* audio;
    QVideoSink* sink;
    VideoSurface* surface;
    VideoTimeline* timeline;
    QLabel *glyph,*title,*status,*clock,*hint,*volumeText,*message;
    QToolButton *play,*centerPlay,*mute,*loopButton,*rewind,*forward;
    QPushButton *retry,*external;
    QWidget *errorPanel;
    QBoxLayout* errorActions;
    QComboBox* speed;
    QComboBox* subtitleChoice;
    QSlider* volume;
    QTimer deadline;
    QString source;
    bool audioOnly=false;
    bool ready=false,priming=false,desiredPlaying=false,seeking=false,resumeAfterSeek=false,failed=false;
    void updateState();
    void updateMetadata();
    void updateTime(qint64 position);
    void updateAudio();
    void fail();
    void applyPosition(qint64 position);
public:
    explicit VideoPlayer(const QString& settingsPath,QWidget* parent=nullptr);
    ~VideoPlayer() override;
    void open(const QString& path,const QString& name,bool audioOnly=false);
    void release();
    void togglePlayback();
    bool handleKey(QKeyEvent* event);
    bool isLoaded() const {return !source.isEmpty();}
signals:
    void exitRequested();
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void hideEvent(QHideEvent* event) override;
};
}
