# Windows C++：摄像头采集 → H.264 编码 → 录制 MP4

一个**可直接编译运行**的最小工程，用 Windows 自带的 **Media Foundation** 完成：

```
摄像头采集  →  帧转 NV12  →  H.264 编码  →  MP4 封装（存盘）
```

**零第三方依赖**：只用 Windows SDK 自带的库（`mfplat.lib` / `mfreadwrite.lib` / `mfuuid.lib` / `mf.lib`），
不需要 FFmpeg、不需要 OpenCV、不需要 vcpkg。

本机实测：MSVC 14.44 + Windows SDK 10.0.26100，`/W4` 零警告通过。

---

## 目录

- [1. 三条技术路线怎么选](#1-三条技术路线怎么选)
- [2. 整体管道](#2-整体管道)
- [3. 工程结构](#3-工程结构)
- [4. 编译与运行](#4-编译与运行)
- [5. 关键代码逐段讲解](#5-关键代码逐段讲解)
- [6. 命令行参数](#6-命令行参数)
- [7. 常见坑（按踩到概率排序）](#7-常见坑按踩到概率排序)
- [8. 本机实测记录](#8-本机实测记录)
- [9. 下一步可以怎么扩展](#9-下一步可以怎么扩展)

---

## 1. 三条技术路线怎么选

| 方案 | 依赖 | 优点 | 缺点 | 适用 |
|------|------|------|------|------|
| **Media Foundation**（本工程） | Windows 自带，零依赖 | 微软官方栈；自带 H.264 编码器 MFT；硬/软编可切；延迟低；不引入 LGPL/GPL 代码 | 只支持 Windows；API 偏啰嗦（COM、HRESULT） | Windows 桌面录制、监控、会议、屏幕/摄像头采集 |
| **FFmpeg**（libavdevice + libx264） | 需要预编译 dev 包（或自己编译） | 格式/编码器最全，跨平台，控制力强（GOP、CRF、preset） | 体积大；许可证要注意（libx264 是 GPL）；Windows 上摄像头走 `dshow`，路径要转义 | 跨平台、要精细控制编码参数、要录 MKV/FLV/RTMP |
| **OpenCV**（VideoCapture + VideoWriter） | opencv_world | 代码最短，几行出结果 | 底层还是 FFmpeg，参数不可控；摄像头枚举/格式控制弱；`VideoWriter` 的 `avc1` 依赖 OpenCV 自带 FFmpeg 是否带 x264 | 快速原型、算法验证 |

**结论**：纯 Windows 产品用 Media Foundation 最划算（本工程）；要跨平台或格式多样就上 FFmpeg。

<details>
<summary>OpenCV 版本（约 15 行，仅供对照）</summary>

```cpp
#include <opencv2/opencv.hpp>

int main() {
    cv::VideoCapture cap(0, cv::CAP_MSMF);          // Windows 上优先 MSMF(Media Foundation)
    if (!cap.isOpened()) return -1;
    cap.set(cv::CAP_PROP_FRAME_WIDTH, 1280);
    cap.set(cv::CAP_PROP_FRAME_HEIGHT, 720);
    cap.set(cv::CAP_PROP_FPS, 30);

    // fourcc 写 'avc1' 才会让 FFmpeg 后端去调 H.264 编码器；写 'H264' 有时会失败
    cv::VideoWriter writer("out.mp4", cv::VideoWriter::fourcc('a','v','c','1'), 30,
                           cv::Size(1280, 720));
    if (!writer.isOpened()) return -2;              // 多半是 OpenCV 的 FFmpeg 没编 x264

    cv::Mat frame;
    while (cap.read(frame)) {
        writer.write(frame);
        if (cv::waitKey(1) == 27) break;
    }
    return 0;   // VideoWriter 析构时自动收尾
}
```
</details>

<details>
<summary>FFmpeg 版本（命令行对照，注意 dshow 设备名要转义）</summary>

```bat
ffmpeg -f dshow -i video="XiaoMi USB 2.0 Webcam" -c:v libx264 -preset veryfast ^
       -b:v 4M -pix_fmt yuv420p -r 30 out.mp4
```
C++ 里就是 `avdevice_register_all()` + `av_find_input_format("dshow")` + `avcodec_send_frame` / `av_interleaved_write_frame`，
比 Media Foundation 多约 300 行胶水代码，但参数完全可控。
</details>

---

## 2. 整体管道

```
 ┌──────────────┐   MFEnumDeviceSources        ┌──────────────────┐
 │  UVC 摄像头   │ ──────────────────────────►  │  IMFActivate      │  枚举出来的设备
 └──────────────┘                              └────────┬─────────┘
                                                        │ ActivateObject
                                                        ▼
                                               ┌──────────────────┐
                                               │  IMFMediaSource   │
                                               └────────┬─────────┘
                                                        │ MFCreateSourceReaderFromMediaSource
                                                        ▼
                         ┌─────────────────────────────────────────────────┐
                         │  IMFSourceReader                                │
                         │  （请求 NV12/RGB32 时自动插入 Video Processor MFT │
                         │    做色彩转换 + 缩放，这就是"免费"的格式协商）    │
                         └────────────────────────┬────────────────────────┘
                                                  │ ReadSample → IMFSample
                                                  ▼
                                    ┌──────────────────────────┐
                                    │  SampleToNv12()          │  采集端已是 NV12 就只做行拷贝；
                                    │  RGB32 → NV12（BT.601/709）│  是 RGB32 才真转
                                    └────────────┬─────────────┘
                                                 │ Nv12Frame（stride 对齐到 16）
                                                 ▼
                         ┌─────────────────────────────────────────────────┐
                         │  IMFSinkWriter                                   │
                         │   AddStream(H.264 / size / fps / bitrate)        │
                         │   SetInputMediaType(NV12)                        │
                         │   BeginWriting → WriteSample → Finalize          │
                         │        └── 内部自动挂 Windows 自带的 H.264 编码器  │
                         │            MFT，并把码流封进 MP4（MPEG-4 Sink）    │
                         └────────────────────────┬────────────────────────┘
                                                  ▼
                                             out.mp4
```

三个要理解的点：

1. **Source Reader 会自动帮你转换格式**。摄像头原生可能是 MJPG / YUY2，你只要
   `SetCurrentMediaType(请求 NV12)`，Media Foundation 会在内部插 Video Processor MFT 完成解码 + 转换 + 缩放。
2. **Sink Writer 会自动帮你接编码器**。你给它"输出类型 = H.264"和"输入类型 = NV12"，
   它自己找到 H.264 编码器 MFT 和 MP4 封装 Sink。
3. **两者都用 100ns（100 纳秒）为单位的时间戳**，必须严格单调递增。

---

## 3. 工程结构

```
video-encode/
├── CMakeLists.txt          CMake 构建（链接 MF 系统库）
├── build.bat               一键编译（自动定位 VS 工具链 + cl.exe）
├── src/
│   ├── main.cpp            入口：参数解析、录制主循环、--list / --test / --input
│   ├── frame_source.h/.cpp 帧来源：摄像头设备 或 视频文件（统一 IMFSourceReader）
│   ├── frame_convert.h/.cpp NV12 帧容器；SampleToNv12；RGB32→NV12；测试图案生成
│   ├── h264_writer.h/.cpp  IMFSinkWriter 封装：H.264 编码 + MP4 封装
│   └── mf_helpers.h/.cpp   HRESULT 错误处理、UTF-8 转换、控制台输出
└── build/                  编译产物（gitignore）
    └── video_record.exe
```

分层的目的是让每个文件只讲一件事，方便对着本文件第 5 节读代码。

---

## 4. 编译与运行

### 4.1 环境要求

- **Visual Studio 2022**（Community / Professional / Enterprise / **Build Tools 都行**），勾选
  *"使用 C++ 的桌面开发"* 工作负载 → 带 MSVC 和 Windows 10/11 SDK。
- 不需要装任何第三方库。Windows 10/11 自带 Media Foundation 运行时。

> Windows **N 版**（媒体功能包被移除的版本）需要先安装
> *Media Feature Pack*，否则找不到 H.264 编码器，`MFCreateSinkWriterFromURL` 会返回
> `MF_E_TOPO_CODEC_NOT_FOUND`。

### 4.2 编译（二选一）

**方式 A：build.bat（推荐，双击/命令行都行）**

```bat
build.bat
```

脚本会用 `vswhere.exe` 自动找到 VS 安装路径 → 调 `vcvars64.bat` → `cl.exe` 编译，
产物在 `build\video_record.exe`。

**方式 B：CMake**

```bat
cmake -S . -B build-cmake -G "Visual Studio 17 2022" -A x64
cmake --build build-cmake --config Release
:: 产物（多配置生成器会多一层 Release 目录）
:: build-cmake\bin\Release\video_record.exe
```

### 4.3 运行

```bat
:: 1) 先看有哪些摄像头、支持什么格式
build\video_record.exe --list

:: 2) 录 10 秒（默认分辨率和帧率取摄像头原生值）
build\video_record.exe --output demo.mp4 --seconds 10

:: 3) 指定 1280x720@30、4Mbps
build\video_record.exe --width 1280 --height 720 --fps 30 --bitrate 4000000

:: 4) 没有摄像头？用测试图案验证整条编码管线
build\video_record.exe --test --seconds 5 --output test.mp4

:: 5) 把一个已有视频转码成 H.264 MP4
build\video_record.exe --input in.mkv --output out.mp4 --bitrate 5000000
```

录制过程中按 **Ctrl+C** 可以提前结束，程序会正常收尾，文件仍然能播放。

> 如果启动时看到 `[环境提示] 当前进程权限受限：完整性级别 Low(0x1000)...`，说明当前终端是
> 低权限/沙箱进程，**摄像头一定打不开**（后面会报 `0x80070005`）。请换一个普通桌面终端再运行，
> 用 `whoami /groups | findstr Mandatory` 确认是 `Medium` 而不是 `Low`。

---

## 5. 关键代码逐段讲解

### 5.1 初始化：COM + Media Foundation

Media Foundation 必须在 `MFStartup` 之后使用，而且推荐用 **MTA**（多线程公寓）：

```cpp
// src/main.cpp —— MfSession
MF_CHECK(CoInitializeEx(nullptr, COINIT_MULTITHREADED));   // 必须是 MTA
MF_CHECK(MFStartup(MF_VERSION));                            // 完整版（不是 MFSTARTUP_LITE）
...
MFShutdown();
CoUninitialize();
```

顺序不能反，而且**所有 MF 对象要先析构，再 `MFShutdown`**（本工程用 RAII 保证：
`MfSession` 是局部变量，`FrameSource` / `H264FileWriter` 在它之前作用域结束）。

### 5.2 枚举摄像头

```cpp
// src/frame_source.cpp —— EnumerateCameras()
ComPtr<IMFAttributes> attributes;
MFCreateAttributes(&attributes, 1);
attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                    MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);

IMFActivate** devices = nullptr;
UINT32 count = 0;
MFEnumDeviceSources(attributes.Get(), &devices, &count);   // 注意：数组和元素都要释放
// 每个 devices[i] 用 GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME) 取名字
```

### 5.3 打开设备 + Source Reader + 格式协商

```cpp
// src/frame_source.cpp —— OpenDevice()
ComPtr<IMFMediaSource> source;
activate->ActivateObject(IID_PPV_ARGS(&source));            // ← 最常见失败点，见第 7 节

ComPtr<IMFAttributes> readerAttributes;
MFCreateAttributes(&readerAttributes, 1);
// 允许自动插入 Video Processor MFT（Win8+）：请求 NV12 / 缩放都靠它
readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);

MFCreateSourceReaderFromMediaSource(source.Get(), readerAttributes.Get(), &reader_);
reader_->SetStreamSelection(ALL_STREAMS, FALSE);            // 只要第一路视频流
reader_->SetStreamSelection(FIRST_VIDEO_STREAM, TRUE);
```

然后按优先级请求输出格式，失败就退到下一个：

```cpp
// src/frame_source.cpp —— Negotiate()
// NV12（编码器直接吃，最省 CPU） → RGB32（兼容性最好，方便画 OSD） → 原生分辨率兜底
std::vector<Candidate> candidates = {
    {MFVideoFormat_NV12,  width, height, fps},
    {MFVideoFormat_RGB32, width, height, fps},
    {MFVideoFormat_NV12,  nativeWidth, nativeHeight, nativeFps},
    {MFVideoFormat_RGB32, nativeWidth, nativeHeight, nativeFps},
};
for (auto& c : candidates) {
    auto type = MakeVideoType(c.subtype, c.width, c.height, c.fps);
    if (SUCCEEDED(reader_->SetCurrentMediaType(FIRST_VIDEO_STREAM, nullptr, type.Get()))) break;
}
reader_->GetCurrentMediaType(FIRST_VIDEO_STREAM, &current);  // 回读真正协商出来的格式
```

> 摄像头大多数原生格式是 **MJPG / YUY2**，直接请求 NV12 一般都能成功（内部帮你解码转换）。
> 如果某台设备不认，代码会自动退到 RGB32，再不行就用原生分辨率。

### 5.4 读一帧

```cpp
// src/frame_source.cpp —— ReadFrame()
DWORD streamIndex = 0, flags = 0;
LONGLONG timestamp = 0;
ComPtr<IMFSample> sample;
reader_->ReadSample(FIRST_VIDEO_STREAM, 0, &streamIndex, &flags, &timestamp, &sample);

if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { /* 设备被拔掉 / 文件读完 */ }
if (!sample) { /* 空包(stream tick)，继续读下一帧 */ }
// timestamp 单位 100ns，是驱动/文件给的真实时间
```

### 5.5 帧 → NV12（只有 RGB32 才需要真转）

```cpp
// src/frame_convert.cpp —— SampleToNv12()
ComPtr<IMFMediaBuffer> buffer;
sample->ConvertToContiguousBuffer(&buffer);      // 关键：MF 的采样可能是分散的

// 用 IMF2DBuffer::Lock2D 拿到"真实行宽"，这是不花屏的关键（见第 7 节）
IMF2DBuffer* buffer2d;
buffer.As(&buffer2d);
BYTE* scan0 = nullptr;
LONG stride = 0;
buffer2d->Lock2D(&scan0, &stride);               // stride 可能大于 width！
```

RGB32 → NV12 用的是 BT.601 / BT.709 limited range 整数系数，色度做 2x2 平均：

```cpp
// Y = (66R + 129G + 25B) >> 8 + 16        (BT.601)
// Y = (47R + 157G + 16B) >> 8 + 16        (BT.709)
// U = (-38R - 74G + 112B) >> 8 + 128      (BT.601)
// V = (112R - 94G - 18B) >> 8 + 128       (BT.601)
```

**为什么矩阵要分开？** Windows 的 Video Processor 做 YUV↔RGB 时，SD（≤576p）用 BT.601、
HD（≥720p）用 BT.709。你自己把 RGB 转回 NV12 时如果系数对不上，颜色会明显偏（实测 PSNR
从 66 dB 掉到 37 dB，肉眼可见发闷）。本工程用 `--colorspace auto` 按高度自动选，
和系统行为保持一致。**默认走 NV12 路径，则根本不做这次转换，也就没有这个问题。**

### 5.6 编码 + 封装：Sink Writer 一条龙

```cpp
// src/h264_writer.cpp —— Open()
MFCreateSinkWriterFromURL(L"out.mp4", nullptr, nullptr, &writer_);   // 由扩展名决定封装

// ① 输出类型：H.264 + 分辨率 + 帧率 + 码率
ComPtr<IMFMediaType> outType;
MFCreateMediaType(&outType);
outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
outType->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, width, height);
MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, fps, 1);
MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
writer_->AddStream(outType.Get(), &streamIndex_);

// ② 输入类型：未压缩 NV12，stride 要和实际数据一致
MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE, width, height);
inType->SetUINT32(MF_MT_DEFAULT_STRIDE, stride);
writer_->SetInputMediaType(streamIndex_, inType.Get(), nullptr);

writer_->BeginWriting();
```

逐帧写：

```cpp
// src/h264_writer.cpp —— WriteFrame()
MFCreateMemoryBuffer(byteSize, &buffer);
buffer->Lock(&dst, nullptr, nullptr);
memcpy(dst, frame.data.data(), byteSize);
buffer->Unlock();
buffer->SetCurrentLength(byteSize);

MFCreateSample(&sample);
sample->AddBuffer(buffer.Get());
sample->SetSampleTime(time);          // 100ns，必须严格单调递增
sample->SetSampleDuration(duration);
writer_->WriteSample(streamIndex_, sample.Get());
```

收尾（**绝对不能忘**）：

```cpp
// src/h264_writer.cpp —— Finalize()
writer_->Finalize();   // 冲出编码器残余帧 + 把 MP4 的 moov box 写回文件头
```

### 5.7 时间戳：最容易出错的一块

```cpp
// src/main.cpp —— RunRecord() 主循环
LONGLONG time;
if (deviceTime >= 0) {                      // 优先用输入的真实时间戳
    if (firstDeviceTime < 0) firstDeviceTime = deviceTime;
    time = deviceTime - firstDeviceTime;    // 重定位到从 0 开始
} else {
    time = frameIndex * frameDuration;      // 没有时间戳就自己算
}
if (time <= lastTime) time = lastTime + frameDuration;   // 强制严格递增
```

- 单位是 **100ns**：`1 秒 = 10,000,000`，`30fps` 一帧 = `333333`。
- 发给编码器的**必须严格递增**，否则报错或播放错乱。
- 用输入的真实时间戳（而不是"帧号 × 帧间隔"）才能在丢帧、可变帧率时保持音画/时间正确。

---

## 6. 命令行参数

| 参数 | 说明 | 默认 |
|------|------|------|
| `--list` | 列出摄像头及其支持的格式 | — |
| `--device <n>` | 摄像头序号 | `0` |
| `--input <file>` | 从视频文件转码，不打开摄像头 | — |
| `--output <file>` | 输出文件（扩展名决定封装：`.mp4`/`.m4v`） | `record.mp4` |
| `--seconds <n>` | 录制时长；`0` = 一直录到 Ctrl+C | `0` |
| `--width` / `--height` | 分辨率（必须是偶数，NV12 要求） | 输入原生 |
| `--fps <n>` | 帧率 | 输入原生 |
| `--bitrate <bps>` | 码率 | 约 `宽×高×fps/8`，钳在 1.5–40 Mbps |
| `--hw` | 允许硬件 H.264 编码器（QSV/NVENC/AMF） | 关（软件编码） |
| `--rgb32` | 优先请求 RGB32（要自己画 OSD 时用） | 关（优先 NV12） |
| `--colorspace auto\|bt601\|bt709` | RGB32→NV12 的矩阵 | `auto` |
| `--test` | 不用摄像头，用测试图案验证编码管线 | 关 |
| `--diag` | 一键诊断（进程权限/相机隐私/MF 激活/DirectShow 对照），并写出 `video_diag.txt` | 关 |

---

## 7. 常见坑（按踩到概率排序）

### ① `ActivateObject` 返回 `0x80070005 拒绝访问`（最高频）

程序枚举得到设备，但一打开就 `E_ACCESSDENIED`。真实原因通常是下面几种，按顺序排查：

| 原因 | 怎么确认 | 怎么解决 |
|------|----------|----------|
| **进程权限受限**：完整性级别是 Low、或用了受限令牌（restricted token）、或在 AppContainer / 沙箱 / 服务里跑 | 程序启动时会打印 `[环境提示] ... 完整性级别 Low(0x1000)，受限令牌(N 个限制 SID)`；也可自己执行 `whoami /groups \| findstr Mandatory` | **从普通桌面窗口运行**（开始菜单打开 Windows Terminal，或资源管理器里双击 exe）。有些 IDE / Agent 工具 / 沙箱环境会把子进程降到 Low 完整性，里面直接跑必然失败 |
| 摄像头被别的程序占用 | 钉钉/腾讯会议/微信/OBS/浏览器是否开着 | 退出占用程序；代码里可加 `MF_DEVSOURCE_ATTRIBUTE_FRAMESERVER_SHARE_MODE = 1` 请求共享模式 |
| 相机隐私设置关闭 | 设置 → 隐私和安全性 → 相机 → "让桌面应用访问相机" | 打开 |
| 设备被禁用/驱动异常 | 设备管理器 → 成像设备 | 启用/重装驱动 |

> **为什么 Low 完整性一定打不开**：Windows 的相机访问要经过「相机帧服务器」（Frame Server）做权限仲裁，
> 它会拒绝低完整性进程和受限令牌进程。这类进程连 DirectShow 也会报
> `Unable to BindToObject`，所以别把它当成摄像头坏了。

**对照测试**（能区分"设备问题"和"进程权限问题"）：

```bat
whoami /groups | findstr Mandatory
:: Medium Mandatory Level -> 正常；Low Mandatory Level -> 换普通终端再试

ffmpeg -f dshow -i video="你的设备名" -frames:v 1 test.png
```

在**普通终端**里 DirectShow 能出图而 Media Foundation 不行 → 占用/Privacy 问题；
两边都不行 → 设备或驱动问题。

### ② 忘了 `Finalize()` → 录出来的 mp4 打不开

MP4 的索引（moov box）在 `Finalize` 时才写回。程序崩溃、被强杀、忘记调用，
都会留下一个 0 字节或无法 seek 的文件。**Ctrl+C 的处理一定要走正常收尾路径**
（本工程用 `SetConsoleCtrlHandler` 置标志位，主循环退出后调用 `Finalize`）。

### ③ 行宽（stride）不对 → 画面斜条纹花屏

摄像头/解码器给的 buffer 行宽常常大于 `width`（对齐到 32/64 字节）。
**永远不要假设 `stride == width`**，要用 `IMF2DBuffer::Lock2D` 拿真实行宽再逐行拷贝。
本工程 `SurfaceLock` 就是干这个的，并且兼容 `stride < 0`（底朝上的 RGB 图）。

### ④ 时间戳错误 → 播放快进、卡顿、编码器报错

- 单位搞错（当成毫秒）→ 时长差 10000 倍。
- 没有严格单调递增 → `WriteSample` 返回 `MF_E_INVALIDREQUEST` 或播放器跳帧。
- 从驱动时间戳原样透传但没减去首帧 → 文件开头有巨大空白。

### ⑤ NV12 宽高必须是偶数

色度是 2x2 下采样，奇数宽高会花屏/直接失败。本工程对奇数分辨率直接报错并提示换偶数。

### ⑥ 颜色发灰 / 偏色（只在 RGB32 路径出现）

见 5.5：系统 Video Processor 在 HD 用 BT.709，你转回 NV12 却用 BT.601 → 偏色。
优先用 NV12 直通；必须 RGB32 时用 `--colorspace` 对齐。

### ⑦ 编码器找不到：`MF_E_TOPO_CODEC_NOT_FOUND`

Windows N 版没装 Media Feature Pack；或系统被精简过（某些 ghost 镜像删了 MF 组件）。

### ⑧ 硬件编码器不是总能开

`--hw`（`MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS`）只是"允许"，实际用不用取决于
GPU 驱动是否提供 H.264 编码 MFT。开不出来时会自动回落到软件编码，不影响产物。

### ⑨ Sink Writer 默认会"节流"

`WriteSample` 在编码器跟不上时会阻塞（防止内存爆掉），所以实时录制不需要自己限速；
如果要离线快速编码，可以设 `MF_SINK_WRITER_DISABLE_THROTTLING = TRUE`，但要自己处理积压。

### ⑩ 想同时录音

还需要另外采集音频（WASAPI loopback / `IMFSourceReader` 的音频设备），
用 `AddStream(AAC)` 加一路，然后 `WriteSample` 写音频流。注意两条流时间戳要共用同一个时钟。

---

## 8. 本机实测记录

环境：Windows，MSVC 14.44.35207，Windows SDK 10.0.26100，ffmpeg 9.0.2（仅用于校验产物）。

| 场景 | 命令 | 结果 |
|------|------|------|
| 编译 | `build.bat` | ✅ 成功，`/W4` 零警告 |
| 合成源编码 | `--test --seconds 3` | ✅ 90 帧，`h264 / Constrained Baseline / 1280x720 / yuv420p / 30fps / 3.000s` |
| 1080p + 硬件编码 | `--test --seconds 2 --width 1920 --height 1080 --hw` | ✅ 60 帧，编码 87 fps |
| 480p | `--test --seconds 2 --width 640 --height 480` | ✅ 60 帧 |
| 文件转码（NV12 直通） | `--input test_pattern.mp4` | ✅ 90 帧，与源逐帧对比 **PSNR 66.4 dB** |
| 文件转码（RGB32 路径） | `--input test_pattern.mp4 --rgb32` | ✅ 90 帧，**PSNR 37.4 dB**（多一次 YUV→RGB→YUV，符合预期） |
| 帧率/码率覆盖 | `--input ... --fps 25 --bitrate 8000000` | ✅ 25fps / 75 帧 / 3.000s |
| 设备枚举 | `--list` | ✅ 正确列出 `XiaoMi USB 2.0 Webcam` 及符号链接 |
| 真实摄像头录制 | `--seconds 5` | ⚠️ 见下方说明 |

> **关于真实摄像头录制这一步**：本工程的开发/验证环境是 **Low 完整性级别 + 受限令牌** 的受限执行环境
> （Agent 工具链的沙箱会把子进程降到 Low IL，实测 `完整性级别 Low(0x1000)，受限令牌(4 个限制 SID)`）。
> Windows 的相机访问要经「相机帧服务器」仲裁，**Low IL / 受限令牌进程一律被拒**，所以
> `ActivateObject` 返回 `0x80070005 拒绝访问`；而**枚举设备是正常的**，容易误判成"摄像头坏了"。
> 程序现在会自己打印这个环境提示，见第 7 节 ①。
>
> 同一台机器上：设备管理器状态 OK、相机隐私设置 Allow、以正常权限用 DirectShow 抓帧能出图，
> 说明是**运行环境权限**而不是代码/驱动问题。
> 请从**普通桌面窗口**（开始菜单 → Windows Terminal，或资源管理器里双击 exe）运行
> `build\video_record.exe --seconds 5` 即可正常录制。
> 如果普通终端里仍报 `E_ACCESSDENIED`，按第 7 节 ① 的几条逐一排查。

另外，`--input` 路径提供了一个不依赖摄像头的完整验证方式：它走的是同一套
`IMFSourceReader → IMFSample → SampleToNv12 → IMFSinkWriter` 代码，只是设备激活那一步换成了打开文件。

---

## 9. 下一步可以怎么扩展

1. **加音频**：WASAPI loopback（系统声）或麦克风采集 → `AddStream(MFMediaType_Audio, AAC)`，
   用同一个 QPC 时钟算时间戳。
2. **实时预览**：D3D11 + `IMFMediaEngine`/EVR，把同一帧同时画到窗口和编码器（共享纹理，零拷贝）。
3. **画 OSD**（时间戳、水印、框）：用 `--rgb32` 拿 RGB32 帧，在内存里画完再转 NV12；
   或者用 D2D/D3D11 渲染到共享纹理。
4. **编码参数（GOP/profile/level/CBR-VBR）**：`SetInputMediaType` 之后拿 `ICodecAPI`
   设置 `CODECAPI_AVEncMPVGOPSize`（关键帧间隔）、`CODECAPI_AVEncCommonRateControlMode`、
   `CODECAPI_AVEncH264CABACEnable` 等。
5. **零拷贝优化**：用 `MFCreate2DMediaBuffer`/`MFCreateVideoSampleFromSurface` 预分配缓冲池，
   省掉每帧一次 memcpy（1080p30 约 186 MB/s 的拷贝量）。
6. **分段录制 / 断连续录**：写成 fragmented MP4（`MF_TRANSCODE_CONTAINERTYPE` 相关属性）
   或按时间切文件，崩溃也能留住已录内容。
7. **多路摄像头 / 采集卡**：`FrameSource` 已经是独立的类，开多个实例即可；
   注意 USB 带宽上限（720p30 的 MJPG 和多路 YUY2 差别很大）。
8. **MKV/TS 封装**：把 `MFCreateSinkWriterFromURL` 的扩展名换成 `.ts`，或直接用
   `IMFMediaSink` 自定义。

---

## 附：License

示例代码可自由使用/修改，无任何担保。
