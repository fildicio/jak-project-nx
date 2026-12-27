#pragma once
/*!
 * FIX 209 (AI-assisted): Jak X puts a black layer over the whole screen at the end of every frame,
 * for its fades. Outside a fade its alpha is 0: nothing to see, but 0.9 ms of GPU time on the Switch.
 */
#include <cstddef>

#include "common/dma/gs.h"

namespace invisible_draw {
/// Is this blend (source - dest) * source alpha + dest, which leaves the picture alone at alpha 0?
inline bool blend_keeps_dest_at_zero_alpha(GsAlpha::BlendMode a,
                                           GsAlpha::BlendMode b,
                                           GsAlpha::BlendMode c,
                                           GsAlpha::BlendMode d) {
  using M = GsAlpha::BlendMode;
  return a == M::SOURCE && b == M::DEST && c == M::SOURCE && d == M::DEST;
}

/// Vertex needs an rgba member. An empty draw is not "invisible": there is nothing to skip.
template <typename Vertex>
bool all_alpha_zero(const Vertex* verts, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (verts[i].rgba[3] != 0) {
      return false;
    }
  }
  return count > 0;
}
}  // namespace invisible_draw
