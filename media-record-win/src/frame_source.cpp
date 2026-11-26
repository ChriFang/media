#include "frame_source.h"

#include <algorithm>

namespace {

// MF_SOURCE_READER_* 是枚举（FIRST_VIDEO_STREAM = -4、ALL_STREAMS = -2），
// 而 API 的形参是 DWORD，这里转成常量避免每处都写 static_cast。
constexpr DWORD kFirstVideoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr DWORD kAllStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);

// 构造一个"视频 / 某子类型 / 某分辨率 / 某帧率"的媒体类型。
ComPtr<IMFMediaType> MakeVideoType(REFGUID subtype, uint32_t width, uint32_t height, uint32_t fps) {
    ComPtr<IMFMediaType> type;
    MF_CHECK(MFCreateMediaType(&type));
    MF_CHECK(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    MF_CHECK(type->SetGUID(MF_MT_SUBTYPE, subtype));
    MF_CHECK(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    MF_CHECK(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, width, height));
    MF_CHECK(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, fps, 1));
    MF_CHECK(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    return type;
}

struct FormatInfo {
    GUID subtype{};
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t fpsNum = 0;
    uint32_t fpsDen = 1;
};

bool ReadFormat(IMFMediaType* type, FormatInfo* info) {
    if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &info->subtype))) return false;
    MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &info->width, &info->height);
    if (FAILED(MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &info->fpsNum, &info->fpsDen)) ||
        info->fpsDen == 0) {
        info->fpsNum = 0;
        info->fpsDen = 1;
    }
    return true;
}

}  // namespace

std::vector<CameraInfo> EnumerateCameras() {
    std::vector<CameraInfo> result;

    ComPtr<IMFAttributes> attributes;
    MF_CHECK(MFCreateAttributes(&attributes, 1));
    MF_CHECK(attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                                 MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));

    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    MF_CHECK(MFEnumDeviceSources(attributes.Get(), &devices, &count));

    for (UINT32 i = 0; i < count; ++i) {
        CameraInfo info;
        // MFEnumDeviceSources 给回来的引用直接接管，避免重复 AddRef。
        info.activate.Attach(devices[i]);

        UINT32 length = 0;
        LPWSTR text = nullptr;
        if (SUCCEEDED(info.activate->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME,
                                                        &text, &length))) {
            info.friendlyName.assign(text, length);
            CoTaskMemFree(text);
        } else {
            info.friendlyName = L"<未命名设备>";
        }

        text = nullptr;
        if (SUCCEEDED(info.activate->GetAllocatedString(
                MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &text, &length))) {
            info.symbolicLink.assign(text, length);
            CoTaskMemFree(text);
        }

        result.push_back(std::move(info));
    }

    CoTaskMemFree(devices);
    return result;
}

void PrintCameraFormats(CameraInfo& camera) {
    ComPtr<IMFMediaSource> source;
    const HRESULT activateHr = camera.activate->ActivateObject(IID_PPV_ARGS(&source));
    if (FAILED(activateHr)) {
        ConsoleOutLine("    无法打开设备读取格式：" + ToUtf8(FormatHResult(activateHr)));
        ConsoleOutLine("    当前进程：" + ToUtf8(DescribeProcessRestriction()));
        ConsoleOutLine("    （设备被占用 / 相机隐私设置关闭 / 进程权限受限时都会这样）");
        return;
    }

    ComPtr<IMFAttributes> attributes;
    MF_CHECK(MFCreateAttributes(&attributes, 1));
    MF_CHECK(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE));

    ComPtr<IMFSourceReader> reader;
    MF_CHECK(MFCreateSourceReaderFromMediaSource(source.Get(), attributes.Get(), &reader));

    bool printed = false;
    for (DWORD index = 0; index < 256; ++index) {
        ComPtr<IMFMediaType> type;
        const HRESULT hr = reader->GetNativeMediaType(kFirstVideoStream, index, &type);
        if (FAILED(hr)) break;

        FormatInfo info;
        if (!ReadFormat(type.Get(), &info)) continue;
        if (!printed) {
            ConsoleOutLine("    支持的格式：");
            printed = true;
        }
        char line[160] = {};
        sprintf_s(line, "      %-6s %5ux%-5u @ %.2f fps",
                  ToUtf8(FormatVideoSubtype(info.subtype)).c_str(),
                  info.width, info.height,
                  static_cast<double>(info.fpsNum) / static_cast<double>(info.fpsDen));
        ConsoleOutLine(line);
    }
    if (!printed) {
        ConsoleOutLine("    没有枚举到原生格式（设备可能被占用）");
    }
}

FrameSource::~FrameSource() {
    // 释放 reader 就等于停止采集、释放摄像头。
    reader_.Reset();
}

void FrameSource::CreateReader(IMFMediaSource* source) {
    // Source Reader 的属性：
    //   ENABLE_ADVANCED_VIDEO_PROCESSING -> 允许自动插入 Video Processor MFT，
    //   这样"请求 NV12/RGB32、请求缩放"都是免费得到的（Win8+）。
    ComPtr<IMFAttributes> readerAttributes;
    MF_CHECK(MFCreateAttributes(&readerAttributes, 1));
    MF_CHECK(readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE));

    MF_CHECK(MFCreateSourceReaderFromMediaSource(source, readerAttributes.Get(), &reader_));

    // 只需要第一路视频流
    MF_CHECK(reader_->SetStreamSelection(kAllStreams, FALSE));
    MF_CHECK(reader_->SetStreamSelection(kFirstVideoStream, TRUE));
}

void FrameSource::OpenDevice(int deviceIndex, uint32_t wantWidth, uint32_t wantHeight,
                             uint32_t wantFps, bool preferRgb32) {
    std::vector<CameraInfo> cameras = EnumerateCameras();
    if (cameras.empty()) {
        throw std::runtime_error(
            "没有找到可用的摄像头。\n"
            "  请检查：设备管理器里是否有「成像设备」；\n"
            "          设置 > 隐私和安全性 > 相机 是否允许桌面应用访问；\n"
            "          摄像头是否被其他程序（钉钉/腾讯会议/OBS）占用。");
    }
    if (deviceIndex < 0 || deviceIndex >= static_cast<int>(cameras.size())) {
        throw std::runtime_error("摄像头序号 " + std::to_string(deviceIndex) + " 超出范围，当前共 " +
                                 std::to_string(cameras.size()) + " 个设备（用 --list 查看）");
    }

    isFile_ = false;
    name_ = cameras[static_cast<size_t>(deviceIndex)].friendlyName;

    ComPtr<IMFMediaSource> source;
    const std::wstring deviceName = cameras[static_cast<size_t>(deviceIndex)].friendlyName;
    const HRESULT activateHr =
        cameras[static_cast<size_t>(deviceIndex)].activate->ActivateObject(IID_PPV_ARGS(&source));
    if (FAILED(activateHr)) {
        throw std::runtime_error(
            "打开摄像头「" + ToUtf8(deviceName) + "」失败：" + ToUtf8(FormatHResult(activateHr)) +
            "\n"
            "  当前进程：" + ToUtf8(DescribeProcessRestriction()) + "\n"
            "  常见原因：\n"
            "    0) 进程权限受限（完整性级别 Low / 受限令牌 / AppContainer）—— 从普通桌面窗口运行；\n"
            "    1) 摄像头正被其他程序占用（钉钉 / 腾讯会议 / 微信 / OBS / 浏览器），先退出它们；\n"
            "    2) 设置 > 隐私和安全性 > 相机 里关闭了「让桌面应用访问相机」；\n"
            "    3) 设备被禁用或驱动异常，打开设备管理器确认摄像头状态。\n"
            "  对照测试（DirectShow 能否出图）：\n"
            "    ffmpeg -f dshow -i video=\"<设备名>\" -frames:v 1 test.png");
    }

    CreateReader(source.Get());
    Negotiate(wantWidth, wantHeight, wantFps, preferRgb32);

    ConsoleOutLine("  设备：" + ToUtf8(name_));
}

void FrameSource::OpenFile(const std::wstring& path, uint32_t wantWidth, uint32_t wantHeight,
                           uint32_t wantFps, bool preferRgb32) {
    isFile_ = true;
    name_ = path;

    // 文件源更简单：直接按 URL 建 Source Reader，内部自己接解码器。
    ComPtr<IMFAttributes> readerAttributes;
    MF_CHECK(MFCreateAttributes(&readerAttributes, 1));
    MF_CHECK(readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE));

    HRESULT hr = MFCreateSourceReaderFromURL(path.c_str(), readerAttributes.Get(), &reader_);
    if (FAILED(hr)) {
        // 少数受限环境（低完整性级别 / 受限令牌）下 URL 方式会被拒，退化成显式字节流。
        ComPtr<IMFByteStream> stream;
        const HRESULT streamHr = MFCreateFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST,
                                              MF_FILEFLAGS_NONE, path.c_str(), &stream);
        if (FAILED(streamHr)) {
            throw std::runtime_error(
                "打不开输入文件：" + ToUtf8(path) + "\n  MFCreateSourceReaderFromURL = " +
                ToUtf8(FormatHResult(hr)) + "\n  MFCreateFile = " +
                ToUtf8(FormatHResult(streamHr)));
        }
        MF_CHECK(MFCreateSourceReaderFromByteStream(stream.Get(), readerAttributes.Get(), &reader_));
    }

    MF_CHECK(reader_->SetStreamSelection(kAllStreams, FALSE));
    MF_CHECK(reader_->SetStreamSelection(kFirstVideoStream, TRUE));

    Negotiate(wantWidth, wantHeight, wantFps, preferRgb32);

    ConsoleOutLine("  输入文件：" + ToUtf8(name_));
}

void FrameSource::Negotiate(uint32_t wantWidth, uint32_t wantHeight, uint32_t wantFps,
                            bool preferRgb32) {
    // 读一下原生格式，作为"用户没指定"时的兜底
    uint32_t nativeWidth = 0;
    uint32_t nativeHeight = 0;
    uint32_t nativeFps = 0;
    {
        ComPtr<IMFMediaType> native;
        if (SUCCEEDED(reader_->GetNativeMediaType(kFirstVideoStream, 0, &native))) {
            FormatInfo info;
            if (ReadFormat(native.Get(), &info)) {
                nativeWidth = info.width;
                nativeHeight = info.height;
                nativeFps = info.fpsDen ? info.fpsNum / info.fpsDen : 0;
            }
        }
    }

    const uint32_t width = wantWidth ? wantWidth : (nativeWidth ? nativeWidth : 1280);
    const uint32_t height = wantHeight ? wantHeight : (nativeHeight ? nativeHeight : 720);
    const uint32_t fps = wantFps ? wantFps : (nativeFps ? nativeFps : 30);

    // 候选输出格式，从优到保守：
    //   NV12 直接就是 H.264 编码器要的格式，省一次 CPU 转换；
    //   RGB32 兼容性最好，也方便自己在画面上画 OSD（时间戳、水印）。
    struct Candidate {
        GUID subtype;
        uint32_t width;
        uint32_t height;
        uint32_t fps;
    };
    std::vector<Candidate> candidates;
    if (preferRgb32) {
        candidates.push_back({MFVideoFormat_RGB32, width, height, fps});
        candidates.push_back({MFVideoFormat_NV12, width, height, fps});
    } else {
        candidates.push_back({MFVideoFormat_NV12, width, height, fps});
        candidates.push_back({MFVideoFormat_RGB32, width, height, fps});
    }
    if (nativeWidth && nativeHeight && (nativeWidth != width || nativeHeight != height)) {
        const uint32_t nfps = nativeFps ? nativeFps : fps;
        candidates.push_back({MFVideoFormat_NV12, nativeWidth, nativeHeight, nfps});
        candidates.push_back({MFVideoFormat_RGB32, nativeWidth, nativeHeight, nfps});
    }

    HRESULT lastResult = E_FAIL;
    for (const Candidate& candidate : candidates) {
        ComPtr<IMFMediaType> type =
            MakeVideoType(candidate.subtype, candidate.width, candidate.height, candidate.fps);
        lastResult = reader_->SetCurrentMediaType(kFirstVideoStream, nullptr, type.Get());
        if (SUCCEEDED(lastResult)) break;
    }
    if (FAILED(lastResult)) {
        ThrowMf(lastResult, "IMFSourceReader::SetCurrentMediaType(NV12/RGB32)", __FILE__, __LINE__);
    }

    // 回读真正协商出来的格式
    ComPtr<IMFMediaType> current;
    MF_CHECK(reader_->GetCurrentMediaType(kFirstVideoStream, &current));
    MF_CHECK(current->GetGUID(MF_MT_SUBTYPE, &subtype_));

    FormatInfo info{};
    ReadFormat(current.Get(), &info);
    width_ = info.width;
    height_ = info.height;
    fps_ = info.fpsDen ? info.fpsNum / info.fpsDen : fps;

    char line[192] = {};
    sprintf_s(line, "  输入格式：%s %ux%u @ %u fps",
              ToUtf8(FormatVideoSubtype(subtype_)).c_str(), width_, height_, fps_);
    ConsoleOutLine(line);
}

FrameSource::ReadResult FrameSource::ReadFrame(ComPtr<IMFSample>* sample, LONGLONG* deviceTime,
                                               DWORD* flags) {
    DWORD streamIndex = 0;
    DWORD streamFlags = 0;
    LONGLONG timestamp = 0;
    ComPtr<IMFSample> result;

    // 第 2 个参数是异步回调指针，同步读取传 nullptr；第 3 个参数传 0。
    const HRESULT hr = reader_->ReadSample(kFirstVideoStream, 0, &streamIndex, &streamFlags,
                                            &timestamp, &result);
    if (FAILED(hr)) {
        ThrowMf(hr, "IMFSourceReader::ReadSample", __FILE__, __LINE__);
    }
    if (streamFlags & MF_SOURCE_READERF_ENDOFSTREAM) {
        return ReadResult::kEndOfStream;
    }
    if (!result) {
        // 空包（stream tick）：还没到出帧时间，继续读下一帧即可。
        return ReadResult::kIdle;
    }

    *sample = result;
    *deviceTime = timestamp;
    *flags = streamFlags;
    return ReadResult::kFrame;
}
