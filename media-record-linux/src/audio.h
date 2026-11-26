// 音频：采集（ALSA / 合成音）→ 重采样 → AAC 编码。
//
// 采集复用 libavdevice 的 "alsa" 输入设备，因此不需要 libasound2-dev：
// 只需要已经安装的 libavdevice/libavformat 开发包。
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
}

class AudioCapture {
 public:
  virtual ~AudioCapture() = default;
  virtual bool open(int sample_rate, int channels, std::string* err) = 0;
  // 读一块 S16 交错样本；pts_us 为该块首样本的 CLOCK_MONOTONIC 时间。
  // 返回 false 表示设备错误（last_error 给出原因）。
  virtual bool read(std::vector<int16_t>* samples, int64_t* pts_us) = 0;
  virtual void close() = 0;
  virtual int sample_rate() const = 0;
  virtual int channels() const = 0;
  virtual const std::string& last_error() const = 0;
};

class AlsaAudioCapture : public AudioCapture {
 public:
  explicit AlsaAudioCapture(std::string device);
  ~AlsaAudioCapture() override;

  bool open(int sample_rate, int channels, std::string* err) override;
  bool read(std::vector<int16_t>* samples, int64_t* pts_us) override;
  void close() override;
  int sample_rate() const override { return sample_rate_; }
  int channels() const override { return channels_; }
  const std::string& last_error() const override { return last_error_; }

 private:
  std::string device_;
  int sample_rate_ = 48000;
  AVFormatContext* fmt_ = nullptr;
  AVStream* stream_ = nullptr;
  AVPacket* pkt_ = nullptr;
  std::string last_error_;
  int channels_ = 0;
  // ALSA 的时间戳可能基于 REALTIME 而非 MONOTONIC，需要一次性校准到单调时钟
  bool clock_calibrated_ = false;
  int64_t clock_offset_us_ = 0;
};

// 合成音源：440Hz 正弦，用于无麦克风环境下的端到端自测。
class TestToneCapture : public AudioCapture {
 public:
  bool open(int sample_rate, int channels, std::string* err) override;
  bool read(std::vector<int16_t>* samples, int64_t* pts_us) override;
  void close() override {}
  int sample_rate() const override { return sample_rate_; }
  int channels() const override { return channels_; }
  const std::string& last_error() const override { return last_error_; }

 private:
  int sample_rate_ = 48000;
  int channels_ = 2;
  int64_t sample_index_ = 0;
  int64_t start_us_ = 0;
  std::string last_error_;
};

class AudioEncoder {
 public:
  using Sink = std::function<bool(AVPacket*)>;
  ~AudioEncoder();

  bool open(int sample_rate, int channels, int bitrate_kbps, int64_t t0_us,
            std::string* err);
  bool feed(const int16_t* data, int frames, int64_t pts_us, std::string* err);
  bool flush(std::string* err);
  void set_sink(Sink sink) { sink_ = std::move(sink); }
  AVCodecContext* ctx() { return ctx_; }
  void set_t0(int64_t t0_us) { t0_us_ = t0_us; }

 private:
  bool encode_frame(std::string* err);
  bool drain(std::string* err);
  int avail_frames() const {
    return channels_ > 0 ? static_cast<int>(fifo_.size() / channels_) - head_frames_
                         : 0;
  }

  AVCodecContext* ctx_ = nullptr;
  AVFrame* frame_ = nullptr;
  SwrContext* swr_ = nullptr;
  Sink sink_;
  int sample_rate_ = 48000;
  int channels_ = 2;
  int frame_size_ = 1024;
  int64_t t0_us_ = 0;
  std::vector<float> fifo_;   // 交错浮点样本
  int head_frames_ = 0;       // fifo 中已消费的帧数
  int64_t fifo_start_ = 0;    // fifo 第 0 帧对应的样本序号
  bool started_ = false;
};
