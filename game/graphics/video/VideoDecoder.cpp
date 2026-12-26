#include "VideoDecoder.h"

#include <atomic>
#include <mutex>

namespace {
std::mutex movie_texture_mutex;
std::shared_ptr<const VideoFrame> movie_texture_frame;
}  // namespace

#ifdef OPENGOAL_FFMPEG
std::unique_ptr<VideoDecoder> open_ffmpeg_video_decoder(const std::string& file_path);
#endif

bool video_decoding_supported() {
#ifdef OPENGOAL_FFMPEG
  return true;
#else
  return false;
#endif
}

std::unique_ptr<VideoDecoder> open_video_decoder(const std::string& file_path) {
#ifdef OPENGOAL_FFMPEG
  return open_ffmpeg_video_decoder(file_path);
#else
  (void)file_path;
  return nullptr;
#endif
}

void set_movie_texture_frame(std::shared_ptr<const VideoFrame> frame) {
  std::lock_guard<std::mutex> lock(movie_texture_mutex);
  movie_texture_frame = std::move(frame);
}

std::shared_ptr<const VideoFrame> get_movie_texture_frame() {
  std::lock_guard<std::mutex> lock(movie_texture_mutex);
  return movie_texture_frame;
}

std::shared_ptr<VideoFrame> VideoFramePool::acquire() {
  for (auto& frame : m_frames) {
    if (frame.use_count() == 1) {
      // another thread may have just dropped its reference: see its reads before writing
      std::atomic_thread_fence(std::memory_order_acquire);
      return frame;
    }
  }
  m_frames.push_back(std::make_shared<VideoFrame>());
  return m_frames.back();
}

void MovieStream::start(std::unique_ptr<VideoDecoder> decoder) {
  stop();
  m_decoder = std::move(decoder);
}

void MovieStream::stop() {
  m_decoder = nullptr;
  m_current = nullptr;
  m_next = nullptr;
  m_frames_decoded = 0;
  m_at_end = false;
}

bool MovieStream::decode() {
  if (!m_decoder || m_at_end) {
    return false;
  }
  auto frame = m_pool.acquire();
  if (!m_decoder->next_frame(frame.get())) {
    m_at_end = true;
    return false;
  }
  m_next = std::move(frame);
  m_frames_decoded++;
  return true;
}

bool MovieStream::show_next_frame() {
  if (!decode()) {
    return false;
  }
  m_current = std::move(m_next);
  m_next = nullptr;
  return true;
}

bool MovieStream::advance(double time, int max_frames) {
  for (int i = 0; i < max_frames; i++) {
    if (!m_next && !decode()) {
      break;
    }
    if (m_current && m_next->time_seconds > time) {
      break;
    }
    m_current = std::move(m_next);
    m_next = nullptr;
  }
  return !(m_at_end && !m_next);
}

bool MovieStream::rewind() {
  if (!m_decoder || !m_decoder->rewind()) {
    return false;
  }
  m_next = nullptr;
  m_frames_decoded = 0;
  m_at_end = false;
  return true;
}

MovieRect movie_letterbox(int fb_w, int fb_h, float display_aspect) {
  constexpr float MOVIE_ASPECT = 16.f / 9.f;
  int w = fb_w;
  int h = fb_h;
  if (display_aspect > MOVIE_ASPECT) {
    w = (int)(w * MOVIE_ASPECT / display_aspect);
  } else {
    h = (int)(h * display_aspect / MOVIE_ASPECT);
  }
  return {(fb_w - w) / 2, (fb_h - h) / 2, w, h};
}
