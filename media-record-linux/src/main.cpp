// vidrec —— Linux 摄像头采集 → H.264(+AAC) 编码 → MP4 录制。
//
// 数据流：
//   V4L2(MMAP) ──▶ sws_scale ──▶ libx264 ──┐
//                                          ├─▶ av_interleaved_write_frame ─▶ .mp4
//   ALSA ──▶ swr ──▶ AAC ──────────────────┘
//
// 时间轴：全程使用 CLOCK_MONOTONIC。录制起点 t0 取「第一帧视频的时间戳」，
//        视频 pts = buf.timestamp - t0，音频 pts = ALSA 包时间戳 - t0，
//        因此两条轨都从 0 附近开始，音画天然对齐。

#include <sys/stat.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include <libavdevice/avdevice.h>
#include <libavutil/log.h>
}

#include "audio.h"
#include "clock.h"
#include "frame.h"
#include "log.h"
#include "muxer.h"
#include "options.h"
#include "test_source.h"
#include "v4l2_source.h"
#include "video_encoder.h"

namespace {

std::atomic<bool> g_stop{false};

void on_signal(int /*sig*/) { g_stop.store(true); }

// 跨线程收集第一条错误信息
class ErrorBox {
 public:
  void set(const std::string& msg) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (msg_.empty()) msg_ = msg;
  }
  std::string get() {
    std::lock_guard<std::mutex> lock(mtx_);
    return msg_;
  }
  bool empty() {
    std::lock_guard<std::mutex> lock(mtx_);
    return msg_.empty();
  }

 private:
  std::mutex mtx_;
  std::string msg_;
};

std::string human_size(int64_t bytes) {
  char buf[64];
  if (bytes >= 1024LL * 1024 * 1024) {
    std::snprintf(buf, sizeof(buf), "%.2f GB", bytes / 1073741824.0);
  } else if (bytes >= 1024 * 1024) {
    std::snprintf(buf, sizeof(buf), "%.2f MB", bytes / 1048576.0);
  } else if (bytes >= 1024) {
    std::snprintf(buf, sizeof(buf), "%.1f KB", bytes / 1024.0);
  } else {
    std::snprintf(buf, sizeof(buf), "%lld B", static_cast<long long>(bytes));
  }
  return buf;
}

std::string human_rate(double kbps) {
  char buf[32];
  if (kbps >= 1000.0) {
    std::snprintf(buf, sizeof(buf), "%.2f Mbps", kbps / 1000.0);
  } else {
    std::snprintf(buf, sizeof(buf), "%.0f kbps", kbps);
  }
  return buf;
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  std::string err;
  if (!parse_options(argc, argv, &opt, &err)) {
    LOG_ERROR("%s", err.c_str());
    return 1;
  }

  if (opt.list_formats) {
    return V4L2Source::list_formats(opt.device) ? 0 : 1;
  }

  // 默认把 ffmpeg 内部日志压到错误级；--log-level debug 时放开
  av_log_set_level(log_level() >= LogLevel::kDebug ? AV_LOG_VERBOSE : AV_LOG_ERROR);

  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);
  std::signal(SIGPIPE, SIG_IGN);

  avdevice_register_all();

  // ---- 视频源 ----
  std::unique_ptr<VideoSource> src;
  if (opt.source == "test") {
    src.reset(new TestSource(opt));
  } else {
    src.reset(new V4L2Source(opt));
  }
  if (!src->open(&err)) {
    LOG_ERROR("%s", err.c_str());
    return 2;
  }

  const int fps = src->fps() > 0 ? src->fps() : opt.fps;
  if (opt.gop <= 0) opt.gop = fps * 2;

  // ---- 输出 ----
  Muxer muxer;
  if (!muxer.open(opt.out, opt.faststart, &err)) {
    LOG_ERROR("%s", err.c_str());
    return 2;
  }

  VideoEncoder venc;
  if (!venc.open(src->width(), src->height(), fps, opt.bitrate_kbps, opt.preset,
                 opt.gop, src->pix_fmt(), muxer.needs_global_header(), 0, &err)) {
    LOG_ERROR("%s", err.c_str());
    return 3;
  }
  AVStream* vstream = muxer.add_stream(venc.ctx(), true, &err);
  if (vstream == nullptr) {
    LOG_ERROR("%s", err.c_str());
    return 3;
  }

  // ---- 音频（可选）：先打开设备以便尽早报错，线程等首帧后再启动 ----
  std::unique_ptr<AudioCapture> acap;
  AudioEncoder aenc;
  AVStream* astream = nullptr;
  int audio_rate = opt.audio_rate;
  int audio_channels = opt.audio_channels;
  if (opt.audio) {
    const bool use_alsa =
        opt.audio_source == "alsa" ||
        (opt.audio_source == "auto" && opt.source != "test");
    if (use_alsa) {
      acap.reset(new AlsaAudioCapture(opt.audio_device));
    } else {
      acap.reset(new TestToneCapture());
    }
    if (!acap->open(opt.audio_rate, opt.audio_channels, &err)) {
      LOG_ERROR("%s", err.c_str());
      return 4;
    }
    audio_rate = acap->sample_rate();
    audio_channels = acap->channels();
    if (audio_rate != opt.audio_rate) {
      LOG_WARN("音频设备实际采样率 %d Hz（请求 %d Hz），按实际值编码", audio_rate,
               opt.audio_rate);
    }
    if (!aenc.open(audio_rate, audio_channels, opt.audio_bitrate_kbps, 0, &err)) {
      LOG_ERROR("%s", err.c_str());
      return 4;
    }
    astream = muxer.add_stream(aenc.ctx(), false, &err);
    if (astream == nullptr) {
      LOG_ERROR("%s", err.c_str());
      return 4;
    }
  }

  if (!muxer.write_header(&err)) {
    LOG_ERROR("%s", err.c_str());
    return 3;
  }

  ErrorBox errors;

  std::thread audio_thread;
  int64_t audio_frames = 0;

  auto start_audio = [&](int64_t t0_us) {
    if (!opt.audio) return;
    aenc.set_t0(t0_us);
    aenc.set_sink([&](AVPacket* pkt) {
      std::string e;
      if (!muxer.write(astream, pkt, &e)) {
        errors.set("音频写入失败: " + e);
        g_stop.store(true);
        return false;
      }
      return true;
    });
    audio_thread = std::thread([&]() {
      std::string e;
      std::vector<int16_t> chunk;
      while (!g_stop.load()) {
        int64_t pts_us = 0;
        if (!acap->read(&chunk, &pts_us)) {
          errors.set(acap->last_error());
          g_stop.store(true);
          break;
        }
        if (!chunk.empty()) {
          const int frames_per_ch =
              static_cast<int>(chunk.size() / audio_channels);
          if (!aenc.feed(chunk.data(), frames_per_ch, pts_us, &e)) {
            errors.set(e);
            g_stop.store(true);
            break;
          }
          audio_frames += frames_per_ch;
        }
      }
      if (!aenc.flush(&e)) errors.set(e);
      LOG_DEBUG("音频线程结束，共采集 %lld 帧",
                static_cast<long long>(audio_frames));
    });
  };

  // ---- 主循环：视频采集 + 编码 + 写入 ----
  LOG_INFO("开始录制 → %s（Ctrl-C 结束）", opt.out.c_str());
  std::vector<AVPacket*> packets;
  int64_t frames = 0;
  int64_t bytes_video = 0;
  int64_t encode_us = 0;
  int64_t t0_us = 0;
  bool started = false;
  const int64_t loop_start_us = clk::now_us();
  int64_t last_report_us = loop_start_us;
  bool fatal = false;

  while (!g_stop.load()) {
    RawFrame raw;
    const ReadResult r = src->read(&raw, 100);
    if (r == ReadResult::kError) {
      errors.set(src->last_error());
      fatal = true;
      break;
    }
    if (r == ReadResult::kTimeout) {
      if (!started && clk::now_us() - loop_start_us > 10000000) {
        errors.set("10 秒内没有收到任何视频帧，设备可能没有在出图");
        fatal = true;
        break;
      }
      if (started && opt.duration > 0 &&
          static_cast<double>(clk::now_us() - t0_us) / 1e6 >= opt.duration) {
        break;
      }
      continue;
    }

    if (!started) {
      started = true;
      t0_us = raw.pts_us;  // 以首帧时间戳作为录制起点
      venc.set_t0(t0_us);
      start_audio(t0_us);
      LOG_DEBUG("录制起点 t0=%lld us", static_cast<long long>(t0_us));
    }

    const int64_t t_start = clk::now_us();
    std::string e;
    if (!venc.encode(raw, &packets, &e)) {
      errors.set(e);
      fatal = true;
      break;
    }
    encode_us += clk::now_us() - t_start;

    for (AVPacket* p : packets) {
      bytes_video += p->size;
      const bool ok = muxer.write(vstream, p, &e);
      av_packet_free(&p);
      if (!ok) {
        errors.set("视频写入失败: " + e);
        fatal = true;
        g_stop.store(true);
        break;
      }
    }
    packets.clear();
    if (fatal) break;
    ++frames;

    const int64_t now = clk::now_us();
    if (opt.duration > 0 && static_cast<double>(now - t0_us) / 1e6 >= opt.duration) {
      LOG_INFO("达到录制时长 %.1fs，结束", opt.duration);
      break;
    }
    if (now - last_report_us >= 2000000) {
      const double secs = static_cast<double>(now - t0_us) / 1e6;
      LOG_INFO("进度 %.1fs | 视频 %lld 帧 (%.1f fps) | %s | 编码占用 %.0f%%", secs,
               static_cast<long long>(frames), secs > 0 ? frames / secs : 0.0,
               human_rate(secs > 0 ? bytes_video * 8.0 / secs / 1000.0 : 0.0).c_str(),
               secs > 0 ? 100.0 * encode_us / (now - t0_us) : 0.0);
      last_report_us = now;
    }
  }

  g_stop.store(true);

  // ---- 收尾：先让音频线程退出，再刷视频编码器，最后写 trailer ----
  if (audio_thread.joinable()) audio_thread.join();

  std::string e;
  if (!venc.flush(&packets, &e)) errors.set(e);
  for (AVPacket* p : packets) {
    if (!muxer.write(vstream, p, &e)) {
      errors.set("视频写入失败: " + e);
      av_packet_free(&p);
      continue;
    }
    bytes_video += p->size;
    av_packet_free(&p);
  }
  packets.clear();

  if (!muxer.finish(&e)) errors.set(e);
  src->close();

  const double total_s = started ? static_cast<double>(clk::now_us() - t0_us) / 1e6 : 0.0;
  int64_t file_size = 0;
  struct stat st {};
  if (::stat(opt.out.c_str(), &st) == 0) file_size = st.st_size;

  std::printf("\n录制结束\n");
  std::printf("  文件    : %s (%s)\n", opt.out.c_str(), human_size(file_size).c_str());
  std::printf("  时长    : %.1f s\n", total_s);
  std::printf("  视频    : %lld 帧, %.1f fps, %s\n", static_cast<long long>(frames),
              total_s > 0 ? frames / total_s : 0.0,
              human_rate(total_s > 0 ? bytes_video * 8.0 / total_s / 1000.0 : 0.0).c_str());
  if (opt.audio) {
    std::printf("  音频    : %lld 帧 (%.1f s), %d Hz %d 声道\n",
                static_cast<long long>(audio_frames),
                static_cast<double>(audio_frames) / audio_rate, audio_rate,
                audio_channels);
  }

  if (!errors.empty()) {
    LOG_ERROR("%s", errors.get().c_str());
    return 5;
  }
  return 0;
}
