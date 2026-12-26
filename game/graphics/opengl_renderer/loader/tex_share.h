#pragma once
/*!
 * Jak X (AI-assisted): which byte-identical textures of a level may share one GPU texture (FIX 103).
 * No GL/Switch code, so the host tests can run it.
 *
 * The game paints Jak X cars at runtime, into the level textures named "...-dest". On disk these are
 * all the same 8x8 grey square, so sharing gave every body panel one texture and the last panel
 * painted (the roof) showed up on the whole car. Such a texture may only share with copies of itself.
 */
#include <string>

#include "common/common_types.h"

namespace tex_share {

/*! Is this a texture the game draws into? */
inline bool is_painted(const std::string& name) {
  static const std::string end = "-dest";
  return name.size() >= end.size() && name.compare(name.size() - end.size(), end.size(), end) == 0;
}

/*! Mixed into the content hash: equal contents with a different key are never found. 0 = no key. */
inline u64 hash_key(bool jakx, const std::string& name, u32 combo_id) {
  return jakx && is_painted(name) ? u64(combo_id) + 1 : 0;
}

/*! The contents were compared already: may `b` use the GPU texture of `a`? */
inline bool can_share(bool jakx,
                      const std::string& name_a,
                      u32 combo_a,
                      const std::string& name_b,
                      u32 combo_b) {
  return hash_key(jakx, name_a, combo_a) == hash_key(jakx, name_b, combo_b);
}

}  // namespace tex_share
