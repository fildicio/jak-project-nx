#pragma once
// FIX 193 (AI-assisted): the per-frame index buffers of tfrag, tie and shrub. Before, each renderer
// had its own copy, and a frame that needed more room than the slot had simply DROPPED the trees that
// did not fit; the slot only grew when it came round again. With 3 slots that was up to 3 frames with
// missing scenery each time a second level came into view (seen as flashing). Now the slot grows
// inside the frame. Pure logic, host tested (test_dk_index_ring.cpp).
//
// A slot is rewritten kSlots builds later. Each build is followed by one present, and present N waits
// for frame N-2's fence, so by build k+3 the GPU is done with everything slot k handed out.
#include <algorithm>
#include <cstdint>
#include <vector>

#include "game/graphics/deko3d_renderer/dk_buffer_pool.h"

namespace dkidx {

class IndexRing {
 public:
  static constexpr uint32_t kSlots = 3;
  explicit IndexRing(uint32_t min_bytes) : m_min(min_bytes) {}

  // Start a frame. Never fails: a failed acquire is retried by reserve().
  void begin(dkpool::BufferPool* pool) {
    m_last_need = m_need;
    m_need = 0;
    m_cur = (m_cur + 1) % kSlots;
    Slot& s = m_slots[m_cur];
    m_used = 0;
    if (pool == nullptr) {
      return;
    }
    for (uint32_t id : s.retired) {
      pool->release(id);  // safe: this slot's last frame is done (see above)
    }
    s.retired.clear();
    // The other slots learn from the frame that grew, so only one frame ever has to.
    if (!s.pb.ok() || s.pb.capacity < m_last_need) {
      if (s.pb.ok()) {
        pool->release(s.pb.id);
      }
      s.pb = pool->acquire(size_for(m_last_need));
      m_grown++;
    }
  }

  // Room for `bytes` this frame. nullptr only when the GPU memory pool is really full.
  // *gpu = GPU address of the returned bytes.
  uint8_t* reserve(dkpool::BufferPool* pool, uint32_t bytes, uint64_t* gpu) {
    const uint32_t aligned = (bytes + 255) & ~255u;
    m_need += aligned;
    Slot& s = m_slots[m_cur];
    if (!s.pb.ok() || m_used + aligned > s.pb.capacity) {
      dkpool::PoolBuffer pb;
      if (pool != nullptr) {
        pb = pool->acquire(size_for(std::max(m_need, m_last_need)));
        if (!pb.ok()) {
          pb = pool->acquire(aligned);  // memory is tight: just what this tree needs
        }
      }
      if (!pb.ok()) {
        return nullptr;
      }
      if (s.pb.ok()) {
        s.retired.push_back(s.pb.id);  // this frame's earlier draws still read it
      }
      s.pb = pb;
      m_used = 0;
      m_grown++;
    }
    uint8_t* cpu = s.pb.cpu + m_used;
    *gpu = s.pb.gpu + m_used;
    m_used += aligned;
    return cpu;
  }

  uint32_t grown() const { return m_grown; }  // how many times any slot got a new buffer
  uint32_t capacity() const { return m_slots[m_cur].pb.capacity; }

 private:
  struct Slot {
    dkpool::PoolBuffer pb;
    std::vector<uint32_t> retired;
  };
  uint32_t size_for(uint32_t need) const { return std::max(m_min, need + need / 2); }

  Slot m_slots[kSlots];
  uint32_t m_min;
  uint32_t m_cur = 0;
  uint32_t m_used = 0;       // bytes used in the current buffer
  uint32_t m_need = 0;       // bytes asked for this frame
  uint32_t m_last_need = 0;  // bytes asked for last frame
  uint32_t m_grown = 0;
};

}  // namespace dkidx
