#include "audio.h"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "clock.h"
#include "log.h"

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
}

namespace {

std::string ff_err(int ret) {
  char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
  av_strerror(ret, buf, sizeof(buf));
  return buf;
}

uint64_t layout_for(int channels) {
  return channels == 1 ? AV_CH_LAYOUT_MONO : AV_CH_LAYOUT_STEREO;
}

int64_t clamp_nonneg(int64_t v) { return v < 0 ? 0 : v; }

}  // namespace

// ---------------------------------------------------------------- ALSA 采集

AlsaAudioCapture::AlsaAudioCapture(std::string device) : device_(std::move(device)) {}

AlsaAudioCapture::~AlsaAudioCapture() { close(); }

bool AlsaAudioCapture::open(int sample_rate, int channels, std::string* err) {
  close();
  channels_ = channels;

  AVInputFormat* ifmt = av_find_input_format("alsa");
  if (ifmt == nullptr) {
    *err = "当前 ffmpeg 未编译 ALSA 输入设备（libavdevice 缺少 alsa）";
    return false;
  }

  AVDictionary* opts = nullptr;
  av_dict_set_int(&opts, "sample_rate", sample_rate, 0);
  av_dict_set_int(&opts, "channels", channels, 0);

  int ret = avformat_open_input(&fmt_, device_.c_str(), ifmt, &opts);
  av_dict_free(&opts);  // 未识别的选项（如某些版本不支持 channels）不应阻断
  if (ret < 0) {
    *err = "打开音频设备 " + device_ + " 失败: " + ff_err(ret) +
           "（可用 --no-audio 只录视频，或 --audio-device 指定设备）";
    return false;
  }

  ret = avformat_find_stream_info(fmt_, nullptr);
  if (ret < 0 || fmt_->nb_streams < 1) {
    *err = "获取音频流信息失败: " + ff_err(ret);
    close();
    return false;
  }
  stream_ = fmt_->streams[0];
  pkt_ = av_packet_alloc();

  const AVCodecParameters* par = stream_->codecpar;
  sample_rate_ = par->sample_rate > 0 ? par->sample_rate : sample_rate;
  channels_ = par->channels > 0 ? par->channels : channels;
  LOG_INFO("音频采集: %s, %d Hz, %d 声道, fmt=%s", device_.c_str(),
           par->sample_rate, par->channels,
           av_get_sample_fmt_name(static_cast<AVSampleFormat>(par->format)));
  if (par->format != AV_SAMPLE_FMT_S16) {
    *err = "ALSA 输入格式不是 S16，当前实现不支持";
    close();
    return false;
  }
  return true;
}

bool AlsaAudioCapture::read(std::vector<int16_t>* samples, int64_t* pts_us) {
  samples->clear();
  if (fmt_ == nullptr || pkt_ == nullptr) {
    last_error_ = "音频设备未打开";
    return false;
  }

  av_packet_unref(pkt_);
  int ret = av_read_frame(fmt_, pkt_);
  if (ret == AVERROR(EAGAIN)) return true;  // 暂时没有数据，交给调用方重试
  if (ret < 0) {
    last_error_ = "读取音频失败: " + ff_err(ret) + "（设备可能已断开）";
    return false;
  }

  const int frame_bytes = static_cast<int>(sizeof(int16_t)) * std::max(1, channels_);
  const int frames = pkt_->size / frame_bytes;
  if (frames <= 0) {
    av_packet_unref(pkt_);
    return true;
  }
  samples->resize(static_cast<size_t>(frames) * channels_);
  std::memcpy(samples->data(), pkt_->data, static_cast<size_t>(frames) * frame_bytes);

  int64_t raw_us = clk::now_us();
  if (pkt_->pts != AV_NOPTS_VALUE) {
    raw_us = static_cast<int64_t>(pkt_->pts * av_q2d(stream_->time_base) * 1000000.0);
  }

  // 把音频时间戳统一到 CLOCK_MONOTONIC：首次读包时比较它更接近哪个时钟。
  if (!clock_calibrated_) {
    const int64_t mono_now = clk::now_us();
    const int64_t wall_now = clk::realtime_us();
    const bool use_wall = std::llabs(raw_us - wall_now) < std::llabs(raw_us - mono_now);
    // 纪元差 = 音频时钟当前值 - 单调时钟当前值；从每个包减去它即得到单调时间
    clock_offset_us_ = (use_wall ? wall_now : mono_now) - mono_now;
    clock_calibrated_ = true;
    LOG_DEBUG("音频时钟校准: %s 时钟, offset=%lldus",
              use_wall ? "REALTIME" : "MONOTONIC",
              static_cast<long long>(clock_offset_us_));
  }
  *pts_us = raw_us - clock_offset_us_;
  av_packet_unref(pkt_);
  return true;
}

void AlsaAudioCapture::close() {
  if (pkt_ != nullptr) av_packet_free(&pkt_);
  if (fmt_ != nullptr) avformat_close_input(&fmt_);
  stream_ = nullptr;
}

// ---------------------------------------------------------------- 合成音源

bool TestToneCapture::open(int sample_rate, int channels, std::string* err) {
  sample_rate_ = sample_rate;
  channels_ = channels;
  sample_index_ = 0;
  start_us_ = clk::now_us();
  LOG_INFO("使用合成音频源: %d Hz, %d 声道, 440Hz 正弦", sample_rate_, channels_);
  (void)err;
  return true;
}

bool TestToneCapture::read(std::vector<int16_t>* samples, int64_t* pts_us) {
  constexpr int kChunkMs = 20;
  const int frames = sample_rate_ * kChunkMs / 1000;
  const int64_t now = clk::now_us();

  // 采样序号 → 绝对时间，避免逐次 sleep 误差累积（否则录久了音频会变短）
  *pts_us = start_us_ + sample_index_ * 1000000LL / sample_rate_;
  const int64_t next_us = start_us_ + (sample_index_ + frames) * 1000000LL / sample_rate_;
  if (next_us > now) ::usleep(static_cast<useconds_t>(next_us - now));

  samples->resize(static_cast<size_t>(frames) * channels_);
  const double two_pi_f = 2.0 * M_PI * 440.0 / sample_rate_;
  for (int i = 0; i < frames; ++i) {
    const double t = static_cast<double>(sample_index_ + i);
    const auto v = static_cast<int16_t>(12000.0 * std::sin(two_pi_f * t));
    for (int c = 0; c < channels_; ++c) {
      (*samples)[static_cast<size_t>(i) * channels_ + c] = v;
    }
  }
  sample_index_ += frames;
  return true;
}

// ---------------------------------------------------------------- AAC 编码

AudioEncoder::~AudioEncoder() {
  if (swr_ != nullptr) swr_free(&swr_);
  if (frame_ != nullptr) av_frame_free(&frame_);
  if (ctx_ != nullptr) avcodec_free_context(&ctx_);
}

bool AudioEncoder::open(int sample_rate, int channels, int bitrate_kbps,
                        int64_t t0_us, std::string* err) {
  sample_rate_ = sample_rate;
  channels_ = channels;
  t0_us_ = t0_us;

  const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
  if (codec == nullptr) {
    *err = "找不到 AAC 编码器";
    return false;
  }
  ctx_ = avcodec_alloc_context3(codec);
  if (ctx_ == nullptr) {
    *err = "avcodec_alloc_context3(AAC) 失败";
    return false;
  }
  ctx_->sample_fmt = codec->sample_fmts != nullptr ? codec->sample_fmts[0]
                                                   : AV_SAMPLE_FMT_FLTP;
  ctx_->sample_rate = sample_rate_;
  ctx_->channel_layout = layout_for(channels_);
  ctx_->channels = channels_;
  ctx_->bit_rate = static_cast<int64_t>(bitrate_kbps) * 1000;
  ctx_->profile = FF_PROFILE_AAC_LOW;
  ctx_->time_base = AVRational{1, sample_rate_};

  int ret = avcodec_open2(ctx_, codec, nullptr);
  if (ret < 0) {
    *err = "avcodec_open2(AAC) 失败: " + ff_err(ret);
    return false;
  }
  frame_size_ = ctx_->frame_size > 0 ? ctx_->frame_size : 1024;

  swr_ = swr_alloc_set_opts(nullptr, static_cast<int64_t>(layout_for(channels_)),
                            static_cast<AVSampleFormat>(ctx_->sample_fmt),
                            sample_rate_, static_cast<int64_t>(layout_for(channels_)),
                            AV_SAMPLE_FMT_S16, sample_rate_, 0, nullptr);
  if (swr_ == nullptr || swr_init(swr_) < 0) {
    *err = "初始化重采样器失败";
    return false;
  }

  LOG_INFO("AAC: %d Hz, %d 声道, %d kbps, 帧长 %d", sample_rate_, channels_,
           bitrate_kbps, frame_size_);
  return true;
}

bool AudioEncoder::feed(const int16_t* data, int frames, int64_t pts_us,
                        std::string* err) {
  if (ctx_ == nullptr || frames <= 0) return true;
  const int ch = channels_;

  int64_t want = (pts_us - t0_us_) * sample_rate_ / 1000000;

  // 采集起点之前的样本属于「录音开始前」的缓冲数据，丢弃以免音频整体后移。
  int skip = 0;
  if (want < 0) {
    skip = static_cast<int>(std::min<int64_t>(frames, -want));
    want = 0;
  }
  if (skip >= frames) return true;
  data += static_cast<size_t>(skip) * ch;
  frames -= skip;

  if (!started_) {
    fifo_start_ = clamp_nonneg(want);
    started_ = true;
  } else {
    const int64_t expected =
        fifo_start_ + static_cast<int64_t>(fifo_.size() / ch);
    if (std::llabs(want - expected) > sample_rate_ / 2) {
      LOG_WARN("音频时间戳跳变 %lldms，重置音频时间轴",
               static_cast<long long>((want - expected) / 1000));
      fifo_.clear();
      head_frames_ = 0;
      fifo_start_ = clamp_nonneg(want);
    }
  }

  // S16 交错 → 编码器采样格式（通常 FLTP）
  const int out_cap = swr_get_out_samples(swr_, frames) + 64;
  std::vector<float> planar(static_cast<size_t>(out_cap) * ch);
  std::vector<uint8_t*> out_planes(ch);
  for (int c = 0; c < ch; ++c) {
    out_planes[c] = reinterpret_cast<uint8_t*>(planar.data()) +
                    static_cast<size_t>(c) * out_cap * sizeof(float);
  }
  const uint8_t* in_planes[1] = {reinterpret_cast<const uint8_t*>(data)};
  int produced = swr_convert(swr_, out_planes.data(), out_cap, in_planes, frames);
  if (produced < 0) {
    *err = "重采样失败: " + ff_err(produced);
    return false;
  }

  const size_t old = fifo_.size();
  fifo_.resize(old + static_cast<size_t>(produced) * ch);
  for (int i = 0; i < produced; ++i) {
    for (int c = 0; c < ch; ++c) {
      fifo_[old + static_cast<size_t>(i) * ch + c] =
          planar[static_cast<size_t>(c) * out_cap + i];
    }
  }

  // 凑满整帧后编码
  while (avail_frames() >= frame_size_) {
    if (!encode_frame(err)) return false;
    head_frames_ += frame_size_;
  }

  // 定期压缩已消费的数据
  if (head_frames_ > sample_rate_) {
    fifo_.erase(fifo_.begin(),
                fifo_.begin() + static_cast<std::ptrdiff_t>(head_frames_) * ch);
    fifo_start_ += head_frames_;
    head_frames_ = 0;
  }
  return true;
}

bool AudioEncoder::encode_frame(std::string* err) {
  if (frame_ == nullptr) {
    frame_ = av_frame_alloc();
    if (frame_ == nullptr) {
      *err = "av_frame_alloc(audio) 失败";
      return false;
    }
    frame_->format = ctx_->sample_fmt;
    frame_->channel_layout = ctx_->channel_layout;
    frame_->nb_samples = frame_size_;
    frame_->sample_rate = sample_rate_;
    if (av_frame_get_buffer(frame_, 0) < 0) {
      *err = "av_frame_get_buffer(audio) 失败";
      return false;
    }
  }
  if (av_frame_make_writable(frame_) < 0) {
    *err = "av_frame_make_writable(audio) 失败";
    return false;
  }
  frame_->pts = fifo_start_ + head_frames_;

  const int ch = channels_;
  const float* src = fifo_.data() + static_cast<size_t>(head_frames_) * ch;
  for (int c = 0; c < ch; ++c) {
    float* dst = reinterpret_cast<float*>(frame_->extended_data[c]);
    for (int i = 0; i < frame_size_; ++i) {
      dst[i] = src[static_cast<size_t>(i) * ch + c];
    }
  }

  int ret = avcodec_send_frame(ctx_, frame_);
  if (ret < 0) {
    *err = "avcodec_send_frame(audio) 失败: " + ff_err(ret);
    return false;
  }
  return drain(err);
}

bool AudioEncoder::drain(std::string* err) {
  while (true) {
    AVPacket* pkt = av_packet_alloc();
    if (pkt == nullptr) {
      *err = "av_packet_alloc(audio) 失败";
      return false;
    }
    int ret = avcodec_receive_packet(ctx_, pkt);
    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
      av_packet_free(&pkt);
      return true;
    }
    if (ret < 0) {
      av_packet_free(&pkt);
      *err = "avcodec_receive_packet(audio) 失败: " + ff_err(ret);
      return false;
    }
    if (!sink_ || !sink_(pkt)) {
      av_packet_free(&pkt);
      *err = "写入音频包失败";
      return false;
    }
  }
}

bool AudioEncoder::flush(std::string* err) {
  if (ctx_ == nullptr) return true;
  if (avail_frames() > 0) {
    LOG_DEBUG("丢弃末尾 %d 个不足一帧的音频样本", avail_frames());
    fifo_.clear();
    head_frames_ = 0;
  }
  int ret = avcodec_send_frame(ctx_, nullptr);
  if (ret < 0 && ret != AVERROR_EOF) {
    *err = "刷新 AAC 编码器失败: " + ff_err(ret);
    return false;
  }
  return drain(err);
}
