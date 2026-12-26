#pragma once

#include <memory>
#include <string>
#include <vector>

#include "common/common_types.h"

// generic video decoder interface, in case we ever want more options than ffmpeg

struct VideoFrame {
  int width = 0;
  int height = 0;
  double time_seconds = 0;
  std::vector<u8> y, u, v;
};

class VideoDecoder {
 public:
  virtual ~VideoDecoder() = default;
  virtual int width() const = 0;
  virtual int height() const = 0;
  virtual double frames_per_second() const = 0;
  // false at the end of the video, or if decoding failed
  virtual bool next_frame(VideoFrame* out) = 0;
  // restart from the first frame
  virtual bool rewind() = 0;
};

// Reuses frame buffers, so playback does not allocate per frame. A frame is free again once
// the pool holds the only reference (the renderer keeps one while it draws it).
class VideoFramePool {
 public:
  std::shared_ptr<VideoFrame> acquire();
  size_t size() const { return m_frames.size(); }

 private:
  std::vector<std::shared_ptr<VideoFrame>> m_frames;
};

// Frame pacing and end-of-movie logic on top of a decoder.
class MovieStream {
 public:
  void start(std::unique_ptr<VideoDecoder> decoder);
  void stop();
  // Decodes one frame and makes it current. false = no more frames.
  bool show_next_frame();
  // Catches up with `time` (seconds), decoding at most max_frames. false = movie is over.
  bool advance(double time, int max_frames);
  bool rewind();
  std::shared_ptr<const VideoFrame> current() const { return m_current; }
  u32 frames_decoded() const { return m_frames_decoded; }
  size_t pool_size() const { return m_pool.size(); }

 private:
  bool decode();

  std::unique_ptr<VideoDecoder> m_decoder;
  VideoFramePool m_pool;
  std::shared_ptr<VideoFrame> m_current;
  std::shared_ptr<VideoFrame> m_next;
  u32 m_frames_decoded = 0;
  bool m_at_end = false;
};

struct MovieRect {
  int x, y, w, h;
};
// Where a 16:9 movie goes in a fb_w x fb_h target (same letterboxing as the GL renderer).
MovieRect movie_letterbox(int fb_w, int fb_h, float display_aspect);

bool video_decoding_supported();

std::unique_ptr<VideoDecoder> open_video_decoder(const std::string& file_path);

void set_movie_texture_frame(std::shared_ptr<const VideoFrame> frame);
std::shared_ptr<const VideoFrame> get_movie_texture_frame();
