#include <cstdio>
#include <cstring>

#include "VideoDecoder.h"

#include "common/log/log.h"
#include "common/util/FileUtil.h"
#include "common/util/FsLock.h"

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"
#include "libavutil/mem.h"
#include "libavutil/pixdesc.h"
}

#ifdef __SWITCH__
// devkitPro's av_get_random_seed() reads the cycle counter (pmccntr_el0), which user code may
// not do on Horizon; the linker redirects FFmpeg's calls here (--wrap). randomGet is libnx.
extern "C" void randomGet(void* buf, size_t len);
extern "C" uint32_t __wrap_av_get_random_seed(void) {
  uint32_t seed = 0;
  randomGet(&seed, sizeof(seed));
  return seed;
}
#endif

namespace {

// block size of the movie file reads: never the whole file in memory
constexpr int IO_BLOCK_SIZE = 64 * 1024;

class FFmpegVideoDecoder : public VideoDecoder {
 public:
  ~FFmpegVideoDecoder() override { close(); }

  bool open(const std::string& file_path) {
    m_file_path = file_path;
    if (!open_io()) {
      lg::error("[video] failed to open {}", file_path);
      return false;
    }
    if (avformat_open_input(&m_format, file_path.c_str(), nullptr, nullptr) < 0) {
      lg::error("[video] failed to open {}", file_path);
      return false;
    }
    if (avformat_find_stream_info(m_format, nullptr) < 0) {
      lg::error("[video] no stream info in {}", file_path);
      return false;
    }
    const AVCodec* codec = nullptr;
    m_stream = av_find_best_stream(m_format, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (m_stream < 0 || !codec) {
      lg::error("[video] no decodable video stream in {}", file_path);
      return false;
    }
    const AVStream* stream = m_format->streams[m_stream];
    m_codec = avcodec_alloc_context3(codec);
    if (m_codec) {
      m_codec->thread_count = 1;  // decode on the calling thread, never spawn workers
    }
    if (!m_codec || avcodec_parameters_to_context(m_codec, stream->codecpar) < 0 ||
        avcodec_open2(m_codec, codec, nullptr) < 0) {
      lg::error("[video] failed to set up the {} decoder for {}", codec->name, file_path);
      return false;
    }
    if (m_codec->width <= 0 || m_codec->height <= 0) {
      lg::error("[video] no picture size in {}", file_path);  // empty or truncated file
      return false;
    }
    AVRational rate = m_codec->framerate;
    if (!rate.num || !rate.den) {
      rate = stream->r_frame_rate;
    }
    if (!rate.num || !rate.den) {
      rate = stream->avg_frame_rate;
    }
    if (!rate.num || !rate.den) {
      lg::error("[video] unknown frame rate in {}", file_path);
      return false;
    }
    m_frames_per_second = av_q2d(rate);
    m_packet = av_packet_alloc();
    m_frame = av_frame_alloc();
    m_frame_idx = 0;
    m_draining = false;
    return m_packet && m_frame;
  }

  int width() const override { return m_codec->width; }
  int height() const override { return m_codec->height; }
  double frames_per_second() const override { return m_frames_per_second; }

  bool next_frame(VideoFrame* out) override {
    while (true) {
      int result = avcodec_receive_frame(m_codec, m_frame);
      if (result == 0) {
        bool ok = copy_frame(out);
        av_frame_unref(m_frame);
        return ok;
      }
      if (result != AVERROR(EAGAIN) || m_draining) {
        return false;
      }
      result = av_read_frame(m_format, m_packet);
      if (result < 0) {
        m_draining = true;
        avcodec_send_packet(m_codec, nullptr);
        continue;
      }
      if (m_packet->stream_index == m_stream) {
        avcodec_send_packet(m_codec, m_packet);
      }
      av_packet_unref(m_packet);
    }
  }

  bool rewind() override {
    close();
    return open(m_file_path);
  }

 private:
  // Our own reader instead of FFmpeg's file protocol, so every SD access takes the FS lock.
  bool open_io() {
    {
      SWITCH_FS_LOCK();
      m_file = file_util::open_file(m_file_path, "rb");
    }
    if (!m_file) {
      return false;
    }
    u8* buffer = (u8*)av_malloc(IO_BLOCK_SIZE);
    m_io = buffer ? avio_alloc_context(buffer, IO_BLOCK_SIZE, 0, this, read_cb, nullptr, seek_cb)
                  : nullptr;
    if (!m_io) {
      av_free(buffer);
      return false;
    }
    m_format = avformat_alloc_context();
    if (!m_format) {
      return false;
    }
    m_format->pb = m_io;
    return true;
  }

  static int read_cb(void* opaque, u8* buf, int size) {
    auto* self = (FFmpegVideoDecoder*)opaque;
    SWITCH_FS_LOCK();
    const size_t got = fread(buf, 1, size, self->m_file);
    if (got) {
      return (int)got;
    }
    return ferror(self->m_file) ? AVERROR(EIO) : AVERROR_EOF;
  }

  static int64_t seek_cb(void* opaque, int64_t offset, int whence) {
    auto* self = (FFmpegVideoDecoder*)opaque;
    SWITCH_FS_LOCK();
    if (whence == AVSEEK_SIZE) {
      const long at = ftell(self->m_file);
      if (at < 0 || fseek(self->m_file, 0, SEEK_END)) {
        return -1;
      }
      const long size = ftell(self->m_file);
      fseek(self->m_file, at, SEEK_SET);
      return size;
    }
    if (fseek(self->m_file, (long)offset, whence & ~AVSEEK_FORCE)) {
      return -1;
    }
    return ftell(self->m_file);
  }

  bool copy_frame(VideoFrame* out) {
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get((AVPixelFormat)m_frame->format);
    if (!desc || desc->nb_components != 3 || desc->log2_chroma_w != 1 || desc->log2_chroma_h != 1 ||
        desc->comp[0].depth != 8 || !(desc->flags & AV_PIX_FMT_FLAG_PLANAR)) {
      lg::error("[video] unsupported pixel format {}", desc ? desc->name : "?");
      return false;
    }
    out->width = m_frame->width;
    out->height = m_frame->height;
    out->time_seconds = m_frame_idx++ / m_frames_per_second;
    copy_plane(&out->y, 0, out->width, out->height);
    copy_plane(&out->u, 1, (out->width + 1) / 2, (out->height + 1) / 2);
    copy_plane(&out->v, 2, (out->width + 1) / 2, (out->height + 1) / 2);
    return true;
  }

  void copy_plane(std::vector<u8>* out, int plane, int w, int h) {
    out->resize(w * h);
    for (int row = 0; row < h; row++) {
      memcpy(out->data() + row * w, m_frame->data[plane] + row * m_frame->linesize[plane], w);
    }
  }

  void close() {
    av_frame_free(&m_frame);
    av_packet_free(&m_packet);
    avcodec_free_context(&m_codec);
    avformat_close_input(&m_format);  // leaves a caller-provided pb alone
    if (m_io) {
      av_freep(&m_io->buffer);
      avio_context_free(&m_io);
    }
    if (m_file) {
      SWITCH_FS_LOCK();
      fclose(m_file);
      m_file = nullptr;
    }
  }

  std::string m_file_path;
  FILE* m_file = nullptr;
  AVIOContext* m_io = nullptr;
  AVFormatContext* m_format = nullptr;
  AVCodecContext* m_codec = nullptr;
  AVPacket* m_packet = nullptr;
  AVFrame* m_frame = nullptr;
  int m_stream = -1;
  double m_frames_per_second = 0;
  s64 m_frame_idx = 0;
  bool m_draining = false;
};

}  // namespace

std::unique_ptr<VideoDecoder> open_ffmpeg_video_decoder(const std::string& file_path) {
  auto decoder = std::make_unique<FFmpegVideoDecoder>();
  if (!decoder->open(file_path)) {
    return nullptr;
  }
  return decoder;
}
