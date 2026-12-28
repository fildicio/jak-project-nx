#pragma once
// FIX 219 (AI-assisted): the draw distances of the plants, as in the original game. Every plant type
// has a near and a far distance: it fades out between them and is not drawn beyond the far one. The
// PC renderer lost both and draws every plant of the level, 465000 triangles per frame in one Jak X
// arena. The game sends the distances when a level logs in (pc-set-shrub-dist).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace dkshrubdist {

struct Range {
  float near_dist = 1e30f;  // game units
  float far_dist = 1e30f;
};

// Written by the game thread, read by the render thread.
class Table {
 public:
  void set(const std::string& name, float near_dist, float far_dist) {
    if (!(far_dist > 0.f) || !(near_dist >= 0.f) || near_dist > far_dist) {
      return;  // unknown data: draw this plant at any distance
    }
    std::lock_guard<std::mutex> lk(m_mutex);
    Range& r = m_ranges[name];
    if (r.near_dist != near_dist || r.far_dist != far_dist) {
      r = {near_dist, far_dist};
      m_version++;
    }
  }

  // Fill `out` with the range of every name. Does nothing when `seen` is already up to date.
  void lookup(const std::vector<std::string>& names, uint32_t* seen, std::vector<Range>* out) const {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (*seen == m_version && out->size() == names.size()) {
      return;
    }
    out->assign(names.size(), {});
    for (size_t i = 0; i < names.size(); i++) {
      const auto it = m_ranges.find(names[i]);
      if (it != m_ranges.end()) {
        (*out)[i] = it->second;
      }
    }
    *seen = m_version;
  }

 private:
  mutable std::mutex m_mutex;
  std::unordered_map<std::string, Range> m_ranges;
  uint32_t m_version = 1;
};

inline Table& table() {
  static Table s_table;
  return s_table;
}

// How many quarters of a group of plants to draw: 4 up to the near distance, fewer and fewer until 0
// beyond the far one. `dist` is the distance to the nearest point of the group. The original faded the
// plants out here, this thins them out, which also saves the work.
inline int quarters(float dist, const Range& r) {
  if (dist <= r.near_dist) {
    return 4;
  }
  if (dist >= r.far_dist) {
    return 0;
  }
  const float left = (r.far_dist - dist) / (r.far_dist - r.near_dist);
  return std::min(4, std::max(1, (int)std::ceil(left * 4.f)));
}

}  // namespace dkshrubdist
