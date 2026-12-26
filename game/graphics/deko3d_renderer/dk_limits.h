#pragma once
/*!
 * Sizes that more than one deko3d file must agree on, per game (AI-assisted).
 *
 * Jak X keeps a whole race track, six cars and six drivers loaded: the 2026-12-26 run used 3838 of
 * 4096 texture slots and 495 of 512 MB of level buffers with 1.5 GB of memory free.
 */
#include <cstdint>

namespace dklimits {
#ifdef SWITCH_GAME_IS_JAKX
inline constexpr uint32_t kTexSlots = 8192;
inline constexpr uint32_t kLevelBufferBytes = 896u * 1024 * 1024;
inline constexpr uint32_t kImageBytes = 384u * 1024 * 1024;
#else
inline constexpr uint32_t kTexSlots = 4096;                        // FIX 119
inline constexpr uint32_t kLevelBufferBytes = 512u * 1024 * 1024;  // FIX 158: 2048 x 256 KB
inline constexpr uint32_t kImageBytes = 0x10000000;                // FIX 119: 256 MB
#endif
}  // namespace dklimits
