// FIX 193 (AI-assisted): the per-frame index ring must never lose data when a frame suddenly needs more.
#include <cstring>
#include <vector>

#include "game/graphics/deko3d_renderer/dk_index_ring.h"

#include "gtest/gtest.h"

namespace {
constexpr uint64_t kGpu = 0x100000000ull;
}

TEST(DkIndexRing, GrowsInsideTheFrameAndKeepsEarlierData) {
  std::vector<uint8_t> mem(64u << 20);
  dkpool::BufferPool pool;
  pool.init(mem.data(), kGpu, (uint32_t)mem.size());
  dkidx::IndexRing ring(1u << 20);
  struct Piece {
    uint64_t gpu;
    uint32_t bytes;
    uint8_t value;
  };
  std::vector<std::vector<Piece>> frames;
  uint8_t value = 1;
  for (int f = 0; f < 40; f++) {
    ring.begin(&pool);
    // small scene, then a second level appears at frame 10, then it goes away at 25
    const std::vector<uint32_t> want = (f >= 10 && f < 25)
                                           ? std::vector<uint32_t>{900000, 3000001, 77, 2500000}
                                           : std::vector<uint32_t>{900000, 77};
    frames.emplace_back();
    for (uint32_t b : want) {
      uint64_t gpu = 0;
      uint8_t* cpu = ring.reserve(&pool, b, &gpu);
      ASSERT_NE(cpu, nullptr) << "frame " << f;
      ASSERT_EQ(cpu - mem.data(), (int64_t)(gpu - kGpu));
      std::memset(cpu, value, b);
      frames.back().push_back({gpu, b, value});
      value = value == 255 ? 1 : value + 1;
    }
    // the GPU may still read this frame and the one before it
    for (int back = 0; back < 2 && back <= f; back++) {
      for (const auto& p : frames[f - back]) {
        const uint8_t* at = mem.data() + (p.gpu - kGpu);
        EXPECT_EQ(at[0], p.value) << "frame " << f << " back " << back;
        EXPECT_EQ(at[p.bytes / 2], p.value);
        EXPECT_EQ(at[p.bytes - 1], p.value);
      }
    }
  }
  EXPECT_LE(pool.outstanding(), 3u);  // nothing leaked
  EXPECT_LE(ring.grown(), 8u);        // and it settles
}

TEST(DkIndexRing, FullPoolFailsWithoutCrashing) {
  std::vector<uint8_t> mem(1u << 20);
  dkpool::BufferPool pool;
  pool.init(mem.data(), kGpu, (uint32_t)mem.size());
  dkidx::IndexRing ring(256u << 10);
  uint64_t gpu = 0;
  ring.begin(nullptr);
  EXPECT_EQ(ring.reserve(nullptr, 100, &gpu), nullptr);
  ring.begin(&pool);
  EXPECT_NE(ring.reserve(&pool, 1000, &gpu), nullptr);
  EXPECT_EQ(ring.reserve(&pool, 8u << 20, &gpu), nullptr);
  ring.begin(&pool);
  EXPECT_NE(ring.reserve(&pool, 1000, &gpu), nullptr);
}
