#pragma once

#include <cmath>

#include "common/common_types.h"

// Jak X split screen: where one viewport goes on the render framebuffer.

struct ViewportGlRects {
  // x, y, width, height, as passed to glScissor and glViewport (origin at the bottom left)
  int scissor[4];
  int viewport[4];
};

/*!
 * rect is the game's viewport: min x, min y, width, height, full screen width, full screen height,
 * with the origin at the top left.
 */
inline ViewportGlRects compute_viewport_gl_rects(const s16* rect, int fb_w, int fb_h) {
  // each viewport is drawn at the top left of the screen, as if it was full size.
  constexpr float FULL_W = 512;
  constexpr float FULL_H = 416;
  const float x = fb_w * (float)rect[0] / rect[4];
  const float w = fb_w * (float)rect[2] / rect[4];
  const float h = fb_h * (float)rect[3] / rect[5];
  const float top = fb_h - fb_h * (float)rect[1] / rect[5];
  const float vp_w = w * FULL_W / rect[2];
  const float vp_h = h * FULL_H / rect[3];
  return {{(int)std::lround(x), (int)std::lround(top - h), (int)std::lround(w),
           (int)std::lround(h)},
          {(int)std::lround(x), (int)std::lround(top - vp_h), (int)std::lround(vp_w),
           (int)std::lround(vp_h)}};
}
