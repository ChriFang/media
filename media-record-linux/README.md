# vidrec —— Linux 摄像头采集 / H.264 编码 / MP4 录制

一个不依赖 OpenCV、不 fork 子进程的 C++ 录制程序：直接 `ioctl` 操作 V4L2 采集摄像头，
用 `libx264` 编码视频、`AAC` 编码音频，交给 `libavformat` 封装成 MP4。

```
 V4L2 (MMAP, 4 buffers) ──┐
                          ├─ sws_scale ── libx264 ──┐
 MJPEG 解码（可选）────────┘                        ├─ av_interleaved_write_frame ─▶ out.mp4
                                                   │
 ALSA ── swr_convert ── AAC ───────────────────────┘
```

## 功能

- 摄像头采集：V4L2 MMAP 零拷贝，4 缓冲，格式自动协商（NV12 → YUYV → MJPEG），
  MJPEG-only 摄像头自动走解码路径，支持 `--list-formats` 枚举设备能力。
- 视频编码：libx264，可配分辨率/帧率/码率/preset/GOP，默认 720p30 / 2.5 Mbps / veryfast。
- 音频：ALSA 采集 → 重采样 → AAC-LC（默认 48 kHz 立体声 128 kbps），与视频共用
  单调时钟，天然 A/V 对齐。
- 封装：MP4（默认 `+faststart`，moov 前置），也支持 `.mkv` / `.h264` 裸流。
- 退出安全：Ctrl-C / SIGTERM 会先刷编码器、写 trailer 再退出，中断后的文件仍可播放。
- 可观测：每 2 秒打印帧率、码率、编码占用；结束时打印时长与文件大小。
- 无摄像头也能自测：`--source test` 生成彩条视频 + 440 Hz 测试音。

## 依赖

| 依赖 | 说明 |
|---|---|
| g++ ≥ 8（C++17）、make | 已用 g++ 8.3 验证 |
| libavformat/libavcodec/libavutil/libswscale/libswresample/libavdevice 的 dev 包 | 已用 FFmpeg 4.4.2 验证 |
| ffmpeg 编译时带 `--enable-libx264` | Deepin 20.9 官方包满足 |

关键点：**不需要 `libasound2-dev`**。音频通过 `libavdevice` 的 `alsa` 输入设备采集，
只依赖已经装好的 ffmpeg 开发包。（很多教程要求 libasound，其实可以省掉。）

```bash
sudo apt install libavformat-dev libavcodec-dev libavutil-dev \
                 libswscale-dev libswresample-dev libavdevice-dev
```

## 构建

```bash
make            # 产出 ./vidrec
make check      # 只检查依赖是否齐全
```

本机没有 cmake，因此用 pkg-config + Makefile；不引入额外构建工具。

## 用法

```bash
# 真机录制到 Ctrl-C（默认 720p30 + 麦克风）
./vidrec --out rec.mp4

# 先看摄像头到底支持什么（分辨率/帧率/像素格式）
./vidrec --list-formats --device /dev/video0

# 录 10 秒 1080p，指定码率与 preset
./vidrec --width 1920 --height 1080 --fps 30 --bitrate 4000 --preset ultrafast \
         --out hd.mp4 --duration 10

# 只要视频，不要音频
./vidrec --no-audio --out video_only.mp4 --duration 5

# 换麦克风（arecord -L 查看设备名）
./vidrec --audio-device hw:1,0 --out rec.mp4

# 无摄像头自测：彩条 + 440Hz 测试音
./vidrec --source test --out test.mp4 --duration 3
```

常用参数（`--help` 看全部）：

| 参数 | 默认 | 说明 |
|---|---|---|
| `--device` | `/dev/video0` | 摄像头设备 |
| `--pixfmt` | `auto` | `auto`/`nv12`/`yuyv`/`mjpeg` |
| `--width` / `--height` / `--fps` | 1280 / 720 / 30 | 设备不支持自动降级并告警 |
| `--bitrate` | 2500 | kbps |
| `--preset` | `veryfast` | x264 preset；弱 CPU 用 `ultrafast` |
| `--gop` | `2*fps` | 关键帧间隔 |
| `--duration` | 0 | 秒，0 表示录到 Ctrl-C |
| `--audio-device` | `default` | ALSA 设备名 |
| `--audio-source` | `auto` | `auto`/`alsa`/`test` |
| `--no-audio` | - | 关闭音频 |

## 实现要点

1. **采集层自己做**：`VIDIOC_S_FMT` 协商失败要能降级（NV12→YUYV→MJPEG），
   `DQBUF` 要处理 `EAGAIN`/`EINTR`，退出要 `STREAMOFF` + `munmap` + `REQBUFS(0)`。
2. **MJPEG 摄像头**：USB2 摄像头在 720p 以上往往只输出 MJPEG，程序自动用
   `libavcodec` 的 mjpeg 解码器解出 YUV，再进入同一条编码流水线。
3. **时间戳统一**：视频用 `v4l2_buffer.timestamp`（MONOTONIC），
   录制起点 `t0` 取第一帧的时间戳，所有 pts 都相对 `t0`。
4. **音频时钟校准（踩过的坑）**：FFmpeg 的 `alsa` 输入设备给的是 **REALTIME**
   时间戳，而 V4L2 是 **MONOTONIC**，两个纪元相差约 56 年。程序在收到第一个
   音频包时比较它更接近哪个时钟，一次性算出纪元差再归一化，否则音频会被当作
   "录制前数据"整段丢弃。
5. **AAC 起始负 pts 是正常的**：编码器有 1024 样本的 priming，首包 pts 为负；
   MP4 muxer 写入 edit list 处理，`ffprobe` 中显示 `start_time=0`。
6. **背压**：采集与编码同线程但 V4L2 有 4 个缓冲做天然队列，设备端不会被写坏；
   音频单独线程读取，避免视频编码阻塞导致 ALSA 溢出。
7. **退出路径**：`sig_atomic` 风格的 `std::atomic<bool>` + 中断信号 →
   `send_frame(NULL)` 排空 → `av_write_trailer`，缺这一步文件会不可播。

## 验证

`./scripts/verify.sh` 覆盖构建、命令行、端到端录制、SIGINT 优雅退出与异常路径，
全部通过（16 项断言）。实测数据（Deepin 20.9 / i5 双核级 CPU / 合成源）：

| 项目 | 结果 |
|---|---|
| 720p30 噪声压测 | 30.0 fps 稳定，2.38 Mbps，主线程编码占用 13% |
| 1080p30 静态画面 | 30.0 fps（编码占用 9%，真实画面会更高，弱机建议 ultrafast） |
| 30 秒 A/V 时长差 | 46 ms（AAC priming 引起，无累积漂移） |
| 视频帧间隔 | 稳定 33.3 ms，无抖动 |
| 麦克风实测 | 录制后 `volumedetect` mean −25.9 dB / max −6.7 dB，非静音 |
| ASan/UBSan | 3~4 秒录制、ALSA 音频、SIGINT 三种场景均无报错 |

> 真机路径需要在有 `/dev/video0` 的桌面会话里验证（本开发环境是沙箱，
> `/dev` 被私有 tmpfs 覆盖且没有 `CAP_MKNOD`，无法打开摄像头）。

## 已知限制

- 仅 Linux（V4L2 + ALSA），未做跨平台抽象。
- 硬件编码（VAAPI/NVENC/QSV）未接入：开发机没有 `/dev/dri` 也没有 N 卡，
  接了也无法验证。架构上 `VideoEncoder` 是独立模块，后续可加后端。
- 不支持热插拔自动重连：拔线会以退出码 5 结束并保证文件完整。
- 长时间录制未做自动分段/滚动删除，只支持 `--duration`。
- 颜色空间未做 BT.601 → BT.709 矩阵转换（只做范围转换），HD 下可能有轻微色偏；
  如需精确色彩可后续接入 `sws_setColorspaceDetails`。
- 音频一旦打开失败即退出（提示加 `--no-audio`），不会静默降级为纯视频。

## 目录

```
src/           源码
  v4l2_source   V4L2 采集、格式协商、MJPEG 解码
  test_source   合成视频源（彩条 + 移动方块 + 可选噪声）
  video_encoder libx264 封装
  audio         ALSA 采集 / 合成音 / AAC 编码
  muxer         libavformat 封装、线程安全写入
  main          编排、信号、统计
scripts/verify.sh  端到端自检
docs/design.md     方案评估（选型对比与决策记录）
out/demo.mp4       合成源 5 秒示例
```
