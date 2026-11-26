// 像素格式转换：把 Source Reader 输出的任意帧统一成 H.264 编码器吃的 NV12。
#pragma once

#include "mf_helpers.h"

// NV12 帧缓冲。
//  - Y 平面按行存放，行宽 = stride（字节）
//  - UV 平面紧跟在 Y 平面之后，交织存放 (U,V)，行宽同样是 stride
//  - stride 对齐到 16，兼容对行宽有对齐要求的编码器
struct Nv12Frame {
    std::vector<uint8_t> data;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;

    size_t ByteSize() const { return static_cast<size_t>(stride) * height * 3 / 2; }

    // 按宽高分配（宽高必须为偶数，NV12 的色度是 2x2 下采样）。
    void Allocate(uint32_t w, uint32_t h);
};

// NV12 行对齐后的 stride。
uint32_t Nv12StrideForWidth(uint32_t width);

// RGB -> YUV 使用的色彩矩阵（limited range）。
// SD（<= 576p）用 BT.601，HD（>= 720p）用 BT.709，和 Windows Video Processor 的默认行为一致。
enum class ColorMatrix { kBt601, kBt709 };

// 把 MF 采样（NV12 或 RGB32/ARGB32）转换成紧凑 NV12，写入已经 Allocate 好的 out。
// NV12 输入时 matrix 参数不起作用。
void SampleToNv12(IMFSample* sample, REFGUID subtype, Nv12Frame& out,
                  ColorMatrix matrix = ColorMatrix::kBt601);

// BGRX（MF 的 RGB32，内存顺序 B,G,R,X，通常 top-down）-> NV12。
// srcStride 可以是负数（底朝上的图也能正确处理）。
void Rgb32ToNv12(const uint8_t* src, LONG srcStride, uint32_t width, uint32_t height,
                 uint32_t dstStride, uint8_t* dst, ColorMatrix matrix = ColorMatrix::kBt601);

// 生成一帧 RGB32 测试图案（--test 模式用，不需要摄像头）。
void RenderTestPattern(uint8_t* dst, uint32_t width, uint32_t height, int frameIndex);
