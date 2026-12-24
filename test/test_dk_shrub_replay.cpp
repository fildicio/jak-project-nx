// T70/T71 (AI-assisted): host replay of the deko3d shrub CPU half (ShrubDk.cpp, compiled with
// DK_HOST_REPLAY). Same dump as DkTfragReplay; no Switch golden yet, so this checks invariants
// against the level data (FIX 191: jak1 skips plants outside the view, never one that is inside it).
//
//   cmake --build build-host --target goalc-test -j8
//   ./build-host/goalc-test --gtest_filter='ShrubReplay.*'

#include <cmath>
#include <cstring>
#include <set>
#include <vector>

#include "common/custom_data/Tfrag3Data.h"

#include "game/graphics/deko3d_renderer/ShrubDk.h"
#include "game/graphics/deko3d_renderer/TFragmentDk.h"
#include "game/graphics/opengl_renderer/background/background_common.h"
#include "game/graphics/opengl_renderer/loader/common.h"

#include "gtest/gtest.h"

bool dk_replay_load(std::vector<u8>* chain, u32* start_offset);  // test_dk_tfrag_replay.cpp
const LevelData* dktf_host_level(const char* name);                // test_dk_tfrag_replay.cpp
const u32* dk_replay_indices(u64 gpu);  // test_dk_tfrag_replay.cpp

namespace {
std::vector<u8> g_chain;
u32 g_start = 0;
}  // namespace

TEST(ShrubReplay, CapturesBothBuckets) {
  if (!dk_replay_load(&g_chain, &g_start)) {
    GTEST_SKIP() << "no replay data (see docs/deko3d/REPLAY_TEST.md)";
  }
  dkshrub::capture_chain(g_chain.data(), g_start);
  const TfragPcPortData* pc0 = dkshrub::captured_pc(0);
  ASSERT_NE(pc0, nullptr) << "bucket 20 (SHRUB_NORMAL_LEVEL0) had no shrub data";
  EXPECT_GT(std::strlen(pc0->level_name), 0u);
  EXPECT_EQ(dkshrub::captured_pc(2), nullptr);  // out of range

  // Shrub level 0 is drawn with the same camera as tfrag pass 0 (same level, same frame).
  dktf::set_golden(nullptr);
  dktf::capture_chain(g_chain.data(), g_start);
  dktf::build_frame(nullptr);
  const auto& tf = dktf::frame_draws();
  ASSERT_FALSE(tf.cams.empty());
  EXPECT_EQ(std::memcmp(tf.cams[0].camera, pc0->camera.camera, sizeof(tf.cams[0].camera)), 0);
  std::printf("dk-shrub: bucket20 %s, bucket26 %s\n", pc0->level_name,
              dkshrub::captured_pc(1) ? dkshrub::captured_pc(1)->level_name : "-");
}

TEST(ShrubReplay, BuildMatchesLevelData) {
  if (!dk_replay_load(&g_chain, &g_start)) {
    GTEST_SKIP() << "no replay data (see docs/deko3d/REPLAY_TEST.md)";
  }
  dkshrub::capture_chain(g_chain.data(), g_start);
  // The chunk build has a time budget per frame (FIX 164), so a busy machine needs more frames than
  // a fast one: build until the result is stable, then 4 more so every ring slot has grown.
  const auto& f = dkshrub::frame_draws();
  size_t last = 0;
  for (int i = 0, same = 0; i < 2000 && same < 8; i++) {
    dkshrub::build_frame(nullptr);
    same = !f.draws.empty() && f.dropped == 0 && f.draws.size() == last ? same + 1 : 0;
    last = f.draws.size();
  }

  size_t want_draws = 0;
  u32 want_tris = 0;
  int passes = 0;
  for (int b = 0; b < dkshrub::kNumPasses; b++) {
    const TfragPcPortData* pc = dkshrub::captured_pc(b);
    if (!pc) {
      continue;
    }
    const LevelData* ld = dktf_host_level(pc->level_name);
    ASSERT_NE(ld, nullptr) << pc->level_name;
    passes++;
    for (const auto& tree : ld->level->shrub_trees) {
      for (const auto& d : tree.static_draws) {
        if (d.num_indices > 0) {
          want_draws++;
          want_tris += d.num_triangles;
        }
      }
    }
  }
  ASSERT_GT(want_draws, 0u) << "level has no shrubs: wrong dump?";
  EXPECT_EQ(f.cams.size(), (size_t)passes);
  EXPECT_EQ(f.dropped, 0u);
  EXPECT_GT(f.draws.size(), 0u);
  EXPECT_LE(f.draws.size(), want_draws);
  EXPECT_LE(f.tris, want_tris);
  for (const auto& c : f.draws) {
    EXPECT_TRUE(c.strips);
    EXPECT_NE(c.vert_gpu, 0u);
    EXPECT_NE(c.idx_gpu, 0u);
    EXPECT_NE(c.tod_id, 0u);
    EXPECT_GT(c.idx_count, 0u);
    EXPECT_LT(c.cam, f.cams.size());
  }
  std::printf("dk-shrub: %zu of %zu draws, %u of %u tris, %zu cams\n", f.draws.size(), want_draws,
              f.tris, want_tris, f.cams.size());
}

// FIX 191: turn the camera all the way round. Every strip with a vertex inside the view must be in
// the index buffer, in every direction, on the first frame (no plants missing while turning).
TEST(ShrubReplay, Jak1CullNeverDropsAVisiblePlant) {
  if (!dk_replay_load(&g_chain, &g_start)) {
    GTEST_SKIP() << "no replay data (see docs/deko3d/REPLAY_TEST.md)";
  }
  dkshrub::capture_chain(g_chain.data(), g_start);
  const auto& f = dkshrub::frame_draws();
  for (int i = 0; i < 300; i++) {
    dkshrub::build_frame(nullptr);  // finish the chunk builds and size every ring slot
  }
  math::Vector4f base[dkshrub::kNumPasses][4];
  for (int b = 0; b < dkshrub::kNumPasses; b++) {
    if (const auto* pc = dkshrub::captured_pc(b)) {
      std::memcpy(base[b], pc->camera.planes, sizeof(base[b]));
    }
  }
  size_t visible = 0, drawn_total = 0, all_total = 0;
  for (int yaw = 0; yaw < 12; yaw++) {
    const float cs = std::cos(yaw * 0.5235988f), sn = std::sin(yaw * 0.5235988f);
    for (int b = 0; b < dkshrub::kNumPasses; b++) {
      const auto* cpc = dkshrub::captured_pc(b);
      if (!cpc) {
        continue;
      }
      auto& cam = const_cast<TfragPcPortData*>(cpc)->camera;
      for (int k = 0; k < 4; k++) {
        const float x = base[b][0][k], y = base[b][1][k], z = base[b][2][k];
        const float nx = cs * x + sn * z, nz = cs * z - sn * x;
        const float t0 = x * cam.trans.x() + y * cam.trans.y() + z * cam.trans.z();
        const float t1 = nx * cam.trans.x() + y * cam.trans.y() + nz * cam.trans.z();
        cam.planes[0][k] = nx;
        cam.planes[2][k] = nz;
        cam.planes[3][k] = base[b][3][k] - t0 + t1;
      }
    }
    dkshrub::build_frame(nullptr);
    ASSERT_EQ(f.dropped, 0u) << "yaw " << yaw;
    std::vector<std::set<std::vector<u32>>> drawn(f.cams.size());
    for (const auto& c : f.draws) {
      const u32* in = dk_replay_indices(c.idx_gpu);
      std::vector<u32> strip;
      for (u32 i = 0; i <= c.idx_count; i++) {
        if (i == c.idx_count || in[i] == UINT32_MAX) {
          if (!strip.empty()) {
            drawn[c.cam].insert(strip);
          }
          strip.clear();
        } else {
          strip.push_back(in[i]);
        }
      }
      drawn_total += c.idx_count;
    }
    int cam_i = 0;
    for (int b = 0; b < dkshrub::kNumPasses; b++) {
      const auto* pc = dkshrub::captured_pc(b);
      if (!pc) {
        continue;
      }
      for (const auto& tree : dktf_host_level(pc->level_name)->level->shrub_trees) {
        for (const auto& d : tree.static_draws) {
          const u32* in = tree.indices.data() + d.first_index_index;
          std::vector<u32> strip;
          bool inside = false;
          for (u32 i = 0; i <= d.num_indices; i++) {
            if (i == d.num_indices || in[i] == UINT32_MAX) {
              if (inside) {
                visible++;
                ASSERT_TRUE(drawn[cam_i].count(strip)) << pc->level_name << " yaw " << yaw;
              }
              strip.clear();
              inside = false;
            } else {
              strip.push_back(in[i]);
              const auto& v = tree.unpacked.vertices[in[i]];
              inside = inside || sphere_in_view_ref(math::Vector4f(v.x, v.y, v.z, 0.f),
                                                    pc->camera.planes);
            }
          }
          all_total += d.num_indices;
        }
      }
      cam_i++;
    }
  }
  EXPECT_GT(visible, 1000u);
  EXPECT_LT(drawn_total, all_total / 2);  // and it must really skip the hidden ones
  std::printf("dk-shrub: 12 directions, %zu visible strips all drawn, %.0f%% of the indices drawn\n",
              visible, 100.0 * drawn_total / all_total);
}
