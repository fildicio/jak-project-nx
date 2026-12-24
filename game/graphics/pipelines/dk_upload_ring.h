#pragma once
/*!
 * FIX 186 (AI-assisted): slot rotation for texture uploads. Pure logic, no deko3d (host tested).
 *
 * Every texture upload used to submit its copy and then wait for it (~5 ms a time while the GPU is
 * busy), so loading an area cost one wait per texture. Now each upload uses the next of kSlots
 * staging + command areas, and the CPU only waits when a slot comes round again or, once per frame,
 * right before the frame that may sample the textures is submitted.
 *
 * Invariant: the GPU never reads current(), so the caller may always overwrite it.
 */
#include <cstdint>

namespace dkupload {
constexpr uint32_t kSlots = 8;

class Ring {
 public:
  uint32_t current() const { return m_cur; }

  //! current() was submitted: move on to the next slot, waiting for its old copy if it has one.
  //! wait(slot) -> bool (false = the GPU did not answer in time).
  template <typename Wait>
  bool submitted(Wait&& wait) {
    m_busy[m_cur] = true;
    m_last = m_cur;
    m_cur = (m_cur + 1) % kSlots;
    if (!m_busy[m_cur]) {
      return true;
    }
    m_busy[m_cur] = false;
    return wait(m_cur);
  }

  //! Wait until every submitted copy is done. One queue runs them in order, so the newest is enough.
  template <typename Wait>
  bool drain(Wait&& wait) {
    bool any = false;
    for (bool& b : m_busy) {
      any |= b;
      b = false;
    }
    return any ? wait(m_last) : true;
  }

 private:
  uint32_t m_cur = 0;
  uint32_t m_last = 0;
  bool m_busy[kSlots] = {};
};
}  // namespace dkupload
