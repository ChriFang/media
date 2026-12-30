#pragma once

#include <QIcon>

enum class PlayerIcon {
    Play,
    Pause,
    Stop,
    SeekBackward,
    SeekForward,
    Volume,
    Muted,
    Fullscreen,
    ExitFullscreen,
    Open
};

// Icons are painted in code so the player has a consistent look on every
// platform and does not depend on icon themes or image resources.
QIcon makePlayerIcon(PlayerIcon icon);
QIcon makeAppIcon();
