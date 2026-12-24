#pragma once
/*!
 * FIX 183 (AI-assisted): spend the frame's loading budget instead of one chunk per frame.
 *
 * The hfrag (jak3 desert ground), merc and collision stages uploaded exactly one chunk per frame.
 * The desert ground is 5 MB of indices sent 32 KB at a time plus 16 MB of vertices sent 128 KB at a
 * time = ~290 frames (4.8 s) without ground, however idle the console was.
 */
#include <algorithm>

#include "common/common_types.h"

namespace loader_chunks {
constexpr u32 kChunkBytes = 256 * 1024;

/*!
 * Upload elements [*next, total), one chunk of at most kChunkBytes at a time, until all are sent
 * (returns true) or the budget is used up (returns false: call again next frame).
 * Always makes progress. upload(first, count), out_of_time() -> bool.
 */
template <typename Upload, typename OutOfTime>
bool upload(u32* next, u32 total, u32 elem_bytes, u32 max_kb, u32* sent_bytes, Upload&& upload_fn,
            OutOfTime&& out_of_time) {
  const u32 chunk = std::max<u32>(1, kChunkBytes / elem_bytes);
  while (*next < total) {
    const u32 count = std::min(chunk, total - *next);
    upload_fn(*next, count);
    *next += count;
    *sent_bytes += count * elem_bytes;
    if (*next < total && (out_of_time() || *sent_bytes / 1024 >= max_kb)) {
      return false;
    }
  }
  return true;
}

/*!
 * First pixel of a row in RGBA (one u32 per pixel) data. The offset is in pixels, not bytes.
 */
inline const u32* rgba_row(const u32* pixels, int width, int row) {
  return pixels + (size_t)row * width;
}
}  // namespace loader_chunks
