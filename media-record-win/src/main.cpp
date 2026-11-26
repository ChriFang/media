// 摄像头采集 -> H.264 编码 -> 存 MP4 的完整示例（Windows / Media Foundation / C++17）
//
// 用法：
//   video_record --list                          列出摄像头和它支持的格式
//   video_record --output out.mp4 --seconds 10   录 10 秒
//   video_record --device 0 --width 1280 --height 720 --fps 30 --bitrate 4000000
//   video_record --input in.mp4 --output out.mp4 不用摄像头，直接把一个视频转码
//   video_record --test --seconds 5              不用摄像头，用测试图案验证编码管线
//
// 按 Ctrl+C 提前结束（文件仍然可以正常播放）。

#include "dshow_probe.h"
#include "frame_convert.h"
#include "frame_source.h"
#include "h264_writer.h"
#include "mf_helpers.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// Ctrl+C
// ---------------------------------------------------------------------------
constexpr const char* kToolVersion = "1.1";

volatile LONG g_interrupt = 0;

BOOL WINAPI OnConsoleCtrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        InterlockedExchange(&g_interrupt, 1);
        return TRUE;
    }
    return FALSE;
}

bool Stopped() {
    return InterlockedCompareExchange(&g_interrupt, 0, 0) != 0;
}

// ---------------------------------------------------------------------------
// Media Foundation 生命周期：CoInitializeEx -> MFStartup ... MFShutdown -> CoUninitialize
// ---------------------------------------------------------------------------
class MfSession {
public:
    MfSession() {
        MF_CHECK(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        MF_CHECK(MFStartup(MF_VERSION));
    }

    ~MfSession() {
        MFShutdown();
        CoUninitialize();
    }

    MfSession(const MfSession&) = delete;
    MfSession& operator=(const MfSession&) = delete;
};

// RGB32 -> NV12 用的色彩矩阵：auto 按分辨率选（HD 用 BT.709，SD 用 BT.601）
enum class ColorChoice { kAuto, kBt601, kBt709 };

// ---------------------------------------------------------------------------
// 命令行参数
// ---------------------------------------------------------------------------
struct Options {
    bool list = false;
    bool test = false;
    bool hardware = false;
    bool rgb32 = false;
    bool diag = false;
    ColorChoice colorspace = ColorChoice::kAuto;
    bool help = false;
    int device = 0;
    int seconds = 0;    // 0 = 一直录到 Ctrl+C
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t fps = 0;
    uint32_t bitrate = 0;
    std::wstring input;   // 非空表示从文件转码，而不是摄像头
    std::wstring output = L"record.mp4";
};

void InitConsole() {
    // 源码是 UTF-8，控制台也切到 UTF-8，中文才不会花。
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
}

void PrintUsage() {
    ConsoleOutLine("摄像头采集 -> H.264 编码 -> MP4 录制示例 (Media Foundation)");
    ConsoleOutLine("");
    ConsoleOutLine("用法：video_record.exe [选项]");
    ConsoleOutLine("");
    ConsoleOutLine("  --list                 列出所有摄像头及其支持的格式");
    ConsoleOutLine("  --device <n>           摄像头序号，默认 0（用 --list 查看）");
    ConsoleOutLine("  --input <file>         从视频文件转码（不打开摄像头）");
    ConsoleOutLine("  --output <file>        输出文件，默认 record.mp4");
    ConsoleOutLine("  --seconds <n>          录制时长（秒），默认一直录到 Ctrl+C");
    ConsoleOutLine("  --width <n>            宽，默认取输入原生分辨率");
    ConsoleOutLine("  --height <n>           高，默认取输入原生分辨率");
    ConsoleOutLine("  --fps <n>              帧率，默认取输入原生帧率");
    ConsoleOutLine("  --bitrate <bps>        码率，默认按分辨率估算（约 0.125 bit/像素）");
    ConsoleOutLine("  --hw                   允许使用硬件 H.264 编码器");
    ConsoleOutLine("  --rgb32                先请求 RGB32 输出（便于自己画 OSD，多一次 CPU 转换）");
    ConsoleOutLine("  --colorspace <name>    RGB32 转 NV12 用的矩阵：auto(默认)/bt601/bt709");
    ConsoleOutLine("  --test                 不打开摄像头，用测试图案验证编码管线");
    ConsoleOutLine("  --diag                 一键诊断（权限/隐私/Media Foundation/DirectShow），并写出 video_diag.txt");
    ConsoleOutLine("  -h, --help             显示本帮助");
    ConsoleOutLine("");
    ConsoleOutLine("示例：");
    ConsoleOutLine("  video_record.exe --list");
    ConsoleOutLine("  video_record.exe --output D:\\video\\demo.mp4 --seconds 10");
    ConsoleOutLine("  video_record.exe --width 1280 --height 720 --fps 30 --hw");
    ConsoleOutLine("  video_record.exe --input in.mkv --output out.mp4 --bitrate 5000000");
}

bool ParseUint32(const wchar_t* text, uint32_t* value) {
    if (text == nullptr || *text == L'\0') return false;
    wchar_t* end = nullptr;
    const unsigned long parsed = wcstoul(text, &end, 10);
    if (end == text || *end != L'\0') return false;
    *value = static_cast<uint32_t>(parsed);
    return true;
}

bool ParseArgs(int argc, wchar_t** argv, Options* options) {
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];

        auto requireValue = [&](const wchar_t* name) -> const wchar_t* {
            if (i + 1 >= argc) {
                throw std::runtime_error(std::string("选项缺少参数：") + ToUtf8(name));
            }
            return argv[++i];
        };

        if (arg == L"--help" || arg == L"-h") {
            options->help = true;
        } else if (arg == L"--list") {
            options->list = true;
        } else if (arg == L"--test") {
            options->test = true;
        } else if (arg == L"--diag") {
            options->diag = true;
        } else if (arg == L"--hw") {
            options->hardware = true;
        } else if (arg == L"--rgb32") {
            options->rgb32 = true;
        } else if (arg == L"--colorspace") {
            const std::wstring value = requireValue(L"--colorspace");
            if (value == L"auto") {
                options->colorspace = ColorChoice::kAuto;
            } else if (value == L"bt601") {
                options->colorspace = ColorChoice::kBt601;
            } else if (value == L"bt709") {
                options->colorspace = ColorChoice::kBt709;
            } else {
                throw std::runtime_error("--colorspace 只能是 auto / bt601 / bt709");
            }
        } else if (arg == L"--device") {
            uint32_t value = 0;
            if (!ParseUint32(requireValue(L"--device"), &value)) {
                throw std::runtime_error("--device 需要一个整数");
            }
            options->device = static_cast<int>(value);
        } else if (arg == L"--seconds") {
            uint32_t value = 0;
            if (!ParseUint32(requireValue(L"--seconds"), &value)) {
                throw std::runtime_error("--seconds 需要一个整数");
            }
            options->seconds = static_cast<int>(value);
        } else if (arg == L"--width") {
            if (!ParseUint32(requireValue(L"--width"), &options->width)) {
                throw std::runtime_error("--width 需要一个整数");
            }
        } else if (arg == L"--height") {
            if (!ParseUint32(requireValue(L"--height"), &options->height)) {
                throw std::runtime_error("--height 需要一个整数");
            }
        } else if (arg == L"--fps") {
            if (!ParseUint32(requireValue(L"--fps"), &options->fps)) {
                throw std::runtime_error("--fps 需要一个整数");
            }
        } else if (arg == L"--bitrate") {
            if (!ParseUint32(requireValue(L"--bitrate"), &options->bitrate)) {
                throw std::runtime_error("--bitrate 需要一个整数（bit/s）");
            }
        } else if (arg == L"--input") {
            options->input = requireValue(L"--input");
        } else if (arg == L"--output") {
            options->output = requireValue(L"--output");
        } else {
            throw std::runtime_error("未知选项：" + ToUtf8(arg));
        }
    }
    return !options->help;
}

// ---------------------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------------------
// 受限进程（低完整性 / 受限令牌 / AppContainer）打不开摄像头，提前告诉用户，
// 免得只看到一个 0x80070005。
void PrintRestrictionWarning() {
    const ProcessRestriction restriction = QueryProcessRestriction();
    if (!restriction.IsRestricted()) return;
    ConsoleOutLine("[环境提示] 当前进程权限受限：" + ToUtf8(DescribeProcessRestriction()));
    ConsoleOutLine("           这种进程无法访问摄像头设备（系统会返回 0x80070005 拒绝访问）。");
    ConsoleOutLine("           请从普通桌面窗口运行，例如：开始菜单打开 Windows Terminal，或资源管理器里双击 exe。");
    ConsoleOutLine("           若父进程明明是正常桌面进程（Medium）却仍显示 Low，说明这个 exe 所在目录");
    ConsoleOutLine("           被打了 Low 完整性标签（Agent/沙箱工具常见做法）：把 exe 复制到桌面等普通目录再运行。");
    ConsoleOutLine("");
}

uint32_t DefaultBitrate(uint32_t width, uint32_t height, uint32_t fps) {
    // 经验值：约 0.125 bit/像素（= 每像素 1/8 比特），钳在 1.5 ~ 40 Mbps
    uint64_t bitrate = static_cast<uint64_t>(width) * height * fps / 8;
    if (bitrate < 1500000ULL) bitrate = 1500000ULL;
    if (bitrate > 40000000ULL) bitrate = 40000000ULL;
    return static_cast<uint32_t>(bitrate);
}

// 只有走 RGB32 这条路才需要自己转 YUV，此时要跟 Video Processor 用同一套矩阵。
ColorMatrix ResolveColorMatrix(const Options& options, uint32_t height) {
    if (options.colorspace == ColorChoice::kBt601) return ColorMatrix::kBt601;
    if (options.colorspace == ColorChoice::kBt709) return ColorMatrix::kBt709;
    return height >= 720 ? ColorMatrix::kBt709 : ColorMatrix::kBt601;
}

std::wstring MakeAbsolutePath(const std::wstring& path) {
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetFullPathNameW(path.c_str(), MAX_PATH, buffer, nullptr);
    if (length == 0 || length >= MAX_PATH) return path;
    return std::wstring(buffer, length);
}

uint64_t QueryFileSize(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

std::string FormatMegabytes(uint64_t bytes) {
    char buffer[32] = {};
    sprintf_s(buffer, "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buffer;
}

void PrintSummary(const std::wstring& output, uint32_t frames, uint64_t elapsedMs,
                  double videoSeconds) {
    const double seconds = static_cast<double>(elapsedMs) / 1000.0;
    ConsoleOutLine("");
    ConsoleOutLine("完成");
    {
        char line[256] = {};
        sprintf_s(line, "  帧数：%u，视频时长：%.2f 秒，用时：%.2f 秒（%.1f fps）", frames,
                  videoSeconds, seconds, seconds > 0 ? frames / seconds : 0.0);
        ConsoleOutLine(line);
    }
    ConsoleOutLine("  文件：" + ToUtf8(output) + "（" + FormatMegabytes(QueryFileSize(output)) + "）");
}

// ---------------------------------------------------------------------------
// --diag：把"为什么打不开摄像头"需要的证据一次打出来
// ---------------------------------------------------------------------------
std::wstring ReadRegistryString(HKEY root, const wchar_t* path, const wchar_t* name) {
    wchar_t buffer[512] = {};
    DWORD size = static_cast<DWORD>(sizeof(buffer));
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ, nullptr, buffer, &size) == ERROR_SUCCESS) {
        return buffer;
    }
    return L"<未设置>";
}

int RunDiag() {
    std::string report;
    auto add = [&report](const std::string& text) {
        report += text;
        report += "\n";
    };

    add(std::string("video_record ") + kToolVersion + " (built " __DATE__ " " __TIME__ ")");
    add("==================================================");

    const ProcessRestriction restriction = QueryProcessRestriction();

    wchar_t modulePath[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, modulePath, MAX_PATH);

    add("[1] 进程权限");
    add("    " + ToUtf8(DescribeProcessRestriction()));
    add("    exe 路径：" + ToUtf8(modulePath));
    add(restriction.IsRestricted() ? "    -> 受限进程，摄像头大概率打不开"
                                   : "    -> 正常桌面进程");

    static const wchar_t* kWebcamConsent =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\webcam";
    const std::wstring nonPackaged = std::wstring(kWebcamConsent) + L"\\NonPackaged";
    add("");
    add("[2] 相机隐私设置（Allow 才正常）");
    add("    HKCU webcam             = " +
        ToUtf8(ReadRegistryString(HKEY_CURRENT_USER, kWebcamConsent, L"Value")));
    add("    HKCU webcam NonPackaged = " +
        ToUtf8(ReadRegistryString(HKEY_CURRENT_USER, nonPackaged.c_str(), L"Value")));
    add("    HKLM webcam             = " +
        ToUtf8(ReadRegistryString(HKEY_LOCAL_MACHINE, kWebcamConsent, L"Value")));

    add("");
    add("[3] Media Foundation 设备枚举");
    std::vector<CameraInfo> cameras;
    try {
        cameras = EnumerateCameras();
    } catch (const std::exception& error) {
        add(std::string("    枚举异常：") + error.what());
    }
    add("    设备数：" + std::to_string(cameras.size()));
    for (size_t i = 0; i < cameras.size(); ++i) {
        add("    [" + std::to_string(i) + "] " + ToUtf8(cameras[i].friendlyName));
    }

    add("");
    add("[4] Media Foundation 激活（ActivateObject）");
    HRESULT activateHr = E_FAIL;
    if (!cameras.empty()) {
        ComPtr<IMFMediaSource> source;
        activateHr = cameras[0].activate->ActivateObject(IID_PPV_ARGS(&source));
        add("    结果：" + ToUtf8(FormatHResult(activateHr)));
        if (SUCCEEDED(activateHr)) {
            ComPtr<IMFSourceReader> reader;
            const HRESULT readerHr =
                MFCreateSourceReaderFromMediaSource(source.Get(), nullptr, &reader);
            add("    Source Reader：" + ToUtf8(FormatHResult(readerHr)));
            if (SUCCEEDED(readerHr)) {
                ComPtr<IMFMediaType> native;
                if (SUCCEEDED(reader->GetNativeMediaType(
                        static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &native))) {
                    UINT32 width = 0, height = 0;
                    MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &width, &height);
                    GUID subtype{};
                    native->GetGUID(MF_MT_SUBTYPE, &subtype);
                    add("    原生格式：" + ToUtf8(FormatVideoSubtype(subtype)) + " " +
                        std::to_string(width) + "x" + std::to_string(height));
                }
            }
        }
    } else {
        add("    没有设备，跳过");
    }

    add("");
    add("[5] DirectShow 对照（BindToObject，能打开才说明设备本身可用）");
    const DShowProbeResult dshow = ProbeDirectShowDevice(0);
    add("    枚举：" + ToUtf8(FormatHResult(dshow.enumerateHr)) + "，设备数：" +
        std::to_string(dshow.deviceCount));
    if (!dshow.firstName.empty()) add("    设备名：" + ToUtf8(dshow.firstName));
    add("    BindToObject：" + ToUtf8(FormatHResult(dshow.bindHr)));
    add("    能力集：" + ToUtf8(FormatHResult(dshow.capsHr)) + "，格式数：" +
        std::to_string(dshow.capabilityCount));

    add("");
    add("[6] 结论");
    if (SUCCEEDED(activateHr)) {
        add("    Media Foundation 可以打开摄像头，直接运行 --seconds N 录制即可。");
    } else if (restriction.IsRestricted()) {
        add("    当前进程受限（Low 完整性 / 受限令牌），Windows 不允许它访问摄像头。");
        add("    注意：Windows 创建进程时会取「父进程令牌完整性」和「exe 文件自身标签」中较低的那个。");
        add("    所以即使双击启动（父进程 Medium），只要 exe 位于被打了 Low 标签的目录（如 Agent 沙箱工作区），");
        add("    进程仍会被降级成 Low -> 摄像头必然被拒。");
        add("    -> 修复：把 build\\video_record.exe 复制到桌面或临时目录（不带 Low 标签）再运行；");
        add("       或者用管理员 cmd 执行：icacls \"<该目录>\" /setintegritylevel (OI)(CI)M /T");
    } else if (SUCCEEDED(dshow.bindHr)) {
        add("    DirectShow 能打开设备，但 Media Foundation 被拒。");
        add("    -> 多半是相机隐私策略 / 安全软件 / 帧服务器问题；也可以改用 DirectShow 后端采集。");
    } else {
        add("    MF 和 DirectShow 都打不开设备。");
        add("    -> 检查占用（钉钉/腾讯会议/微信/OBS/浏览器）、相机隐私设置、设备管理器里的设备状态。");
    }

    const std::wstring path = MakeAbsolutePath(L"video_diag.txt");
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"wb") == 0 && file != nullptr) {
        std::fwrite(report.data(), 1, report.size(), file);
        std::fclose(file);
    }
    ConsoleOut(report);
    ConsoleOutLine("");
    ConsoleOutLine("诊断报告也写入了：" + ToUtf8(path));
    return SUCCEEDED(activateHr) ? 0 : 1;
}
// ---------------------------------------------------------------------------
// --list
// ---------------------------------------------------------------------------
int RunList() {
    ConsoleOutLine(std::string("video_record v") + kToolVersion + "  (built " __DATE__ " " __TIME__ ")");
    std::vector<CameraInfo> cameras = EnumerateCameras();
    if (cameras.empty()) {
        ConsoleOutLine("没有找到视频采集设备。");
        return 1;
    }
    ConsoleOutLine("发现 " + std::to_string(cameras.size()) + " 个视频采集设备：");
    for (size_t i = 0; i < cameras.size(); ++i) {
        ConsoleOutLine("");
        ConsoleOutLine("[" + std::to_string(i) + "] " + ToUtf8(cameras[i].friendlyName));
        ConsoleOutLine("    符号链接：" + ToUtf8(cameras[i].symbolicLink));
        PrintCameraFormats(cameras[i]);
    }
    return 0;
}

// ---------------------------------------------------------------------------
// --test：不需要摄像头，验证"生成帧 -> NV12 -> H.264 -> MP4"
// ---------------------------------------------------------------------------
int RunTest(const Options& options) {
    uint32_t width = options.width ? options.width : 1280;
    uint32_t height = options.height ? options.height : 720;
    width &= ~1u;  // NV12 要求偶数，向下取偶
    height &= ~1u;
    const uint32_t fps = options.fps ? options.fps : 30;
    const int seconds = options.seconds > 0 ? options.seconds : 5;
    const uint32_t bitrate = options.bitrate ? options.bitrate : DefaultBitrate(width, height, fps);
    const std::wstring output = MakeAbsolutePath(options.output);

    ConsoleOutLine("测试模式（无摄像头）");
    {
        char line[128] = {};
        sprintf_s(line, "  分辨率：%ux%u @ %u fps，时长 %d 秒", width, height, fps, seconds);
        ConsoleOutLine(line);
    }
    ConsoleOutLine("  输出文件：" + ToUtf8(output));

    H264FileWriter writer;
    writer.Open(output, width, height, fps, bitrate, options.hardware);

    Nv12Frame frame;
    frame.Allocate(width, height);
    std::vector<uint8_t> rgb(static_cast<size_t>(width) * height * 4);
    const ColorMatrix matrix = ResolveColorMatrix(options, height);

    const LONGLONG frameDuration = 10000000LL / fps;
    const uint32_t totalFrames = static_cast<uint32_t>(seconds) * fps;
    const ULONGLONG startTick = GetTickCount64();
    ULONGLONG lastReportTick = startTick;

    for (uint32_t index = 0; index < totalFrames && !Stopped(); ++index) {
        RenderTestPattern(rgb.data(), width, height, static_cast<int>(index));
        Rgb32ToNv12(rgb.data(), static_cast<LONG>(width * 4), width, height, frame.stride,
                    frame.data.data(), matrix);
        writer.WriteFrame(frame, static_cast<LONGLONG>(index) * frameDuration, frameDuration);

        const ULONGLONG now = GetTickCount64();
        if (now - lastReportTick >= 1000 || index + 1 == totalFrames) {
            lastReportTick = now;
            char line[160] = {};
            sprintf_s(line, "  [%5.1fs] %u/%u 帧", (now - startTick) / 1000.0, index + 1, totalFrames);
            ConsoleOutLine(line);
        }
    }

    writer.Finalize();
    PrintSummary(output, writer.framesWritten(), GetTickCount64() - startTick,
                 static_cast<double>(writer.framesWritten()) / fps);
    return writer.framesWritten() > 0 ? 0 : 1;
}

// ---------------------------------------------------------------------------
// 录制/转码主循环：帧来源 -> NV12 -> H.264 -> MP4
// ---------------------------------------------------------------------------
int RunRecord(const Options& options) {
    FrameSource source;
    if (!options.input.empty()) {
        source.OpenFile(MakeAbsolutePath(options.input), options.width, options.height, options.fps,
                        options.rgb32);
    } else {
        source.OpenDevice(options.device, options.width, options.height, options.fps, options.rgb32);
    }

    const uint32_t width = source.Width();
    const uint32_t height = source.Height();
    if (width == 0 || height == 0) {
        throw std::runtime_error("输入的分辨率无效");
    }
    if ((width % 2) != 0 || (height % 2) != 0) {
        char message[256] = {};
        sprintf_s(message,
                  "NV12 需要偶数分辨率，当前为 %ux%u。请用 --width/--height 指定一个偶数分辨率。",
                  width, height);
        throw std::runtime_error(message);
    }

    const uint32_t fps = source.Fps() ? source.Fps() : (options.fps ? options.fps : 30);
    const uint32_t bitrate = options.bitrate ? options.bitrate : DefaultBitrate(width, height, fps);
    const std::wstring output = MakeAbsolutePath(options.output);

    ConsoleOutLine("  输出文件：" + ToUtf8(output));

    H264FileWriter writer;
    writer.Open(output, width, height, fps, bitrate, options.hardware);

    // 文件输入按帧跑完就结束；摄像头输入按时长或 Ctrl+C 结束
    const bool fromFile = source.IsFile();
    if (!fromFile && options.seconds == 0) {
        ConsoleOutLine("  按 Ctrl+C 停止");
    }

    Nv12Frame frame;
    frame.Allocate(width, height);
    const ColorMatrix matrix = ResolveColorMatrix(options, height);

    const LONGLONG frameDuration = 10000000LL / fps;
    LONGLONG firstDeviceTime = -1;
    LONGLONG lastTime = -1;
    uint32_t frameIndex = 0;

    const ULONGLONG startTick = GetTickCount64();
    ULONGLONG lastReportTick = startTick;

    while (!Stopped()) {
        if (!fromFile && options.seconds > 0 &&
            GetTickCount64() - startTick >= static_cast<ULONGLONG>(options.seconds) * 1000ULL) {
            break;
        }

        ComPtr<IMFSample> sample;
        LONGLONG deviceTime = 0;
        DWORD flags = 0;
        const FrameSource::ReadResult read = source.ReadFrame(&sample, &deviceTime, &flags);
        if (read == FrameSource::ReadResult::kEndOfStream) {
            if (!fromFile) {
                ConsoleOutLine("");
                ConsoleOutLine("视频流结束（设备被拔出或被其他程序占用）");
            }
            break;
        }
        if (read == FrameSource::ReadResult::kIdle) {
            continue;
        }

        // 帧 -> NV12（采集端已经是 NV12 时这里只做行拷贝）
        SampleToNv12(sample.Get(), source.Subtype(), frame, matrix);

        // 时间戳：用输入的真实时间戳，换算成"从 0 开始"的 100ns；
        // 没有时间戳就按帧率自己算。
        LONGLONG time;
        if (deviceTime >= 0) {
            if (firstDeviceTime < 0) firstDeviceTime = deviceTime;
            time = deviceTime - firstDeviceTime;
        } else {
            time = static_cast<LONGLONG>(frameIndex) * frameDuration;
        }
        // 编码器要求严格单调递增，防止驱动时间戳抖动/回绕
        if (time <= lastTime) time = lastTime + frameDuration;
        lastTime = time;

        writer.WriteFrame(frame, time, frameDuration);
        ++frameIndex;

        const ULONGLONG now = GetTickCount64();
        if (now - lastReportTick >= 1000) {
            lastReportTick = now;
            const double elapsed = static_cast<double>(now - startTick) / 1000.0;
            char line[200] = {};
            sprintf_s(line, "  [%5.1fs] %u 帧，%.1f fps，%.2f MB", elapsed, frameIndex,
                      elapsed > 0 ? frameIndex / elapsed : 0.0,
                      static_cast<double>(QueryFileSize(output)) / (1024.0 * 1024.0));
            ConsoleOutLine(line);
        }
    }

    // 关键：不调用 Finalize 的话 MP4 的索引没写回，文件打不开
    writer.Finalize();

    PrintSummary(output, writer.framesWritten(), GetTickCount64() - startTick,
                 static_cast<double>(writer.framesWritten()) / fps);
    if (writer.framesWritten() == 0) {
        ConsoleError("没有采集到任何帧。");
        return 1;
    }
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    InitConsole();
    SetConsoleCtrlHandler(OnConsoleCtrl, TRUE);

    try {
        Options options;
        if (!ParseArgs(argc, argv, &options)) {
            PrintUsage();
            return 0;
        }

        PrintRestrictionWarning();
        MfSession session;
        if (options.list) {
            return RunList();
        }
        if (options.diag) {
            return RunDiag();
        }
        return options.test ? RunTest(options) : RunRecord(options);
    } catch (const std::exception& error) {
        ConsoleError("");
        ConsoleError(std::string("错误：") + error.what());
        ConsoleError("");
        ConsoleError("提示：用 --help 查看用法；用 --list 查看可用摄像头；");
        ConsoleError("      没有摄像头时可以用 --test 验证编码管线，或用 --input 转码一个视频文件。");
        return 1;
    }
}
