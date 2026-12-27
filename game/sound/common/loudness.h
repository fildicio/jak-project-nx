#pragma once
/*!
 * AI-assisted. Makes the finished mix louder without crackling.
 *
 * The games mix as quietly as on the PS2, with about 20 dB of unused room above the loudest
 * moments. That is too quiet for the small Switch speakers. The mix is multiplied by a fixed gain;
 * a peak above the ceiling turns the gain down at once and it comes back within about 0.2 s, so
 * nothing is ever cut off (cut-off peaks are what crackles).
 */
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "common/versions/versions.h"

#include "game/sound/common/sound_types.h"

namespace snd {
/// Gain for the Switch. Measured with all sliders at 100%: Jak 1 averages -20 dB, the others about
/// -31 dB. This brings all four to roughly the same loudness.
inline float switch_gain(GameVersion game) {
  return game == GameVersion::Jak1 ? 1.5f : 3.f;
}

class Loudness {
 public:
  explicit Loudness(float gain) : m_gain(gain), m_now(gain) {}

  s16Output Run(s16Output in) {
    if (m_gain <= 1.f) {
      return in;
    }
    const float peak = float(std::max(std::abs(int(in.left)), std::abs(int(in.right))));
    m_now += (m_gain - m_now) * kRecover;
    if (peak * m_now > kCeiling) {
      m_now = kCeiling / peak;
    }
    s16Output out;
    out.left = s16(std::lrint(in.left * m_now));
    out.right = s16(std::lrint(in.right * m_now));
    return out;
  }

 private:
  static constexpr float kCeiling = 32000.f;
  static constexpr float kRecover = 1.f / (0.2f * 48000.f);  // 0.2 s at 48 kHz
  float m_gain;
  float m_now;
};
}  // namespace snd
