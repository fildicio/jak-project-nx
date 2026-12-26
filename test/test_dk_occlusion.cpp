// FIX 202 (AI-assisted): hidden scenery culling with the game's own visibility strings.
//   ./build-host/goalc-test --gtest_filter='DkOcclusion.*'
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "common/custom_data/Tfrag3Data.h"
#include "common/dma/dma_chain_read.h"
#include "common/util/FileUtil.h"
#include "common/util/Serializer.h"
#include "common/util/compress.h"

#include "game/graphics/deko3d_renderer/HfragDk.h"
#include "game/graphics/deko3d_renderer/TFragmentDk.h"
#include "game/graphics/deko3d_renderer/TieDk.h"
#include "game/graphics/deko3d_renderer/dk_level_prep.h"
#include "game/graphics/opengl_renderer/background/background_common.h"
#include "game/graphics/opengl_renderer/buckets.h"
#include "game/graphics/opengl_renderer/loader/common.h"

#include "gtest/gtest.h"

bool dk_replay_load(std::vector<u8>* chain, u32* start_offset);  // test_dk_tfrag_replay.cpp
const LevelData* dktf_host_level(const char* name);
void dktf_host_set_level(const char* name, std::unique_ptr<LevelData> ld);

namespace {
// Reads the strings straight from the frame, the way GL TFragment::render does, without the dk code.
std::vector<std::vector<u8>> strings_from_chain(const std::vector<u8>& chain, u32 start) {
  std::vector<std::vector<u8>> out(2);
  DmaFollower d(chain.data(), start + 16 + 16 * 6);  // default-regs CALL, then bucket 6
  d.read_and_advance();
  for (auto& s : out) {
    auto p = d.read_and_advance();
    if (p.size_bytes == 128 * 16) {
      s.assign(p.data, p.data + p.size_bytes);
    }
    d.read_and_advance();
  }
  return out;
}

// Alpha only: same rules as fix89_decode_bcn_mip_impl (LoaderStages.cpp).
void decode_bcn(const u8* src, u32 w, u32 h, bool bc1, u32* dst) {
  for (u32 by = 0; by < (h + 3) / 4; by++) {
    for (u32 bx = 0; bx < (w + 3) / 4; bx++) {
      u32 pal[8] = {255, 255, 255, 255, 255, 255, 255, 255};
      u64 bits = 0;
      if (!bc1) {
        const u32 a = src[0], b = src[1];
        pal[0] = a;
        pal[1] = b;
        const u32 n = a > b ? 7 : 5;
        for (u32 i = 1; i < n; i++) {
          pal[i + 1] = ((n - i) * a + i * b) / n;
        }
        if (a <= b) {
          pal[6] = 0;
          pal[7] = 255;
        }
        for (int i = 0; i < 6; i++) {
          bits |= u64(src[2 + i]) << (8 * i);
        }
      }
      src += bc1 ? 8 : 16;
      for (u32 i = 0; i < 16; i++) {
        const u32 x = bx * 4 + i % 4, y = by * 4 + i / 4;
        if (x < w && y < h) {
          dst[y * w + x] = pal[(bits >> (3 * i)) & 7] << 24;
        }
      }
    }
  }
}
}  // namespace

TEST(DkOcclusion, Jak1GroundAndSceneryMatchTheGamesStrings) {
  std::vector<u8> chain;
  u32 start = 0;
  if (!dk_replay_load(&chain, &start)) {
    GTEST_SKIP() << "no replay data (see docs/deko3d/REPLAY_TEST.md)";
  }
  dktf::set_game(GameVersion::Jak1);
  const auto strings = strings_from_chain(chain, start);
  ASSERT_FALSE(strings[0].empty() && strings[1].empty()) << "the dump has no visibility strings";
  dktf::capture_chain(chain.data(), start);
  dktie::capture_chain(chain.data(), start);
  for (int lev = 0; lev < 2; lev++) {
    const u8* got = dktf::occlusion_string_level(lev);
    ASSERT_EQ(got == nullptr, strings[lev].empty()) << "level " << lev;
    if (got) {
      EXPECT_EQ(std::memcmp(got, strings[lev].data(), strings[lev].size()), 0);
    }
  }
  const int pass_level[8] = {0, 1, 0, 0, 0, 1, 1, 1};  // GL init_bucket_renderers_jak1
  for (int p = 0; p < 8; p++) {
    EXPECT_EQ(dktf::occlusion_string(p), dktf::occlusion_string_level(pass_level[p])) << p;
  }

  auto build = [&](bool occ, u32* ground, u32* scenery) {
    dktf::set_occlusion(occ);
    dktf::build_frame(nullptr);
    dktie::build_frame(nullptr);
    dktf::set_occlusion(true);
    EXPECT_EQ(dktf::frame_draws().dropped, 0u);
    EXPECT_EQ(dktie::frame_draws().dropped, 0u);
    *ground = dktf::frame_draws().tris;
    *scenery = dktie::frame_draws().tris;
  };
  u32 g_off, s_off, g_on, s_on;
  build(false, &g_off, &s_off);
  build(true, &g_on, &s_on);

  // Independent count of the scenery that is in view and marked visible (near + far version).
  u32 want = 0;
  for (int b = 0; b < 2; b++) {
    const auto* pc = dktie::captured_pc(b);
    if (!pc) {
      continue;
    }
    const auto* ld = dktf_host_level(pc->level_name);
    ASSERT_NE(ld, nullptr);
    for (size_t t = 0; t < ld->level->tie_trees[0].size(); t++) {
      const auto& nodes = ld->level->tie_trees[0][t].bvh.vis_nodes;
      const auto& far = ld->dk_prep.tie_far.at(t).is_far;
      for (int v = 0; v < 2; v++) {
        for (const auto& d : ld->level->tie_trees[v == 0 ? 0 : 3][t].static_draws) {
          for (const auto& g : d.vis_groups) {
            if (g.vis_idx_in_pc_bvh == 0xffff) {
              want += v == 0 ? g.num_tris : 0;
              continue;
            }
            const auto& n = nodes.at(g.vis_idx_in_pc_bvh);
            const bool is_far = !far.empty() && far.at(g.vis_idx_in_pc_bvh);
            const bool shown =
                strings[b].empty() ||
                (n.my_id != 0xffff && (strings[b][n.my_id / 8] & (0x80 >> (n.my_id % 8))));
            if (is_far == (v == 1) && shown && sphere_in_view_ref(n.bsphere, pc->camera.planes)) {
              want += g.num_tris;
            }
          }
        }
      }
    }
  }
  EXPECT_EQ(s_on, want);
  EXPECT_LE(g_on, g_off);
  EXPECT_LE(s_on, s_off);
  EXPECT_GT(g_on, 0u);
  std::printf("dk-occlusion: ground %u -> %u tris, scenery %u -> %u tris\n", g_off, g_on, s_off, s_on);

  // The strings belong to one frame only.
  dktf::capture_chain(nullptr, 0);
  EXPECT_EQ(dktf::occlusion_string_level(0), nullptr);
  EXPECT_EQ(dktf::occlusion_string_level(1), nullptr);
}

// jak3: the desert ground (hfrag). A small gen-2 frame with one visibility string per level.
TEST(DkOcclusion, Jak3DesertGroundFollowsTheString) {
  const auto path = file_util::get_jak_project_dir() / "out" / "jak3" / "fr3" / "desert.fr3";
  if (!fs::exists(path)) {
    GTEST_SKIP() << "no jak3 desert.fr3";
  }
  const auto file = file_util::read_binary_file(path);
  const auto raw = compression::decompress_zstd(file.data(), file.size());
  auto ld = std::make_unique<LevelData>();
  ld->level = std::make_unique<tfrag3::Level>();
  Serializer ser(raw.data(), raw.size());
  ld->level->serialize(ser);
  ld->textures.resize(ld->level->textures.size(), 1);
  const u64 hf_offset = ld->level->hfrag.occlusion_offset;
  const tfrag3::Hfragment hf = ld->level->hfrag;
  dktf_host_set_level("deserttest", std::move(ld));

  constexpr int kLevels = 10, kLevel = 3;
  constexpr u32 kVisBucket = (u32)jak3::BucketId::BUCKET_2;
  constexpr u32 kSlots = (u32)jak3::BucketId::MAX_BUCKETS + 1;
  std::vector<u8> chain(16 * kSlots + kLevels * (16 + 2048 + 16) + 64, 0);
  auto tag = [&](u32 at, u32 qwc, u32 id, u32 addr, u32 vif1) {
    const u64 t = (u64)qwc | ((u64)id << 28) | ((u64)addr << 32);
    std::memcpy(&chain[at], &t, 8);
    std::memcpy(&chain[at + 12], &vif1, 4);
  };
  constexpr u32 kCnt = 1, kNext = 2;
  for (u32 i = 0; i < kSlots; i++) {
    tag(16 * i, 0, kNext, 16 * (i + 1), 0);
  }
  tag(16 * kVisBucket, 0, kNext, 16 * kSlots, 0);
  std::vector<u32> data_at;
  for (int i = 0; i < kLevels; i++) {
    const u32 at = 16 * kSlots + i * (16 + 2048 + 16);
    tag(at, 128, kCnt, 0, (u32)VifCode::Kind::PC_PORT << 24);
    data_at.push_back(at + 16);
    const u32 end = at + 16 + 2048;
    tag(end, 0, kNext, i == kLevels - 1 ? 16 * (kVisBucket + 1) : end + 16, 0);
  }

  TfragPcPortData pc = {};
  std::strcpy(pc.level_name, "deserttest");
  for (int k = 0; k < 4; k++) {
    pc.camera.planes[3][k] = -1e20f;  // everything is in view
  }
  size_t all = 0, odd = 0;
  for (size_t b = 1; b < hf.buckets.size(); b++) {
    for (u32 c : hf.buckets[b].corners) {
      all++;
      odd += hf.corners.at(c).vis_id & 1;
    }
  }
  ASSERT_GT(all, odd);
  ASSERT_GT(odd, 0u);

  dktf::set_game(GameVersion::Jak3);
  auto visible = [&](u8 fill, int level) {
    // the corner ids start occlusion_offset bytes into the string; other levels hide everything
    for (u32 at : data_at) {
      std::memset(&chain[at], 0, 2048);
    }
    std::memset(&chain[data_at[kLevel] + hf_offset], fill, 2048 - hf_offset);
    dktf::capture_chain(chain.data(), 0);
    EXPECT_NE(dktf::occlusion_string_level(kLevel), nullptr);
    dkhfrag::capture_chain(nullptr, 0);
    dkhfrag::capture_packet(&pc, level);
    dkhfrag::build_frame(nullptr);
    return (size_t)dkhfrag::diag().vis_corners;
  };
  EXPECT_EQ(visible(0xff, kLevel), all);
  EXPECT_EQ(visible(0x00, kLevel), 0u);
  EXPECT_EQ(visible(0x55, kLevel), odd);      // bit 7 = first id, so 0x55 = the odd ids
  EXPECT_EQ(visible(0xff, kLevel + 1), 0u);   // another level's string
  EXPECT_EQ(visible(0x00, -1), all);          // unknown level: draw everything
  std::printf("dk-occlusion: desert %zu corners, %zu odd, string offset %llu\n", all, odd,
              (unsigned long long)hf_offset);

  for (size_t c = 0; c < hf.corners.size(); c++) {
    ASSERT_LT(hf_offset + hf.corners[c].vis_id / 8, 2048u);
  }
  dktf::set_game(GameVersion::Jak1);
  dkhfrag::capture_chain(nullptr, 0);
  dktf_host_set_level("deserttest", nullptr);
}

// FIX 203: every draw marked "alpha test can never fail" is checked pixel by pixel here, with the real
// textures (decoded) and the real palettes at several times of day.
TEST(DkOpaqueGround, MarkedDrawsNeverFailTheAlphaTest) {
  const auto dir = file_util::get_jak_project_dir() / "out";
  struct Lev {
    const char* game;
    const char* name;
  };
  u64 all_tris = 0, fast_tris = 0;
  int levels = 0;
  for (const Lev& l : {Lev{"jak1", "village1"}, Lev{"jak1", "jungle"}, Lev{"jak1", "snow"},
                       Lev{"jak1", "ogre"}, Lev{"jak2", "ctywide"}, Lev{"jak2", "tomba"},
                       Lev{"jak3", "deserta"}, Lev{"jak3", "wascityb"}, Lev{"jak3", "foresta"}}) {
    const auto path = dir / l.game / "fr3" / (std::string(l.name) + ".fr3");
    if (!fs::exists(path)) {
      continue;
    }
    levels++;
    const auto file = file_util::read_binary_file(path);
    const auto raw = compression::decompress_zstd(file.data(), file.size());
    tfrag3::Level lev;
    Serializer ser(raw.data(), raw.size());
    lev.serialize(ser);
    for (auto& g : lev.tfrag_trees) {
      for (auto& tree : g) {
        tree.unpack();
      }
    }
    dkprep::LevelPrep prep;
    std::vector<int> cache(lev.textures.size(), -1);
    std::vector<int> real_alpha(lev.textures.size(), -1);
    auto lowest = [&](int id) {  // the decoder the game itself uses, all mips
      int& out = real_alpha[id];
      if (out < 0) {
        const auto& tex = lev.textures[id];
        out = 255;
        std::vector<u32> px = tex.data;
        for (size_t m = 0; tex.format != tfrag3::TEXTURE_FMT_RGBA && m < tex.mip_offsets.size(); m++) {
          const u32 w = std::max(1, tex.w >> m), h = std::max(1, tex.h >> m);
          std::vector<u32> mip(w * h);
          decode_bcn(tex.bcn_data.data() + tex.mip_offsets[m], w, h,
                     tex.format == tfrag3::TEXTURE_FMT_BC1, mip.data());
          px.insert(px.end(), mip.begin(), mip.end());
        }
        for (u32 p : px) {
          out = std::min(out, int(p >> 24));
        }
      }
      return out;
    };
    for (int g = 0; g < tfrag3::TFRAG_GEOS; g++) {
      for (const auto& tree : lev.tfrag_trees[g]) {
        auto opaque = dkprep::find_opaque_draws(lev, tree, cache);
        for (u8& o : opaque) {
          o &= dkprep::kNeverFails;
        }
        ASSERT_EQ(opaque.size(), tree.draws.size());
        for (int time = 0; time < 9; time++) {
          math::Vector<s32, 4> itimes[4];
          for (int c = 0; c < 8; c++) {  // one palette at full strength, or a blend of two
            const int a = time % 8, b = (time + 1) % 8;
            const s32 w = time == 8 ? 8 : (c == a ? 40 : c == b ? 24 : 0);
            itimes[c / 2][(c % 2) * 2] = w | (w << 16);
            itimes[c / 2][(c % 2) * 2 + 1] = w | (w << 16);
          }
          ASSERT_TRUE(dkprep::full_vertex_alpha(itimes));
          std::vector<math::Vector<u8, 4>> colors(tree.colors.color_count + 4);
          interp_time_of_day(itimes, tree.colors, colors.data());
          for (size_t i = 0; i < opaque.size(); i++) {
            const auto& d = tree.draws[i];
            u32 tris = 0;
            for (const auto& v : d.vis_groups) {
              tris += v.num_tris;
            }
            if (time == 0 && g == 0) {
              all_tris += tris;
              fast_tris += opaque[i] ? tris : 0;
            }
            if (!opaque[i]) {
              continue;
            }
            int vert_alpha = 255;
            const size_t begin = d.unpacked.idx_of_first_idx_in_full_buffer;
            const size_t end = i + 1 < tree.draws.size()
                                   ? tree.draws[i + 1].unpacked.idx_of_first_idx_in_full_buffer
                                   : tree.unpacked.indices.size();
            for (size_t k = begin; k < end; k++) {
              if (tree.unpacked.indices[k] != UINT32_MAX) {
                const auto& v = tree.unpacked.vertices[tree.unpacked.indices[k]];
                vert_alpha = std::min<int>(vert_alpha, colors[v.color_index][3]);
              }
            }
            const float alpha = 4.f * vert_alpha / 255.f * lowest(d.tree_tex_id) / 255.f;
            ASSERT_GT(alpha, d.mode.get_aref() / 127.f + 0.02f)
                << l.game << " " << l.name << " draw " << i << " time " << time;
          }
        }
      }
    }
  }
  if (levels == 0) {
    GTEST_SKIP() << "no level files";
  }
  // too weak palettes must not count as full strength
  math::Vector<s32, 4> weak[4];
  for (auto& w : weak) {
    w = {0, 7 << 16, 0, 7 << 16};
  }
  EXPECT_FALSE(dkprep::full_vertex_alpha(weak));
  EXPECT_GT(fast_tris * 10, all_tris * 5);
  std::printf("dk-opaque: %d levels, %.1f%% of the ground triangles skip the alpha test\n", levels,
              100.0 * fast_tris / all_tris);
}
