// Jak X deko3d bucket tables (AI-assisted). The reference is the GL renderer itself: the test
// reads OpenGLRenderer::init_bucket_renderers_jakx() and buckets.h, so a table that drifts from
// them fails. Also pins the Jak 1-3 native tables to their values from before the Jak X work.
//   ./build-host/goalc-test --gtest_filter='JakXDk.*'
#include <cstring>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "common/common_types.h"
#include "common/dma/dma.h"
#include "common/util/FileUtil.h"
#include "common/versions/versions.h"

#include "game/graphics/deko3d_renderer/ShrubDk.h"
#include "game/graphics/deko3d_renderer/SpriteDk.h"
#include "game/graphics/deko3d_renderer/TFragmentDk.h"
#include "game/graphics/deko3d_renderer/TieDk.h"
#include "game/graphics/deko3d_renderer/dk_jakx_bucket_names.h"
#include "game/graphics/deko3d_renderer/dk_jakx_buckets.h"
#include "game/graphics/opengl_renderer/background/background_common.h"
#include "game/graphics/opengl_renderer/sprite/sprite_common.h"

#include "gtest/gtest.h"

namespace {

std::string read_repo_file(const std::string& path) {
  std::ifstream f(file_util::get_file_path({path}));
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

// "NAME = id," lines of namespace jakx in buckets.h
std::map<std::string, int> enum_ids() {
  std::string s = read_repo_file("game/graphics/opengl_renderer/buckets.h");
  s = s.substr(s.find("namespace jakx"));
  s = s.substr(s.find("enum class BucketId"));
  s = s.substr(0, s.find("};"));
  std::map<std::string, int> out;
  const std::regex re("\\n\\s*([A-Z0-9_]+)\\s*=\\s*([0-9]+)");
  for (std::sregex_iterator it(s.begin(), s.end(), re), end; it != end; ++it) {
    out[(*it)[1]] = std::stoi((*it)[2]);
  }
  return out;
}

struct GlBucket {
  std::string renderer;  // GL class
  std::string text;      // the registration call
  int viewport = -1;     // GL m_init_viewport of the registration (-1 = common)
};

// Every bucket init_bucket_renderers_jakx registers a renderer on, with its viewport. A
// VP_BUCKET registration stands for both (it sits in a "for vp" loop).
std::map<int, GlBucket> gl_registrations() {
  const auto ids = enum_ids();
  std::string s = read_repo_file("game/graphics/opengl_renderer/OpenGLRenderer.cpp");
  s = s.substr(s.find("void OpenGLRenderer::init_bucket_renderers_jakx()"));
  s = s.substr(0, s.find("auto eye_renderer"));
  std::map<int, GlBucket> out;
  const std::regex call("init_bucket_renderer<(\\w+)>\\(([^;]*)\\);");
  const std::regex name("(VP_BUCKET\\(|BucketId::)([A-Z0-9_]+)");
  for (std::sregex_iterator it(s.begin(), s.end(), call), end; it != end; ++it) {
    const std::string cls = (*it)[1];
    const std::string body = (*it)[2];
    std::vector<std::pair<std::string, bool>> found;  // name, per viewport
    for (std::sregex_iterator n(body.begin(), body.end(), name), ne; n != ne; ++n) {
      found.emplace_back((*n)[2], (*n)[1] == "VP_BUCKET(");
    }
    if (found.empty()) {
      continue;  // the SkipRenderer fill loop
    }
    const bool list = body.find("GET_BUCKET_ID_FOR_LIST") != std::string::npos;
    std::string base = found[0].first;
    const bool per_vp = found[0].second;
    auto add = [&](const std::string& n) {
      for (int vp = 0; vp < (per_vp ? 2 : 1); vp++) {
        const std::string full = per_vp ? n + (vp ? "_VP1" : "_VP0") : n;
        const auto f = ids.find(full);
        ASSERT_TRUE(f != ids.end()) << full;
        ASSERT_EQ(out.count(f->second), 0u) << "registered twice: " << full;
        int view = per_vp ? vp : -1;
        if (!per_vp && full.size() > 4 && full.substr(full.size() - 4) == "_VP0") {
          view = 0;
        }
        if (!per_vp && full.size() > 4 && full.substr(full.size() - 4) == "_VP1") {
          view = 1;
        }
        out[f->second] = {cls, body, view};
      }
    };
    if (!list) {
      add(base);
      continue;
    }
    // L0 lists cover levels 0..5, the _L6_ lists levels 6..17
    const bool high = base.find("_L6_") != std::string::npos;
    const std::string tag = high ? "_L6_" : "_L0_";
    const size_t at = base.find(tag);
    EXPECT_NE(at, std::string::npos) << base;
    for (int i = high ? 6 : 0; i < (high ? 18 : 6); i++) {
      std::string n = base;
      n.replace(at, tag.size(), "_L" + std::to_string(i) + "_");
      add(n);
    }
  }
  return out;
}

using Kind = dkjakx::Kind;

// the GL class a dkgl kind stands for
std::string gl_class(Kind k) {
  switch (k) {
    case Kind::Vis:
      return "VisDataHandler";
    case Kind::Blit:
      return "BlitDisplays";
    case Kind::Sky:
      return "SkyViewportRenderer";
    case Kind::OceanMidFar:
      return "OceanMidAndFar";
    case Kind::OceanNear:
      return "OceanNear";
    case Kind::TieMaster:
      return "Tie3";
    case Kind::TieTrans:
    case Kind::TieTransEnvmap:
    case Kind::TieWater:
    case Kind::TieWaterEnvmap:
      return "Tie3AnotherCategory";
    case Kind::TfragWater:
      return "TFragment";
    case Kind::Merc:
      return "Merc2BucketRenderer";
    case Kind::Generic:
    case Kind::GenericPrim:
      return "Generic2BucketRenderer";
    case Kind::Shadow:
      return "Shadow2";
    case Kind::Warp:
      return "Warp";
    case Kind::TexEyes:
    case Kind::TexCar:
    case Kind::TexDirect:
      return "TextureUploadHandler";
    case Kind::Direct:
      return "DirectRenderer";
    case Kind::MotionBlur:
      return "";  // GL: a SkipRenderer bucket followed by apply_motion_blur
  }
  return "?";
}

std::set<int> native_draws() {
  std::set<int> out;
  for (const auto& p : dkjakx::kTfragPasses) {
    out.insert(p.bucket);
  }
  out.insert(dkjakx::kTieBuckets.begin(), dkjakx::kTieBuckets.end());
  out.insert(dkjakx::kEtieBuckets.begin(), dkjakx::kEtieBuckets.end());
  out.insert(dkjakx::kShrubBuckets.begin(), dkjakx::kShrubBuckets.end());
  out.insert(dkjakx::kSpriteBuckets.begin(), dkjakx::kSpriteBuckets.end());
  return out;
}

std::string name_of(int id) {
  return dkjakx::kBucketNames[id];
}
int view_of(const std::string& n) {
  if (n.size() > 4 && n.substr(n.size() - 4) == "_VP0") {
    return 0;
  }
  if (n.size() > 4 && n.substr(n.size() - 4) == "_VP1") {
    return 1;
  }
  return -1;
}

}  // namespace

TEST(JakXDk, BucketNamesMatchBucketsH) {
  const auto ids = enum_ids();
  ASSERT_EQ((int)std::size(dkjakx::kBucketNames), (int)jakx::BucketId::MAX_BUCKETS);
  for (int i = 0; i < (int)std::size(dkjakx::kBucketNames); i++) {
    const auto f = ids.find(dkjakx::kBucketNames[i]);
    ASSERT_TRUE(f != ids.end()) << i;
    EXPECT_EQ(f->second, i) << dkjakx::kBucketNames[i];
  }
}

// Viewport 0 first, then viewport 1, each in GL order; dkgl is one ascending list.
TEST(JakXDk, TablesAreInGlOrderPerViewport) {
  auto check = [](const std::vector<int>& t, const char* what) {
    for (size_t i = 0; i < t.size(); i++) {
      if (i) {
        EXPECT_LT(t[i - 1], t[i]) << what << " " << name_of(t[i]);
      }
    }
  };
  auto half = [&](const std::vector<int>& t, const char* what) {
    ASSERT_EQ(t.size() % 2, 0u);
    for (int vp = 0; vp < 2; vp++) {
      const std::vector<int> h(t.begin() + vp * t.size() / 2, t.begin() + (vp + 1) * t.size() / 2);
      check(h, what);
      for (int id : h) {
        EXPECT_EQ(view_of(name_of(id)), vp) << what << " " << name_of(id);
      }
    }
  };
  std::vector<int> tf;
  for (const auto& p : dkjakx::kTfragPasses) {
    tf.push_back(p.bucket);
  }
  // tfrag: per viewport NORMAL then TRANS
  half(tf, "tfrag");
  half({dkjakx::kTieBuckets.begin(), dkjakx::kTieBuckets.end()}, "tie");
  half({dkjakx::kEtieBuckets.begin(), dkjakx::kEtieBuckets.end()}, "etie");
  half({dkjakx::kShrubBuckets.begin(), dkjakx::kShrubBuckets.end()}, "shrub");
  half({dkjakx::kSpriteBuckets.begin(), dkjakx::kSpriteBuckets.end()}, "sprite");
  check({dkjakx::kTexBuckets.begin(), dkjakx::kTexBuckets.end()}, "tex");
  std::vector<int> gl;
  for (const auto& b : dkjakx::kDkglBuckets) {
    gl.push_back(b.id);
  }
  check(gl, "dkgl");
}

TEST(JakXDk, PerLevelSpacing) {
  for (int vp = 0; vp < dkjakx::kViewports; vp++) {
    const std::string v = "_VP" + std::to_string(vp);
    for (int i = 0; i < dkjakx::kLevels; i++) {
      const std::string l = "_L" + std::to_string(i) + "_";
      const int tf = vp * dkjakx::kTfragPassesPerView + i;
      const int at = vp * dkjakx::kLevels + i;
      EXPECT_EQ(name_of(dkjakx::kTfragPasses[tf].bucket), "TFRAG" + l + "TFRAG" + v);
      EXPECT_FALSE(dkjakx::kTfragPasses[tf].alpha);
      EXPECT_EQ(name_of(dkjakx::kTfragPasses[6 + tf].bucket), "TFRAG" + l + "ALPHA" + v);
      EXPECT_TRUE(dkjakx::kTfragPasses[6 + tf].alpha);
      EXPECT_EQ(name_of(dkjakx::kTieBuckets[at]), "TIE" + l + "TFRAG" + v);
      EXPECT_EQ(name_of(dkjakx::kEtieBuckets[at]), "ETIE" + l + "TFRAG" + v);
      EXPECT_EQ(name_of(dkjakx::kShrubBuckets[at]), "SHRUB" + l + "SHRUB" + v);
    }
  }
  // every dkgl bucket with a level has that level in its name
  for (const auto& b : dkjakx::kDkglBuckets) {
    const std::string n = dkjakx::kBucketNames[b.id];
    const size_t at = n.find("_L");
    if (at != std::string::npos && isdigit(n[at + 2])) {
      if (b.kind != Kind::TexEyes && b.kind != Kind::TexCar) {
        EXPECT_EQ(std::stoi(n.substr(at + 2)), b.level) << n;
      }
    }
  }
}

// GL m_bucket_viewports: what dkgl selects before running a bucket.
TEST(JakXDk, DkglViewportsMatchTheGlRegistrations) {
  const auto gl = gl_registrations();
  int per_view[2] = {0, 0};
  for (const auto& b : dkjakx::kDkglBuckets) {
    const auto f = gl.find(b.id);
    if (f == gl.end()) {
      EXPECT_EQ(b.view, -1) << name_of(b.id);
      continue;
    }
    EXPECT_EQ(b.view, f->second.viewport) << name_of(b.id);
    if (b.view >= 0) {
      per_view[b.view]++;
    }
  }
  EXPECT_EQ(per_view[0], per_view[1]);
  EXPECT_EQ(per_view[0], dkjakx::kNumDkglPerView);
}

TEST(JakXDk, DkglTableMatchesTheGlRenderers) {
  const auto gl = gl_registrations();
  ASSERT_GT(gl.size(), 250u);
  for (const auto& b : dkjakx::kDkglBuckets) {
    const std::string n = dkjakx::kBucketNames[b.id];
    const auto f = gl.find(b.id);
    if (b.kind == Kind::MotionBlur) {
      EXPECT_EQ(b.id, (int)jakx::BucketId::BUCKET784);
      EXPECT_TRUE(f == gl.end());
      continue;
    }
    ASSERT_TRUE(f != gl.end()) << n << " has no GL renderer";
    EXPECT_EQ(f->second.renderer, gl_class(b.kind)) << n;
    const std::string& call = f->second.text;
    auto has = [&](const char* s) { return call.find(s) != std::string::npos; };
    if (b.kind == Kind::Generic) {
      EXPECT_TRUE(has("Mode::NORMAL")) << n;
    } else if (b.kind == Kind::GenericPrim) {
      EXPECT_TRUE(has("Mode::PRIM")) << n;
    } else if (b.kind == Kind::TieTrans) {
      EXPECT_TRUE(has("TieCategory::TRANS") && !has("TRANS_ENVMAP")) << n;
    } else if (b.kind == Kind::TieTransEnvmap) {
      EXPECT_TRUE(has("TieCategory::TRANS_ENVMAP")) << n;
    } else if (b.kind == Kind::TieWater) {
      EXPECT_TRUE(has("TieCategory::WATER") && !has("WATER_ENVMAP")) << n;
    } else if (b.kind == Kind::TieWaterEnvmap) {
      EXPECT_TRUE(has("TieCategory::WATER_ENVMAP")) << n;
    } else if (b.kind == Kind::TfragWater) {
      EXPECT_TRUE(has("TFragmentTreeKind::WATER")) << n;
    } else if (b.kind == Kind::TexCar) {
      EXPECT_TRUE(has("m_texture_animator, false, true")) << n;
    } else if (b.kind == Kind::TexDirect) {
      EXPECT_TRUE(has("m_texture_animator, true") || has("true")) << n;
    } else if (b.kind == Kind::TexEyes) {
      EXPECT_FALSE(has("true")) << n;
    }
  }
}

TEST(JakXDk, TextureBucketsAreAllTheUploadHandlers) {
  std::set<int> want;
  for (const auto& [id, b] : gl_registrations()) {
    if (b.renderer == "TextureUploadHandler") {
      want.insert(id);
    }
  }
  EXPECT_EQ(std::set<int>(dkjakx::kTexBuckets.begin(), dkjakx::kTexBuckets.end()), want);
}

// Every bucket with a GL renderer (both viewports and common) is drawn by exactly one of the
// native passes and dkgl. The rest have no GL renderer (SkipRenderer): the listed skips.
TEST(JakXDk, EveryGlBucketIsDrawnExactlyOnce) {
  std::set<int> dkgl;
  for (const auto& b : dkjakx::kDkglBuckets) {
    if (b.kind != Kind::TieMaster) {  // setup only, TieDk draws it
      dkgl.insert(b.id);
    }
  }
  const auto native = native_draws();
  const auto gl = gl_registrations();
  for (const auto& [id, b] : gl) {
    const std::string n = dkjakx::kBucketNames[id];
    EXPECT_EQ(native.count(id) + dkgl.count(id), 1u) << n << " (" << b.renderer << ")";
  }
  for (int id : native) {
    EXPECT_EQ(gl.count(id), 1u) << dkjakx::kBucketNames[id];
  }
  // the deliberate skips are only these families
  const std::regex skip(
      "(EMERC|TIE_SCISSOR|TFRAG_SCISSOR|ETIE_SCISSOR|TIE_VANISH|SHRUB_VANISH|SHRUB_NEAR|BILLBOARD|TFRAG_"
      "LCOM_WATER|TIE_LCOM_WATER|ETIE_LCOM_WATER)|^(BUCKET|SPARKS|ANTI_ALIAS)");
  for (int id = 0; id < (int)jakx::BucketId::MAX_BUCKETS; id++) {
    const std::string n = dkjakx::kBucketNames[id];
    if (gl.count(id) || dkgl.count(id)) {
      continue;
    }
    EXPECT_TRUE(std::regex_search(n, skip)) << "not drawn and not a known skip: " << n;
  }
}

TEST(JakXDk, NativeModulesPickTheJakXTables) {
  dktf::set_game(GameVersion::JakX);
  ASSERT_EQ(dktf::pass_count(), 24);
  for (int i = 0; i < 24; i++) {
    EXPECT_EQ(dktf::pass_bucket(i), dkjakx::kTfragPasses[i].bucket);
  }
  dkshrub::set_game(GameVersion::JakX);
  ASSERT_EQ(dkshrub::pass_count(), 12);
  dktie::set_game(GameVersion::JakX);
  ASSERT_EQ(dktie::pass_count(), 12);
  EXPECT_EQ(dktie::ranges_per_pass(), 2);
  for (int i = 0; i < 12; i++) {
    EXPECT_EQ(dkshrub::pass_bucket(i), dkjakx::kShrubBuckets[i]);
    EXPECT_EQ(dktie::pass_bucket(i), dkjakx::kTieBuckets[i]);
  }
  dktf::set_game(GameVersion::Jak1);
  dkshrub::set_game(GameVersion::Jak1);
  dktie::set_game(GameVersion::Jak1);
}

// Golden: the Jak 1-3 native tables as they were before Jak X.
TEST(JakXDk, Jak1Jak2Jak3NativeTablesUnchanged) {
  using V = std::vector<int>;
  auto tf = [] {
    V v;
    for (int i = 0; i < dktf::pass_count(); i++) {
      v.push_back(dktf::pass_bucket(i));
    }
    return v;
  };
  auto tie = [] {
    V v;
    for (int i = 0; i < dktie::pass_count(); i++) {
      v.push_back(dktie::pass_bucket(i));
    }
    return v;
  };
  auto shrub = [] {
    V v;
    for (int i = 0; i < dkshrub::pass_count(); i++) {
      v.push_back(dkshrub::pass_bucket(i));
    }
    return v;
  };
  auto set = [](GameVersion v) {
    dktf::set_game(v);
    dktie::set_game(v);
    dkshrub::set_game(v);
  };

  set(GameVersion::Jak2);
  EXPECT_EQ(tf(), (V{8, 19, 30, 41, 52, 63, 128, 138, 148, 158, 168, 178}));
  EXPECT_EQ(tie(), (V{9, 20, 31, 42, 53, 64}));
  EXPECT_EQ(shrub(), (V{74, 83, 92, 101, 110, 119}));
  EXPECT_EQ(dktie::ranges_per_pass(), 2);

  set(GameVersion::Jak3);
  EXPECT_EQ(tf(), (V{11, 23, 35, 47, 59, 71, 83, 95, 107, 119,
                     231, 242, 253, 264, 275, 286, 297, 308, 319, 330}));
  EXPECT_EQ(tie(), (V{12, 24, 36, 48, 60, 72, 84, 96, 108, 120}));
  EXPECT_EQ(shrub(), (V{131, 141, 151, 161, 171, 181, 191, 201, 211, 221}));
  EXPECT_EQ(dktie::ranges_per_pass(), 6);

  set(GameVersion::Jak1);
  EXPECT_EQ(tf(), (V{6, 13, 32, 34, 36, 39, 41, 43}));
  EXPECT_EQ(tie(), (V{9, 16}));
  EXPECT_EQ(shrub(), (V{20, 26}));

  auto vec = [](const auto& a) { return V(std::begin(a), std::end(a)); };
  EXPECT_EQ(vec(dksprite::kJak1TexBuckets),
            (V{5, 12, 19, 25, 31, 38, 48, 51, 57, 60, 65}));
  EXPECT_EQ(vec(dksprite::kJak2TexBuckets),
            (V{4,   7,   18,  29,  40,  51,  62,  73,  82,  91,  100, 109, 118, 127, 137, 147,
               157, 167, 177, 187, 191, 196, 200, 204, 208, 212, 216, 220, 224, 228, 232, 236,
               240, 244, 252, 261, 270, 279, 288, 297, 306, 309, 312, 316, 318, 319, 322}));
  EXPECT_EQ(vec(dksprite::kJak3TexBuckets),
            (V{4,   10,  22,  34,  46,  58,  70,  82,  94,  106, 118, 130, 140, 150, 160,
               170, 180, 190, 200, 210, 220, 230, 241, 252, 263, 274, 285, 296, 307, 318,
               329, 340, 345, 351, 356, 361, 366, 371, 376, 381, 386, 391, 396, 401, 406,
               411, 416, 421, 426, 431, 436, 441, 446, 451, 461, 463, 473, 483, 493, 503,
               513, 523, 533, 543, 553, 563, 568, 575, 577, 578, 580}));
  EXPECT_EQ(dksprite::kJak1SpriteBucket, 66);
  EXPECT_EQ(dksprite::kJak2SpriteBucket, 313);
  EXPECT_EQ(dksprite::kJak3SpriteBucket, 570);
  EXPECT_EQ(dksprite::kJakXSpriteBucket, (int)jakx::BucketId::PARTICLES_VP0);
}

TEST(JakXDk, ViewportOffsetMatchesGl) {
  math::Vector4f m[4] = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}, {13, 14, 15, 16}};
  math::Vector4f centred[4] = {m[0], m[1], m[2], m[3]};
  dkjakx::apply_viewport_offset(centred, 2048.f, 2048.f);
  for (int i = 0; i < 4; i++) {
    EXPECT_EQ(centred[i], m[i]);
  }
  dkjakx::apply_viewport_offset(m, 2048.f + 256.f, 2048.f - 128.f);  // offsets +1, +1
  EXPECT_EQ(m[0], math::Vector4f(5, 6, 3, 4));
  EXPECT_EQ(m[2], math::Vector4f(21, 22, 11, 12));
  EXPECT_EQ(m[3], math::Vector4f(13, 14, 15, 16));  // the w row never moves
}

// A Jak X tie bucket starts with the pc data: no per-frame setup block (GL Tie3.cpp).
TEST(JakXDk, TieWalkReadsTheJakXBucket) {
  std::vector<u8> mem(1 << 16, 0);
  const u32 base = 0x100;
  const int bucket = dkjakx::kTieBuckets[0];
  auto tag = [&](u32 at, DmaTag::Kind kind, u32 qwc, u32 addr) {
    const u64 v = (u64)qwc | ((u64)kind << 28) | ((u64)addr << 32);
    memcpy(mem.data() + at, &v, 8);
  };
  for (int i = 0; i < (int)jakx::BucketId::MAX_BUCKETS; i++) {
    tag(base + 16 * i, DmaTag::Kind::CNT, 0, 0);
  }
  const u32 data = 0x8000;
  tag(base + 16 * bucket, DmaTag::Kind::NEXT, 0, data);
  const u32 pc_qwc = sizeof(TfragPcPortData) / 16;
  u32 at = data;
  tag(at, DmaTag::Kind::CNT, pc_qwc, 0);
  TfragPcPortData pc = {};
  strcpy(pc.level_name, "lvl");
  memcpy(mem.data() + at + 16, &pc, sizeof(pc));
  at += 16 + 16 * pc_qwc;
  tag(at, DmaTag::Kind::CNT, 1, 0);  // proto vis mask
  at += 32;
  tag(at, DmaTag::Kind::CNT, 1, 0);  // envmap colour
  const float env[4] = {1, 2, 3, 4};
  memcpy(mem.data() + at + 16, env, 16);
  at += 32;
  tag(at, DmaTag::Kind::NEXT, 0, base + 16 * (bucket + 1));

  dktie::set_game(GameVersion::JakX);
  dktie::capture_chain(mem.data(), base);
  const auto* got = dktie::captured_pc(0);
  ASSERT_NE(got, nullptr);
  EXPECT_STREQ(got->level_name, "lvl");
  EXPECT_EQ(dktie::captured_envmap(0)[3], 4.f);
  EXPECT_EQ(dktie::captured_pc(1), nullptr);
  dktie::set_game(GameVersion::Jak1);
}

// dk_renderer records the native passes at these positions: each native bucket once, in GL
// order, with the range that module uses for it.
TEST(JakXDk, NativeSplits) {
  std::set<int> seen;
  for (int i = 0; i < dkjakx::kNumNativeSplits; i++) {
    const auto& s = dkjakx::kNativeSplits[i];
    if (i) {
      EXPECT_LT(dkjakx::kNativeSplits[i - 1].bucket, s.bucket);
    }
    seen.insert(s.bucket);
    EXPECT_EQ(s.view, view_of(name_of(s.bucket))) << name_of(s.bucket);
    if (s.module == 0) {
      EXPECT_EQ(s.bucket, dkjakx::kTfragPasses.at(s.range).bucket);
    } else if (s.module == 1) {
      EXPECT_EQ(s.bucket, dkjakx::kShrubBuckets.at(s.range));
    } else {
      EXPECT_EQ(s.bucket,
                (s.range % 2 ? dkjakx::kEtieBuckets : dkjakx::kTieBuckets).at(s.range / 2));
    }
  }
  auto native = native_draws();
  for (int id : dkjakx::kSpriteBuckets) {
    native.erase(id);  // recorded by the sprite step
  }
  EXPECT_EQ(seen, native);
}

// Jak X's sprite frame setup is 2 quadwords, Jak 2/3's is 3 (GL handle_sprite_frame_setup).
TEST(JakXDk, SpriteWalkTakesTheJakXFrameSetup) {
  std::vector<u8> mem(1 << 17, 0);
  const u32 base = 0x100;
  const int bucket = dkjakx::kSpriteBucket;
  auto tag = [&](u32 at, DmaTag::Kind kind, u32 qwc, u32 addr) {
    const u64 v = (u64)qwc | ((u64)kind << 28) | ((u64)addr << 32);
    memcpy(mem.data() + at, &v, 8);
  };
  for (int i = 0; i <= (int)jakx::BucketId::MAX_BUCKETS; i++) {
    tag(base + 16 * i, DmaTag::Kind::CNT, 0, 0);
  }
  u32 at = 0x8000;
  tag(base + 16 * bucket, DmaTag::Kind::NEXT, 0, at);
  auto packet = [&](u32 bytes) {
    tag(at, DmaTag::Kind::CNT, bytes / 16, 0);
    at += 16 + bytes;
  };
  packet(7 * 16);  // distorter setup
  packet(16);      // aspect
  packet(16);      // sine tables
  packet(32);      // frame setup direct (jak x)
  packet(sizeof(SpriteFrameData));
  packet(0);  // mscalf
  packet(0);  // base/offset
  packet(sizeof(Sprite3DMatrixData));
  packet(0);  // fake shadow
  packet(sizeof(SpriteHudMatrixData));
  tag(at, DmaTag::Kind::NEXT, 0, base + 16 * (bucket + 1));

  auto walk = [&](GameVersion v) {
    dksprite::set_game(v);
    dksprite::capture_chain(mem.data(), base, nullptr, nullptr, nullptr, nullptr, 0, bucket, true,
                            false);
    return dksprite::capture_stats();
  };
  const auto jakx_stats = walk(GameVersion::JakX);
  EXPECT_TRUE(jakx_stats.ran);
  EXPECT_FALSE(jakx_stats.bad);
  EXPECT_TRUE(walk(GameVersion::Jak2).bad);
  dksprite::set_game(GameVersion::Jak1);
}

// The dkgl tables and native splits of Jak 1-3 live in Switch-only files, so pin their source
// text (comments and spaces stripped) to what it was before Jak X.
TEST(JakXDk, Jak1Jak2Jak3DkglTablesUnchanged) {
  auto hash = [](const std::string& file, const std::string& from, const std::string& to) {
    std::string s = read_repo_file(file);
    const size_t i = s.find(from);
    const size_t j = s.find(to, i);
    EXPECT_TRUE(i != std::string::npos && j != std::string::npos) << from;
    s = std::regex_replace(s.substr(i, j - i), std::regex("//[^\n]*"), "");
    u64 h = 0xcbf29ce484222325ull;
    for (unsigned char c : s) {
      if (!isspace(c)) {
        h = (h ^ c) * 0x100000001b3ull;
      }
    }
    return h;
  };
  const std::string frame = "game/graphics/deko3d_renderer/dkgl/dkgl_frame.cpp";
  const std::string renderer = "game/graphics/pipelines/dk_renderer.cpp";
  EXPECT_EQ(hash(frame, "constexpr int kJak1Buckets[]", "};"), 0x2f63d6e1cc1a29b4ull);
  EXPECT_EQ(hash(frame, "constexpr int kJak2Buckets[]", "};"), 0x98c74a47b55024cdull);
  EXPECT_EQ(hash(frame, "constexpr int kJak3Buckets[]", "};"), 0x3c57daa5ba85f7fcull);
  EXPECT_EQ(hash(renderer, "constexpr Gen2NativeSplit kJak2NativeSplits[]", "};"),
            0x20af143677229599ull);
  EXPECT_EQ(hash(renderer, "build_jak3_splits() {", "return t;"), 0xe39f71dbaacbcf0eull);
}

// Crash at the first track with water: both viewports' near ocean renderers were stored in one
// unique_ptr, so the bucket list kept a pointer to the deleted first one. In init_jakx a renderer
// kept in a plain (not indexed) variable must have exactly one bucket.
TEST(JakXDk, SharedVariablesHoldOneBucketOnly) {
  EXPECT_EQ(dkjakx::count_kind(Kind::OceanNear), dkjakx::kViewports);
  const std::string src = file_util::read_text_file(
      file_util::get_jak_project_dir() / "game/graphics/deko3d_renderer/dkgl/dkgl_frame.cpp");
  const size_t from = src.find("bool init_jakx(");
  const size_t to = src.find("void jakx_log_undrawn", from);
  ASSERT_NE(from, std::string::npos);
  ASSERT_NE(to, std::string::npos);
  const size_t loop = src.find("switch (b.kind)", from);
  ASSERT_LT(loop, to);
  const std::string body = src.substr(loop, to - loop);
  const std::regex plain("(s_[a-z0-9_]+) =\\s*std::make_(unique|shared)<(\\w+)>");
  std::set<std::string> found;
  for (std::sregex_iterator it(body.begin(), body.end(), plain), end; it != end; ++it) {
    found.insert((*it)[3]);
  }
  EXPECT_EQ(found, (std::set<std::string>{"BlitDisplays", "OceanMidAndFar", "FullScreenDraw"}));
}
