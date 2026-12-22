#pragma once
// FIX 180 (AI-assisted, Switch perf): skip shrub strips that are too small on screen (LOD by
// projected size). The strips of a chunk are stored biggest first, so far chunks draw a shorter
// prefix: plants drop out one by one as they shrink, never a whole patch at once.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace dkshrub {

// Limits in pixels of a 1280x720 picture. Small ground plants go early; everything else
// (trees: trunk and leaves are separate strips) only when it is about a pixel.
inline constexpr float kThinSmallPx = 3.0f;
inline constexpr float kThinOtherPx = 1.5f;

struct StripCut {
  float size;    // bounding-box diagonal, world units
  uint32_t end;  // indices from the chunk start to the end of this strip (restart included)
};

inline bool is_small_plant(std::string_view tex) {
  return tex.find("pebbles") != std::string_view::npos ||
         tex.find("grass") != std::string_view::npos ||
         tex.find("-shrub-") != std::string_view::npos;
}

// Smallest strip still worth drawing for a chunk. px_scale = pixels covered by an object as big
// as its distance. The nearest point of the chunk is used, so the limit is never exceeded.
inline float min_strip_size(float center_dist, float radius, float px_scale, float min_px) {
  const float near_dist = center_dist - radius;
  if (!(near_dist > 0.f) || !(px_scale > 0.f)) {
    return 0.f;  // camera inside the chunk, or unusable camera: draw everything
  }
  return min_px * near_dist / px_scale;
}

// Indices to draw from a chunk of `count`; cuts sorted by size, biggest first (empty = no data).
inline uint32_t thin_count(const std::vector<StripCut>& cuts, uint32_t count, float min_size) {
  if (cuts.empty() || !(min_size > 0.f)) {
    return count;
  }
  const auto it = std::partition_point(cuts.begin(), cuts.end(),
                                       [&](const StripCut& c) { return c.size >= min_size; });
  return it == cuts.begin() ? 0 : std::prev(it)->end;
}

}  // namespace dkshrub
