#include "frame_convert.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr uint32_t kStrideAlign = 16;

uint32_t AlignUp(uint32_t value, uint32_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

inline const uint8_t* RowPtr(const uint8_t* base, LONG stride, uint32_t row) {
    return base + static_cast<ptrdiff_t>(stride) * static_cast<ptrdiff_t>(row);
}

inline uint8_t ClampByte(int value) {
    return static_cast<uint8_t>(std::min(255, std::max(0, value)));
}

// 把 IMFMediaBuffer 映射成"首地址 + 行宽"。
// 视频帧基本都是 2D 缓冲，优先用 IMF2DBuffer::Lock2D 拿真实行宽，
// 这样即使驱动给了带填充的行宽也不会花屏（斜条纹）。
class SurfaceLock {
public:
    SurfaceLock(IMFMediaBuffer* buffer, REFGUID subtype, uint32_t width) : buffer_(buffer) {
        ComPtr<IMF2DBuffer> buffer2d;
        if (SUCCEEDED(buffer_->QueryInterface(IID_PPV_ARGS(&buffer2d)))) {
            buffer2d_ = buffer2d;
            MF_CHECK(buffer2d_->Lock2D(&scan0_, &stride_));
            return;
        }

        // 兜底：非 2D 缓冲，按理论行宽处理。
        DWORD maxLength = 0;
        MF_CHECK(buffer_->Lock(&scan0Raw_, &maxLength, nullptr));
        scan0_ = scan0Raw_;
        LONG stride = 0;
        if (subtype == MFVideoFormat_RGB32 || subtype == MFVideoFormat_ARGB32) {
            MF_CHECK(MFGetStrideForBitmapInfoHeader(subtype.Data1, width, &stride));
        } else {
            stride = static_cast<LONG>(width);  // NV12 的亮度行宽
        }
        stride_ = stride;
    }

    ~SurfaceLock() {
        if (buffer2d_) {
            buffer2d_->Unlock2D();
        } else if (scan0Raw_) {
            buffer_->Unlock();
        }
    }

    SurfaceLock(const SurfaceLock&) = delete;
    SurfaceLock& operator=(const SurfaceLock&) = delete;

    const uint8_t* data() const { return scan0_; }
    LONG stride() const { return stride_; }

private:
    IMFMediaBuffer* buffer_ = nullptr;
    ComPtr<IMF2DBuffer> buffer2d_;
    BYTE* scan0_ = nullptr;
    BYTE* scan0Raw_ = nullptr;
    LONG stride_ = 0;
};

void CopyNv12Planes(const SurfaceLock& src, uint32_t width, uint32_t height,
                    uint32_t dstStride, uint8_t* dst) {
    for (uint32_t row = 0; row < height; ++row) {
        std::memcpy(dst + static_cast<size_t>(row) * dstStride,
                    RowPtr(src.data(), src.stride(), row), width);
    }
    const uint8_t* srcUv = RowPtr(src.data(), src.stride(), height);
    uint8_t* dstUv = dst + static_cast<size_t>(dstStride) * height;
    for (uint32_t row = 0; row < height / 2; ++row) {
        std::memcpy(dstUv + static_cast<size_t>(row) * dstStride,
                    RowPtr(srcUv, src.stride(), row), width);
    }
}

}  // namespace

uint32_t Nv12StrideForWidth(uint32_t width) {
    return AlignUp(width, kStrideAlign);
}

void Nv12Frame::Allocate(uint32_t w, uint32_t h) {
    if (w == 0 || h == 0) {
        throw std::runtime_error("NV12 帧的宽高不能为 0");
    }
    if ((w % 2) != 0 || (h % 2) != 0) {
        throw std::runtime_error("NV12 要求偶数宽高，当前为 " + std::to_string(w) + "x" +
                                 std::to_string(h) + "，请换一个偶数分辨率");
    }
    width = w;
    height = h;
    stride = Nv12StrideForWidth(w);
    data.assign(ByteSize(), 0);
}

void SampleToNv12(IMFSample* sample, REFGUID subtype, Nv12Frame& out, ColorMatrix matrix) {
    ComPtr<IMFMediaBuffer> buffer;
    MF_CHECK(sample->ConvertToContiguousBuffer(&buffer));

    if (subtype == MFVideoFormat_NV12) {
        SurfaceLock locked(buffer.Get(), subtype, out.width);
        CopyNv12Planes(locked, out.width, out.height, out.stride, out.data.data());
        return;
    }

    if (subtype == MFVideoFormat_RGB32 || subtype == MFVideoFormat_ARGB32) {
        SurfaceLock locked(buffer.Get(), subtype, out.width);
        Rgb32ToNv12(locked.data(), locked.stride(), out.width, out.height,
                    out.stride, out.data.data(), matrix);
        return;
    }

    throw std::runtime_error("不支持的采集像素格式: " + ToUtf8(FormatVideoSubtype(subtype)));
}

void Rgb32ToNv12(const uint8_t* src, LONG srcStride, uint32_t width, uint32_t height,
                 uint32_t dstStride, uint8_t* dst, ColorMatrix matrix) {
    // limited range 整数系数（8 bit）。两套的标准：
    //   BT.601：SD（576p 及以下）     Y = 0.257R + 0.504G + 0.098B + 16
    //   BT.709：HD（720p 及以上）    Y = 0.213R + 0.715G + 0.072B + 16
    // Windows 的 Video Processor 做 YUV <-> RGB 转换时会按分辨率在这两者之间切换，
    // 所以自己把 RGB 转回 NV12 时必须用同一套系数，否则颜色会偏（PSNR 差十几 dB）。
    int yr = 66, yg = 129, yb = 25;    // Y 系数
    int ur = -38, ug = -74, ub = 112;  // U 系数
    int vr = 112, vg = -94, vb = -18;  // V 系数
    if (matrix == ColorMatrix::kBt709) {
        yr = 47;
        yg = 157;
        yb = 16;
        ur = -26;
        ug = -86;
        ub = 112;
        vr = 112;
        vg = -102;
        vb = -10;
    }

    uint8_t* yPlane = dst;
    for (uint32_t row = 0; row < height; ++row) {
        const uint8_t* s = RowPtr(src, srcStride, row);
        uint8_t* d = yPlane + static_cast<size_t>(row) * dstStride;
        for (uint32_t x = 0; x < width; ++x) {
            const int b = s[x * 4 + 0];
            const int g = s[x * 4 + 1];
            const int r = s[x * 4 + 2];
            d[x] = ClampByte(((yr * r + yg * g + yb * b + 128) >> 8) + 16);
        }
    }

    // 色度：2x2 取平均再转，比直接取左上角像素干净得多
    uint8_t* uvPlane = dst + static_cast<size_t>(dstStride) * height;
    for (uint32_t row = 0; row + 1 < height; row += 2) {
        const uint8_t* s0 = RowPtr(src, srcStride, row);
        const uint8_t* s1 = RowPtr(src, srcStride, row + 1);
        uint8_t* d = uvPlane + static_cast<size_t>(row / 2) * dstStride;
        for (uint32_t x = 0; x + 1 < width; x += 2) {
            const uint8_t* p00 = s0 + x * 4;
            const uint8_t* p01 = s0 + (x + 1) * 4;
            const uint8_t* p10 = s1 + x * 4;
            const uint8_t* p11 = s1 + (x + 1) * 4;

            const int b = (p00[0] + p01[0] + p10[0] + p11[0]) / 4;
            const int g = (p00[1] + p01[1] + p10[1] + p11[1]) / 4;
            const int r = (p00[2] + p01[2] + p10[2] + p11[2]) / 4;

            const int u = ((ur * r + ug * g + ub * b + 128) >> 8) + 128;
            const int v = ((vr * r + vg * g + vb * b + 128) >> 8) + 128;

            d[x] = ClampByte(u);
            d[x + 1] = ClampByte(v);
        }
    }
}

void RenderTestPattern(uint8_t* dst, uint32_t width, uint32_t height, int frameIndex) {
    static const uint8_t kBars[8][3] = {  // RGB
        {255, 255, 255}, {0, 255, 255}, {255, 255, 0}, {0, 255, 0},
        {255, 0, 255},   {255, 0, 0},   {0, 0, 255},   {16, 16, 16},
    };

    const uint32_t barHeight = height * 2 / 3;
    const uint32_t barWidth = std::max(1u, width / 8);

    for (uint32_t y = 0; y < height; ++y) {
        uint8_t* row = dst + static_cast<size_t>(y) * width * 4;
        for (uint32_t x = 0; x < width; ++x) {
            uint8_t r = 0, g = 0, b = 0;
            if (y < barHeight) {
                const uint32_t bar = std::min<uint32_t>(x / barWidth, 7);
                r = kBars[bar][0];
                g = kBars[bar][1];
                b = kBars[bar][2];
            } else {
                // 下三分之一：从左到右的灰度渐变
                const uint8_t value = static_cast<uint8_t>(x * 255 / std::max(1u, width - 1));
                r = g = b = value;
            }

            // 一个横向移动的方块：录制时肉眼可判断帧是否在推进
            const uint32_t boxSize = std::max(8u, height / 10);
            const uint32_t boxX = (static_cast<uint32_t>(frameIndex) * 7) % std::max(1u, width - boxSize);
            const uint32_t boxY = barHeight / 4;
            if (x >= boxX && x < boxX + boxSize && y >= boxY && y < boxY + boxSize) {
                r = g = b = 255;
            }

            // MF 的 RGB32 在内存里是 B,G,R,X
            uint8_t* pixel = row + x * 4;
            pixel[0] = b;
            pixel[1] = g;
            pixel[2] = r;
            pixel[3] = 255;
        }
    }
}
