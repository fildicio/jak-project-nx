#pragma once
/*!
 * Jak X (AI-assisted): load the whole race track ahead. No GL/Switch code, so the host tests run it.
 *
 * Most tracks are cut into parts ("icea", "iceb", ...). The game only holds the parts near the cars,
 * and the part it needed next was loaded when it was already in view: black ground for seconds, on
 * every lap. As soon as one part of a track is held, the others are loaded in the background, the
 * next one on the road first, and they are kept until the race moves to another track.
 */
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace track_parts {

struct Track {
  const char* name;
  int parts;  // a, b, c, ...
};

inline constexpr Track kTracks[] = {
    {"canyon", 5}, {"docks", 5}, {"drome", 4}, {"haven", 5},   {"ice", 4},    {"jungle", 7},
    {"kras", 3},   {"peak", 5},  {"sewer", 6}, {"spargus", 5}, {"temple", 5},
};

/*! The track this level is a part of, or nullptr. `part` = 0 for "a". */
inline const Track* find(const std::string& level, int* part = nullptr) {
  for (const Track& t : kTracks) {
    const std::string name = t.name;
    if (level.size() == name.size() + 1 && level.compare(0, name.size(), name) == 0) {
      const int p = level.back() - 'a';
      if (p >= 0 && p < t.parts) {
        if (part) {
          *part = p;
        }
        return &t;
      }
    }
  }
  return nullptr;
}

/*! Is `level` a part of a track that the game holds a part of now? */
inline bool on_held_track(const std::vector<std::string>& held, const std::string& level) {
  const Track* t = find(level);
  return t && std::any_of(held.begin(), held.end(),
                          [&](const std::string& h) { return find(h) == t; });
}

/*! The other parts of the held tracks, the ones reached first at the front (tracks are loops). */
inline std::vector<std::string> parts_ahead(const std::vector<std::string>& held) {
  std::vector<std::string> out;
  auto add = [&](const Track* t, int part) {
    const std::string name =
        std::string(t->name) + char('a' + ((part % t->parts) + t->parts) % t->parts);
    if (std::find(held.begin(), held.end(), name) == held.end() &&
        std::find(out.begin(), out.end(), name) == out.end()) {
      out.push_back(name);
    }
  };
  for (int step = 1; step < 8; step++) {
    for (const int dir : {1, -1}) {
      for (const auto& h : held) {
        int part = 0;
        if (const Track* t = find(h, &part)) {
          add(t, part + dir * step);
        }
      }
    }
  }
  return out;
}

/*!
 * The next file for the loader thread: first what the game holds, then (`ahead`) the rest of the
 * track. `have(name)` = already loaded or on its way. Empty string = nothing to do.
 */
template <typename Have>
std::string next_request(const std::vector<std::string>& held, bool ahead, Have&& have) {
  for (const auto& name : held) {
    if (!have(name)) {
      return name;
    }
  }
  if (ahead) {
    for (const auto& name : parts_ahead(held)) {
      if (!have(name)) {
        return name;
      }
    }
  }
  return "";
}

/*!
 * The menus are up and the game waits for these levels: a load may take most of a frame then. In a
 * race menu2 is gone.
 */
inline bool in_menus(const std::vector<std::string>& held) {
  return std::find(held.begin(), held.end(), "menu2") != held.end();
}

/*!
 * FIX 221: the game says when the screen is black or shows only "loading". A load may take most of a
 * frame then too: menu2 is already gone while the track of a race loads.
 */
inline std::atomic<bool>& load_screen() {
  static std::atomic<bool> on{false};
  return on;
}
inline bool player_waits(const std::vector<std::string>& held) {
  return in_menus(held) || load_screen().load(std::memory_order_relaxed);
}

// Free buffer memory needed to read the next part of a track ahead: up to ~60 MB, twice that with one
// waiting, and some spare.
constexpr uint64_t kRoomForPart = 160ull << 20;
// FIX 223 (AI-assisted): below this, tracks and cars of earlier races are thrown out. They stayed until a
// request had failed: after 17 minutes 23-46 MB were free, so nothing was read ahead any more, and
// 8 requests failed while the sewer and Kras still filled the memory on Ice.
constexpr uint64_t kKeepFree = 256ull << 20;
inline bool make_room(uint64_t free_bytes) {
  return free_bytes < kKeepFree;
}

/*!
 * FIX 208: looking for a part to read ahead (and above all measuring the free memory) took 7 ms, on
 * every frame of a race. After a look that found nothing to do or no room, wait before the next one.
 */
class LookAgainLater {
 public:
  static constexpr double kWaitMs = 500;
  bool may_look(double now_ms) const { return now_ms >= m_next_ms; }
  void nothing_found(double now_ms) { m_next_ms = now_ms + kWaitMs; }

 private:
  double m_next_ms = 0;
};

}  // namespace track_parts
