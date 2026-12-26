// Jak X (AI-assisted): draws marked "the alpha test can never fail" use a shader without it, so the
// GPU can skip hidden pixels. Checked here against the real tracks with decoded textures.
#include <algorithm>

#include "common/custom_data/Tfrag3Data.h"
#include "common/util/FileUtil.h"
#include "common/util/Serializer.h"
#include "common/util/compress.h"

#include "game/graphics/deko3d_renderer/dk_effect_test.h"
#include "game/graphics/deko3d_renderer/dk_jakx_bucket_names.h"
#include "game/graphics/deko3d_renderer/dk_level_prep.h"
#include "gtest/gtest.h"

namespace {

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

int lowest_alpha(const tfrag3::Texture& tex) {
  std::vector<u32> px = tex.data;
  for (size_t m = 0; tex.format != tfrag3::TEXTURE_FMT_RGBA && m < tex.mip_offsets.size(); m++) {
    const u32 w = std::max(1, tex.w >> m), h = std::max(1, tex.h >> m);
    std::vector<u32> mip(w * h);
    decode_bcn(tex.bcn_data.data() + tex.mip_offsets[m], w, h,
               tex.format == tfrag3::TEXTURE_FMT_BC1, mip.data());
    px.insert(px.end(), mip.begin(), mip.end());
  }
  int out = 255;
  for (u32 p : px) {
    out = std::min(out, int(p >> 24));
  }
  return out;
}

struct Count {
  u64 all = 0, fast = 0, solid = 0;
  double solid_percent() const { return all ? 100.0 * solid / all : 0; }
  double percent() const { return all ? 100.0 * fast / all : 0; }
};

// Every marked draw: real texture alpha and all palettes must stay above the test's limit.
template <typename Vertex>
void check(const tfrag3::Level& lev, const tfrag3::PackedTimeOfDay& colors, const DrawMode& mode,
           s64 tex, const std::vector<Vertex>& verts, const std::vector<u32>& idx, size_t begin,
           size_t end, u8 marked, std::vector<int>& real, Count& count) {
  count.all += end - begin;
  if (!marked) {
    return;
  }
  count.fast += marked & dkprep::kNeverFails ? end - begin : 0;
  count.solid += marked & dkprep::kSolid ? end - begin : 0;
  ASSERT_GE(tex, 0);
  if (real[tex] < 0) {
    real[tex] = lowest_alpha(lev.textures[tex]);
  }
  int vert = 255;
  for (size_t k = begin; k < end; k++) {
    if (idx[k] == UINT32_MAX) {
      continue;
    }
    const u32 c = verts[idx[k]].color_index;
    for (int p = 0; p < 8; p++) {
      vert = std::min<int>(vert, colors.data[(c / 4) * 128 + p * 16 + (c % 4) * 4 + 3]);
    }
  }
  const float alpha = 4.f * vert / 255.f * real[tex] / 255.f;
  if (marked & dkprep::kNeverFails) {
    ASSERT_GT(alpha, mode.get_aref() / 127.f + 0.02f);
  }
  if (marked & dkprep::kSolid) {
    ASSERT_GE(alpha, 1.f);
  }
}

}  // namespace

TEST(JakXOpaque, MarkedDrawsOfTheTracksNeverFailTheAlphaTest) {
  const auto dir = file_util::get_jak_project_dir() / "out/jakx/fr3";
  int levels = 0;
  Count tie_sum, shrub_sum;
  for (const char* name : {"desisle", "kcross", "cliffs", "snobowl", "atoll", "canyona"}) {
    const auto path = dir / (std::string(name) + ".fr3");
    if (!fs::exists(path)) {
      continue;
    }
    levels++;
    const auto file = file_util::read_binary_file(path);
    const auto raw = compression::decompress_zstd(file.data(), file.size());
    tfrag3::Level lev;
    Serializer ser(raw.data(), raw.size());
    lev.serialize(ser);
    std::vector<int> cache(lev.textures.size(), -1), real(lev.textures.size(), -1);
    Count tie, shrub;
    for (auto& tree : lev.tie_trees[0]) {
      tree.unpack();
      const auto marks = dkprep::find_opaque_draws(lev, tree, cache);
      ASSERT_EQ(marks.size(), tree.static_draws.size());
      for (size_t i = 0; i < marks.size(); i++) {
        const auto& d = tree.static_draws[i];
        const size_t end = i + 1 < marks.size()
                               ? tree.static_draws[i + 1].unpacked.idx_of_first_idx_in_full_buffer
                               : tree.unpacked.indices.size();
        check(lev, tree.colors, d.mode, d.tree_tex_id, tree.unpacked.vertices,
              tree.unpacked.indices, d.unpacked.idx_of_first_idx_in_full_buffer, end, marks[i],
              real, tie);
      }
    }
    for (auto& tree : lev.shrub_trees) {
      tree.unpack();
      const auto marks = dkprep::find_opaque_draws(lev, tree, cache);
      ASSERT_EQ(marks.size(), tree.static_draws.size());
      for (size_t i = 0; i < marks.size(); i++) {
        const auto& d = tree.static_draws[i];
        check(lev, tree.time_of_day_colors, d.mode, d.tree_tex_id, tree.unpacked.vertices,
              tree.indices, d.first_index_index, (size_t)d.first_index_index + d.num_indices,
              marks[i], real, shrub);
      }
    }
    printf("%-9s objects: no test %.0f%% solid %.0f%%, plants: no test %.0f%% solid %.0f%%\n", name,
           tie.percent(), tie.solid_percent(), shrub.percent(), shrub.solid_percent());
    tie_sum.all += tie.all, tie_sum.fast += tie.fast, tie_sum.solid += tie.solid;
    shrub_sum.all += shrub.all, shrub_sum.fast += shrub.fast;
  }
  if (levels == 0) {
    GTEST_SKIP() << "no level files";
  }
  printf("all: %.0f%% of the objects solid, %.0f%% of the plants without test\n",
         tie_sum.solid_percent(), shrub_sum.percent());
  EXPECT_GT(tie_sum.solid + shrub_sum.fast, 0u);
}

// The hand-written fast shaders must stay the original ones minus the alpha test.
TEST(JakXOpaque, FastShadersOnlyDropTheAlphaTest) {
  const auto dir = file_util::get_jak_project_dir() / "game/graphics/deko3d_renderer/shaders";
  auto code = [](const fs::path& path, bool drop_test) {
    std::string text = file_util::read_text_file(path);
    text = text.substr(text.find("#version"));
    if (drop_test) {
      const size_t at = text.find("discard;");
      EXPECT_NE(at, std::string::npos);
      const size_t from = text.rfind("if (", at);
      text.erase(from, text.find('}', at) + 1 - from);
    }
    EXPECT_EQ(text.find("discard"), std::string::npos);
    text.erase(std::remove_if(text.begin(), text.end(), [](unsigned char c) { return isspace(c); }),
               text.end());
    return text;
  };
  EXPECT_EQ(code(dir / "shrub.frag.glsl", true), code(dir / "shrub_opaque.frag.glsl", false));
  EXPECT_EQ(code(dir / "dkgl/merc2.frag.glsl", true), code(dir / "dkgl/merc2_fast.frag.glsl", false));
}

TEST(JakXEffectTest, HidesEveryPartOnceAndReportsItsCost) {
  dkeffect::Runner run;
  EXPECT_EQ(run.frame(20), "");
  EXPECT_EQ(run.hidden(), dkeffect::Part::None);
  run.on = true;
  std::vector<std::string> lines;
  const int parts = (int)dkeffect::Part::Count - 1;
  for (int f = 0; f < 2 * parts * dkeffect::Runner::kTurn; f++) {
    const auto line = run.frame(run.hides(dkeffect::Part::Shadows) ? 17.5 : 20.0);
    if (!line.empty()) {
      lines.push_back(line);
    }
  }
  ASSERT_EQ((int)lines.size(), parts);
  EXPECT_NE(lines[(int)dkeffect::Part::Shadows - 1].find("shadows 17.50 ms, with 20.00 ms, costs 2.50"),
            std::string::npos);
  EXPECT_EQ(run.hidden(), dkeffect::Part::None);
}

TEST(JakXEffectTest, NeverHidesMenusOrTextures) {
  int hidden = 0;
  for (const char* name : dkjakx::kBucketNames) {
    const std::string n = name;
    if (dkeffect::part_of_bucket(n) != dkeffect::Part::None) {
      hidden++;
      EXPECT_NE(n.substr(0, 4), "TEX_") << n;
      EXPECT_EQ(n.find("HUD"), std::string::npos) << n;
      EXPECT_EQ(n.find("MENU"), std::string::npos) << n;
    }
  }
  EXPECT_GT(hidden, 20);
}
