#include "h264_writer.h"

#include <cstring>

namespace {

ComPtr<IMFMediaType> MakeEncodedOutputType(uint32_t width, uint32_t height, uint32_t fps,
                                           uint32_t bitrate) {
    ComPtr<IMFMediaType> type;
    MF_CHECK(MFCreateMediaType(&type));
    MF_CHECK(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    // 关键：输出子类型直接选 H.264，SinkWriter 会据此插编码器
    MF_CHECK(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264));
    MF_CHECK(type->SetUINT32(MF_MT_AVG_BITRATE, bitrate));
    MF_CHECK(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    MF_CHECK(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, width, height));
    MF_CHECK(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, fps, 1));
    MF_CHECK(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    return type;
}

ComPtr<IMFMediaType> MakeNv12InputType(uint32_t width, uint32_t height, uint32_t stride,
                                       uint32_t fps) {
    ComPtr<IMFMediaType> type;
    MF_CHECK(MFCreateMediaType(&type));
    MF_CHECK(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    // 编码器的输入是"未压缩"的 NV12
    MF_CHECK(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
    MF_CHECK(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    MF_CHECK(type->SetUINT32(MF_MT_DEFAULT_STRIDE, stride));
    MF_CHECK(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, width, height));
    MF_CHECK(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, fps, 1));
    MF_CHECK(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    return type;
}

}  // namespace

H264FileWriter::~H264FileWriter() {
    if (writing_) {
        // 析构时兜底收尾，尽量避免留下坏文件。正常路径应该在 main 里显式调用 Finalize()。
        try {
            Finalize();
        } catch (...) {
        }
    }
}

void H264FileWriter::Open(const std::wstring& filePath, uint32_t width, uint32_t height,
                          uint32_t fps, uint32_t bitrate, bool preferHardware) {
    width_ = width;
    height_ = height;
    stride_ = Nv12StrideForWidth(width);
    fps_ = fps;
    framesWritten_ = 0;

    ComPtr<IMFAttributes> attributes;
    if (preferHardware) {
        MF_CHECK(MFCreateAttributes(&attributes, 1));
        MF_CHECK(attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));
    }

    // 由文件扩展名决定封装格式；.mp4 会接 MPEG-4 文件 Sink。
    MF_CHECK(MFCreateSinkWriterFromURL(filePath.c_str(), nullptr, attributes.Get(), &writer_));

    ComPtr<IMFMediaType> outputType = MakeEncodedOutputType(width, height, fps, bitrate);
    MF_CHECK(writer_->AddStream(outputType.Get(), &streamIndex_));

    ComPtr<IMFMediaType> inputType = MakeNv12InputType(width, height, stride_, fps);
    // 第 3 个参数可传编码器参数（MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS 之外，
    // 比如用 ICodecAPI 指定 profile / level），这里用默认值。
    MF_CHECK(writer_->SetInputMediaType(streamIndex_, inputType.Get(), nullptr));

    MF_CHECK(writer_->BeginWriting());
    writing_ = true;

    ConsoleOut("  编码器：H.264");
    {
        char line[128] = {};
        sprintf_s(line, "，目标码率 %u kbps", bitrate / 1000);
        ConsoleOut(line);
    }
    ConsoleOutLine(preferHardware ? "，优先硬件编码" : "，软件编码");
}

void H264FileWriter::WriteFrame(const Nv12Frame& frame, LONGLONG time, LONGLONG duration) {
    if (!writing_ || !writer_) {
        throw std::logic_error("H264FileWriter 没有打开就调用了 WriteFrame");
    }
    if (frame.width != width_ || frame.height != height_ || frame.stride != stride_) {
        throw std::logic_error("写入帧的尺寸和编码器输入类型不一致");
    }

    const DWORD byteSize = static_cast<DWORD>(frame.ByteSize());

    // 一帧 = 一个 IMFMediaBuffer + 一个 IMFSample。
    // 这里用 MFCreateMemoryBuffer 拷贝一次；追求极致性能可以用
    // MFCreate2DMediaBuffer 预分配缓冲池，省掉这次 memcpy。
    ComPtr<IMFMediaBuffer> buffer;
    MF_CHECK(MFCreateMemoryBuffer(byteSize, &buffer));

    BYTE* destination = nullptr;
    MF_CHECK(buffer->Lock(&destination, nullptr, nullptr));
    std::memcpy(destination, frame.data.data(), byteSize);
    MF_CHECK(buffer->Unlock());
    MF_CHECK(buffer->SetCurrentLength(byteSize));

    ComPtr<IMFSample> sample;
    MF_CHECK(MFCreateSample(&sample));
    MF_CHECK(sample->AddBuffer(buffer.Get()));
    // 时间戳是 100ns 单位，必须是单调递增的，否则编码器/封装器会报错。
    MF_CHECK(sample->SetSampleTime(time));
    MF_CHECK(sample->SetSampleDuration(duration));

    MF_CHECK(writer_->WriteSample(streamIndex_, sample.Get()));
    ++framesWritten_;
}

void H264FileWriter::Finalize() {
    if (!writer_) {
        writing_ = false;
        return;
    }
    if (writing_) {
        // 把编码器里剩下的帧冲出来，并把索引写回文件头。
        MF_CHECK(writer_->Finalize());
        writing_ = false;
    }
    writer_.Reset();
}
