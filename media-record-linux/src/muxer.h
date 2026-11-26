// MP4/MKV 封装：libavformat 负责 Annex-B → avcC、索引、交错写入。
#pragma once

#include <mutex>
#include <string>

extern "C" {
#include <libavformat/avformat.h>
}

class Muxer {
 public:
  ~Muxer();

  bool open(const std::string& path, bool faststart, std::string* err);
  // 在 write_header 之前调用
  AVStream* add_stream(const AVCodecContext* enc, bool is_video, std::string* err);
  bool write_header(std::string* err);

  // 线程安全；内部 av_interleaved_write_frame 会接管 packet 引用。
  bool write(AVStream* stream, AVPacket* pkt, std::string* err);
  bool finish(std::string* err);

  bool needs_global_header() const {
    return oc_ != nullptr && (oc_->oformat->flags & AVFMT_GLOBALHEADER) != 0;
  }
  const std::string& path() const { return path_; }

 private:
  AVFormatContext* oc_ = nullptr;
  std::mutex mtx_;
  std::string path_;
};
