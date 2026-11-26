// libx264 编码封装：任意输入像素格式 → 编码器所需格式，负责 pts 与 EOS 排空。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

#include "frame.h"

class VideoEncoder {
 public:
  ~VideoEncoder();

  bool open(int width, int height, int fps, int bitrate_kbps,
            const std::string& preset, int gop, AVPixelFormat in_fmt,
            bool global_header, int64_t t0_us, std::string* err);

  // 编码一帧；产出 0..N 个 packet 追加到 out（调用方负责 av_packet_free）。
  bool encode(const RawFrame& frame, std::vector<AVPacket*>* out, std::string* err);
  // 刷出编码器内部缓存的帧
  bool flush(std::vector<AVPacket*>* out, std::string* err);

  AVCodecContext* ctx() { return ctx_; }
  // 录制起点（首帧时间戳），在开始采集前设置
  void set_t0(int64_t t0_us) { t0_us_ = t0_us; }
  AVPixelFormat enc_pix_fmt() const { return enc_fmt_; }

 private:
  bool drain(std::vector<AVPacket*>* out, std::string* err);

  AVCodecContext* ctx_ = nullptr;
  AVFrame* frame_ = nullptr;
  SwsContext* sws_ = nullptr;
  AVPixelFormat in_fmt_ = AV_PIX_FMT_NONE;
  AVPixelFormat enc_fmt_ = AV_PIX_FMT_NONE;
  int width_ = 0;
  int height_ = 0;
  int64_t t0_us_ = 0;
  int64_t last_pts_ = -1;
};
