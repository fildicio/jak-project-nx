#pragma once
// Effect test (AI-assisted, Jak X): hides one part of the picture at a time and logs what the GPU
// then saves. Off unless sdmc:/switch/jakx/gk_effecttest.txt exists. Stand still while it runs.
// No deko3d here, so test/test_jakx_opaque.cpp can run it on the PC.
#include <cstdio>
#include <string>
#include <string_view>

namespace dkeffect {

// The shaders without alpha test and the draws without blending (same picture, less work).
inline bool g_fast_paths = true;

enum class Part { None, Ground, Objects, Plants, Cars, Sky, Water, Shadows, Particles, Blur, FastPaths, Count };

inline constexpr const char* kPartNames[(int)Part::Count] = {
    "nothing", "ground", "objects", "plants",      "cars and people", "sky",
    "water",   "shadows", "particles", "motion blur", "fast paths"};

// Native splits: 0 ground, 1 plants, 2 objects.
inline Part part_of_native(int module) {
  return module == 0 ? Part::Ground : module == 1 ? Part::Plants : Part::Objects;
}

// Only buckets that just draw into the picture; everything else (textures, menus) is never hidden.
inline Part part_of_bucket(std::string_view name) {
  auto starts = [&](std::string_view s) { return name.substr(0, s.size()) == s; };
  if (starts("MERC_") || starts("EMERC_") || starts("GMERC")) {
    return Part::Cars;
  }
  if (name == "SKY") {
    return Part::Sky;
  }
  if (starts("OCEAN_")) {
    return Part::Water;
  }
  if (starts("SHADOW")) {
    return Part::Shadows;
  }
  if (starts("PARTICLES")) {
    return Part::Particles;
  }
  if (name == "BUCKET784") {
    return Part::Blur;
  }
  return Part::None;
}

class Runner {
 public:
  static constexpr int kTurn = 120;  // frames per turn
  static constexpr int kSkip = 8;    // the first ones still hold the old picture's times

  bool on = false;

  // The part hidden this frame. Every second turn shows everything, so a moving scene matters less.
  Part hidden() const {
    return on && m_turn % 2 == 1 ? (Part)(1 + m_turn / 2) : Part::None;
  }
  bool hides(Part p) const { return p != Part::None && hidden() == p; }

  // Once per frame with the GPU time of the picture. Returns a line to log, or "".
  std::string frame(double gpu_ms) {
    if (!on) {
      return "";
    }
    if (m_frame >= kSkip && gpu_ms > 0) {
      m_sum += gpu_ms;
      m_count++;
    }
    if (++m_frame < kTurn) {
      return "";
    }
    const double mean = m_count ? m_sum / m_count : 0;
    std::string line;
    if (m_turn % 2 == 0) {
      m_all = mean;
    } else {
      char text[128];
      snprintf(text, sizeof(text), "[dk] effect test: without %s %.2f ms, with %.2f ms, costs %.2f",
               kPartNames[(int)hidden()], mean, m_all, m_all - mean);
      line = text;
    }
    m_turn = (m_turn + 1) % (2 * ((int)Part::Count - 1));
    m_frame = m_count = 0;
    m_sum = 0;
    return line;
  }

 private:
  int m_turn = 0, m_frame = 0, m_count = 0;
  double m_sum = 0, m_all = 0;
};

}  // namespace dkeffect
