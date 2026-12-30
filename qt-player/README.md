# Qt MP4 播放器

一个使用 **Qt 6 Widgets + Qt Multimedia** 实现的轻量本地 MP4 播放器，界面简洁，支持播放、暂停、停止、进度跳转、音量调节、静音、全屏和拖放打开。

![运行截图](docs/screenshot.png)

## 功能

- 打开本地 `.mp4` / `.m4v` 文件：文件对话框、菜单、命令行参数，或直接拖放到窗口
- 播放、暂停、停止；播放到结尾后再次播放会从头开始
- 点击或拖动进度条跳转，拖动过程中会实时显示目标时间
- 当前时间和总时长显示
- 键盘 `←` / `→` 快退 / 快进 5 秒
- 音量滑块与静音切换
- 全屏显示：F11、双击视频画面、菜单或控制栏按钮，`Esc` 退出；全屏时保留控制栏
- 深色 Fusion 界面与自绘矢量图标，不依赖外部图标主题或图片资源
- 打开无效文件时会弹窗说明原因，并回到开始界面

## 依赖

- C++17 编译器
- CMake 3.21 或更高版本
- Qt 6.4 或更高版本，包含 `Widgets`、`Multimedia`、`MultimediaWidgets` 模块
- 运行单元测试还需要 Qt 的 `Test` 模块

Linux 下播放能力由 Qt Multimedia 的后端提供。Qt 6.5 及以上版本在 Linux 上默认使用 FFmpeg 后端，系统需要安装相应的 FFmpeg 运行库；如果发行版使用 GStreamer 后端，请确保已安装 GStreamer 的 MP4 / H.264 / AAC 相关插件。

### 安装依赖

Ubuntu / Debian：

```bash
sudo apt install cmake ninja-build g++ qt6-base-dev qt6-multimedia-dev
```

Fedora：

```bash
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel qt6-qtmultimedia-devel
```

Arch Linux：

```bash
sudo pacman -S --needed base-devel cmake ninja qt6-base qt6-multimedia
```

macOS：

```bash
brew install qt cmake ninja
```

Windows：安装 Qt 6（MSVC 2022 64-bit 或 MinGW 64-bit）、CMake 和 Ninja，并确保 `cmake` 能找到 Qt。

## 构建与运行

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

运行时可以直接启动，或把视频路径作为参数传入：

```bash
./build/qt-mp4-player
./build/qt-mp4-player /path/to/video.mp4
```

如果 CMake 找不到 Qt，请指定 Qt 的安装前缀，例如：

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH=/path/to/Qt/6.10.2/gcc_64
```

如果系统的 Qt 6 只安装了基础模块、没有 `Multimedia`，CMake 会自动尝试项目目录下的 `.deps/root/usr` 本地回退树；也可以通过 `-DQT_MP4_LOCAL_QT_ROOT=/path/to/qt-root/usr` 指定其它位置。使用本地回退时，构建过程会自动把多媒体后端插件复制到构建目录的 `multimedia/` 下，因此无需手动设置 `QT_PLUGIN_PATH`。本地回退树需要与系统 Qt 6 版本匹配；正式环境仍推荐安装发行版提供的 Qt Multimedia 开发包。

Windows 下可执行文件通常位于 `build\qt-mp4-player.exe`；macOS 下位于 `build/qt-mp4-player.app`。

## 操作方式

| 操作 | 方式 |
| --- | --- |
| 打开文件 | “打开”按钮、`Ctrl+O`、菜单“文件 → 打开文件…”或拖放文件 |
| 播放 / 暂停 | 控制栏按钮、菜单“播放 → 播放 / 暂停”或空格键 |
| 停止 | 控制栏停止按钮或菜单“播放 → 停止” |
| 跳转 | 点击或拖动进度条；`←` / `→` 每次 5 秒 |
| 音量 / 静音 | 拖动音量滑块；`M` 或扬声器按钮切换静音 |
| 全屏 | `F11`、双击视频画面、菜单“视图 → 全屏”或控制栏按钮 |
| 退出全屏 | `Esc` 或再次按 `F11` |
| 退出程序 | `Ctrl+Q` |

## 测试

```bash
ctest --test-dir build --output-on-failure
```

当前测试覆盖了时长格式化（秒、分钟、小时及未知时长）。播放、暂停、键盘跳转、进度条点击跳转、音量、静音、拖放打开、停止、结尾重播、全屏、无效文件回退等交互已通过带真实 MP4 的 GUI 冒烟测试验证。

## 项目结构

```text
.
├── CMakeLists.txt
├── README.md
├── docs/
│   └── screenshot.png
├── src/
│   ├── main.cpp             应用入口、深色主题与命令行解析
│   ├── mainwindow.cpp/.h    主窗口、播放器控制逻辑与快捷键
│   ├── videowidget.cpp/.h   视频控件及双击切换全屏
│   ├── seekslider.cpp/.h    点击即跳转的自定义进度条
│   ├── icons.cpp/.h         使用 QPainter 绘制的图标
│   └── timeformat.cpp/.h    时间显示格式化
└── tests/
    └── tst_timeformat.cpp   时间格式化单元测试
```

## 实现说明

- 播放核心使用 `QMediaPlayer`，音频输出使用 `QAudioOutput`，画面通过 `QVideoWidget` 显示。
- 进度条使用自定义的 `SeekSlider`，点击轨道会直接跳到对应位置，而不是按页滚动；拖动时只更新预览时间，释放鼠标后才调用 `QMediaPlayer::setPosition()`。
- `positionChanged`、`durationChanged` 与播放状态信号用于同步进度条、时间文本和播放 / 暂停按钮。
- 画面采用 `Qt::KeepAspectRatio` 保持视频宽高比；全屏针对主窗口而不是单独的视频控件，因此控制栏始终可用。
- 所有图标都由 `QPainter` 在代码中生成，Windows、macOS 与 Linux 上的外观保持一致。

## 已知边界

- 仅面向本地文件播放，不支持网络流、播放列表、字幕和倍速播放。
- 具体支持哪些编码取决于 Qt Multimedia 后端及系统安装的解码器。
