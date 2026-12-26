// Jak X movies (AI-assisted): decoder, frame reuse, pacing / end of movie, letterbox, shader.
// The clip is a synthetic MPEG-2 stream written here, no game data. To also decode real movies:
//   JAKX_MOVIE_DIR=<out/jakx/iso> goalc-test --gtest_filter='JakXMovie.RealFiles'

#include <cstdlib>
#include <cstring>
#include <set>

#include "common/util/FileUtil.h"
#include "common/util/Timer.h"

#include "game/graphics/deko3d_renderer/dkgl/dkgl_uniform_table.inc"
#include "game/graphics/video/VideoDecoder.h"

#include "gtest/gtest.h"

namespace {

// ---- a tiny MPEG-2 elementary stream: gray I-frames, one value per frame ----------------------
struct BitWriter {
  std::vector<u8> out;
  u32 acc = 0;
  int count = 0;
  void put(u32 value, int bits) {
    for (int i = bits - 1; i >= 0; i--) {
      acc = (acc << 1) | ((value >> i) & 1);
      if (++count == 8) {
        out.push_back(acc);
        acc = 0;
        count = 0;
      }
    }
  }
  void start_code(u8 code) {
    if (count) {
      put(0, 8 - count);
    }
    put(0x000001, 24);
    put(code, 8);
  }
};

constexpr int kClipSize = 32;  // 2 x 2 macroblocks
int clip_luma(int frame) {
  return 128 + 32 + 4 * frame;  // the DC differential must stay in 32..63
}

std::vector<u8> make_clip(int frames) {
  BitWriter w;
  w.start_code(0xb3);  // sequence header
  w.put(kClipSize, 12);
  w.put(kClipSize, 12);
  w.put(1, 4);  // square pixels
  w.put(3, 4);  // 25 fps
  w.put(1000, 18);
  w.put(1, 1);
  w.put(112, 10);
  w.put(0, 3);
  w.start_code(0xb5);  // sequence extension: main profile, progressive, 4:2:0
  w.put(1, 4);
  w.put(0x48, 8);
  w.put(1, 1);
  w.put(1, 2);
  w.put(0, 16);
  w.put(1, 1);
  w.put(0, 16);
  for (int f = 0; f < frames; f++) {
    w.start_code(0x00);  // picture header: I
    w.put(f, 10);
    w.put(1, 3);
    w.put(0xffff, 16);
    w.put(0, 1);
    w.start_code(0xb5);  // picture coding extension: frame picture
    w.put(8, 4);
    w.put(0xffff, 16);
    w.put(0, 2);  // 8 bit DC
    w.put(3, 2);  // frame
    w.put(0b0100000110, 10);  // tff, frame_pred, ..., chroma_420, progressive
    for (int row = 0; row < kClipSize / 16; row++) {
      w.start_code(row + 1);  // slice
      w.put(8, 5);
      w.put(0, 1);
      for (int mb = 0; mb < kClipSize / 16; mb++) {
        w.put(1, 1);  // address increment 1
        w.put(1, 1);  // intra
        for (int block = 0; block < 4; block++) {
          if (mb == 0 && block == 0) {
            w.put(0b11110, 5);  // dct_dc_size 6
            w.put(clip_luma(f) - 128, 6);
          } else {
            w.put(0b100, 3);  // size 0: same DC as before
          }
          w.put(0b10, 2);  // end of block
        }
        for (int block = 0; block < 2; block++) {
          w.put(0b00, 2);
          w.put(0b10, 2);
        }
      }
    }
  }
  w.start_code(0xb7);
  return w.out;
}

fs::path write_temp(const std::string& name, const std::vector<u8>& data) {
  const auto path = fs::temp_directory_path() / name;
  file_util::write_binary_file(path, data.data(), data.size());
  return path;
}

// a decoder with `count` frames at 10 fps, for the pacing logic
class FakeDecoder : public VideoDecoder {
 public:
  explicit FakeDecoder(int count) : m_count(count) {}
  int width() const override { return 4; }
  int height() const override { return 4; }
  double frames_per_second() const override { return 10; }
  bool next_frame(VideoFrame* out) override {
    if (m_next >= m_count) {
      return false;
    }
    out->width = out->height = 4;
    out->time_seconds = m_next / 10.0;
    out->y.assign(16, (u8)m_next);
    m_next++;
    return true;
  }
  bool rewind() override {
    m_next = 0;
    return true;
  }

 private:
  int m_count;
  int m_next = 0;
};

}  // namespace

TEST(JakXMovie, MissingAndBadFilesDoNotOpen) {
  EXPECT_EQ(open_video_decoder("/nonexistent/NOPE.M2V"), nullptr);
  const auto bad = write_temp("jakx_movie_bad.m2v", std::vector<u8>(4096, 0x5a));
  EXPECT_EQ(open_video_decoder(bad.string()), nullptr);
  const auto empty = write_temp("jakx_movie_empty.ipu", {});
  EXPECT_EQ(open_video_decoder(empty.string()), nullptr);
}

TEST(JakXMovie, DecodesRewindsAndEnds) {
  if (!video_decoding_supported()) {
    GTEST_SKIP() << "built without FFmpeg";
  }
  constexpr int kFrames = 6;
  const auto path = write_temp("jakx_movie_tiny.m2v", make_clip(kFrames));
  auto decoder = open_video_decoder(path.string());
  ASSERT_TRUE(decoder);
  EXPECT_EQ(decoder->width(), kClipSize);
  EXPECT_EQ(decoder->height(), kClipSize);
  EXPECT_DOUBLE_EQ(decoder->frames_per_second(), 25);
  for (int pass = 0; pass < 2; pass++) {
    VideoFrame frame;
    for (int f = 0; f < kFrames; f++) {
      ASSERT_TRUE(decoder->next_frame(&frame)) << "pass " << pass << " frame " << f;
      EXPECT_NEAR(frame.time_seconds, f / 25.0, 1e-9);
      ASSERT_EQ(frame.y.size(), size_t(kClipSize * kClipSize));
      ASSERT_EQ(frame.u.size(), size_t(kClipSize * kClipSize / 4));
      EXPECT_NEAR(frame.y[0], clip_luma(f), 1);
      EXPECT_NEAR(frame.y.back(), clip_luma(f), 1);
      EXPECT_NEAR(frame.u[0], 128, 1);
    }
    EXPECT_FALSE(decoder->next_frame(&frame));
    EXPECT_FALSE(decoder->next_frame(&frame));
    ASSERT_TRUE(decoder->rewind());
  }
}

TEST(JakXMovie, PacingFollowsTheClockAndEnds) {
  MovieStream movie;
  movie.start(std::make_unique<FakeDecoder>(20));
  EXPECT_TRUE(movie.advance(0.0, 8));
  ASSERT_TRUE(movie.current());
  EXPECT_EQ(movie.current()->y[0], 0);
  EXPECT_TRUE(movie.advance(0.05, 8));  // the next frame is not due yet
  EXPECT_EQ(movie.current()->y[0], 0);
  EXPECT_TRUE(movie.advance(0.25, 8));
  EXPECT_EQ(movie.current()->y[0], 2);
  EXPECT_TRUE(movie.advance(100.0, 8));  // far behind: at most 8 frames per call
  EXPECT_EQ(movie.current()->y[0], 10);
  EXPECT_TRUE(movie.advance(100.0, 8));
  EXPECT_FALSE(movie.advance(100.0, 8));  // past the last frame
  EXPECT_EQ(movie.frames_decoded(), 20u);
  EXPECT_FALSE(movie.show_next_frame());
  ASSERT_TRUE(movie.rewind());
  EXPECT_EQ(movie.frames_decoded(), 0u);
  EXPECT_TRUE(movie.show_next_frame());
  EXPECT_EQ(movie.current()->y[0], 0);
  movie.stop();
  EXPECT_FALSE(movie.current());
  EXPECT_FALSE(movie.rewind());
}

TEST(JakXMovie, FrameBuffersAreReusedButNeverWhileHeld) {
  MovieStream movie;
  movie.start(std::make_unique<FakeDecoder>(100));
  std::shared_ptr<const VideoFrame> held;  // what the renderer still draws
  std::set<const VideoFrame*> seen;
  for (int i = 0; i < 50; i++) {
    ASSERT_TRUE(movie.show_next_frame());
    ASSERT_NE(movie.current().get(), held.get());
    if (held) {
      EXPECT_EQ(held->y[0], i - 1);  // not overwritten by the newer decode
    }
    held = movie.current();
    seen.insert(held.get());
  }
  EXPECT_LE(movie.pool_size(), 3u);
  EXPECT_EQ(seen.size(), movie.pool_size());
}

TEST(JakXMovie, Letterbox) {
  const MovieRect full = movie_letterbox(1280, 720, 1280.f / 720.f);
  EXPECT_EQ(full.x, 0);
  EXPECT_EQ(full.w, 1280);
  EXPECT_EQ(full.h, 720);
  const MovieRect tall = movie_letterbox(640, 480, 4.f / 3.f);
  EXPECT_EQ(tall.w, 640);
  EXPECT_EQ(tall.h, 360);
  EXPECT_EQ(tall.y, 60);
}

TEST(JakXMovie, DkglHasTheYuvProgram) {
  const dkgl::ProgramUniformTable* table = nullptr;
  for (const auto& p : dkgl::kProgramUniformTables) {
    if (std::strcmp(p.program_name, "movie_yuv") == 0) {
      table = &p;
    }
  }
  ASSERT_TRUE(table);
  const auto dir = file_util::get_jak_project_dir() / "game/graphics/deko3d_renderer/shaders/dkgl";
  const auto frag = file_util::read_text_file(dir / "movie_yuv.frag.glsl");
  // MovieRenderer binds the planes to units 0, 1, 2
  EXPECT_NE(frag.find("binding = 0) uniform highp sampler2D tex_y"), std::string::npos);
  EXPECT_NE(frag.find("binding = 1) uniform highp sampler2D tex_u"), std::string::npos);
  EXPECT_NE(frag.find("binding = 2) uniform highp sampler2D tex_v"), std::string::npos);
}

TEST(JakXMovie, RealFiles) {
  const char* dir = std::getenv("JAKX_MOVIE_DIR");
  if (!dir || !video_decoding_supported()) {
    GTEST_SKIP() << "set JAKX_MOVIE_DIR to decode game movies";
  }
  for (const char* name : {"INTRO.M2V", "THX.M2V", "INTRO.PAL", "LOGO.IPU", "ASHELIN.IPU"}) {
    Timer open_timer;
    auto decoder = open_video_decoder((fs::path(dir) / name).string());
    ASSERT_TRUE(decoder) << name;
    const double open_ms = open_timer.getMs();
    VideoFrame frame;
    int frames = 0;
    double total = 0, worst = 0;
    while (true) {
      Timer t;
      if (!decoder->next_frame(&frame)) {
        break;
      }
      const double ms = t.getMs();
      total += ms;
      worst = std::max(worst, ms);
      frames++;
    }
    EXPECT_GT(frames, 0) << name;
    printf("%s: %dx%d %.3f fps, %d frames, open %.1f ms, decode avg %.2f ms max %.2f ms\n", name,
           decoder->width(), decoder->height(), decoder->frames_per_second(), frames, open_ms,
           frames ? total / frames : 0, worst);
    EXPECT_TRUE(decoder->rewind());
    EXPECT_TRUE(decoder->next_frame(&frame));
  }
}
