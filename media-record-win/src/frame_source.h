// 视频帧来源：摄像头设备 或 本地视频文件。
// 两者内部都是 IMFSourceReader，所以"取帧 -> 转 NV12 -> 编码"的代码完全一致。
#pragma once

#include "mf_helpers.h"

struct CameraInfo {
    std::wstring friendlyName;
    std::wstring symbolicLink;
    ComPtr<IMFActivate> activate;
};

// 枚举系统里所有视频采集设备（UVC 摄像头 / 采集卡 / 虚拟摄像头）。
std::vector<CameraInfo> EnumerateCameras();

// 打开设备并打印它支持的原生格式（分辨率 / 帧率 / 像素格式）。
void PrintCameraFormats(CameraInfo& camera);

class FrameSource {
public:
    enum class ReadResult {
        kFrame,        // 拿到一帧
        kIdle,         // 本次没有数据（stream tick），继续读
        kEndOfStream,  // 流结束（摄像头被拔掉 / 文件读完）
    };

    FrameSource() = default;
    ~FrameSource();
    FrameSource(const FrameSource&) = delete;
    FrameSource& operator=(const FrameSource&) = delete;

    // 打开第 deviceIndex 个摄像头。wantWidth/wantHeight/wantFps 为 0 表示用设备原生值。
    void OpenDevice(int deviceIndex, uint32_t wantWidth, uint32_t wantHeight, uint32_t wantFps,
                    bool preferRgb32);

    // 打开本地视频文件（转码 / 离线重编码用）。
    void OpenFile(const std::wstring& path, uint32_t wantWidth, uint32_t wantHeight,
                  uint32_t wantFps, bool preferRgb32);

    // 读一帧。deviceTime 单位 100ns，来自设备或文件的时间戳。
    ReadResult ReadFrame(ComPtr<IMFSample>* sample, LONGLONG* deviceTime, DWORD* flags);

    REFGUID Subtype() const { return subtype_; }
    uint32_t Width() const { return width_; }
    uint32_t Height() const { return height_; }
    uint32_t Fps() const { return fps_; }
    const std::wstring& Name() const { return name_; }
    bool IsFile() const { return isFile_; }

private:
    void CreateReader(IMFMediaSource* source);
    void Negotiate(uint32_t wantWidth, uint32_t wantHeight, uint32_t wantFps, bool preferRgb32);

    ComPtr<IMFSourceReader> reader_;
    GUID subtype_{};
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t fps_ = 0;
    std::wstring name_;
    bool isFile_ = false;
};
