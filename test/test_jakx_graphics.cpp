// Jak X renderer port (AI-assisted). No GPU or game data needed.
//   ./build-host/goalc-test --gtest_filter='JakXGraphics.*'
#include <memory>
#include <string>
#include <type_traits>

#include "common/texture/texture_slots.h"
#include "common/util/FileUtil.h"

#include "game/graphics/jakx_texture_remap.h"
#include "game/graphics/opengl_renderer/BucketRenderer.h"
#include "game/graphics/opengl_renderer/Shader.h"
#include "game/graphics/opengl_renderer/TextureUploadHandler.h"
#include "game/graphics/opengl_renderer/buckets.h"
#include "game/graphics/opengl_renderer/sprite/Sprite3.h"
#include "game/graphics/opengl_renderer/viewport_math.h"
#include "game/graphics/texture/jakx_tpage_dir.h"
#include "game/graphics/video/VideoDecoder.h"

#include "gtest/gtest.h"

namespace {
std::string read_source(const std::string& path) {
  return file_util::read_text_file(file_util::get_jak_project_dir() / path);
}

int count_of(const std::string& text, const std::string& what) {
  int n = 0;
  for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) {
    n++;
  }
  return n;
}
}  // namespace

TEST(JakXGraphics, Jak1BucketsUnchanged) {
  using B = jak1::BucketId;
  EXPECT_EQ((int)B::BUCKET0, 0);
  EXPECT_EQ((int)B::TFRAG_NEAR_LEVEL0, 7);
  EXPECT_EQ((int)B::TFRAG_LEVEL1, 13);
  EXPECT_EQ((int)B::MERC_AFTER_ALPHA, 45);
  EXPECT_EQ((int)B::OCEAN_NEAR, 63);
  EXPECT_EQ((int)B::SUBTITLE, 69);
  EXPECT_EQ((int)B::MAX_BUCKETS, 70);
}

TEST(JakXGraphics, Jak2BucketsUnchanged) {
  using B = jak2::BucketId;
  EXPECT_EQ((int)B::BUCKET_0, 0);
  EXPECT_EQ((int)B::ETIE_L2_TFRAG, 32);
  EXPECT_EQ((int)B::TFRAG_T_L0_ALPHA, 128);
  EXPECT_EQ((int)B::MERC_LCOM_SHRUB, 192);
  EXPECT_EQ((int)B::TEX_L4_WATER, 288);
  EXPECT_EQ((int)B::PROGRESS, 320);
  EXPECT_EQ((int)B::MAX_BUCKETS, 327);
}

TEST(JakXGraphics, Jak3BucketsUnchanged) {
  using B = jak3::BucketId;
  EXPECT_EQ((int)B::BUCKET_2, 2);
  EXPECT_EQ((int)B::ETIE_L4_TFRAG, 61);
  EXPECT_EQ((int)B::EMERC_L0_ALPHA, 235);
  EXPECT_EQ((int)B::TEX_L0_PRIS, 351);
  EXPECT_EQ((int)B::TIE_L0_WATER, 467);
  EXPECT_EQ((int)B::DEBUG, 583);
  EXPECT_EQ((int)B::MAX_BUCKETS, 587);
}

TEST(JakXGraphics, JakXBuckets) {
  using B = jakx::BucketId;
  EXPECT_EQ((int)B::BUCKET2, 2);
  EXPECT_EQ((int)B::TEX_L0_ALPHA, 259);
  EXPECT_EQ((int)B::BUCKET784, 784);
  EXPECT_EQ((int)B::TEX_HUD_HUD_ALPHA, 786);
  EXPECT_EQ((int)B::BUCKET788, 788);
  EXPECT_EQ((int)B::MAX_BUCKETS, 796);
}

// SharedRenderState needs a GL context, so the pointer logic lives in its base.
static_assert(std::is_base_of_v<ViewportOcclusionVis, SharedRenderState>);

TEST(JakXGraphics, OcclusionVisPointsIntoItsOwnObject) {
  auto a = std::make_unique<ViewportOcclusionVis>();
  EXPECT_EQ(a->occlusion_vis, a->viewport_occlusion_vis[0]);

  for (int vp = 0; vp < ViewportOcclusionVis::MAX_VIEWPORTS; vp++) {
    a->viewport_occlusion_vis[vp][31].valid = true;
    a->viewport_occlusion_vis[vp][31].data[2047] = 10 + vp;
    a->occlusion_vis = a->viewport_occlusion_vis[vp];

    auto copied = std::make_unique<ViewportOcclusionVis>(*a);
    EXPECT_EQ(copied->occlusion_vis, copied->viewport_occlusion_vis[vp]);
    EXPECT_TRUE(copied->occlusion_vis[31].valid);
    EXPECT_EQ(copied->occlusion_vis[31].data[2047], 10 + vp);

    auto assigned = std::make_unique<ViewportOcclusionVis>();
    *assigned = *a;
    EXPECT_EQ(assigned->occlusion_vis, assigned->viewport_occlusion_vis[vp]);
  }
}

TEST(JakXGraphics, ViewportFullScreen) {
  const s16 rect[6] = {0, 0, 512, 416, 512, 416};
  const auto r = compute_viewport_gl_rects(rect, 1280, 720);
  for (const int* box : {r.scissor, r.viewport}) {
    EXPECT_EQ(box[0], 0);
    EXPECT_EQ(box[1], 0);
    EXPECT_EQ(box[2], 1280);
    EXPECT_EQ(box[3], 720);
  }
}

TEST(JakXGraphics, ViewportTwoPlayers) {
  // top and bottom halves. Each one is drawn as a full size screen and cut by the scissor.
  const s16 top[6] = {0, 0, 512, 208, 512, 416};
  const s16 bottom[6] = {0, 208, 512, 208, 512, 416};
  const auto t = compute_viewport_gl_rects(top, 1280, 832);
  const auto b = compute_viewport_gl_rects(bottom, 1280, 832);
  EXPECT_EQ(t.scissor[1], 416);
  EXPECT_EQ(t.scissor[3], 416);
  EXPECT_EQ(t.viewport[1], 0);
  EXPECT_EQ(t.viewport[3], 832);
  EXPECT_EQ(b.scissor[1], 0);
  EXPECT_EQ(b.scissor[3], 416);
  EXPECT_EQ(b.viewport[1], -416);
  EXPECT_EQ(b.viewport[3], 832);
  EXPECT_EQ(b.viewport[2], 1280);
}

TEST(JakXGraphics, TpageDirAndTextureRemap) {
  const auto& dir = get_jakx_tpage_dir();
  ASSERT_EQ(dir.size(), 3987u);
  EXPECT_EQ(dir[0], 0x0u);
  EXPECT_EQ(dir[1], 0xbu);
  EXPECT_EQ(dir[3], 0x6bu);

  EXPECT_EQ(lookup_jakx_texture_dest_offset(2, 1), 1);
  EXPECT_EQ(lookup_jakx_texture_dest_offset(4, 72), 1);
  EXPECT_EQ(lookup_jakx_texture_dest_offset(4, 73), 2);
  EXPECT_EQ(lookup_jakx_texture_dest_offset(2, 9999), 0);
  EXPECT_EQ(lookup_jakx_texture_dest_offset(9999, 1), 0);
}

// The definitions need GL to build, so count them in the sources. The numbers are the ones from
// before TextureAnimatorDefs.cpp was split into one file per game.
TEST(JakXGraphics, Jak2Jak3AnimatedTextureDefinitionsUnchanged) {
  EXPECT_EQ(jak2_animated_texture_slots().size(), 32u);
  EXPECT_EQ(jak3_animated_texture_slots().size(), 100u);

  struct Expected {
    const char* file;
    int defs, layers, arrays, names;
  };
  const Expected expected[] = {{"TextureAnimatorDefs.cpp", 3, 6, 3, 9},
                               {"TextureAnimatorDefsJak2.cpp", 16, 29, 12, 45},
                               {"TextureAnimatorDefsJak3.cpp", 89, 121, 46, 210}};
  for (const auto& e : expected) {
    SCOPED_TRACE(e.file);
    const auto text = read_source(std::string("game/graphics/opengl_renderer/") + e.file);
    EXPECT_EQ(count_of(text, "FixedAnimDef "), e.defs);
    EXPECT_EQ(count_of(text, "layers.emplace_back"), e.layers);
    EXPECT_EQ(count_of(text, "create_fixed_anim_array("), e.arrays);
    EXPECT_EQ(count_of(text, "tex_name ="), e.names);
  }
}

TEST(JakXGraphics, OtherGamesKeepTheirShaders) {
  EXPECT_EQ((int)ShaderId::POST_PROCESSING_FSR, 45);
  EXPECT_TRUE(shader_is_jakx_only(ShaderId::CAR_TEXTURE_LAYER));
  EXPECT_TRUE(shader_is_jakx_only(ShaderId::MOTION_BLUR));
  EXPECT_TRUE(shader_is_jakx_only(ShaderId::MOVIE_YUV));
  EXPECT_FALSE(shader_is_jakx_only(ShaderId::TEX_ANIM));
  EXPECT_FALSE(shader_is_jakx_only(ShaderId::POST_PROCESSING_FSR));

  for (auto id :
       {ShaderId::SPRITE_DISTORT, ShaderId::SPRITE_DISTORT_INSTANCED, ShaderId::TEX_ANIM}) {
    const std::string base = shader_name_for_version(id, GameVersion::Jak1);
    EXPECT_EQ(base, shader_name_for_version(id, GameVersion::Jak2));
    EXPECT_EQ(base, shader_name_for_version(id, GameVersion::Jak3));
    EXPECT_EQ(base + "_jakx", shader_name_for_version(id, GameVersion::JakX));

    const auto frag = read_source("game/graphics/opengl_renderer/shaders/" + base + ".frag");
    EXPECT_EQ(count_of(frag, "u_tex_y"), 0) << base;
    EXPECT_EQ(count_of(frag, "alpha_ref"), 0) << base;
  }
}

TEST(JakXGraphics, DistortBufferSizeOnlyGrowsForJakX) {
  EXPECT_EQ(sprite_max_distort_sprites(GameVersion::Jak1), 256 * 12);
  EXPECT_EQ(sprite_max_distort_sprites(GameVersion::Jak2), 256 * 12);
  EXPECT_EQ(sprite_max_distort_sprites(GameVersion::Jak3), 256 * 12);
  EXPECT_EQ(sprite_max_distort_sprites(GameVersion::JakX), 384 * 12);
}

TEST(JakXGraphics, VideoDecoderWithoutFFmpeg) {
  if (video_decoding_supported()) {
    GTEST_SKIP() << "built with FFmpeg";
  }
  EXPECT_EQ(open_video_decoder("no-such-file.pss"), nullptr);
}

// First Switch run: with no animator in the car texture bucket, the animation's end marker (code 13)
// was read as a car level name (also code 13) and the game stopped.
namespace {
struct FakeChain {
  std::vector<u8> mem;
  u32 add(DmaTag::Kind kind, u32 qwc, u32 pc_port_code) {
    const u32 at = mem.size();
    mem.resize(at + 16 + 16 * qwc);
    const u64 tag = qwc | ((u64)kind << 28);
    const u32 vif0 = pc_port_code ? (((u32)VifCode::Kind::PC_PORT << 24) | pc_port_code) : 0;
    memcpy(&mem[at], &tag, 8);
    memcpy(&mem[at + 8], &vif0, 4);
    return at;
  }
};
}  // namespace

TEST(JakXGraphics, SkippedTextureAnimLeavesTheCarLevelName) {
  FakeChain c;
  c.add(DmaTag::Kind::CNT, 0, 12);                       // start of the animations
  c.add(DmaTag::Kind::CNT, 2, 40);                       // some animation
  c.add(DmaTag::Kind::CNT, 6, 0);                        // its data
  c.add(DmaTag::Kind::CNT, 0, 13);                       // end marker
  const u32 level = c.add(DmaTag::Kind::CNT, 2, 13);     // car level name
  const u32 next_bucket = c.add(DmaTag::Kind::CNT, 0, 0);
  c.add(DmaTag::Kind::END, 0, 0);

  DmaFollower dma(c.mem.data(), 0);
  dma.read_and_advance();
  EXPECT_TRUE(skip_texture_anim_block(dma, next_bucket));
  EXPECT_EQ(dma.current_tag_offset(), level);
  EXPECT_EQ(dma.read_and_advance().size_bytes, 32u);
  EXPECT_EQ(dma.current_tag_offset(), next_bucket);
}

TEST(JakXGraphics, SkippedTextureAnimStaysInItsBucket) {
  FakeChain c;
  c.add(DmaTag::Kind::CNT, 0, 12);
  c.add(DmaTag::Kind::CNT, 2, 40);  // the end marker is missing
  const u32 next_bucket = c.add(DmaTag::Kind::CNT, 0, 13);
  c.add(DmaTag::Kind::END, 0, 0);

  DmaFollower dma(c.mem.data(), 0);
  dma.read_and_advance();
  EXPECT_FALSE(skip_texture_anim_block(dma, next_bucket));
  EXPECT_EQ(dma.current_tag_offset(), next_bucket);
}
