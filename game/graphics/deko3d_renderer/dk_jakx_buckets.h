#pragma once
// Jak X bucket tables for the deko3d renderer, both viewports and the common buckets
// (AI-assisted).
// The reference is OpenGLRenderer::init_bucket_renderers_jakx(); test/test_dk_jakx_buckets.cpp
// checks every table here against it. Viewport 1 only has data in split screen (see
// dk_jakx_split.h).
// Plain C++ (no deko3d, no GL), so the host tests can include it.
#include <array>
#include <cstdint>

#include "game/graphics/opengl_renderer/buckets.h"

namespace dkjakx {

using B = jakx::BucketId;

inline constexpr int kLevels = jakx::BACKGROUND_LEVEL_MAX;  // 6
inline constexpr int kPrisLevels = jakx::PRIS_LEVEL_MAX;    // 18

// Bucket of level i, from the level 0 and level 1 ids (GL GET_BUCKET_ID_FOR_LIST).
constexpr int lvl(B l0, B l1, int i) {
  return (int)l0 + ((int)l1 - (int)l0) * i;
}
// The pris blocks of levels 6..17 have their own stride (GL: _L6_ / _L7_ pair).
constexpr int pris(B l0, B l1, B l6, B l7, int i) {
  return i < kLevels ? lvl(l0, l1, i) : lvl(l6, l7, i - kLevels);
}

inline constexpr int kViewports = 2;  // GL SharedRenderState::MAX_VIEWPORTS

// The bucket of viewport vp (GL VP_BUCKET).
#define JX_VPB(name) (vp == 0 ? B::name##_VP0 : B::name##_VP1)

// ---- native passes ---------------------------------------------------------------------
// Every native table holds viewport 0 first, then viewport 1.
struct TfragPass {
  int bucket;
  bool alpha;  // false: NORMAL trees, true: TRANS trees
};
inline constexpr int kTfragPassesPerView = 2 * kLevels;
constexpr std::array<TfragPass, kViewports * kTfragPassesPerView> make_tfrag_passes() {
  std::array<TfragPass, kViewports * kTfragPassesPerView> t{};
  for (int vp = 0; vp < kViewports; vp++) {
    for (int i = 0; i < kLevels; i++) {
      const int at = vp * kTfragPassesPerView + i;
      t[at] = {lvl(JX_VPB(TFRAG_L0_TFRAG), JX_VPB(TFRAG_L1_TFRAG), i), false};
      t[at + kLevels] = {lvl(JX_VPB(TFRAG_L0_ALPHA), JX_VPB(TFRAG_L1_ALPHA), i), true};
    }
  }
  return t;
}
inline constexpr auto kTfragPasses = make_tfrag_passes();

enum class PerLevel { Tie, Etie, Shrub };
constexpr std::array<int, kViewports * kLevels> per_level(PerLevel which) {
  std::array<int, kViewports * kLevels> t{};
  for (int vp = 0; vp < kViewports; vp++) {
    for (int i = 0; i < kLevels; i++) {
      t[vp * kLevels + i] =
          which == PerLevel::Tie    ? lvl(JX_VPB(TIE_L0_TFRAG), JX_VPB(TIE_L1_TFRAG), i)
          : which == PerLevel::Etie ? lvl(JX_VPB(ETIE_L0_TFRAG), JX_VPB(ETIE_L1_TFRAG), i)
                                    : lvl(JX_VPB(SHRUB_L0_SHRUB), JX_VPB(SHRUB_L1_SHRUB), i);
    }
  }
  return t;
}
// TieDk captures from TIE_L{n}_TFRAG and records NORMAL there, the envmap range at ETIE.
inline constexpr auto kTieBuckets = per_level(PerLevel::Tie);
inline constexpr auto kEtieBuckets = per_level(PerLevel::Etie);
inline constexpr auto kShrubBuckets = per_level(PerLevel::Shrub);
inline constexpr std::array<int, kViewports> kSpriteBuckets = {(int)B::PARTICLES_VP0,
                                                               (int)B::PARTICLES_VP1};
inline constexpr int kSpriteBucket = kSpriteBuckets[0];
inline constexpr int kVisBucket = (int)B::BUCKET2;

// Every TextureUploadHandler bucket, ascending: SpriteDk replays their uploads in this order.
inline constexpr int kNumTexBuckets = 1 + 5 * kLevels + kPrisLevels + 5 + 2 + 3;
constexpr std::array<int, kNumTexBuckets> make_tex_buckets() {
  std::array<int, kNumTexBuckets> t{};
  int n = 0;
  t[n++] = (int)B::TEX_LCOM_SKY_PRE;
  for (int i = 0; i < kLevels; i++) {
    t[n++] = lvl(B::TEX_L0_TFRAG, B::TEX_L1_TFRAG, i);
    t[n++] = lvl(B::TEX_L0_SHRUB, B::TEX_L1_SHRUB, i);
    t[n++] = lvl(B::TEX_L0_ALPHA, B::TEX_L1_ALPHA, i);
    t[n++] = lvl(B::TEX_L0_PRIS2, B::TEX_L1_PRIS2, i);
    t[n++] = lvl(B::TEX_L0_WATER, B::TEX_L1_WATER, i);
  }
  for (int i = 0; i < kPrisLevels; i++) {
    t[n++] = pris(B::TEX_L0_PRIS, B::TEX_L1_PRIS, B::TEX_L6_PRIS, B::TEX_L7_PRIS, i);
  }
  for (B b : {B::TEX_LCOM_TFRAG, B::TEX_LCOM_SHRUB, B::TEX_LCOM_PRIS, B::TEX_LCOM_SKY_POST,
              B::TEX_LCOM_WATER, B::TEX_SPRITE, B::TEX_WARP, B::DEBUG_NO_ZBUF1,
              B::TEX_HUD_HUD_ALPHA, B::TEX_HUD_PRIS2}) {
    t[n++] = (int)b;
  }
  for (int i = 1; i < n; i++) {  // insertion sort (constexpr)
    const int v = t[i];
    int j = i - 1;
    for (; j >= 0 && t[j] > v; j--) {
      t[j + 1] = t[j];
    }
    t[j + 1] = v;
  }
  return t;
}
inline constexpr auto kTexBuckets = make_tex_buckets();

// Where the native passes record between the dkgl buckets (dk_renderer.cpp), ascending.
// module: 0 = dktf, 1 = dkshrub, 2 = dktie. range = that module's record_pass argument
// (tfrag: index into kTfragPasses; shrub: index into kShrubBuckets; tie: 2 * index into
// kTieBuckets + 0 normal / 1 envmap). view = the viewport the pass draws into.
struct NativeSplit {
  int bucket;
  uint8_t module;
  uint8_t range;
  uint8_t view;
};
inline constexpr int kNumNativeSplits = kViewports * 5 * kLevels;
constexpr std::array<NativeSplit, kNumNativeSplits> make_native_splits() {
  std::array<NativeSplit, kNumNativeSplits> t{};
  int n = 0;
  for (int vp = 0; vp < kViewports; vp++) {
    for (int i = 0; i < kLevels; i++) {
      const int tf = vp * kTfragPassesPerView + i;
      const int at = vp * kLevels + i;
      const uint8_t v = (uint8_t)vp;
      t[n++] = {kTfragPasses[tf].bucket, 0, (uint8_t)tf, v};
      t[n++] = {kTfragPasses[tf + kLevels].bucket, 0, (uint8_t)(tf + kLevels), v};
      t[n++] = {kTieBuckets[at], 2, (uint8_t)(2 * at), v};
      t[n++] = {kEtieBuckets[at], 2, (uint8_t)(2 * at + 1), v};
      t[n++] = {kShrubBuckets[at], 1, (uint8_t)at, v};
    }
  }
  for (int i = 1; i < n; i++) {
    const NativeSplit v = t[i];
    int j = i - 1;
    for (; j >= 0 && t[j].bucket > v.bucket; j--) {
      t[j + 1] = t[j];
    }
    t[j + 1] = v;
  }
  return t;
}
inline constexpr auto kNativeSplits = make_native_splits();

// ---- dkgl (the unchanged GL renderers) -------------------------------------------------
enum class Kind : uint8_t {
  Vis,           // VisDataHandler: fog, occlusion strings, camera (the native tfrag reads too)
  Blit,          // BlitDisplays
  Sky,           // SkyViewportRenderer
  OceanMidFar,
  OceanNear,
  TieMaster,     // Tie3 setup only; TieDk draws the bucket
  TieTrans,      // Tie3AnotherCategory x4
  TieTransEnvmap,
  TieWater,
  TieWaterEnvmap,
  TfragWater,
  Merc,
  Generic,       // Generic2 NORMAL
  GenericPrim,   // Generic2 PRIM
  Shadow,
  Warp,
  TexEyes,       // eye DMA of a texture bucket (uploads are replayed by SpriteDk)
  TexCar,        // pris levels 6..17: eyes and car paint
  TexDirect,     // texture bucket with direct data (add_direct)
  MotionBlur,    // GL applies the motion blur after this bucket
  Direct,
};

struct DkglBucket {
  int id = 0;
  Kind kind = Kind::Vis;
  int level = 0;
  int view = -1;  // GL m_bucket_viewports: the viewport selected before the bucket, -1 = none
};

inline constexpr int kNumDkglPerView = 1                  // ocean near
                                       + kLevels * 21     // per background level
                                       + kPrisLevels * 3  // merc/gmerc/gmerc2 pris
                                       + 4 * 3            // lcom merc rows
                                       + 3 + 3 + 1;       // shadows, generic sprites, warp
inline constexpr int kNumDkgl = 4    // vis, blit, sky, ocean mid/far
                                + kViewports * kNumDkglPerView
                                + kNumTexBuckets
                                + 9;  // motion blur and the HUD / debug tail
constexpr std::array<DkglBucket, kNumDkgl> make_dkgl_buckets(int* used) {
  std::array<DkglBucket, kNumDkgl> t{};
  int n = 0;
  int view = -1;
  auto put = [&t, &n, &view](int id, Kind kind, int level) {
    t[n++] = DkglBucket{id, kind, level, view};
  };
  auto one = [&put](B b, Kind kind) { put((int)b, kind, 0); };

  one(B::BUCKET2, Kind::Vis);
  one(B::BLIT, Kind::Blit);
  one(B::SKY, Kind::Sky);
  one(B::OCEAN_MID_FAR, Kind::OceanMidFar);
  for (int vp = 0; vp < kViewports; vp++) {
    view = vp;
    one(JX_VPB(OCEAN_NEAR), Kind::OceanNear);

#define JX_MGG(group, i)                                                                \
  put(lvl(JX_VPB(MERC_L0_##group), JX_VPB(MERC_L1_##group), i), Kind::Merc, i);         \
  put(lvl(JX_VPB(GMERC_L0_##group), JX_VPB(GMERC_L1_##group), i), Kind::Generic, i);    \
  put(lvl(JX_VPB(GMERC2_L0_##group), JX_VPB(GMERC2_L1_##group), i), Kind::GenericPrim, i)
    for (int i = 0; i < kLevels; i++) {
      put(lvl(JX_VPB(TIE_L0_TFRAG), JX_VPB(TIE_L1_TFRAG), i), Kind::TieMaster, i);
      JX_MGG(TFRAG, i);
      JX_MGG(SHRUB, i);
      put(lvl(JX_VPB(TIE_L0_ALPHA), JX_VPB(TIE_L1_ALPHA), i), Kind::TieTrans, i);
      put(lvl(JX_VPB(ETIE_L0_ALPHA), JX_VPB(ETIE_L1_ALPHA), i), Kind::TieTransEnvmap, i);
      JX_MGG(ALPHA, i);
      JX_MGG(PRIS2, i);
      JX_MGG(WATER, i);
      put(lvl(JX_VPB(TFRAG_L0_WATER), JX_VPB(TFRAG_L1_WATER), i), Kind::TfragWater, i);
      put(lvl(JX_VPB(TIE_L0_WATER), JX_VPB(TIE_L1_WATER), i), Kind::TieWater, i);
      put(lvl(JX_VPB(ETIE_L0_WATER), JX_VPB(ETIE_L1_WATER), i), Kind::TieWaterEnvmap, i);
    }
#undef JX_MGG
    for (int i = 0; i < kPrisLevels; i++) {
      put(pris(JX_VPB(MERC_L0_PRIS), JX_VPB(MERC_L1_PRIS), JX_VPB(MERC_L6_PRIS),
               JX_VPB(MERC_L7_PRIS), i),
          Kind::Merc, i);
      put(pris(JX_VPB(GMERC_L0_PRIS), JX_VPB(GMERC_L1_PRIS), JX_VPB(GMERC_L6_PRIS),
               JX_VPB(GMERC_L7_PRIS), i),
          Kind::Generic, i);
      put(pris(JX_VPB(GMERC2_L0_PRIS), JX_VPB(GMERC2_L1_PRIS), JX_VPB(GMERC2_L6_PRIS),
               JX_VPB(GMERC2_L7_PRIS), i),
          Kind::GenericPrim, i);
    }
#define JX_LCOM(group)                               \
  one(JX_VPB(MERC_LCOM_##group), Kind::Merc);        \
  one(JX_VPB(GMERC_LCOM_##group), Kind::Generic);    \
  one(JX_VPB(GMERC2_LCOM_##group), Kind::GenericPrim)
    JX_LCOM(TFRAG);
    JX_LCOM(SHRUB);
    JX_LCOM(PRIS);
    JX_LCOM(WATER);
#undef JX_LCOM
    one(JX_VPB(SHADOW), Kind::Shadow);
    one(JX_VPB(SHADOW2), Kind::Shadow);
    one(JX_VPB(SHADOW3), Kind::Shadow);
    one(JX_VPB(GENERIC_SPRITE_1), Kind::GenericPrim);
    one(JX_VPB(GENERIC_SPRITE_2), Kind::GenericPrim);
    one(JX_VPB(GENERIC_SPRITE_3), Kind::GenericPrim);
    one(JX_VPB(GENERIC_WARP), Kind::Warp);
  }
  view = -1;
  one(B::BUCKET784, Kind::MotionBlur);
  one(B::HUD_DRAW_HUD_ALPHA, Kind::Direct);
  one(B::BUCKET788, Kind::GenericPrim);
  one(B::HUD_DRAW_PRIS2, Kind::Direct);
  one(B::BUCKET791, Kind::Direct);
  one(B::BUCKET792, Kind::Direct);
  one(B::DEBUG, Kind::Direct);
  one(B::DEBUG_NO_ZBUF2, Kind::Direct);
  one(B::DEBUG_MENU, Kind::Direct);

  // Texture buckets: SpriteDk replays the uploads; GL's TextureUploadHandler also draws the eyes
  // there (and direct data / car textures), which the dkgl side handles per bucket.
  for (int b : kTexBuckets) {
    Kind kind = Kind::TexEyes;
    if (b == (int)B::DEBUG_NO_ZBUF1 || b == (int)B::TEX_HUD_HUD_ALPHA ||
        b == (int)B::TEX_HUD_PRIS2) {
      kind = Kind::TexDirect;
    }
    for (int i = kLevels; i < kPrisLevels; i++) {
      if (b == pris(B::TEX_L0_PRIS, B::TEX_L1_PRIS, B::TEX_L6_PRIS, B::TEX_L7_PRIS, i)) {
        kind = Kind::TexCar;
      }
    }
    put(b, kind, 0);
  }

  for (int i = 1; i < n; i++) {  // ascending = GL dispatch order
    const DkglBucket v = t[i];
    int j = i - 1;
    for (; j >= 0 && t[j].id > v.id; j--) {
      t[j + 1] = t[j];
    }
    t[j + 1] = v;
  }
  if (used) {
    *used = n;
  }
  return t;
}
constexpr int count_dkgl_buckets() {
  int n = 0;
  make_dkgl_buckets(&n);
  return n;
}
inline constexpr auto kDkglBuckets = make_dkgl_buckets(nullptr);
static_assert(count_dkgl_buckets() == kNumDkgl, "kNumDkgl must match the table");
constexpr int count_kind(Kind kind) {
  int n = 0;
  for (const auto& b : kDkglBuckets) {
    n += b.kind == kind;
  }
  return n;
}

// GL Sprite3 / background_common: split screen viewports aren't centered on the screen.
// pc_camera = 4 columns x 4 rows, as make_new_cam_mat returns it.
template <typename Mat>
inline void apply_viewport_offset(Mat& pc_camera, float hvdf_x, float hvdf_y) {
  const float x_offset = (hvdf_x - 2048.f) / 256.f;
  const float y_offset = (hvdf_y - 2048.f) / -128.f;
  for (int row = 0; row < 3; row++) {
    pc_camera[row][0] += x_offset * pc_camera[row][3];
    pc_camera[row][1] += y_offset * pc_camera[row][3];
  }
}

#undef JX_VPB

}  // namespace dkjakx
