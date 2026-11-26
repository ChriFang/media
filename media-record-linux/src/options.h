#pragma once

#include <string>

struct Options {
  // 输出
  std::string out = "out.mp4";
  bool faststart = true;

  // 采集源
  std::string source = "v4l2";  // v4l2 | test
  std::string device = "/dev/video0";
  std::string pixfmt = "auto";  // auto | nv12 | yuyv | mjpeg

  // 视频参数
  int width = 1280;
  int height = 720;
  int fps = 30;
  int bitrate_kbps = 2500;
  std::string preset = "veryfast";
  int gop = 0;  // 0 表示 2 秒一个关键帧

  // 音频参数
  bool audio = true;
  std::string audio_source = "auto";  // auto | alsa | test
  std::string audio_device = "default";
  int audio_rate = 48000;
  int audio_channels = 2;
  int audio_bitrate_kbps = 128;

  // 运行控制
  double duration = 0.0;   // 秒；0 表示录制到 SIGINT
  int timeout_ms = 2000;   // 等待摄像头帧的超时
  bool list_formats = false;
  bool test_noise = false;  // 合成源叠加噪声，用于压测编码器
  std::string log_level = "info";
};

bool parse_options(int argc, char** argv, Options* opt, std::string* err);
void print_help();
