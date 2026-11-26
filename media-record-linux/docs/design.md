# Linux 视频采集 → H.264 编码 → 本地文件：方案评估

> 目标：C++ 程序，从摄像头采集 → H.264 编码 → 落地为本地文件。
> 本文只做方案评估与设计决策，不含实现代码。

## 1. 环境勘察（本机实测）

| 项目 | 实测结果 |
|---|---|
| 系统 | Deepin 20.9 (Debian 10 系)，kernel 5.15.77，x86_64 |
| 编译器 | g++ 8.3.0（支持 C++17）；有 make、gdb；**无 cmake** |
| 摄像头 | Realtek USB Camera `0bda:57b5`，`uvcvideo` 已加载，sysfs 有 `video0`(81:0)、`video1`(81:1) |
| `/dev` 节点 | **缺失**：当前 shell 的 `/dev` 是私有 tmpfs，且无 `CAP_MKNOD`（mknod 返回 EPERM），故本沙箱内无法真机采集 |
| 显卡 | Intel HD 5500 + AMD Mars，**无 `/dev/dri`** → VAAPI 不可用；无 NVIDIA → 无 NVENC；无 QSV |
| FFmpeg | 4.4.2，`ffmpeg/ffprobe` 可用；`libavcodec/format/util/swscale/swresample/device` 的 **dev 包已装**，pkg-config 正常，头文件在 `/usr/include/x86_64-linux-gnu/` |
| 编码器 | ffmpeg 编译时 `--enable-libx264`，`libx264` 运行时存在；x264 头文件未装（不影响，走 libavcodec 即可） |
| 磁盘 | `/home` 剩余 31G |

**结论：纯软件 x264 是唯一可靠路径；硬件编码只能作为「设计上可选、当前不可用」的扩展位。**
真实采集需在正常桌面会话（有 `/dev/video0`）验证；本沙箱内用「合成测试源」验证编码/封装链路。

## 2. 需求拆解

```
 [摄像头 V4L2] → [可选: MJPEG 解码] → [像素格式转换 swscale] → [x264 编码] → [封装 MP4] → [本地文件]
```

隐含的工程需求（不是「能跑」就行）：
1. 设备与格式协商：分辨率/帧率/像素格式要有枚举能力，选不到就降级并明确报错；
2. 时间戳正确：否则播放器帧率飘、音画不同步、MP4 时间轴出错；
3. 背压与丢帧：编码跟不上时不能无限堆积内存，要有策略；
4. 优雅退出：Ctrl-C / 异常退出后文件仍可播放（moov 写入）；
5. 资源清理：V4L2 缓冲 unmap、`STREAMOFF`、设备关闭，可重复启动；
6. 可观测：实时 fps、码率、丢帧数、错误原因。

## 3. 候选方案对比

| 方案 | 采集 | 编码 | 封装 | 代码量 | 控制力 | 依赖 | 评价 |
|---|---|---|---|---|---|---|---|
| **A. 全 FFmpeg 高层 API** | libavdevice `v4l2` | libavcodec | libavformat | ~150 行 | 中 | ffmpeg dev | 最快出活；但格式/缓冲/丢帧策略被 libavdevice 黑盒化，异常难调 |
| **B. V4L2 直采 + libavcodec + libavformat** ⭐ | 自己 ioctl/MMAP | libavcodec(x264) | libavformat | ~800 行 | 高 | ffmpeg dev + videodev2.h | 推荐：采集可控、封装不用自己写 |
| C. V4L2 + x264 裸 API + 自写 MP4 | 自己 | libx264 | 自己写 | ~1500 行 | 最高 | x264-dev | MP4 封装要自己实现（stbl/stsc/stco…），性价比低 |
| D. 硬件编码 VAAPI/NVENC/QSV | 自己 | vaapi/nvenc | libavformat | ~1000 行 | 高 | 驱动+dev | 本机无 `/dev/dri`、无 N 卡，**当前不可用**；适合作为可选后端 |
| E. 管道调 `ffmpeg` CLI / OpenCV `VideoWriter` | 外部进程 | 外部 | 外部 | ~50 行 | 低 | ffmpeg / opencv | 原型可用；延迟、失败恢复、参数透传都别扭，不算「用 C++ 实现」 |

**选 B。** 理由：
- 采集层是坑最多、也最需要控制的地方（格式协商、缓冲区、超时、掉线），必须自己写；
- 编码直接用 `libavcodec` 调 `libx264`，不必自己搭 x264 参数与 Annex-B 处理；
- 封装交给 `libavformat`——它自动完成 Annex-B → avcC 的转换和 MP4 索引，崩溃风险远小于手写封装；
- 不引入 OpenCV（体积大、参数受限）和子进程管道（不可控）。

## 4. 推荐架构

```
src/
├── main.cpp            命令行解析、信号处理、主循环编排
├── options.{h,cpp}     参数定义与校验
├── log.h               分级日志
├── source.h            采集源抽象接口 (open/read_frame/close)
├── v4l2_source.{h,cpp} V4L2 实现（MMAP、格式协商、MJPEG 解码）
├── test_source.{h,cpp} 合成源（testsrc/YUV 文件），用于无摄像头环境自测
├── encoder.{h,cpp}     libx264 封装（NV12/YUV420P、码控、EOS flush）
├── muxer.{h,cpp}       libavformat 输出（mp4/mkv/h264 裸流、faststart）
└── frame_queue.h       有界队列 + 丢帧策略
Makefile                pkg-config 构建（不依赖 cmake）
```

**线程模型（v1 建议单线程 + 一处背压）**：
- 主线程：`DQBUF → 转换 → send_frame → receive_packet → write`；
- v4l2 侧 4 个 MMAP 缓冲，编码跟不上就自然积压 → 队列超阈值时丢最旧帧并计数；
- v2 可选：采集线程 / 编码线程 / 写盘线程 + 有界队列（x264 自身已多线程，先不要过度设计）。

**关键参数**：
- 编码器：`libx264`，preset `veryfast`（1080p 实时）或 `ultrafast`（弱 CPU 兜底），`tune zerolatency`（低延迟场景）；
- 默认 `1280x720@30`、码率 2.5 Mbps、`g=fps*2`、`bframes=0`（可配）；
- 像素格式：优先设备 NV12（零拷贝直喂），否则 YUYV→sws_scale，MJPEG→先解码；
- 输出：MP4 + `movflags=+faststart`；也支持 `.mkv`（断电安全）与 `.h264`（裸流）。

## 5. 技术坑位清单（实现时逐条处理）

1. **格式协商**：`VIDIOC_ENUM_FMT/FRAMESIZES/FRAMEINTERVALS` 枚举；按 `NV12 → YUYV → MJPEG` 优先级尝试，失败则回退到设备默认并打日志。提供 `--list-formats`。
2. **MJPEG-only 摄像头**（很常见，尤其 USB2 高分辨率）：必须带 MJPEG 解码回路，用 `avcodec` 的 mjpeg 解码器；UVC 每缓冲通常是一整帧 JPEG。
3. **V4L2 细节**：`REQBUFS` 4 个、`QUERYBUF`+`mmap`、`QBUF` 全部；`DQBUF` 处理 `EAGAIN`（配 `poll()` 超时）与 `EINTR`；退出时 `STREAMOFF`、`munmap`、`REQBUFS(0)`、`close`。
4. **时间戳**：用 `buf.timestamp`（CLOCK_MONOTONIC）换算 pts（timebase 1/90000），首帧对齐 0；**不要用 `gettimeofday` 打点**，会抖。设备热插拔/重连导致时间戳跳变时要重置基准。
5. **编码器初始化**：若封装要求全局头（MP4 需要），设 `AV_CODEC_FLAG_GLOBAL_HEADER`，让 libavformat 生成 avcC；`ctx->framerate` 与 `time_base` 都要设对。
6. **EOS 与退出**：先 `send_frame(NULL)` 再循环 `receive_packet`，之后 `av_write_trailer`——漏掉就会丢尾帧、moov 缺失导致文件不可播。
7. **信号**：`SIGINT/SIGTERM` 用 `sig_atomic_t` 置位；阻塞在 `poll()` 上时用 `self-pipe`/短超时唤醒，别在信号处理函数里做清理。
8. **背压/丢帧**：采集侧队列上限（如 8 帧），超限丢最旧帧并计数；`--drop-policy=drop|block`。
9. **异常**：`ENODEV`（拔线）→ 收尾写 trailer 后正常退出；`ENOSPC`（磁盘满）→ 停止并报错；所有 ioctl 失败打印 `errno` 文本。
10. **FFmpeg 版本兼容**：主机是 4.4，避免被删 API（`av_register_all` 等）；编码参数走 `av_opt_set` 的 `priv_data`，以便将来迁到 5.x/6.x 少改代码。

## 6. 验证方案

| 层级 | 方法 | 通过标准 |
|---|---|---|
| 构建 | `make` | 零警告（`-Wall -Wextra`），无未定义符号 |
| 编码链路 | `--source test --duration 5 --out /tmp/t.mp4` | 文件生成；`ffprobe` 显示 h264 / 正确分辨率 / ≈5s / 帧数≈150 |
| 画面正确 | `ffmpeg -i t.mp4 -frames:v 1 frame.png` 肉眼查看 | 测试图案无花屏、无绿边（像素格式/stride 正确） |
| 参数化 | 多组 分辨率/帧率/码率/preset | 码率与 GOP 符合预期 |
| 异常路径 | 输出到只读目录、`SIGINT` 中断、假设备路径 | 有明确错误信息；中断文件仍可播 |
| 真机（用户侧） | `--list-formats` → `--duration 10` | 设备格式被正确枚举；录出的 MP4 可播、fps 稳定 |

## 7. 工作量与风险

- 工作量：约 800–900 行 C++17 + Makefile；一轮实现 + 一轮验证。
- 风险：
  - 中：摄像头可能只支持 MJPEG（已纳入设计，含解码路径）；
  - 中：本沙箱无 `/dev/video*`，真机路径只能由用户侧验证（我会把自检与日志做足）；
  - 低：x264 在弱 CPU 上跑 1080p30 可能掉帧 → 提供 `--preset/--bitrate` 与掉帧统计，默认 720p；
  - 低：FFmpeg 4.4 与新版 API 差异 → 只在 4.4 上验证，代码保留升级余地。

## 8. 需求确认（已定稿）

| 项 | 结论 |
|---|---|
| 封装 | MP4（`+faststart`）；顺带支持 `.mkv` / `.h264` |
| 音频 | 需要，且要求音视频同步 → ALSA 采集 + AAC-LC |
| 默认参数 | 720p30 / 2.5 Mbps / veryfast |

## 9. 实施结果（与评估的差异）

1. **音频采集改用 libavdevice 的 `alsa` 输入设备**，而不是直接链 `libasound`。
   原因：本机没有 `libasound2-dev`（无 root 可装），而 ffmpeg 自带 ALSA 输入，
   实测能正常采到麦克风（mean −26 dB）。少一个系统依赖，构建更省事。
2. **发现并处理了一个时钟纪元问题**：`alsa` 输入设备输出的 pts 基于 REALTIME，
   V4L2 基于 MONOTONIC，两者相差约 56 年。若不归一化，音频样本会被误判为
   "录制起点之前"而全部丢弃（表现为 MP4 里没有音轨、AAC `Qavg: nan`）。
   处理方式：首包时比较 pts 更接近哪个时钟，算出纪元差后统一到 MONOTONIC。
3. **线程模型**：视频采集+编码在主线程，音频采集+编码+写入在独立线程，
   封装层加互斥锁。比评估里的"单线程 poll 多路"更简单，也避免了编码阻塞
   导致的 ALSA 溢出。
4. **t0 取首帧视频时间戳**，而不是进程启动时间，避免设备预热阶段的时间被算进
   文件开头（否则首帧会被压到 0 附近并产生异常抖动）。

### 实测结果

| 项目 | 结果 |
|---|---|
| 720p30 噪声压测 | 30.0 fps，2.38 Mbps，编码占用 13% |
| 1080p30 静态 | 30.0 fps（真实画面开销更高，弱机建议 ultrafast） |
| 30s 音视频时长差 | 46 ms（AAC priming），无累积漂移 |
| 视频帧间隔 | 33.3 ms 恒定 |
| 麦克风 | 录制后 volumedetect −25.9 dB / −6.7 dB |
| 内存/UB | ASan + UBSan 三种场景无报错 |
| 端到端自检 | `scripts/verify.sh` 16 项全部通过 |
