#pragma once
/*!
 * FIX 220 (AI-assisted): Jak X explosions covered the screen up to 85 times with smoke, 46 ms of GPU
 * time at 360 lines (log of 2026-12-29: 25 fps for seconds). The more smoke, the smaller the layer it
 * is drawn in; normal effects keep the full layer height. Pure logic, host tested.
 */
#include <algorithm>

namespace dkparticles {
constexpr int kSteps = 4;
constexpr float kScale[kSteps] = {1.f, 0.75f, 0.5f, 0.4f};    // 360, 270, 180, 144 lines
constexpr float kMaxCover[kSteps - 1] = {10.f, 18.f, 40.f};   // screens of particles a step takes
constexpr int kHoldFrames = 20;                               // before going back up one step
constexpr float kUpMargin = 0.8f;

inline int step_height(int base_h, int step) {
  return std::max(2, (int)(base_h * kScale[step] + 0.5f)) & ~1;
}

class StepPicker {
 public:
  //! cover = how many times this frame's particles fill the screen. Down at once, up slowly.
  int pick(float cover) {
    int want = 0;
    while (want < kSteps - 1 && cover > kMaxCover[want]) {
      want++;
    }
    if (want >= m_step) {
      m_step = want;
      m_hold = kHoldFrames;
    } else if (cover > kMaxCover[m_step - 1] * kUpMargin) {
      m_hold = kHoldFrames;  // still close to the limit
    } else if (--m_hold <= 0) {
      m_step--;
      m_hold = kHoldFrames;
    }
    return m_step;
  }

 private:
  int m_step = 0;
  int m_hold = 0;
};
}  // namespace dkparticles
