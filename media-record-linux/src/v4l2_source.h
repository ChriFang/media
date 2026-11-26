// V4L2 采集：MMAP 零拷贝、格式协商、时间戳统一到 CLOCK_MONOTONIC。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <linux/videodev2.h>

extern "C" {
#include <libavcodec/avcodec.h>
}

#include "frame.h"
#include "options.h"

class V4L2Source : public VideoSource {
 public:
  explicit V4L2Source(const Options& opt);
  ~V4L2Source() override;

  bool open(std::string* err) override;
  ReadResult read(RawFrame* frame, int timeout_ms) override;
  void close() override;

  int width() const override { return width_; }
  int height() const override { return height_; }
  int fps() const override { return fps_; }
  AVPixelFormat pix_fmt() const override { return pix_fmt_; }
  const std::string& last_error() const override { return last_error_; }

  // 枚举设备支持的格式（对应 --list-formats）
  static bool list_formats(const std::string& device);

 private:
  struct Buffer {
    void* start = nullptr;
    size_t length = 0;
  };

  bool set_format(std::string* err);
  bool set_fps(std::string* err);
  bool init_buffers(std::string* err);
  bool start_stream(std::string* err);
  bool decode_mjpeg(const void* data, size_t size, std::string* err);
  bool try_format(uint32_t v4l2_fmt, uint32_t* actual);

  const Options& opt_;
  int fd_ = -1;
  std::vector<Buffer> buffers_;
  int pending_index_ = -1;  // 已 DQBUF 但尚未 QBUF 的缓冲区
  bool streaming_ = false;

  uint32_t v4l2_fmt_ = 0;
  int width_ = 0;
  int height_ = 0;
  int line_bytes_ = 0;  // V4L2 的 bytesperline
  int fps_ = 0;
  AVPixelFormat pix_fmt_ = AV_PIX_FMT_NONE;
  std::string last_error_;

  // MJPEG 解码器（仅 MJPEG 摄像头使用）
  AVCodecContext* jpeg_dec_ = nullptr;
  AVFrame* decoded_ = nullptr;
  AVPacket* pkt_ = nullptr;
};
