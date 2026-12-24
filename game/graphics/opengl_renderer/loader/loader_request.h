#pragma once
/*!
 * FIX 196 (AI-assisted): which file the loader thread reads, and what happens to a cancelled one.
 *
 * A cancelled background load was forgotten one frame later, while the loader thread was still
 * reading its file: the unwanted level was then loaded anyway and the game's real request was wiped.
 * All calls are made with Loader::m_loader_mutex held.
 */
#include <string>

namespace loader_request {
/*!
 * Nothing is left to throw away: not queued, not being read, not being sent to the GPU.
 */
inline bool discard_is_done(const std::string& discard,
                            const std::string& queued,
                            const std::string& reading,
                            bool staging) {
  return !staging && queued != discard && reading != discard;
}

/*!
 * The game asks for `level`. If that is the cancelled file still being read, keep it after all.
 */
inline void request(const std::string& level,
                    std::string* queued,
                    std::string* discard,
                    const std::string& reading) {
  *queued = level;
  if (*discard == level && reading == level) {
    discard->clear();
  }
}

/*!
 * The loader thread has finished reading. Returns true if the level must be used, false if it was
 * cancelled. A newer request in `queued` is never touched.
 */
inline bool file_done(std::string* queued, std::string* discard, std::string* reading) {
  const std::string level = std::move(*reading);
  reading->clear();
  if (!discard->empty() && *discard == level) {
    discard->clear();
    return false;
  }
  if (*queued == level) {
    queued->clear();
  }
  return true;
}
}  // namespace loader_request
