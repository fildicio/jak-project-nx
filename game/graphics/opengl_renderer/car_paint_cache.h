#pragma once
/*!
 * Jak X (AI-assisted): the game sends the paint layers of every car on every frame, and each time the
 * texture and its mipmaps were made again (2-3 ms of GPU on the Switch). They only change in the
 * garage, so a texture is painted again only if its layers differ from the last time. No GL code here.
 */
#include <unordered_map>
#include <utility>
#include <vector>

#include "common/common_types.h"

class CarPaintCache {
 public:
  // Repaint now and then anyway: a layer's own picture may have been replaced (streaming).
  static constexpr u64 kRefreshFrames = 30;

  /*! `key`: everything the picture depends on. True = paint it (and remember that). */
  bool needs_paint(u32 target, std::vector<u64> key, u64 frame) {
    auto& last = m_last[target];
    // the refreshes of the cars are spread over different frames
    const bool refresh = (frame + target * 7) % kRefreshFrames == 0 ||
                         frame - last.frame > kRefreshFrames;
    if (!refresh && !last.key.empty() && last.key == key) {
      return false;
    }
    last.key = std::move(key);
    last.frame = frame;
    if (m_last.size() > 256) {  // old cars
      std::erase_if(m_last, [&](const auto& e) { return frame - e.second.frame > 600; });
    }
    return true;
  }

 private:
  struct Painted {
    std::vector<u64> key;
    u64 frame = 0;
  };
  std::unordered_map<u32, Painted> m_last;
};
