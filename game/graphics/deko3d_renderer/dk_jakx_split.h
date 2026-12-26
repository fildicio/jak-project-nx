#pragma once
// Jak X split screen on the deko3d renderer (AI-assisted). The game draws at most two viewports
// (GL SharedRenderState::MAX_VIEWPORTS). The vis bucket holds, per viewport, the occlusion
// strings, the pc data and the viewport rect: the same walk as GL VisDataHandler::render.
// Where a viewport goes on the framebuffer is viewport_math.h, shared with GL.
// Plain C++ (no deko3d, no GL), so the host tests can include it.
#include <cstdint>
#include <cstring>

#include "common/dma/dma_chain_read.h"

#include "game/graphics/deko3d_renderer/dk_jakx_buckets.h"
#include "game/graphics/opengl_renderer/viewport_math.h"

namespace dkjakx {

inline constexpr uint32_t kVisBytes = 128 * 16;

struct FrameViews {
  int num = 0;                     // 2 = split screen; 0 or 1 = the whole screen
  int16_t rect[kViewports][8] = {};  // min x, min y, width, height, screen width, screen height
  const uint8_t* occ[kViewports][kLevels] = {};  // into the chain; null = none sent
  uint32_t fog = 0;                // vif0 of the last vis packet (GL: fog colour)
  bool split() const { return num >= 2; }
};

// Walks the vis bucket. Pointers in the result stay valid as long as `chain` does.
inline FrameViews parse_vis_bucket(const void* chain, uint32_t buckets_base) {
  FrameViews out;
  if (!chain) {
    return out;
  }
  const uint32_t slot = buckets_base + 16 * (uint32_t)kVisBucket;
  const uint32_t next = slot + 16;
  DmaFollower d(chain, slot);
  if (d.current_tag_offset() == next) {
    return out;
  }
  d.read_and_advance();  // bucket start
  auto done = [&] { return d.ended() || d.current_tag_offset() == next; };
  for (int vp = 0; vp < kViewports && !done(); vp++) {
    for (int i = 0; i < kPrisLevels && !done(); i++) {
      const auto p = d.read_and_advance();
      out.fog = p.vif0();
      if (p.vifcode1().kind != VifCode::Kind::PC_PORT) {
        break;
      }
      if (i < kLevels && p.size_bytes == kVisBytes) {
        out.occ[vp][i] = p.data;
      }
      if (!d.ended()) {
        d.read_and_advance();  // size-0 terminator after every vis packet
      }
    }
    if (!done()) {
      d.read_and_advance();  // pc data (the passes read their own copy from their buckets)
      if (done()) {
        break;
      }
      const auto r = d.read_and_advance();
      if (r.size_bytes == sizeof(out.rect[vp])) {
        memcpy(out.rect[vp], r.data, sizeof(out.rect[vp]));
        out.num = vp + 1;
      }
      if (!done()) {
        d.read_and_advance();  // terminator
      }
    }
  }
  return out;
}

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
};
struct ViewRects {
  Rect scissor;   // clipped to the framebuffer
  Rect viewport;  // may reach outside it; the scissor cuts
};

// The framebuffer rectangles of viewport `vp` (GL origin, bottom left). Not split screen, a
// viewport the frame does not have, or a zero-sized screen rect: the whole framebuffer.
inline ViewRects view_rects(const FrameViews& f, int vp, int fb_w, int fb_h) {
  const Rect full{0, 0, fb_w, fb_h};
  if (!f.split() || vp < 0 || vp >= f.num || f.rect[vp][4] == 0 || f.rect[vp][5] == 0 ||
      f.rect[vp][2] == 0 || f.rect[vp][3] == 0) {
    return {full, full};
  }
  const auto g = compute_viewport_gl_rects(f.rect[vp], fb_w, fb_h);
  int x0 = g.scissor[0], y0 = g.scissor[1];
  int x1 = x0 + g.scissor[2], y1 = y0 + g.scissor[3];
  x0 = x0 < 0 ? 0 : x0;
  y0 = y0 < 0 ? 0 : y0;
  x1 = x1 > fb_w ? fb_w : x1;
  y1 = y1 > fb_h ? fb_h : y1;
  return {{x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0},
          {g.viewport[0], g.viewport[1], g.viewport[2], g.viewport[3]}};
}

// What the native record passes draw into: set by dk_renderer (rects of this frame, and the
// viewport of the pass about to be recorded). Default = whole screen; only Jak X sets them.
inline FrameViews& record_views() {
  static FrameViews v;
  return v;
}
inline int& record_view() {
  static int vp = 0;
  return vp;
}

}  // namespace dkjakx
