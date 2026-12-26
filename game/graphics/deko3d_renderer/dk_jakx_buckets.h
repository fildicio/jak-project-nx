#pragma once
// Jak X bucket tables for the deko3d renderer, viewport 0 and the common buckets (AI-assisted).
// The reference is OpenGLRenderer::init_bucket_renderers_jakx(); test/test_dk_jakx_buckets.cpp
// checks every table here against it. Viewport 1 (split screen) is not drawn yet.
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

// ---- native passes ---------------------------------------------------------------------
struct TfragPass {
  int bucket;
  bool alpha;  // false: NORMAL trees, true: TRANS trees
};
constexpr std::array<TfragPass, 2 * kLevels> make_tfrag_passes() {
  std::array<TfragPass, 2 * kLevels> t{};
  for (int i = 0; i < kLevels; i++) {
    t[i] = {lvl(B::TFRAG_L0_TFRAG_VP0, B::TFRAG_L1_TFRAG_VP0, i), false};
    t[kLevels + i] = {lvl(B::TFRAG_L0_ALPHA_VP0, B::TFRAG_L1_ALPHA_VP0, i), true};
  }
  return t;
}
inline constexpr auto kTfragPasses = make_tfrag_passes();

constexpr std::array<int, kLevels> per_level(B l0, B l1) {
  std::array<int, kLevels> t{};
  for (int i = 0; i < kLevels; i++) {
    t[i] = lvl(l0, l1, i);
  }
  return t;
}
// TieDk captures from TIE_L{n}_TFRAG and records NORMAL there, the envmap range at ETIE.
inline constexpr auto kTieBuckets = per_level(B::TIE_L0_TFRAG_VP0, B::TIE_L1_TFRAG_VP0);
inline constexpr auto kEtieBuckets = per_level(B::ETIE_L0_TFRAG_VP0, B::ETIE_L1_TFRAG_VP0);
inline constexpr auto kShrubBuckets = per_level(B::SHRUB_L0_SHRUB_VP0, B::SHRUB_L1_SHRUB_VP0);
inline constexpr int kSpriteBucket = (int)B::PARTICLES_VP0;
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
// (tfrag: index into kTfragPasses; shrub: level; tie: 2 * level + 0 normal / 1 envmap).
struct NativeSplit {
  int bucket;
  uint8_t module;
  uint8_t range;
};
inline constexpr int kNumNativeSplits = 5 * kLevels;
constexpr std::array<NativeSplit, kNumNativeSplits> make_native_splits() {
  std::array<NativeSplit, kNumNativeSplits> t{};
  int n = 0;
  for (int i = 0; i < kLevels; i++) {
    t[n++] = {kTfragPasses[i].bucket, 0, (uint8_t)i};
    t[n++] = {kTfragPasses[kLevels + i].bucket, 0, (uint8_t)(kLevels + i)};
    t[n++] = {kTieBuckets[i], 2, (uint8_t)(2 * i)};
    t[n++] = {kEtieBuckets[i], 2, (uint8_t)(2 * i + 1)};
    t[n++] = {kShrubBuckets[i], 1, (uint8_t)i};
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
  TexCar,        // pris levels 6..17: eyes; car textures are not composited yet
  TexDirect,     // texture bucket with direct data (add_direct)
  MotionBlur,    // GL applies the motion blur after this bucket
  Direct,
};

struct DkglBucket {
  int id = 0;
  Kind kind = Kind::Vis;
  int level = 0;
};

inline constexpr int kNumDkgl = 5                // vis, blit, sky, ocean x2
                                + kLevels * 21   // per background level
                                + kPrisLevels * 3  // merc/gmerc/gmerc2 pris
                                + 4 * 3          // lcom merc rows
                                + kNumTexBuckets
                                + 3 + 3 + 1      // shadows, generic sprites, warp
                                + 9;             // motion blur and the HUD / debug tail
constexpr std::array<DkglBucket, kNumDkgl> make_dkgl_buckets(int* used) {
  std::array<DkglBucket, kNumDkgl> t{};
  int n = 0;
  auto put = [&t, &n](int id, Kind kind, int level) { t[n++] = DkglBucket{id, kind, level}; };
  auto one = [&put](B b, Kind kind) { put((int)b, kind, 0); };

  one(B::BUCKET2, Kind::Vis);
  one(B::BLIT, Kind::Blit);
  one(B::SKY, Kind::Sky);
  one(B::OCEAN_MID_FAR, Kind::OceanMidFar);
  one(B::OCEAN_NEAR_VP0, Kind::OceanNear);

#define JX_MGG(group, i)                                                                  \
  put(lvl(B::MERC_L0_##group##_VP0, B::MERC_L1_##group##_VP0, i), Kind::Merc, i);         \
  put(lvl(B::GMERC_L0_##group##_VP0, B::GMERC_L1_##group##_VP0, i), Kind::Generic, i);    \
  put(lvl(B::GMERC2_L0_##group##_VP0, B::GMERC2_L1_##group##_VP0, i), Kind::GenericPrim, i)
  for (int i = 0; i < kLevels; i++) {
    put(lvl(B::TIE_L0_TFRAG_VP0, B::TIE_L1_TFRAG_VP0, i), Kind::TieMaster, i);
    JX_MGG(TFRAG, i);
    JX_MGG(SHRUB, i);
    put(lvl(B::TIE_L0_ALPHA_VP0, B::TIE_L1_ALPHA_VP0, i), Kind::TieTrans, i);
    put(lvl(B::ETIE_L0_ALPHA_VP0, B::ETIE_L1_ALPHA_VP0, i), Kind::TieTransEnvmap, i);
    JX_MGG(ALPHA, i);
    JX_MGG(PRIS2, i);
    JX_MGG(WATER, i);
    put(lvl(B::TFRAG_L0_WATER_VP0, B::TFRAG_L1_WATER_VP0, i), Kind::TfragWater, i);
    put(lvl(B::TIE_L0_WATER_VP0, B::TIE_L1_WATER_VP0, i), Kind::TieWater, i);
    put(lvl(B::ETIE_L0_WATER_VP0, B::ETIE_L1_WATER_VP0, i), Kind::TieWaterEnvmap, i);
  }
#undef JX_MGG
  for (int i = 0; i < kPrisLevels; i++) {
    put(pris(B::MERC_L0_PRIS_VP0, B::MERC_L1_PRIS_VP0, B::MERC_L6_PRIS_VP0, B::MERC_L7_PRIS_VP0,
             i),
        Kind::Merc, i);
    put(pris(B::GMERC_L0_PRIS_VP0, B::GMERC_L1_PRIS_VP0, B::GMERC_L6_PRIS_VP0,
             B::GMERC_L7_PRIS_VP0, i),
        Kind::Generic, i);
    put(pris(B::GMERC2_L0_PRIS_VP0, B::GMERC2_L1_PRIS_VP0, B::GMERC2_L6_PRIS_VP0,
             B::GMERC2_L7_PRIS_VP0, i),
        Kind::GenericPrim, i);
  }
#define JX_LCOM(group)                                 \
  one(B::MERC_LCOM_##group##_VP0, Kind::Merc);         \
  one(B::GMERC_LCOM_##group##_VP0, Kind::Generic);     \
  one(B::GMERC2_LCOM_##group##_VP0, Kind::GenericPrim)
  JX_LCOM(TFRAG);
  JX_LCOM(SHRUB);
  JX_LCOM(PRIS);
  JX_LCOM(WATER);
#undef JX_LCOM
  one(B::SHADOW_VP0, Kind::Shadow);
  one(B::SHADOW2_VP0, Kind::Shadow);
  one(B::SHADOW3_VP0, Kind::Shadow);
  one(B::GENERIC_SPRITE_1_VP0, Kind::GenericPrim);
  one(B::GENERIC_SPRITE_2_VP0, Kind::GenericPrim);
  one(B::GENERIC_SPRITE_3_VP0, Kind::GenericPrim);
  one(B::GENERIC_WARP_VP0, Kind::Warp);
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

}  // namespace dkjakx
