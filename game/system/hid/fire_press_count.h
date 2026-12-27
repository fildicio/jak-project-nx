#pragma once
/*!
 * AI-assisted: proof for "the fire button does not always work". Counts the presses of the two gun
 * buttons (L1, R1) that the controller sent, and those the game saw when it read the pad.
 * The controller side counts on the render thread, the game side on the EE thread.
 */
#include <atomic>
#include <cstdint>

#include "common/common_types.h"

namespace fire_press {
class Counter {
 public:
  void sent() { m_sent.fetch_add(1, std::memory_order_relaxed); }
  /// The game read the pad: one press is one change from up to down.
  void game_read(bool down) {
    if (down && !m_was_down) {
      m_seen.fetch_add(1, std::memory_order_relaxed);
    }
    m_was_down = down;
  }
  u32 total_sent() const { return m_sent.load(std::memory_order_relaxed); }
  u32 total_seen() const { return m_seen.load(std::memory_order_relaxed); }

 private:
  std::atomic<u32> m_sent{0}, m_seen{0};
  bool m_was_down = false;  // game side only
};
inline Counter g_l1, g_r1;
}  // namespace fire_press
