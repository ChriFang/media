// 采集帧的中间表示：不依赖具体采集后端（V4L2 / 合成源）。
#pragma once

#include <cstdint>
#include <string>

extern "C" {
#include <libavutil/pixfmt.h>
}

struct RawFrame {
  const uint8_t* data[4] = {nullptr, nullptr, nullptr, nullptr};
  int linesize[4] = {0, 0, 0, 0};
  int width = 0;
  int height = 0;
  AVPixelFormat pix_fmt = AV_PIX_FMT_NONE;
  int64_t pts_us = 0;  // CLOCK_MONOTONIC 微秒
};

enum class ReadResult { kFrame, kTimeout, kError };

// 采集源统一接口
class VideoSource {
 public:
  virtual ~VideoSource() = default;
  virtual bool open(std::string* err) = 0;
  // kTimeout: 本次没有帧但可继续；kError: 设备已不可用，应结束录制。
  virtual ReadResult read(RawFrame* frame, int timeout_ms) = 0;
  virtual void close() = 0;
  virtual int width() const = 0;
  virtual int height() const = 0;
  virtual int fps() const = 0;
  virtual AVPixelFormat pix_fmt() const = 0;
  virtual const std::string& last_error() const = 0;
};
