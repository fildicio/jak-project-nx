#pragma once
/*!
 * AI-assisted. A button that remembers a change the game has not seen yet.
 *
 * SDL events change the buttons on the render thread, the game looks once per game frame on the EE
 * thread. With a plain bool, a press that came and went between two looks was lost, and so was a
 * quick release while tapping. Here the game sees every press for at least one look, and sees the
 * button up between two presses.
 */
#include <atomic>

#include "common/common_types.h"

class LatchedButton {
 public:
  LatchedButton(bool down = false) : m_state(down ? kDown : 0) {}

  /// Render thread: the button as the controller reports it. Repeating a value changes nothing.
  LatchedButton& operator=(bool down) {
    u8 old = m_state.load();
    u8 next;
    do {
      if (bool(old & kDown) == down) {
        return *this;
      }
      next = down ? (old | kDown | kPressed) : ((old & ~kDown) | kReleased);
    } while (!m_state.compare_exchange_weak(old, next));
    return *this;
  }

  /// The button right now.
  operator bool() const { return m_state.load() & kDown; }

  /// Render thread: up, and forget what the game has not seen.
  void reset() { m_state.store(0); }

  /// Game thread, once per look: at most one change per look.
  bool look() {
    const u8 s = m_state.fetch_and(u8(~(kPressed | kReleased)));
    if (m_last_look) {
      // A new press or release since the last look: show the button up first, the press next time.
      m_last_look = (s & kDown) && !(s & (kPressed | kReleased));
      m_owed_press = s & kPressed;
    } else {
      m_last_look = (s & (kDown | kPressed)) || m_owed_press;
      m_owed_press = false;
    }
    return m_last_look;
  }

 private:
  static constexpr u8 kDown = 1, kPressed = 2, kReleased = 4;
  std::atomic<u8> m_state;
  bool m_last_look = false;   // game thread only
  bool m_owed_press = false;  // game thread only
};
