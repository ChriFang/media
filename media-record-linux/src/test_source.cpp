#include "test_source.h"

#include <unistd.h>

#include <algorithm>
#include <cmath>

#include "clock.h"
#include "log.h"

namespace {

struct Yuv {
  uint8_t y;
  uint8_t u;
  uint8_t v;
};

// BT.601 limited range
constexpr Yuv kPalette[] = {
    {16, 128, 128},   // 黑
    {235, 128, 128},  // 白
    {81, 90, 240},    // 红
    {145, 54, 34},    // 绿
    {41, 240, 110},   // 蓝
    {210, 16, 146},   // 黄
    {170, 166, 16},   // 青
    {106, 202, 222},  // 品红
};
constexpr int kPaletteSize = sizeof(kPalette) / sizeof(kPalette[0]);

}  // namespace

TestSource::TestSource(const Options& opt) : opt_(opt) {}

bool TestSource::open(std::string* err) {
  width_ = opt_.width;
  height_ = opt_.height;
  fps_ = opt_.fps;
  if (width_ % 2) width_ -= 1;
  if (height_ % 2) height_ -= 1;
  buf_.assign(static_cast<size_t>(width_) * height_ * 3 / 2, 0);
  frame_index_ = 0;
  start_us_ = clk::now_us();
  LOG_INFO("使用合成视频源: %dx%d @ %dfps（彩条 + 移动方块）", width_, height_, fps_);
  (void)err;
  return true;
}

void TestSource::fill_frame(int64_t index) {
  const int w = width_;
  const int h = height_;
  uint8_t* y_plane = buf_.data();
  uint8_t* u_plane = y_plane + static_cast<size_t>(w) * h;
  uint8_t* v_plane = u_plane + static_cast<size_t>(w / 2) * (h / 2);

  // 8 条竖直彩条
  const int bar_w = std::max(1, w / kPaletteSize);
  for (int x = 0; x < w; ++x) {
    const Yuv& c = kPalette[std::min(kPaletteSize - 1, x / bar_w)];
    const uint8_t luma =
        static_cast<uint8_t>(std::min<int>(255, c.y + (x % 32 < 16 ? 0 : 12)));
    for (int y = 0; y < h; ++y) y_plane[static_cast<size_t>(y) * w + x] = luma;
  }
  for (int y = 0; y < h / 2; ++y) {
    for (int x = 0; x < w / 2; ++x) {
      const Yuv& c = kPalette[std::min(kPaletteSize - 1, (x * 2) / bar_w)];
      u_plane[static_cast<size_t>(y) * (w / 2) + x] = c.u;
      v_plane[static_cast<size_t>(y) * (w / 2) + x] = c.v;
    }
  }

  // 移动白块：贯穿画面，任何一行都经过，便于发现撕裂/错位
  const int box = std::max(8, h / 6);
  const int travel = std::max(1, w - box);
  const int bx = static_cast<int>((index * 20) % travel);
  const int by = h / 2 - box / 2;
  for (int y = 0; y < box && by + y < h; ++y) {
    for (int x = 0; x < box && bx + x < w; ++x) {
      y_plane[static_cast<size_t>(by + y) * w + bx + x] = 255;
    }
  }

  // 随机噪声：让编码器无法 skip，用于测量真实编码开销
  if (opt_.test_noise) {
    uint32_t rng = 0x9E3779B9u ^ static_cast<uint32_t>(index);
    for (int y = 0; y < h; ++y) {
      uint8_t* row = y_plane + static_cast<size_t>(y) * w;
      for (int x = 0; x < w; ++x) {
        rng = rng * 1664525u + 1013904223u;
        row[x] = static_cast<uint8_t>(row[x] + ((rng >> 24) & 0x3f) - 32);
      }
    }
  }

  // 底部渐变带：检查 8bit 量化是否正常
  for (int y = h - h / 8; y < h; ++y) {
    const uint8_t luma = static_cast<uint8_t>(16 + ((y - (h - h / 8)) * 219) / std::max(1, h / 8));
    for (int x = 0; x < w; ++x) y_plane[static_cast<size_t>(y) * w + x] = luma;
  }
}

ReadResult TestSource::read(RawFrame* frame, int timeout_ms) {
  // 按帧率节流
  const int64_t interval_us = 1000000 / std::max(1, fps_);
  const int64_t due = start_us_ + static_cast<int64_t>(frame_index_) * interval_us;
  const int64_t now = clk::now_us();
  if (due > now) {
    const int64_t wait_us = due - now;
    const int64_t wait_ms = wait_us / 1000;
    if (wait_ms > timeout_ms) {
      ::usleep(static_cast<useconds_t>(timeout_ms * 1000));
      return ReadResult::kTimeout;
    }
    if (wait_us > 0) ::usleep(static_cast<useconds_t>(wait_us));
  }

  fill_frame(static_cast<int64_t>(frame_index_));
  frame->data[0] = buf_.data();
  frame->data[1] = buf_.data() + static_cast<size_t>(width_) * height_;
  frame->data[2] = buf_.data() + static_cast<size_t>(width_) * height_ +
                   static_cast<size_t>(width_ / 2) * (height_ / 2);
  frame->linesize[0] = width_;
  frame->linesize[1] = width_ / 2;
  frame->linesize[2] = width_ / 2;
  frame->width = width_;
  frame->height = height_;
  frame->pix_fmt = AV_PIX_FMT_YUV420P;
  // 用理想时间轴，避免 sleep 抖动污染帧率与时间戳
  frame->pts_us = start_us_ + static_cast<int64_t>(frame_index_) * interval_us;
  ++frame_index_;
  return ReadResult::kFrame;
}
