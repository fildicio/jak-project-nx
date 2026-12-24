#pragma once
/*!
 * FIX 189 (AI-assisted): jak1 "load ahead" choices, kept free of GL/Switch code so the host tests
 * can run them.
 *
 * The two load-ahead slots kept Beach and Jungle for minutes after the player had moved on to the
 * Blue Sage's village, so Precursor Basin was never loaded ahead and streamed in live.
 */
#include <algorithm>
#include <string>
#include <vector>

namespace level_neighbors {

/*!
 * Can `name` be reached directly from one of the levels the game holds now?
 * graph: map of level -> list of next levels. learned: map of level -> (next level -> times seen);
 * it must count too, or a learned load-ahead level would be dropped and reloaded for ever.
 */
template <typename Graph, typename Learned>
bool is_neighbor(const Graph& graph,
                 const Learned& learned,
                 const std::vector<std::string>& held,
                 const std::string& name) {
  return std::any_of(held.begin(), held.end(), [&](const std::string& from) {
    const auto seen = learned.find(from);
    if (seen != learned.end() && seen->second.count(name) > 0) {
      return true;
    }
    const auto it = graph.find(from);
    return it != graph.end() &&
           std::find(it->second.begin(), it->second.end(), name) != it->second.end();
  });
}

/*!
 * A load-ahead level that is no longer next to the player (its slot can be given away), or "".
 */
template <typename Graph, typename Learned, typename Names>
std::string find_stale(const Graph& graph,
                       const Learned& learned,
                       const std::vector<std::string>& held,
                       const Names& cached) {
  for (const auto& name : cached) {
    if (!is_neighbor(graph, learned, held, name)) {
      return name;
    }
  }
  return {};
}

/*!
 * Should `a` be thrown away before `b`? Levels that are not next to the player go first, then the
 * one unused for longest.
 */
inline bool evict_before(bool a_near, int a_age, bool b_near, int b_age) {
  return a_near != b_near ? !a_near : a_age > b_age;
}

/*!
 * Loading time for this frame: the measured spare time minus a margin, never under `floor_ms` (the
 * load must finish) and never over the tier's own limit. free_ms < 0 = not measured.
 */
inline double stream_budget_ms(double free_ms, double margin_ms, double floor_ms, double tier_ms) {
  if (free_ms < 0) {
    return tier_ms;
  }
  return std::max(std::min(free_ms - margin_ms, tier_ms), std::min(floor_ms, tier_ms));
}

/*!
 * FIX 192: jak3, the garage at the Spargus gate ("wasdoors"). Its door only leads to the desert, and
 * the desert always starts with these two levels, in this order. This is known, not guessed.
 */
inline const std::vector<std::string>& gate_levels() {
  static const std::vector<std::string> levels = {"desert", "desertb"};
  return levels;
}

inline bool is_gate_level(const std::string& name) {
  return std::find(gate_levels().begin(), gate_levels().end(), name) != gate_levels().end();
}

/*!
 * Is the player in the garage, still on the city side? (With the desert held they come from it, or are
 * already through the door.)
 */
inline bool at_gate(const std::vector<std::string>& held) {
  return std::find(held.begin(), held.end(), "wasdoors") != held.end() &&
         std::find(held.begin(), held.end(), "desert") == held.end();
}

}  // namespace level_neighbors
