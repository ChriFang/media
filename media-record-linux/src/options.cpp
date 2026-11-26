#include "options.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "log.h"

void print_help() {
  std::printf(
      "vidrec —— Linux V4L2 视频采集，H.264/AAC 编码，录制为 MP4\n"
      "\n"
      "用法: vidrec [选项]\n"
      "\n"
      "输出:\n"
      "  --out FILE             输出文件，按扩展名选择封装 (默认 out.mp4)\n"
      "  --no-faststart         不把 moov 前置（默认开启，便于边下边播）\n"
      "\n"
      "采集源:\n"
      "  --source v4l2|test     采集源 (默认 v4l2)\n"
      "  --device PATH          摄像头设备 (默认 /dev/video0)\n"
      "  --pixfmt auto|nv12|yuyv|mjpeg  期望像素格式 (默认 auto，按质量降级)\n"
      "  --list-formats         列出设备支持的格式后退出\n"
      "  --test-noise           合成源叠加随机噪声（压测编码性能用）\n"
      "\n"
      "视频:\n"
      "  --width N              宽 (默认 1280)\n"
      "  --height N             高 (默认 720)\n"
      "  --fps N                帧率 (默认 30)\n"
      "  --bitrate N            视频码率 kbps (默认 2500)\n"
      "  --preset NAME          x264 preset (默认 veryfast)\n"
      "  --gop N                关键帧间隔帧数 (默认 2*fps)\n"
      "\n"
      "音频:\n"
      "  --no-audio             不录音\n"
      "  --audio-source SRC     auto|alsa|test (默认 auto：v4l2 用 alsa，test 用合成音)\n"
      "  --audio-device NAME    ALSA 设备 (默认 default)\n"
      "  --audio-rate N         采样率 (默认 48000)\n"
      "  --audio-channels N     声道数 (默认 2)\n"
      "  --audio-bitrate N      AAC 码率 kbps (默认 128)\n"
      "\n"
      "运行:\n"
      "  --duration SEC         录制时长，0 表示录到 Ctrl-C (默认 0)\n"
      "  --timeout-ms N         单帧等待超时 (默认 2000)\n"
      "  --log-level L          error|warn|info|debug (默认 info)\n"
      "  -h, --help             显示帮助\n"
      "\n"
      "示例:\n"
      "  vidrec --device /dev/video0 --out rec.mp4 --duration 10\n"
      "  vidrec --source test --out test.mp4 --duration 3   # 无摄像头自测\n");
}

namespace {

bool parse_int(const std::string& s, int* out) {
  if (s.empty()) return false;
  char* end = nullptr;
  long v = std::strtol(s.c_str(), &end, 10);
  if (end == nullptr || *end != '\0') return false;
  if (v < -1000000 || v > 1000000) return false;
  *out = static_cast<int>(v);
  return true;
}

bool parse_double(const std::string& s, double* out) {
  if (s.empty()) return false;
  char* end = nullptr;
  double v = std::strtod(s.c_str(), &end);
  if (end == nullptr || *end != '\0' || v < 0.0) return false;
  *out = v;
  return true;
}

}  // namespace

bool parse_options(int argc, char** argv, Options* opt, std::string* err) {
  std::vector<std::string> args(argv + 1, argv + argc);
  for (size_t i = 0; i < args.size(); ++i) {
    std::string key = args[i];
    std::string val;
    bool has_inline = false;

    if (key.rfind("--", 0) == 0) {
      auto eq = key.find('=');
      if (eq != std::string::npos) {
        val = key.substr(eq + 1);
        key = key.substr(0, eq);
        has_inline = true;
      }
    }

    auto need_value = [&](std::string* v) -> bool {
      if (has_inline) {
        *v = val;
        return true;
      }
      if (i + 1 >= args.size()) {
        *err = "选项 " + key + " 缺少参数";
        return false;
      }
      *v = args[++i];
      return true;
    };

    if (key == "-h" || key == "--help") {
      print_help();
      std::exit(0);
    } else if (key == "--out") {
      if (!need_value(&opt->out)) return false;
    } else if (key == "--source") {
      std::string v;
      if (!need_value(&v)) return false;
      if (v != "v4l2" && v != "test") {
        *err = "--source 只支持 v4l2 或 test";
        return false;
      }
      opt->source = v;
    } else if (key == "--device") {
      if (!need_value(&opt->device)) return false;
    } else if (key == "--pixfmt") {
      std::string v;
      if (!need_value(&v)) return false;
      if (v != "auto" && v != "nv12" && v != "yuyv" && v != "mjpeg") {
        *err = "--pixfmt 只支持 auto|nv12|yuyv|mjpeg";
        return false;
      }
      opt->pixfmt = v;
    } else if (key == "--width" || key == "--height" || key == "--fps" ||
               key == "--bitrate" || key == "--gop" || key == "--audio-rate" ||
               key == "--audio-channels" || key == "--audio-bitrate" ||
               key == "--timeout-ms") {
      std::string v;
      if (!need_value(&v)) return false;
      int n = 0;
      if (!parse_int(v, &n)) {
        *err = "选项 " + key + " 需要整数，实际为 '" + v + "'";
        return false;
      }
      if (key == "--width") opt->width = n;
      else if (key == "--height") opt->height = n;
      else if (key == "--fps") opt->fps = n;
      else if (key == "--bitrate") opt->bitrate_kbps = n;
      else if (key == "--gop") opt->gop = n;
      else if (key == "--audio-rate") opt->audio_rate = n;
      else if (key == "--audio-channels") opt->audio_channels = n;
      else if (key == "--audio-bitrate") opt->audio_bitrate_kbps = n;
      else if (key == "--timeout-ms") opt->timeout_ms = n;
    } else if (key == "--preset") {
      if (!need_value(&opt->preset)) return false;
    } else if (key == "--audio-source") {
      std::string v;
      if (!need_value(&v)) return false;
      if (v != "auto" && v != "alsa" && v != "test") {
        *err = "--audio-source 只支持 auto|alsa|test";
        return false;
      }
      opt->audio_source = v;
    } else if (key == "--audio-device") {
      if (!need_value(&opt->audio_device)) return false;
    } else if (key == "--duration") {
      std::string v;
      if (!need_value(&v)) return false;
      if (!parse_double(v, &opt->duration)) {
        *err = "--duration 需要非负秒数";
        return false;
      }
    } else if (key == "--log-level") {
      if (!need_value(&opt->log_level)) return false;
      if (!log_set_level(opt->log_level)) {
        *err = "--log-level 只支持 error|warn|info|debug";
        return false;
      }
    } else if (key == "--no-audio") {
      opt->audio = false;
    } else if (key == "--no-faststart") {
      opt->faststart = false;
    } else if (key == "--list-formats") {
      opt->list_formats = true;
    } else if (key == "--test-noise") {
      opt->test_noise = true;
    } else {
      *err = "未知选项: " + key + "（--help 查看用法）";
      return false;
    }
  }

  // 参数合法性校验
  if (opt->width < 16 || opt->width > 8192 || opt->height < 16 || opt->height > 8192) {
    *err = "分辨率超出范围 (16..8192)";
    return false;
  }
  if ((opt->width % 2) != 0 || (opt->height % 2) != 0) {
    *err = "宽度与高度必须是偶数（H.264 4:2:0 要求）";
    return false;
  }
  if (opt->fps < 1 || opt->fps > 240) {
    *err = "--fps 超出范围 (1..240)";
    return false;
  }
  if (opt->bitrate_kbps < 50 || opt->bitrate_kbps > 200000) {
    *err = "--bitrate 超出范围 (50..200000 kbps)";
    return false;
  }
  if (opt->gop < 0) {
    *err = "--gop 不能为负";
    return false;
  }
  if (opt->audio_channels != 1 && opt->audio_channels != 2) {
    *err = "--audio-channels 只支持 1 或 2";
    return false;
  }
  if (opt->audio_rate != 44100 && opt->audio_rate != 48000) {
    *err = "--audio-rate 只支持 44100 或 48000";
    return false;
  }
  if (opt->out.empty()) {
    *err = "--out 不能为空";
    return false;
  }
  return true;
}
