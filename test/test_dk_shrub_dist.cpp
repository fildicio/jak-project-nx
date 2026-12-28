// FIX 219 (AI-assisted): plants are drawn up to the distance of the original game.
#include <algorithm>

#include "common/custom_data/Tfrag3Data.h"

#include "game/graphics/deko3d_renderer/dk_level_prep.h"
#include "game/graphics/deko3d_renderer/dk_shrub_dist.h"
#include "gtest/gtest.h"

namespace {
constexpr float kM = 4096.f;

// `count` separate triangles in a row, 1 m apart, one draw
tfrag3::ShrubTree make_tree(int count) {
  tfrag3::ShrubTree t;
  for (int i = 0; i < count; i++) {
    for (int k = 0; k < 3; k++) {
      tfrag3::ShrubGpuVertex v{};
      v.x = i * kM + (k == 1 ? 0.5f * kM : 0.f);
      v.y = k == 2 ? kM : 0.f;
      t.indices.push_back((u32)t.unpacked.vertices.size());
      t.unpacked.vertices.push_back(v);
    }
    t.indices.push_back(0xffffffffu);
  }
  tfrag3::ShrubDraw d;
  d.first_index_index = 0;
  d.num_indices = (u32)t.indices.size();
  t.static_draws.push_back(d);
  return t;
}
}  // namespace

TEST(DkShrubDist, FadesOutBetweenNearAndFar) {
  const dkshrubdist::Range r{100 * kM, 200 * kM};
  EXPECT_EQ(dkshrubdist::quarters(-5.f, r), 4);  // the camera is inside the group
  EXPECT_EQ(dkshrubdist::quarters(100 * kM, r), 4);
  EXPECT_EQ(dkshrubdist::quarters(130 * kM, r), 3);
  EXPECT_EQ(dkshrubdist::quarters(160 * kM, r), 2);
  EXPECT_EQ(dkshrubdist::quarters(199 * kM, r), 1);
  EXPECT_EQ(dkshrubdist::quarters(200 * kM, r), 0);
}

TEST(DkShrubDist, UnknownPlantsAreAlwaysDrawn) {
  dkshrubdist::Table t;
  t.set("grass", 100 * kM, 200 * kM);
  t.set("bad-order", 300 * kM, 200 * kM);
  t.set("zero", 0.f, 0.f);
  uint32_t seen = 0;
  std::vector<dkshrubdist::Range> out;
  t.lookup({"grass", "tree", "bad-order", "zero"}, &seen, &out);
  ASSERT_EQ(out.size(), 4u);
  EXPECT_EQ(out[0].far_dist, 200 * kM);
  for (int i = 1; i < 4; i++) {
    EXPECT_EQ(dkshrubdist::quarters(5000 * kM, out[i]), 4) << i;
  }
}

TEST(DkShrubDist, LookupSeesLaterChanges) {
  dkshrubdist::Table t;
  uint32_t seen = 0;
  std::vector<dkshrubdist::Range> out;
  t.lookup({"grass"}, &seen, &out);
  EXPECT_EQ(dkshrubdist::quarters(500 * kM, out[0]), 4);
  t.set("grass", 100 * kM, 200 * kM);
  t.lookup({"grass"}, &seen, &out);
  EXPECT_EQ(dkshrubdist::quarters(500 * kM, out[0]), 0);
}

TEST(DkShrubDist, QuartersAreWholeStripsSpreadOverTheChunk) {
  const auto tree = make_tree(1000);
  dkprep::ShrubTreeChunks plain, mixed;
  dkprep::build_shrub_chunks(tree, plain);
  dkprep::build_shrub_chunks(tree, mixed, true);
  // the other games keep their order, Jak X draws the same strips in another one
  ASSERT_EQ(plain.sorted.size(), mixed.sorted.size());
  ASSERT_EQ(plain.chunks[0].size(), mixed.chunks[0].size());
  EXPECT_NE(plain.sorted, mixed.sorted);
  for (size_t i = 0; i < mixed.chunks[0].size(); i++) {
    const auto& p = plain.chunks[0][i];
    const auto& c = mixed.chunks[0][i];
    EXPECT_EQ(p.begin, c.begin);
    EXPECT_EQ(p.count, c.count);
    std::vector<u32> a(plain.sorted.begin() + p.begin, plain.sorted.begin() + p.begin + p.count);
    std::vector<u32> b(mixed.sorted.begin() + c.begin, mixed.sorted.begin() + c.begin + c.count);
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    EXPECT_EQ(a, b);
    EXPECT_EQ(c.quarter[3], c.count);
    u32 lo = ~0u, hi = 0;
    for (int q = 0; q < 4; q++) {
      ASSERT_GT(c.quarter[q], q ? c.quarter[q - 1] : 0u);
      EXPECT_NEAR(c.quarter[q], c.count * (q + 1) / 4.f, 4.f);
      EXPECT_EQ(mixed.sorted[c.begin + c.quarter[q] - 1], 0xffffffffu);  // ends with a whole strip
    }
    for (u32 k = 0; k < c.quarter[0]; k++) {
      const u32 v = mixed.sorted[c.begin + k];
      if (v != 0xffffffffu) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
      }
    }
    EXPECT_GT(hi - lo, a.size() / 3);  // the first quarter is not one corner of the chunk
  }
}
