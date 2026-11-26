#include "video_encoder.h"

#include <algorithm>

extern "C" {
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
}

#include "log.h"

namespace {

constexpr AVRational kVideoTimeBase{1, 90000};

void set_opt(AVCodecContext* ctx, const char* key, const char* value) {
  if (ctx->priv_data == nullptr) return;
  int ret = av_opt_set(ctx->priv_data, key, value, 0);
  if (ret < 0) LOG_DEBUG("设置 x264 参数 %s=%s 失败: %d", key, value, ret);
}

void set_opt_int(AVCodecContext* ctx, const char* key, int value) {
  if (ctx->priv_data == nullptr) return;
  int ret = av_opt_set_int(ctx->priv_data, key, value, 0);
  if (ret < 0) LOG_DEBUG("设置 x264 参数 %s=%d 失败: %d", key, value, ret);
}

}  // namespace

VideoEncoder::~VideoEncoder() {
  if (sws_ != nullptr) sws_freeContext(sws_);
  if (frame_ != nullptr) av_frame_free(&frame_);
  if (ctx_ != nullptr) avcodec_free_context(&ctx_);
}

bool VideoEncoder::open(int width, int height, int fps, int bitrate_kbps,
                        const std::string& preset, int gop, AVPixelFormat in_fmt,
                        bool global_header, int64_t t0_us, std::string* err) {
  width_ = width;
  height_ = height;
  in_fmt_ = in_fmt;
  t0_us_ = t0_us;

  const AVCodec* codec = avcodec_find_encoder_by_name("libx264");
  if (codec == nullptr) codec = avcodec_find_encoder(AV_CODEC_ID_H264);
  if (codec == nullptr) {
    *err = "找不到 H.264 编码器（libx264）";
    return false;
  }

  ctx_ = avcodec_alloc_context3(codec);
  if (ctx_ == nullptr) {
    *err = "avcodec_alloc_context3 失败";
    return false;
  }

  // NV12 输入时直喂编码器，避免一次转换；其余统一转 YUV420P。
  enc_fmt_ = (in_fmt == AV_PIX_FMT_NV12) ? AV_PIX_FMT_NV12 : AV_PIX_FMT_YUV420P;

  ctx_->width = width_;
  ctx_->height = height_;
  ctx_->time_base = kVideoTimeBase;
  ctx_->framerate = AVRational{fps, 1};
  ctx_->pix_fmt = enc_fmt_;
  ctx_->bit_rate = static_cast<int64_t>(bitrate_kbps) * 1000;
  ctx_->rc_max_rate = ctx_->bit_rate;
  ctx_->rc_buffer_size = static_cast<int>(ctx_->bit_rate / 2);  // 0.5s 缓冲，CBR 近似
  ctx_->gop_size = gop > 0 ? gop : fps * 2;
  ctx_->max_b_frames = 0;  // 录制场景：dts == pts，降低同步与延迟复杂度
  ctx_->thread_count = 0;  // 由 x264 自行决定线程数
  if (global_header) ctx_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

  set_opt(ctx_, "preset", preset.c_str());
  set_opt_int(ctx_, "keyint", ctx_->gop_size);
  set_opt_int(ctx_, "min-keyint", std::max(1, fps));
  set_opt_int(ctx_, "scenecut", 0);  // 固定 GOP，便于定位与切片
  set_opt_int(ctx_, "repeat-headers", 1);

  int ret = avcodec_open2(ctx_, codec, nullptr);
  if (ret < 0) {
    *err = "avcodec_open2(libx264) 失败: " + std::to_string(ret);
    return false;
  }

  sws_ = sws_getContext(width_, height_, in_fmt_, width_, height_, enc_fmt_,
                        SWS_BILINEAR, nullptr, nullptr, nullptr);
  if (sws_ == nullptr) {
    *err = "sws_getContext 失败（像素格式转换）";
    return false;
  }

  frame_ = av_frame_alloc();
  if (frame_ == nullptr) {
    *err = "av_frame_alloc 失败";
    return false;
  }
  frame_->format = enc_fmt_;
  frame_->width = width_;
  frame_->height = height_;
  if (av_frame_get_buffer(frame_, 32) < 0) {
    *err = "av_frame_get_buffer 失败";
    return false;
  }

  LOG_INFO("H.264: %dx%d @ %dfps, %d kbps, preset=%s, GOP=%d, 输入=%s",
           width_, height_, fps, bitrate_kbps, preset.c_str(), ctx_->gop_size,
           av_get_pix_fmt_name(in_fmt_));
  return true;
}

bool VideoEncoder::encode(const RawFrame& raw, std::vector<AVPacket*>* out,
                          std::string* err) {
  if (raw.width != width_ || raw.height != height_ || raw.data[0] == nullptr) {
    *err = "输入帧尺寸与编码器不一致: " + std::to_string(raw.width) + "x" +
           std::to_string(raw.height) + " vs " + std::to_string(width_) + "x" +
           std::to_string(height_);
    return false;
  }
  if (av_frame_make_writable(frame_) < 0) {
    *err = "av_frame_make_writable 失败";
    return false;
  }

  const uint8_t* src_data[4] = {raw.data[0], raw.data[1], raw.data[2], raw.data[3]};
  int src_linesize[4] = {raw.linesize[0], raw.linesize[1], raw.linesize[2],
                         raw.linesize[3]};
  sws_scale(sws_, src_data, src_linesize, 0, raw.height, frame_->data,
            frame_->linesize);

  int64_t pts_us = raw.pts_us - t0_us_;
  if (pts_us < 0) pts_us = 0;
  int64_t pts = pts_us * ctx_->time_base.den / 1000000;
  if (pts <= last_pts_) pts = last_pts_ + 1;  // 保证严格递增，避免 muxer 报错
  frame_->pts = pts;
  last_pts_ = pts;

  int ret = avcodec_send_frame(ctx_, frame_);
  if (ret < 0) {
    *err = "avcodec_send_frame 失败: " + std::to_string(ret);
    return false;
  }
  return drain(out, err);
}

bool VideoEncoder::flush(std::vector<AVPacket*>* out, std::string* err) {
  int ret = avcodec_send_frame(ctx_, nullptr);
  if (ret < 0 && ret != AVERROR_EOF) {
    *err = "刷新编码器失败: " + std::to_string(ret);
    return false;
  }
  return drain(out, err);
}

bool VideoEncoder::drain(std::vector<AVPacket*>* out, std::string* err) {
  while (true) {
    AVPacket* pkt = av_packet_alloc();
    if (pkt == nullptr) {
      *err = "av_packet_alloc 失败";
      return false;
    }
    int ret = avcodec_receive_packet(ctx_, pkt);
    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
      av_packet_free(&pkt);
      return true;
    }
    if (ret < 0) {
      av_packet_free(&pkt);
      *err = "avcodec_receive_packet 失败: " + std::to_string(ret);
      return false;
    }
    out->push_back(pkt);
  }
}
