// H.264 编码 + MP4 封装：用 IMFSinkWriter 一条龙搞定。
// SinkWriter 内部会自动接上：
//   NV12 输入 -> H.264 编码器 MFT（Windows 自带）-> MPEG-4 文件 Sink（写 .mp4）
#pragma once

#include "frame_convert.h"
#include "mf_helpers.h"

class H264FileWriter {
public:
    H264FileWriter() = default;
    ~H264FileWriter();
    H264FileWriter(const H264FileWriter&) = delete;
    H264FileWriter& operator=(const H264FileWriter&) = delete;

    // bitrate 单位 bit/s；preferHardware=true 时允许使用显卡自带的 H.264 编码器。
    void Open(const std::wstring& filePath, uint32_t width, uint32_t height, uint32_t fps,
              uint32_t bitrate, bool preferHardware);

    // 写一帧。time / duration 单位都是 100ns。
    void WriteFrame(const Nv12Frame& frame, LONGLONG time, LONGLONG duration);

    // 必须调用：MP4 的 moov box 要在这里写回文件，不调用的话录出来的文件播不了。
    void Finalize();

    uint32_t framesWritten() const { return framesWritten_; }

private:
    ComPtr<IMFSinkWriter> writer_;
    DWORD streamIndex_ = 0;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t stride_ = 0;
    uint32_t fps_ = 0;
    uint32_t framesWritten_ = 0;
    bool writing_ = false;
};
