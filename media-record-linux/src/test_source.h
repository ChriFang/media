// 合成视频源：无需摄像头即可验证「转码 → 封装」全链路。
// 生成 YUV420P 彩条 + 移动方块 + 亮度渐变，便于肉眼检查花屏/绿边/色偏。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "frame.h"
#include "options.h"

class TestSource : public VideoSource {
 public:
  explicit TestSource(const Options& opt);
  ~TestSource() override = default;

  bool open(std::string* err) override;
  ReadResult read(RawFrame* frame, int timeout_ms) override;
  void close() override {}

  int width() const override { return width_; }
  int height() const override { return height_; }
  int fps() const override { return fps_; }
  AVPixelFormat pix_fmt() const override { return AV_PIX_FMT_YUV420P; }
  const std::string& last_error() const override { return last_error_; }

 private:
  void fill_frame(int64_t index);

  const Options& opt_;
  int width_ = 0;
  int height_ = 0;
  int fps_ = 0;
  uint64_t frame_index_ = 0;
  int64_t start_us_ = 0;
  std::vector<uint8_t> buf_;
  std::string last_error_;
};
