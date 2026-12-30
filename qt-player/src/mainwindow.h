#pragma once

#include <QMainWindow>
#include <QMediaPlayer>

class QAction;
class QAudioOutput;
class QLabel;
class QSlider;
class QStackedWidget;
class QWidget;
class SeekSlider;
class VideoWidget;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

    bool openFile(const QString &filePath);
    QString currentFile() const;

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void createActions();
    void createMenus();
    void createCentralUi();
    QWidget *createPlaceholderPage();
    QWidget *createControlBar();
    void connectPlayer();

    void openFileDialog();
    void togglePlayback();
    void stopPlayback();
    void seekBy(qint64 delta);
    void handlePlaybackStateChanged(QMediaPlayer::PlaybackState state);
    void handleMediaStatusChanged(QMediaPlayer::MediaStatus status);
    void handlePositionChanged(qint64 position);
    void handleDurationChanged(qint64 duration);
    void handleError(QMediaPlayer::Error error, const QString &errorString);
    void handleSeekPressed();
    void handleSeekMoved(int value);
    void handleSeekReleased();
    void updateTransportUi();
    void handleVolumeChanged(int value);
    void handleMuteToggled(bool muted);
    void updateVolumeUi();
    void toggleFullScreen();
    void setFullScreen(bool enabled);
    void syncFullScreenUi();
    void showAbout();

    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_audioOutput = nullptr;
    VideoWidget *m_videoWidget = nullptr;
    QStackedWidget *m_pages = nullptr;
    QWidget *m_placeholderPage = nullptr;
    QWidget *m_videoPage = nullptr;
    QLabel *m_placeholderHint = nullptr;
    SeekSlider *m_seekSlider = nullptr;
    QSlider *m_volumeSlider = nullptr;
    QLabel *m_elapsedLabel = nullptr;
    QLabel *m_durationLabel = nullptr;

    QAction *m_openAction = nullptr;
    QAction *m_playPauseAction = nullptr;
    QAction *m_stopAction = nullptr;
    QAction *m_seekBackwardAction = nullptr;
    QAction *m_seekForwardAction = nullptr;
    QAction *m_muteAction = nullptr;
    QAction *m_fullScreenAction = nullptr;
    QAction *m_quitAction = nullptr;
    QAction *m_aboutAction = nullptr;

    QString m_currentFile;
    qint64 m_duration = 0;
    bool m_hasMedia = false;
    bool m_userSeeking = false;
    QMediaPlayer::Error m_lastError = QMediaPlayer::NoError;
    QString m_lastErrorString;
};
