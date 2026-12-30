#include "mainwindow.h"

#include "icons.h"
#include "seekslider.h"
#include "timeformat.h"
#include "videowidget.h"

#include <QAction>
#include <QAudioOutput>
#include <QCoreApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <limits>

namespace {

constexpr qint64 kSeekStepMs = 5'000;

const char *const kStyleSheet = R"qss(
QMainWindow {
    background-color: #12151b;
}
QWidget#placeholderPage {
    background-color: #101319;
}
QWidget#videoPage {
    background-color: #000000;
}
QFrame#controlBar {
    background-color: #1c212a;
    border-top: 1px solid #2a313d;
}
QLabel#timeLabel {
    color: #d3d9e3;
    font-size: 12px;
}
QLabel#heroTitle {
    color: #f2f5f9;
    font-size: 28px;
    font-weight: 600;
}
QLabel#heroSubtitle {
    color: #98a3b3;
    font-size: 13px;
}
QToolButton {
    background-color: transparent;
    border: none;
    border-radius: 7px;
    padding: 4px;
    color: #e8ecf2;
}
QToolButton:hover {
    background-color: #2b3340;
}
QToolButton:pressed {
    background-color: #384252;
}
QToolButton:disabled {
    background-color: transparent;
}
QToolButton#playButton {
    background-color: #3b82f6;
    border-radius: 20px;
    padding: 0;
}
QToolButton#playButton:hover {
    background-color: #5b98fa;
}
QToolButton#playButton:pressed {
    background-color: #2f6fd6;
}
QToolButton#playButton:disabled {
    background-color: #2a3442;
}
QToolButton#openButton {
    padding: 6px 8px;
    font-size: 13px;
}
QToolButton#heroOpenButton {
    background-color: #2a3342;
    border: 1px solid #3c485b;
    border-radius: 10px;
    padding: 10px 20px;
    font-size: 14px;
    font-weight: 600;
}
QToolButton#heroOpenButton:hover {
    background-color: #344052;
    border-color: #4a5a73;
}
QToolButton#heroOpenButton:pressed {
    background-color: #26303e;
}
QLabel#placeholderHint {
    color: #f0a6a6;
    font-size: 13px;
}
QSlider::groove:horizontal {
    height: 4px;
    background: #333c4a;
    border-radius: 2px;
}
QSlider::sub-page:horizontal {
    background: #5b98fa;
    border-radius: 2px;
}
QSlider::handle:horizontal {
    width: 12px;
    height: 12px;
    margin: -4px 0;
    border-radius: 6px;
    background: #f3f5f8;
}
QSlider::handle:horizontal:hover {
    background: #ffffff;
}
QSlider::handle:horizontal:disabled {
    background: #566173;
}
QSlider::sub-page:horizontal:disabled {
    background: #3c4553;
}
QMenuBar {
    background-color: #1b1f27;
    color: #e8ecf2;
    border-bottom: 1px solid #2a313d;
}
QMenuBar::item {
    background: transparent;
    padding: 5px 10px;
}
QMenuBar::item:selected {
    background: #2b3340;
    border-radius: 4px;
}
QMenu {
    background-color: #20252e;
    color: #e8ecf2;
    border: 1px solid #343d4b;
    padding: 4px;
}
QMenu::item {
    padding: 6px 28px 6px 28px;
    border-radius: 4px;
}
QMenu::item:selected {
    background-color: #2f6fd6;
}
QMenu::item:disabled {
    color: #6b7382;
}
QMenu::separator {
    height: 1px;
    background: #343d4b;
    margin: 4px 8px;
}
)qss";

QString localFileFromMimeData(const QMimeData *mimeData)
{
    if (!mimeData || !mimeData->hasUrls())
        return {};

    for (const QUrl &url : mimeData->urls()) {
        if (!url.isLocalFile())
            continue;

        const QString path = url.toLocalFile();
        if (QFileInfo(path).isFile())
            return path;
    }

    return {};
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(tr("Qt MP4 播放器"));
    setMinimumSize(760, 500);
    resize(1040, 660);
    setAcceptDrops(true);

    m_player = new QMediaPlayer(this);
    m_audioOutput = new QAudioOutput(this);
    m_audioOutput->setVolume(0.8f);
    m_player->setAudioOutput(m_audioOutput);

    createActions();
    createMenus();
    createCentralUi();
    connectPlayer();

    updateTransportUi();
    updateVolumeUi();
    setStyleSheet(QString::fromUtf8(kStyleSheet));

    auto *escapeShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escapeShortcut, &QShortcut::activated, this, [this] {
        if (isFullScreen())
            setFullScreen(false);
    });
}

QString MainWindow::currentFile() const
{
    return m_currentFile;
}

void MainWindow::createActions()
{
    m_openAction = new QAction(makePlayerIcon(PlayerIcon::Open), tr("打开文件…"), this);
    m_openAction->setShortcut(QKeySequence::Open);
    m_openAction->setToolTip(tr("打开 MP4 文件 (Ctrl+O)"));
    connect(m_openAction, &QAction::triggered, this, &MainWindow::openFileDialog);

    m_playPauseAction = new QAction(makePlayerIcon(PlayerIcon::Play), tr("播放"), this);
    m_playPauseAction->setShortcut(QKeySequence(Qt::Key_Space));
    m_playPauseAction->setToolTip(tr("播放 (空格)"));
    connect(m_playPauseAction, &QAction::triggered, this, &MainWindow::togglePlayback);

    m_stopAction = new QAction(makePlayerIcon(PlayerIcon::Stop), tr("停止"), this);
    m_stopAction->setToolTip(tr("停止"));
    connect(m_stopAction, &QAction::triggered, this, &MainWindow::stopPlayback);

    m_seekBackwardAction = new QAction(makePlayerIcon(PlayerIcon::SeekBackward), tr("快退 5 秒"), this);
    m_seekBackwardAction->setShortcut(QKeySequence(Qt::Key_Left));
    m_seekBackwardAction->setToolTip(tr("快退 5 秒 (←)"));
    connect(m_seekBackwardAction, &QAction::triggered, this, [this] {
        seekBy(-kSeekStepMs);
    });

    m_seekForwardAction = new QAction(makePlayerIcon(PlayerIcon::SeekForward), tr("快进 5 秒"), this);
    m_seekForwardAction->setShortcut(QKeySequence(Qt::Key_Right));
    m_seekForwardAction->setToolTip(tr("快进 5 秒 (→)"));
    connect(m_seekForwardAction, &QAction::triggered, this, [this] {
        seekBy(kSeekStepMs);
    });

    m_muteAction = new QAction(makePlayerIcon(PlayerIcon::Volume), tr("静音"), this);
    m_muteAction->setCheckable(true);
    m_muteAction->setShortcut(QKeySequence(Qt::Key_M));
    m_muteAction->setToolTip(tr("静音 (M)"));
    connect(m_muteAction, &QAction::toggled, this, &MainWindow::handleMuteToggled);

    m_fullScreenAction = new QAction(makePlayerIcon(PlayerIcon::Fullscreen), tr("全屏"), this);
    m_fullScreenAction->setCheckable(true);
    m_fullScreenAction->setShortcut(QKeySequence(Qt::Key_F11));
    m_fullScreenAction->setToolTip(tr("全屏 (F11)"));
    connect(m_fullScreenAction, &QAction::toggled, this, &MainWindow::setFullScreen);

    m_quitAction = new QAction(tr("退出"), this);
    m_quitAction->setShortcut(QKeySequence::Quit);
    m_quitAction->setMenuRole(QAction::QuitRole);
    connect(m_quitAction, &QAction::triggered, this, &QWidget::close);

    m_aboutAction = new QAction(tr("关于"), this);
    m_aboutAction->setMenuRole(QAction::AboutRole);
    connect(m_aboutAction, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::createMenus()
{
    QMenu *fileMenu = menuBar()->addMenu(tr("文件(&F)"));
    fileMenu->addAction(m_openAction);
    fileMenu->addSeparator();
    fileMenu->addAction(m_quitAction);

    QMenu *playbackMenu = menuBar()->addMenu(tr("播放(&P)"));
    playbackMenu->addAction(m_playPauseAction);
    playbackMenu->addAction(m_stopAction);
    playbackMenu->addSeparator();
    playbackMenu->addAction(m_seekBackwardAction);
    playbackMenu->addAction(m_seekForwardAction);
    playbackMenu->addSeparator();
    playbackMenu->addAction(m_muteAction);

    QMenu *viewMenu = menuBar()->addMenu(tr("视图(&V)"));
    viewMenu->addAction(m_fullScreenAction);

    QMenu *helpMenu = menuBar()->addMenu(tr("帮助(&H)"));
    helpMenu->addAction(m_aboutAction);
}

void MainWindow::createCentralUi()
{
    auto *central = new QWidget(this);
    auto *rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    m_pages = new QStackedWidget(central);

    m_placeholderPage = createPlaceholderPage();
    m_pages->addWidget(m_placeholderPage);

    m_videoPage = new QWidget(m_pages);
    m_videoPage->setObjectName(QStringLiteral("videoPage"));
    auto *videoLayout = new QVBoxLayout(m_videoPage);
    videoLayout->setContentsMargins(0, 0, 0, 0);
    videoLayout->setSpacing(0);

    m_videoWidget = new VideoWidget(m_videoPage);
    videoLayout->addWidget(m_videoWidget);
    connect(m_videoWidget, &VideoWidget::doubleClicked, this, &MainWindow::toggleFullScreen);

    m_pages->addWidget(m_videoPage);
    m_pages->setCurrentWidget(m_placeholderPage);

    rootLayout->addWidget(m_pages, 1);
    rootLayout->addWidget(createControlBar());

    setCentralWidget(central);
}

QWidget *MainWindow::createPlaceholderPage()
{
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("placeholderPage"));

    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(32, 32, 32, 32);
    layout->setSpacing(0);
    layout->addStretch(1);

    auto *logo = new QLabel(page);
    logo->setAlignment(Qt::AlignCenter);
    logo->setPixmap(makeAppIcon().pixmap(88, 88));
    layout->addWidget(logo, 0, Qt::AlignHCenter);
    layout->addSpacing(22);

    auto *title = new QLabel(tr("Qt MP4 播放器"), page);
    title->setObjectName(QStringLiteral("heroTitle"));
    title->setAlignment(Qt::AlignCenter);
    layout->addWidget(title);
    layout->addSpacing(8);

    auto *subtitle = new QLabel(tr("将 MP4 文件拖放到这里，或点击下方按钮打开"), page);
    subtitle->setObjectName(QStringLiteral("heroSubtitle"));
    subtitle->setAlignment(Qt::AlignCenter);
    subtitle->setWordWrap(true);
    layout->addWidget(subtitle);
    layout->addSpacing(24);

    auto *openButton = new QToolButton(page);
    openButton->setObjectName(QStringLiteral("heroOpenButton"));
    openButton->setIcon(makePlayerIcon(PlayerIcon::Open));
    openButton->setIconSize(QSize(22, 22));
    openButton->setText(tr("打开 MP4 文件"));
    openButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    openButton->setFocusPolicy(Qt::NoFocus);
    connect(openButton, &QToolButton::clicked, this, &MainWindow::openFileDialog);
    layout->addWidget(openButton, 0, Qt::AlignHCenter);
    layout->addSpacing(20);

    m_placeholderHint = new QLabel(page);
    m_placeholderHint->setObjectName(QStringLiteral("placeholderHint"));
    m_placeholderHint->setAlignment(Qt::AlignCenter);
    m_placeholderHint->setWordWrap(true);
    m_placeholderHint->setVisible(false);
    layout->addWidget(m_placeholderHint);

    layout->addStretch(1);
    return page;
}

QWidget *MainWindow::createControlBar()
{
    auto *bar = new QFrame;
    bar->setObjectName(QStringLiteral("controlBar"));

    auto *layout = new QVBoxLayout(bar);
    layout->setContentsMargins(16, 10, 16, 12);
    layout->setSpacing(8);

    auto *seekRow = new QHBoxLayout;
    seekRow->setContentsMargins(0, 0, 0, 0);
    seekRow->setSpacing(10);

    m_elapsedLabel = new QLabel(formatTime(0), bar);
    m_elapsedLabel->setObjectName(QStringLiteral("timeLabel"));
    m_elapsedLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    m_durationLabel = new QLabel(formatTime(-1), bar);
    m_durationLabel->setObjectName(QStringLiteral("timeLabel"));
    m_durationLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    const int timeWidth =
        QFontMetrics(m_elapsedLabel->font()).horizontalAdvance(QStringLiteral("00:00:00")) + 8;
    m_elapsedLabel->setMinimumWidth(timeWidth);
    m_durationLabel->setMinimumWidth(timeWidth);

    m_seekSlider = new SeekSlider(bar);
    m_seekSlider->setObjectName(QStringLiteral("seekSlider"));
    m_seekSlider->setRange(0, 0);
    m_seekSlider->setFixedHeight(22);
    m_seekSlider->setToolTip(tr("拖动以跳转"));

    seekRow->addWidget(m_elapsedLabel);
    seekRow->addWidget(m_seekSlider, 1);
    seekRow->addWidget(m_durationLabel);
    layout->addLayout(seekRow);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setContentsMargins(0, 0, 0, 0);
    buttonRow->setSpacing(4);

    auto *openButton = new QToolButton(bar);
    openButton->setObjectName(QStringLiteral("openButton"));
    openButton->setIcon(makePlayerIcon(PlayerIcon::Open));
    openButton->setIconSize(QSize(20, 20));
    openButton->setText(tr("打开"));
    openButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    openButton->setToolTip(tr("打开 MP4 文件 (Ctrl+O)"));
    openButton->setFocusPolicy(Qt::NoFocus);
    connect(openButton, &QToolButton::clicked, this, &MainWindow::openFileDialog);
    buttonRow->addWidget(openButton);
    buttonRow->addSpacing(6);

    auto createActionButton = [bar, buttonRow](QAction *action, int iconSize) {
        auto *button = new QToolButton(bar);
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setIconSize(QSize(iconSize, iconSize));
        button->setFocusPolicy(Qt::NoFocus);
        buttonRow->addWidget(button);
        return button;
    };

    auto *playButton = createActionButton(m_playPauseAction, 22);
    playButton->setObjectName(QStringLiteral("playButton"));
    playButton->setFixedSize(40, 40);

    createActionButton(m_stopAction, 19);
    createActionButton(m_seekBackwardAction, 20);
    createActionButton(m_seekForwardAction, 20);

    buttonRow->addStretch(1);

    createActionButton(m_muteAction, 20);

    m_volumeSlider = new QSlider(Qt::Horizontal, bar);
    m_volumeSlider->setObjectName(QStringLiteral("volumeSlider"));
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setValue(80);
    m_volumeSlider->setFixedWidth(110);
    m_volumeSlider->setFocusPolicy(Qt::NoFocus);
    m_volumeSlider->setCursor(Qt::PointingHandCursor);
    m_volumeSlider->setToolTip(tr("音量"));
    connect(m_volumeSlider, &QSlider::valueChanged, this, &MainWindow::handleVolumeChanged);
    buttonRow->addWidget(m_volumeSlider);

    buttonRow->addSpacing(4);
    createActionButton(m_fullScreenAction, 20);

    layout->addLayout(buttonRow);
    return bar;
}

void MainWindow::connectPlayer()
{
    m_player->setVideoOutput(m_videoWidget);
    m_audioOutput->setVolume(m_volumeSlider->value() / 100.0f);

    connect(m_player, &QMediaPlayer::playbackStateChanged,
            this, &MainWindow::handlePlaybackStateChanged);
    connect(m_player, &QMediaPlayer::mediaStatusChanged,
            this, &MainWindow::handleMediaStatusChanged);
    connect(m_player, &QMediaPlayer::positionChanged,
            this, &MainWindow::handlePositionChanged);
    connect(m_player, &QMediaPlayer::durationChanged,
            this, &MainWindow::handleDurationChanged);
    connect(m_player, &QMediaPlayer::errorOccurred,
            this, &MainWindow::handleError);

    connect(m_seekSlider, &QSlider::sliderPressed,
            this, &MainWindow::handleSeekPressed);
    connect(m_seekSlider, &QSlider::sliderMoved,
            this, &MainWindow::handleSeekMoved);
    connect(m_seekSlider, &QSlider::sliderReleased,
            this, &MainWindow::handleSeekReleased);
}

void MainWindow::openFileDialog()
{
    QString startDir;
    if (!m_currentFile.isEmpty())
        startDir = QFileInfo(m_currentFile).absolutePath();
    if (startDir.isEmpty() || !QDir(startDir).exists())
        startDir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (startDir.isEmpty() || !QDir(startDir).exists())
        startDir = QDir::homePath();

    const QString filePath = QFileDialog::getOpenFileName(
        this,
        tr("打开 MP4 文件"),
        startDir,
        tr("MP4 视频 (*.mp4 *.m4v);;所有文件 (*)"));

    if (!filePath.isEmpty())
        openFile(filePath);
}

bool MainWindow::openFile(const QString &filePath)
{
    const QFileInfo fileInfo(filePath);
    if (filePath.isEmpty() || !fileInfo.exists() || !fileInfo.isFile() || !fileInfo.isReadable()) {
        QMessageBox::warning(
            this,
            tr("无法打开文件"),
            tr("文件不存在或无法读取：\n%1").arg(filePath));
        return false;
    }

    m_player->stop();
    m_userSeeking = false;
    m_currentFile = fileInfo.absoluteFilePath();
    m_duration = 0;
    m_hasMedia = true;
    m_lastError = QMediaPlayer::NoError;
    m_lastErrorString.clear();

    m_seekSlider->setRange(0, 0);
    m_seekSlider->setValue(0);
    m_elapsedLabel->setText(formatTime(0));
    m_durationLabel->setText(formatTime(-1));
    m_placeholderHint->clear();
    m_placeholderHint->setVisible(false);
    m_pages->setCurrentWidget(m_videoPage);
    setWindowTitle(tr("%1 — %2").arg(fileInfo.fileName(), tr("Qt MP4 播放器")));
    updateTransportUi();

    m_player->setSource(QUrl::fromLocalFile(m_currentFile));
    m_player->play();
    updateTransportUi();
    return true;
}

void MainWindow::togglePlayback()
{
    if (!m_hasMedia)
        return;

    if (m_player->playbackState() == QMediaPlayer::PlayingState) {
        m_player->pause();
        return;
    }

    // Starting playback from the last frame restarts the video.
    if (m_player->mediaStatus() == QMediaPlayer::EndOfMedia
        || (m_duration > 0 && m_player->position() >= m_duration)) {
        m_userSeeking = false;
        m_player->setPosition(0);
        m_seekSlider->setValue(0);
        m_elapsedLabel->setText(formatTime(0));
    }

    m_player->play();
}

void MainWindow::stopPlayback()
{
    if (!m_hasMedia)
        return;

    m_userSeeking = false;
    m_player->stop();
    m_seekSlider->setValue(0);
    m_elapsedLabel->setText(formatTime(0));
    updateTransportUi();
}

void MainWindow::seekBy(qint64 delta)
{
    if (!m_hasMedia || m_duration <= 0)
        return;

    const qint64 target = qBound<qint64>(
        qint64(0), m_player->position() + delta, m_duration);
    m_player->setPosition(target);
    m_seekSlider->setValue(static_cast<int>(qMin<qint64>(target, m_seekSlider->maximum())));
    m_elapsedLabel->setText(formatTime(target));
}

void MainWindow::handlePlaybackStateChanged(QMediaPlayer::PlaybackState state)
{
    Q_UNUSED(state)
    updateTransportUi();
}

void MainWindow::handleMediaStatusChanged(QMediaPlayer::MediaStatus status)
{
    if (status == QMediaPlayer::InvalidMedia) {
        m_userSeeking = false;
        m_hasMedia = false;
        m_duration = 0;
        m_seekSlider->setRange(0, 0);
        m_seekSlider->setValue(0);
        m_elapsedLabel->setText(formatTime(0));
        m_durationLabel->setText(formatTime(-1));
        m_placeholderHint->setText(
            tr("无法播放该文件，请尝试其他 MP4 文件。"));
        m_placeholderHint->setVisible(true);
        m_pages->setCurrentWidget(m_placeholderPage);
        setWindowTitle(tr("Qt MP4 播放器"));
        updateTransportUi();
        return;
    }

    if (status != QMediaPlayer::EndOfMedia)
        return;

    m_userSeeking = false;
    m_seekSlider->setValue(m_seekSlider->maximum());
    m_elapsedLabel->setText(formatTime(m_duration));
}

void MainWindow::handlePositionChanged(qint64 position)
{
    if (m_userSeeking)
        return;

    const int sliderValue = static_cast<int>(
        qBound<qint64>(qint64(0), position, static_cast<qint64>(m_seekSlider->maximum())));
    if (m_seekSlider->value() != sliderValue)
        m_seekSlider->setValue(sliderValue);
    m_elapsedLabel->setText(formatTime(position));
}

void MainWindow::handleDurationChanged(qint64 duration)
{
    m_duration = qMax<qint64>(0, duration);
    m_durationLabel->setText(formatTime(duration));

    const int sliderMaximum = static_cast<int>(
        qMin<qint64>(m_duration, std::numeric_limits<int>::max()));
    m_seekSlider->setRange(0, sliderMaximum);

    if (!m_userSeeking) {
        const qint64 position = qBound<qint64>(
            qint64(0), m_player->position(), static_cast<qint64>(sliderMaximum));
        m_seekSlider->setValue(static_cast<int>(position));
        m_elapsedLabel->setText(formatTime(position));
    }

    updateTransportUi();
}

void MainWindow::handleError(QMediaPlayer::Error error, const QString &errorString)
{
    if (error == QMediaPlayer::NoError)
        return;
    if (error == m_lastError && errorString == m_lastErrorString)
        return;

    m_lastError = error;
    m_lastErrorString = errorString;

    QMessageBox::warning(
        this,
        tr("播放失败"),
        tr("无法播放“%1”。\n\n%2")
            .arg(QFileInfo(m_currentFile).fileName(),
                 errorString.isEmpty() ? tr("未知错误") : errorString));
}

void MainWindow::handleSeekPressed()
{
    m_userSeeking = true;
}

void MainWindow::handleSeekMoved(int value)
{
    m_userSeeking = true;
    m_elapsedLabel->setText(formatTime(value));
}

void MainWindow::handleSeekReleased()
{
    if (!m_hasMedia) {
        m_userSeeking = false;
        return;
    }

    const qint64 target = qBound<qint64>(
        qint64(0), static_cast<qint64>(m_seekSlider->value()), m_duration);
    m_userSeeking = false;
    m_player->setPosition(target);
    m_elapsedLabel->setText(formatTime(target));
}

void MainWindow::updateTransportUi()
{
    const bool playing = m_player->playbackState() == QMediaPlayer::PlayingState;

    m_playPauseAction->setEnabled(m_hasMedia);
    m_playPauseAction->setIcon(makePlayerIcon(playing ? PlayerIcon::Pause : PlayerIcon::Play));
    m_playPauseAction->setText(playing ? tr("暂停") : tr("播放"));
    m_playPauseAction->setToolTip(playing ? tr("暂停 (空格)") : tr("播放 (空格)"));

    m_stopAction->setEnabled(
        m_hasMedia && m_player->playbackState() != QMediaPlayer::StoppedState);

    const bool canSeek = m_hasMedia && m_duration > 0;
    m_seekBackwardAction->setEnabled(canSeek);
    m_seekForwardAction->setEnabled(canSeek);
    m_seekSlider->setEnabled(canSeek);
}

void MainWindow::handleVolumeChanged(int value)
{
    m_audioOutput->setVolume(value / 100.0f);
}

void MainWindow::handleMuteToggled(bool muted)
{
    m_audioOutput->setMuted(muted);
    updateVolumeUi();
}

void MainWindow::updateVolumeUi()
{
    const bool muted = m_audioOutput->isMuted();
    m_muteAction->setIcon(makePlayerIcon(muted ? PlayerIcon::Muted : PlayerIcon::Volume));
    m_muteAction->setToolTip(muted ? tr("取消静音 (M)") : tr("静音 (M)"));
}

void MainWindow::toggleFullScreen()
{
    setFullScreen(!isFullScreen());
}

void MainWindow::setFullScreen(bool enabled)
{
    if (enabled == isFullScreen()) {
        syncFullScreenUi();
        return;
    }

    if (enabled)
        showFullScreen();
    else
        showNormal();
}

void MainWindow::syncFullScreenUi()
{
    if (!m_fullScreenAction || !menuBar())
        return;

    const bool fullScreen = isFullScreen();
    menuBar()->setVisible(!fullScreen);

    QSignalBlocker blocker(m_fullScreenAction);
    m_fullScreenAction->setChecked(fullScreen);
    m_fullScreenAction->setText(fullScreen ? tr("退出全屏") : tr("全屏"));
    m_fullScreenAction->setIcon(
        makePlayerIcon(fullScreen ? PlayerIcon::ExitFullscreen : PlayerIcon::Fullscreen));
    m_fullScreenAction->setToolTip(
        fullScreen ? tr("退出全屏 (F11)") : tr("全屏 (F11)"));
}

void MainWindow::showAbout()
{
    QMessageBox::about(
        this,
        tr("关于 Qt MP4 播放器"),
        tr("<h3>Qt MP4 播放器 %1</h3>"
           "<p>一个使用 Qt 6 和 Qt Multimedia 实现的轻量视频播放器。</p>"
           "<p>支持播放、暂停、拖动跳转、音量调节、全屏和拖放打开。</p>"
           "<p>快捷键：空格 播放/暂停 · ←/→ 快退/快进 5 秒 · M 静音 · F11 全屏</p>")
            .arg(QCoreApplication::applicationVersion()));
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (!localFileFromMimeData(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
        return;
    }

    event->ignore();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QString filePath = localFileFromMimeData(event->mimeData());
    if (filePath.isEmpty()) {
        event->ignore();
        return;
    }

    event->acceptProposedAction();
    openFile(filePath);
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange)
        syncFullScreenUi();
}
