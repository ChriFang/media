#include "muxer.h"

#include <unistd.h>

#include <cstring>

extern "C" {
#include <libavutil/opt.h>
}

#include "log.h"

namespace {

std::string ff_err(int ret) {
  char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
  av_strerror(ret, buf, sizeof(buf));
  return buf;
}

}  // namespace

Muxer::~Muxer() {
  if (oc_ != nullptr) {
    if (oc_->pb != nullptr) avio_closep(&oc_->pb);
    avformat_free_context(oc_);
    oc_ = nullptr;
  }
}

bool Muxer::open(const std::string& path, bool faststart, std::string* err) {
  path_ = path;
  int ret = avformat_alloc_output_context2(&oc_, nullptr, nullptr, path.c_str());
  if (ret < 0 || oc_ == nullptr) {
    *err = "无法推断输出格式（" + path + "）: " + ff_err(ret);
    return false;
  }
  LOG_INFO("输出格式: %s%s", oc_->oformat->name,
           faststart ? "（moov 前置）" : "");

  // 保留 faststart 选择，实际在 write_header 时使用
  av_opt_set(oc_->priv_data, "movflags", faststart ? "+faststart" : "0", 0);
  return true;
}

AVStream* Muxer::add_stream(const AVCodecContext* enc, bool is_video, std::string* err) {
  AVStream* st = avformat_new_stream(oc_, nullptr);
  if (st == nullptr) {
    *err = "avformat_new_stream 失败";
    return nullptr;
  }
  int ret = avcodec_parameters_from_context(st->codecpar, enc);
  if (ret < 0) {
    *err = "avcodec_parameters_from_context 失败: " + ff_err(ret);
    return nullptr;
  }
  st->time_base = enc->time_base;
  st->codecpar->codec_tag = 0;
  if (is_video) {
    st->avg_frame_rate = enc->framerate;
    st->r_frame_rate = enc->framerate;
  }
  return st;
}

bool Muxer::write_header(std::string* err) {
  if (oc_ == nullptr) {
    *err = "Muxer 未初始化";
    return false;
  }
  if (::access(path_.c_str(), F_OK) == 0) {
    LOG_WARN("输出文件 %s 已存在，将被覆盖", path_.c_str());
  }
  if ((oc_->oformat->flags & AVFMT_NOFILE) == 0) {
    int ret = avio_open(&oc_->pb, path_.c_str(), AVIO_FLAG_WRITE);
    if (ret < 0) {
      *err = "无法创建输出文件 " + path_ + ": " + ff_err(ret);
      return false;
    }
  }
  AVDictionary* opts = nullptr;
  int ret = avformat_write_header(oc_, &opts);
  av_dict_free(&opts);
  if (ret < 0) {
    *err = "avformat_write_header 失败: " + ff_err(ret);
    return false;
  }
  return true;
}

bool Muxer::write(AVStream* stream, AVPacket* pkt, std::string* err) {
  {
    std::lock_guard<std::mutex> lock(mtx_);
    pkt->stream_index = stream->index;
    int ret = av_interleaved_write_frame(oc_, pkt);  // 接管 pkt
    if (ret < 0) {
      *err = "av_interleaved_write_frame 失败: " + ff_err(ret);
      return false;
    }
  }
  return true;
}

bool Muxer::finish(std::string* err) {
  std::lock_guard<std::mutex> lock(mtx_);
  if (oc_ == nullptr) return true;
  int ret = av_write_trailer(oc_);
  if (ret < 0) {
    *err = "av_write_trailer 失败: " + ff_err(ret);
    // 继续关闭资源
  }
  if (oc_->pb != nullptr) avio_closep(&oc_->pb);
  avformat_free_context(oc_);
  oc_ = nullptr;
  return ret >= 0;
}
