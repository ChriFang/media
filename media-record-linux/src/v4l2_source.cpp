#include "v4l2_source.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "clock.h"
#include "log.h"

namespace {

constexpr int kNumBuffers = 4;

const char* fourcc_str(uint32_t fmt, char out[5]) {
  out[0] = static_cast<char>(fmt & 0xff);
  out[1] = static_cast<char>((fmt >> 8) & 0xff);
  out[2] = static_cast<char>((fmt >> 16) & 0xff);
  out[3] = static_cast<char>((fmt >> 24) & 0xff);
  out[4] = '\0';
  return out;
}

bool to_av_pixfmt(uint32_t v4l2_fmt, AVPixelFormat* out) {
  switch (v4l2_fmt) {
    case V4L2_PIX_FMT_NV12: *out = AV_PIX_FMT_NV12; return true;
    case V4L2_PIX_FMT_YUYV: *out = AV_PIX_FMT_YUYV422; return true;
    case V4L2_PIX_FMT_UYVY: *out = AV_PIX_FMT_UYVY422; return true;
    case V4L2_PIX_FMT_YUV420: *out = AV_PIX_FMT_YUV420P; return true;
    case V4L2_PIX_FMT_MJPEG:  // 走解码器，此处的 pix_fmt 由解码结果决定
    case V4L2_PIX_FMT_JPEG:   *out = AV_PIX_FMT_YUVJ420P; return true;
    default: return false;
  }
}

}  // namespace

V4L2Source::V4L2Source(const Options& opt) : opt_(opt) {}

V4L2Source::~V4L2Source() { close(); }

bool V4L2Source::open(std::string* err) {
  close();

  fd_ = ::open(opt_.device.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd_ < 0) {
    *err = "打开 " + opt_.device + " 失败: " + std::strerror(errno);
    if (errno == ENOENT) {
      *err += "（设备不存在；若在容器/沙箱内运行，请确认 /dev/video* 已映射）";
    }
    return false;
  }

  v4l2_capability cap{};
  if (::ioctl(fd_, VIDIOC_QUERYCAP, &cap) < 0) {
    *err = std::string("VIDIOC_QUERYCAP 失败: ") + std::strerror(errno);
    close();
    return false;
  }
  const bool can_capture = (cap.capabilities & V4L2_CAP_VIDEO_CAPTURE) ||
                           (cap.device_caps & V4L2_CAP_VIDEO_CAPTURE);
  const bool can_stream = (cap.capabilities & V4L2_CAP_STREAMING) ||
                          (cap.device_caps & V4L2_CAP_STREAMING);
  if (!can_capture || !can_stream) {
    *err = std::string("设备 ") + reinterpret_cast<const char*>(cap.card) +
           " 不支持视频采集或流式 IO（可能是元数据节点，试试 /dev/video1）";
    close();
    return false;
  }
  LOG_INFO("打开设备 %s (%s)", opt_.device.c_str(),
           reinterpret_cast<const char*>(cap.card));

  if (!set_format(err)) { close(); return false; }
  if (!set_fps(err)) {
    LOG_WARN("%s", err->c_str());
    err->clear();
    fps_ = opt_.fps;
  }
  if (!init_buffers(err)) { close(); return false; }
  if (!start_stream(err)) { close(); return false; }

  if (v4l2_fmt_ == V4L2_PIX_FMT_MJPEG || v4l2_fmt_ == V4L2_PIX_FMT_JPEG) {
    const AVCodec* dec = avcodec_find_decoder(AV_CODEC_ID_MJPEG);
    if (dec == nullptr) {
      *err = "找不到 MJPEG 解码器";
      close();
      return false;
    }
    jpeg_dec_ = avcodec_alloc_context3(dec);
    jpeg_dec_->thread_count = 1;
    if (avcodec_open2(jpeg_dec_, dec, nullptr) < 0) {
      *err = "打开 MJPEG 解码器失败";
      close();
      return false;
    }
    decoded_ = av_frame_alloc();
    pkt_ = av_packet_alloc();
    LOG_INFO("MJPEG 摄像头：启用软件解码（部分 USB 摄像头只输出 MJPEG）");
  }

  char fcc[5];
  LOG_INFO("采集参数: %dx%d @ %dfps, 格式 %s, 缓冲 %d 个", width_, height_, fps_,
           fourcc_str(v4l2_fmt_, fcc), kNumBuffers);
  return true;
}

bool V4L2Source::try_format(uint32_t v4l2_fmt, uint32_t* actual) {
  v4l2_format fmt{};
  fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  fmt.fmt.pix.width = static_cast<uint32_t>(opt_.width);
  fmt.fmt.pix.height = static_cast<uint32_t>(opt_.height);
  fmt.fmt.pix.pixelformat = v4l2_fmt;
  fmt.fmt.pix.field = V4L2_FIELD_NONE;
  if (::ioctl(fd_, VIDIOC_S_FMT, &fmt) < 0) return false;
  *actual = fmt.fmt.pix.pixelformat;
  return *actual == v4l2_fmt;
}

bool V4L2Source::set_format(std::string* err) {
  struct Candidate {
    uint32_t fmt;
    const char* name;
  };
  // auto 模式：优先无损/低开销格式，最后才 MJPEG。
  // 对 USB2 摄像头，720p 以上往往只有 MJPEG 可用。
  const Candidate kAuto[] = {
      {V4L2_PIX_FMT_NV12, "NV12"},
      {V4L2_PIX_FMT_YUYV, "YUYV"},
      {V4L2_PIX_FMT_MJPEG, "MJPEG"},
  };
  const Candidate kForcedNv12[] = {{V4L2_PIX_FMT_NV12, "NV12"}};
  const Candidate kForcedYuyv[] = {{V4L2_PIX_FMT_YUYV, "YUYV"}};
  const Candidate kForcedMjpeg[] = {{V4L2_PIX_FMT_MJPEG, "MJPEG"}};

  const Candidate* list = kAuto;
  size_t count = sizeof(kAuto) / sizeof(kAuto[0]);
  if (opt_.pixfmt == "nv12") { list = kForcedNv12; count = 1; }
  else if (opt_.pixfmt == "yuyv") { list = kForcedYuyv; count = 1; }
  else if (opt_.pixfmt == "mjpeg") { list = kForcedMjpeg; count = 1; }

  for (size_t i = 0; i < count; ++i) {
    uint32_t actual = 0;
    if (!try_format(list[i].fmt, &actual)) {
      LOG_DEBUG("设备不支持 %s，尝试下一种格式", list[i].name);
      continue;
    }
    AVPixelFormat av_fmt = AV_PIX_FMT_NONE;
    if (!to_av_pixfmt(actual, &av_fmt)) {
      LOG_DEBUG("%s 无对应的 AV 像素格式，跳过", list[i].name);
      continue;
    }

    // 取回设备实际生效的分辨率
    v4l2_format got{};
    got.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (::ioctl(fd_, VIDIOC_G_FMT, &got) < 0) {
      *err = std::string("VIDIOC_G_FMT 失败: ") + std::strerror(errno);
      return false;
    }
    v4l2_fmt_ = actual;
    width_ = static_cast<int>(got.fmt.pix.width);
    height_ = static_cast<int>(got.fmt.pix.height);
    line_bytes_ = static_cast<int>(got.fmt.pix.bytesperline);
    pix_fmt_ = av_fmt;

    if (width_ != opt_.width || height_ != opt_.height) {
      LOG_WARN("设备不支持 %dx%d，已调整为 %dx%d", opt_.width, opt_.height,
               width_, height_);
    }
    char fcc[5];
    LOG_INFO("像素格式: %s (fourcc=%s)", list[i].name, fourcc_str(actual, fcc));
    return true;
  }

  *err = "设备不支持请求的像素格式（--pixfmt auto 依次尝试 NV12/YUYV/MJPEG）。"
         "用 --list-formats 查看设备实际支持的格式。";
  return false;
}

bool V4L2Source::set_fps(std::string* err) {
  v4l2_streamparm parm{};
  parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  if (::ioctl(fd_, VIDIOC_G_PARM, &parm) < 0) {
    *err = std::string("VIDIOC_G_PARM 失败: ") + std::strerror(errno);
    return false;
  }
  if (!(parm.parm.capture.capability & V4L2_CAP_TIMEPERFRAME)) {
    *err = "设备不支持设置帧率，使用默认帧率";
    return false;
  }
  parm.parm.capture.timeperframe.numerator = 1;
  parm.parm.capture.timeperframe.denominator = static_cast<uint32_t>(opt_.fps);
  if (::ioctl(fd_, VIDIOC_S_PARM, &parm) < 0) {
    *err = std::string("VIDIOC_S_PARM 失败: ") + std::strerror(errno);
    return false;
  }
  v4l2_streamparm got{};
  got.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  if (::ioctl(fd_, VIDIOC_G_PARM, &got) == 0) {
    const auto& tf = got.parm.capture.timeperframe;
    if (tf.numerator > 0 && tf.denominator > 0) {
      const int actual =
          static_cast<int>((tf.denominator + tf.numerator / 2) / tf.numerator);
      if (actual != opt_.fps) {
        LOG_WARN("设备实际帧率为 %dfps（请求 %dfps），按实际值编码", actual, opt_.fps);
      }
      fps_ = actual > 0 ? actual : opt_.fps;
      return true;
    }
  }
  fps_ = opt_.fps;
  return true;
}

bool V4L2Source::init_buffers(std::string* err) {
  v4l2_requestbuffers req{};
  req.count = kNumBuffers;
  req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  req.memory = V4L2_MEMORY_MMAP;
  if (::ioctl(fd_, VIDIOC_REQBUFS, &req) < 0) {
    *err = std::string("VIDIOC_REQBUFS 失败: ") + std::strerror(errno);
    return false;
  }
  if (req.count < 2) {
    *err = "驱动程序分配的缓冲区不足（" + std::to_string(req.count) + " 个）";
    return false;
  }

  buffers_.resize(req.count);
  for (uint32_t i = 0; i < req.count; ++i) {
    v4l2_buffer buf{};
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = i;
    if (::ioctl(fd_, VIDIOC_QUERYBUF, &buf) < 0) {
      *err = std::string("VIDIOC_QUERYBUF 失败: ") + std::strerror(errno);
      return false;
    }
    buffers_[i].length = buf.length;
    buffers_[i].start = ::mmap(nullptr, buf.length, PROT_READ | PROT_WRITE,
                               MAP_SHARED, fd_, buf.m.offset);
    if (buffers_[i].start == MAP_FAILED) {
      buffers_[i].start = nullptr;
      *err = std::string("mmap 失败: ") + std::strerror(errno);
      return false;
    }
    if (::ioctl(fd_, VIDIOC_QBUF, &buf) < 0) {
      *err = std::string("VIDIOC_QBUF 失败: ") + std::strerror(errno);
      return false;
    }
  }
  return true;
}

bool V4L2Source::start_stream(std::string* err) {
  v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  if (::ioctl(fd_, VIDIOC_STREAMON, &type) < 0) {
    *err = std::string("VIDIOC_STREAMON 失败: ") + std::strerror(errno);
    return false;
  }
  streaming_ = true;
  return true;
}

ReadResult V4L2Source::read(RawFrame* frame, int timeout_ms) {
  if (fd_ < 0) {
    last_error_ = "设备未打开";
    return ReadResult::kError;
  }

  // 上一帧用完，归还缓冲区
  if (pending_index_ >= 0) {
    v4l2_buffer buf{};
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = static_cast<uint32_t>(pending_index_);
    if (::ioctl(fd_, VIDIOC_QBUF, &buf) < 0) {
      last_error_ = std::string("VIDIOC_QBUF 失败: ") + std::strerror(errno);
      return ReadResult::kError;
    }
    pending_index_ = -1;
  }

  struct pollfd pfd {
    fd_, POLLIN, 0
  };
  int pr = ::poll(&pfd, 1, timeout_ms);
  if (pr < 0) {
    if (errno == EINTR) return ReadResult::kTimeout;
    last_error_ = std::string("poll 失败: ") + std::strerror(errno);
    return ReadResult::kError;
  }
  if (pr == 0) return ReadResult::kTimeout;
  if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
    last_error_ = "摄像头设备异常（可能已拔出）";
    return ReadResult::kError;
  }

  v4l2_buffer buf{};
  buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  buf.memory = V4L2_MEMORY_MMAP;
  if (::ioctl(fd_, VIDIOC_DQBUF, &buf) < 0) {
    if (errno == EAGAIN || errno == EINTR) return ReadResult::kTimeout;
    last_error_ = std::string("VIDIOC_DQBUF 失败: ") + std::strerror(errno);
    return ReadResult::kError;
  }
  if (buf.index >= buffers_.size() || buffers_[buf.index].start == nullptr) {
    last_error_ = "驱动返回了非法的缓冲区索引";
    return ReadResult::kError;
  }

  const int64_t pts_us =
      ((buf.flags & V4L2_BUF_FLAG_TIMESTAMP_MASK) == V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC)
          ? clk::timeval_to_us(buf.timestamp)
          : clk::now_us();

  if (v4l2_fmt_ == V4L2_PIX_FMT_MJPEG || v4l2_fmt_ == V4L2_PIX_FMT_JPEG) {
    std::string err;
    if (!decode_mjpeg(buffers_[buf.index].start, buf.bytesused, &err)) {
      last_error_ = err;
      return ReadResult::kError;
    }
    // 解码完成，缓冲区可立即归还
    if (::ioctl(fd_, VIDIOC_QBUF, &buf) < 0) {
      last_error_ = std::string("VIDIOC_QBUF 失败: ") + std::strerror(errno);
      return ReadResult::kError;
    }
    frame->data[0] = decoded_->data[0];
    frame->data[1] = decoded_->data[1];
    frame->data[2] = decoded_->data[2];
    frame->linesize[0] = decoded_->linesize[0];
    frame->linesize[1] = decoded_->linesize[1];
    frame->linesize[2] = decoded_->linesize[2];
    frame->width = decoded_->width;
    frame->height = decoded_->height;
    frame->pix_fmt = static_cast<AVPixelFormat>(decoded_->format);
    frame->pts_us = pts_us;
    return ReadResult::kFrame;
  }

  const auto& buffer = buffers_[buf.index];
  frame->data[0] = static_cast<const uint8_t*>(buffer.start);
  frame->data[1] = nullptr;
  frame->data[2] = nullptr;
  frame->linesize[0] = line_bytes_ > 0 ? line_bytes_ : width_;
  frame->linesize[1] = 0;
  frame->linesize[2] = 0;

  if (pix_fmt_ == AV_PIX_FMT_NV12) {
    frame->linesize[1] = frame->linesize[0];
    frame->data[1] = frame->data[0] + static_cast<size_t>(frame->linesize[0]) * height_;
  } else if (pix_fmt_ == AV_PIX_FMT_YUV420P) {
    // V4L2_PIX_FMT_YUV420 是平面 YUV420P，后续两个平面按行宽推
    frame->linesize[1] = frame->linesize[2] = frame->linesize[0] / 2;
    frame->data[1] = frame->data[0] + static_cast<size_t>(frame->linesize[0]) * height_;
    frame->data[2] = frame->data[1] +
                     static_cast<size_t>(frame->linesize[1]) * (height_ / 2);
  }

  frame->width = width_;
  frame->height = height_;
  frame->pix_fmt = pix_fmt_;
  frame->pts_us = pts_us;
  pending_index_ = static_cast<int>(buf.index);
  return ReadResult::kFrame;
}

bool V4L2Source::decode_mjpeg(const void* data, size_t size, std::string* err) {
  if (jpeg_dec_ == nullptr || decoded_ == nullptr || pkt_ == nullptr) {
    *err = "MJPEG 解码器未初始化";
    return false;
  }
  if (size < 2) {
    *err = "MJPEG 帧过短";
    return false;
  }
  av_frame_unref(decoded_);
  if (av_new_packet(pkt_, static_cast<int>(size)) < 0) {
    *err = "为 MJPEG 帧分配 packet 失败";
    return false;
  }
  std::memcpy(pkt_->data, data, size);

  int ret = avcodec_send_packet(jpeg_dec_, pkt_);
  av_packet_unref(pkt_);
  if (ret < 0 && ret != AVERROR(EAGAIN)) {
    *err = "MJPEG 解码失败: " + std::to_string(ret);
    return false;
  }
  bool got = false;
  while ((ret = avcodec_receive_frame(jpeg_dec_, decoded_)) >= 0) {
    got = true;
    break;
  }
  if (!got) {
    *err = "MJPEG 解码未产出图像（帧可能被截断）";
    return false;
  }
  return true;
}

void V4L2Source::close() {
  if (fd_ < 0) {
    if (jpeg_dec_ != nullptr) { avcodec_free_context(&jpeg_dec_); }
    if (decoded_ != nullptr) av_frame_free(&decoded_);
    if (pkt_ != nullptr) av_packet_free(&pkt_);
    return;
  }
  if (streaming_) {
    v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ::ioctl(fd_, VIDIOC_STREAMOFF, &type);
    streaming_ = false;
  }
  for (auto& b : buffers_) {
    if (b.start != nullptr && b.start != MAP_FAILED) {
      ::munmap(b.start, b.length);
    }
  }
  buffers_.clear();
  pending_index_ = -1;

  v4l2_requestbuffers req{};
  req.count = 0;
  req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  req.memory = V4L2_MEMORY_MMAP;
  ::ioctl(fd_, VIDIOC_REQBUFS, &req);

  ::close(fd_);
  fd_ = -1;

  if (jpeg_dec_ != nullptr) avcodec_free_context(&jpeg_dec_);
  if (decoded_ != nullptr) av_frame_free(&decoded_);
  if (pkt_ != nullptr) av_packet_free(&pkt_);
}

bool V4L2Source::list_formats(const std::string& device) {
  int fd = ::open(device.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    LOG_ERROR("打开 %s 失败: %s", device.c_str(), std::strerror(errno));
    return false;
  }

  v4l2_capability cap{};
  if (::ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0) {
    std::printf("设备: %s\n  驱动: %s\n  总线: %s\n  名称: %s\n\n", device.c_str(),
                reinterpret_cast<const char*>(cap.driver),
                reinterpret_cast<const char*>(cap.bus_info),
                reinterpret_cast<const char*>(cap.card));
  }

  for (uint32_t i = 0;; ++i) {
    v4l2_fmtdesc desc{};
    desc.index = i;
    desc.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (::ioctl(fd, VIDIOC_ENUM_FMT, &desc) < 0) break;

    char fcc[5];
    std::printf("[%u] %s  (%s)\n", i, fourcc_str(desc.pixelformat, fcc),
                reinterpret_cast<const char*>(desc.description));

    for (uint32_t j = 0;; ++j) {
      v4l2_frmsizeenum size{};
      size.index = j;
      size.pixel_format = desc.pixelformat;
      if (::ioctl(fd, VIDIOC_ENUM_FRAMESIZES, &size) < 0) break;

      if (size.type == V4L2_FRMSIZE_TYPE_DISCRETE) {
        std::printf("      %ux%u\n", size.discrete.width, size.discrete.height);
        // 顺带打印该分辨率下前几种帧率
        for (uint32_t k = 0; k < 6; ++k) {
          v4l2_frmivalenum iv{};
          iv.index = k;
          iv.pixel_format = desc.pixelformat;
          iv.width = size.discrete.width;
          iv.height = size.discrete.height;
          if (::ioctl(fd, VIDIOC_ENUM_FRAMEINTERVALS, &iv) < 0) break;
          if (iv.type == V4L2_FRMIVAL_TYPE_DISCRETE && iv.discrete.numerator > 0) {
            std::printf("          %u fps\n",
                        iv.discrete.denominator / iv.discrete.numerator);
          }
        }
      } else {
        std::printf("      %ux%u - %ux%u (步进)\n", size.stepwise.min_width,
                    size.stepwise.min_height, size.stepwise.max_width,
                    size.stepwise.max_height);
        break;
      }
    }
  }

  ::close(fd);
  return true;
}
