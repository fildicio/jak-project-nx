// Jak X split screen on the deko3d renderer (AI-assisted): the vis bucket walk, where each
// viewport goes on the framebuffer, and the per-viewport native captures.
//   ./build-host/goalc-test --gtest_filter='JakXDk*'
#include <cstring>
#include <vector>

#include "common/common_types.h"
#include "common/dma/dma.h"
#include "common/versions/versions.h"

#include "game/graphics/deko3d_renderer/SpriteDk.h"
#include "game/graphics/deko3d_renderer/TFragmentDk.h"
#include "game/graphics/deko3d_renderer/TieDk.h"
#include "game/graphics/deko3d_renderer/dk_jakx_split.h"
#include "game/graphics/opengl_renderer/background/background_common.h"
#include "game/graphics/opengl_renderer/sprite/sprite_common.h"

#include "gtest/gtest.h"

namespace {

constexpr u32 kBase = 0x100;

// A chain with an empty bucket table; fill() appends packets to one bucket.
struct Chain {
  std::vector<u8> mem = std::vector<u8>(1 << 21, 0);
  u32 at = 0x10000;

  Chain() {
    for (int i = 0; i <= (int)jakx::BucketId::MAX_BUCKETS; i++) {
      tag(kBase + 16 * i, DmaTag::Kind::CNT, 0, 0);
    }
  }
  void tag(u32 where, DmaTag::Kind kind, u32 qwc, u32 addr, u32 vif1 = 0) {
    const u64 v = (u64)qwc | ((u64)kind << 28) | ((u64)addr << 32);
    memcpy(mem.data() + where, &v, 8);
    memcpy(mem.data() + where + 12, &vif1, 4);
  }
  void begin(int bucket) { tag(kBase + 16 * bucket, DmaTag::Kind::NEXT, 0, at); }
  u8* packet(u32 bytes, u32 vif1 = 0) {
    tag(at, DmaTag::Kind::CNT, bytes / 16, 0, vif1);
    u8* data = mem.data() + at + 16;
    at += 16 + bytes;
    return data;
  }
  void end(int bucket) {
    tag(at, DmaTag::Kind::NEXT, 0, kBase + 16 * (bucket + 1));
    at += 16;
  }
};

constexpr u32 kPcPort = (u32)VifCode::Kind::PC_PORT << 24;

// The vis bucket as the game writes it: per viewport 18 vis packets, pc data, rect.
void write_vis(Chain& c, int viewports) {
  c.begin(dkjakx::kVisBucket);
  for (int vp = 0; vp < viewports; vp++) {
    for (int i = 0; i < dkjakx::kPrisLevels; i++) {
      u8* d = c.packet(i < dkjakx::kLevels ? dkjakx::kVisBytes : 0, kPcPort);
      if (i < dkjakx::kLevels) {
        d[0] = (u8)(16 * (vp + 1) + i);
      }
      c.packet(0);
    }
    c.packet(sizeof(TfragPcPortData));
    const s16 rect[8] = {0, (s16)(vp * 224), 512, 224, 512, 448, 0, 0};
    memcpy(c.packet(sizeof(rect)), rect, sizeof(rect));
    c.packet(0);
  }
  c.end(dkjakx::kVisBucket);
}

dkjakx::FrameViews views_of(Chain& c) {
  return dkjakx::parse_vis_bucket(c.mem.data(), kBase);
}

}  // namespace

TEST(JakXDkSplit, VisBucketOfOnePlayerIsNotSplit) {
  Chain c;
  write_vis(c, 1);
  const auto v = views_of(c);
  EXPECT_EQ(v.num, 1);
  EXPECT_FALSE(v.split());
  ASSERT_NE(v.occ[0][5], nullptr);
  EXPECT_EQ(v.occ[0][5][0], 16 + 5);
  EXPECT_EQ(v.occ[1][0], nullptr);
}

TEST(JakXDkSplit, VisBucketOfTwoPlayers) {
  Chain c;
  write_vis(c, 2);
  const auto v = views_of(c);
  ASSERT_TRUE(v.split());
  EXPECT_EQ(v.rect[1][1], 224);
  EXPECT_EQ(v.rect[0][1], 0);
  for (int i = 0; i < dkjakx::kLevels; i++) {
    ASSERT_NE(v.occ[0][i], nullptr);
    ASSERT_NE(v.occ[1][i], nullptr);
    EXPECT_EQ(v.occ[0][i][0], 16 + i);
    EXPECT_EQ(v.occ[1][i][0], 32 + i);
  }
}

TEST(JakXDkSplit, EmptyVisBucket) {
  Chain c;
  EXPECT_EQ(views_of(c).num, 0);
  EXPECT_EQ(dkjakx::parse_vis_bucket(nullptr, 0).num, 0);
}

// Each native pass culls with its own player's strings.
TEST(JakXDkSplit, TfragOcclusionFollowsTheViewport) {
  Chain c;
  write_vis(c, 2);
  dktf::set_game(GameVersion::JakX);
  dktf::capture_chain(c.mem.data(), kBase);
  for (int pass = 0; pass < 24; pass++) {
    const u8* s = dktf::occlusion_string(pass);
    ASSERT_NE(s, nullptr) << pass;
    EXPECT_EQ(s[0], 16 * (pass / 12 + 1) + pass % 6) << pass;
  }
  EXPECT_EQ(dktf::occlusion_string_level(2, 1)[0], 32 + 2);
  EXPECT_EQ(dktf::occlusion_string_level(2)[0], 16 + 2);
  // next frame back to one player: viewport 1's strings are gone
  Chain one;
  write_vis(one, 1);
  dktf::capture_chain(one.mem.data(), kBase);
  EXPECT_EQ(dktf::occlusion_string_level(2, 1), nullptr);
  dktf::set_game(GameVersion::Jak1);
}

TEST(JakXDkSplit, RectsAt720p) {
  dkjakx::FrameViews v;
  v.num = 2;
  const s16 top[8] = {0, 0, 512, 224, 512, 448, 0, 0};
  const s16 bottom[8] = {0, 224, 512, 224, 512, 448, 0, 0};
  memcpy(v.rect[0], top, sizeof(top));
  memcpy(v.rect[1], bottom, sizeof(bottom));
  const auto a = dkjakx::view_rects(v, 0, 1280, 720);
  const auto b = dkjakx::view_rects(v, 1, 1280, 720);
  // origin bottom left: player 1 is the upper half
  EXPECT_EQ(a.scissor.x, 0);
  EXPECT_EQ(a.scissor.y, 360);
  EXPECT_EQ(a.scissor.w, 1280);
  EXPECT_EQ(a.scissor.h, 360);
  EXPECT_EQ(b.scissor.y, 0);
  EXPECT_EQ(b.scissor.h, 360);
  // the viewport is full size (512x416), hanging from the top of its half
  EXPECT_EQ(a.viewport.h, 669);  // 360 * 416 / 224
  EXPECT_EQ(a.viewport.y + a.viewport.h, 720);
  EXPECT_EQ(b.viewport.y + b.viewport.h, 360);
  EXPECT_LT(b.viewport.y, 0);  // below the framebuffer: the scissor cuts it
  // same numbers as the GL renderer
  const auto gl = compute_viewport_gl_rects(bottom, 1280, 720);
  EXPECT_EQ(b.viewport.y, gl.viewport[1]);
  EXPECT_EQ(b.viewport.w, gl.viewport[2]);
}

TEST(JakXDkSplit, RectsAt1080pSideBySide) {
  dkjakx::FrameViews v;
  v.num = 2;
  const s16 left[8] = {0, 0, 256, 448, 512, 448, 0, 0};
  const s16 right[8] = {256, 0, 256, 448, 512, 448, 0, 0};
  memcpy(v.rect[0], left, sizeof(left));
  memcpy(v.rect[1], right, sizeof(right));
  const auto a = dkjakx::view_rects(v, 0, 1920, 1080);
  const auto b = dkjakx::view_rects(v, 1, 1920, 1080);
  EXPECT_EQ(a.scissor.w, 960);
  EXPECT_EQ(b.scissor.x, 960);
  EXPECT_EQ(b.scissor.w, 960);
  EXPECT_EQ(a.scissor.h, 1080);
  EXPECT_EQ(b.scissor.x + b.scissor.w, 1920);  // never past the target
  EXPECT_EQ(a.viewport.w, 1920);
}

TEST(JakXDkSplit, OnePlayerIsTheWholeScreen) {
  dkjakx::FrameViews v;
  for (int num = 0; num < 2; num++) {
    v.num = num;
    const auto r = dkjakx::view_rects(v, 0, 1280, 720);
    EXPECT_EQ(r.viewport.w, 1280);
    EXPECT_EQ(r.viewport.h, 720);
    EXPECT_EQ(r.viewport.y, 0);
    EXPECT_EQ(r.scissor.w, 1280);
  }
}

// Player 2's particles have their own bucket and camera; with one player it is empty.
TEST(JakXDkSplit, SpritesOfBothPlayers) {
  auto sprite_bucket = [](Chain& c, int bucket, float camera0) {
    c.begin(bucket);
    c.packet(7 * 16);  // distorter setup
    c.packet(16);      // aspect
    c.packet(16);      // sine tables
    c.packet(32);      // frame setup direct (jak x)
    c.packet(sizeof(SpriteFrameData));
    c.packet(0);  // mscalf
    c.packet(0);  // base/offset
    Sprite3DMatrixData m = {};
    memcpy(&m.camera, &camera0, 4);
    memcpy(c.packet(sizeof(m)), &m, sizeof(m));
    c.packet(0);  // fake shadow
    c.packet(sizeof(SpriteHudMatrixData));
    c.end(bucket);
  };
  auto walk = [](Chain& c) {
    dksprite::capture_chain(c.mem.data(), kBase, nullptr, nullptr, nullptr, nullptr, 0,
                            dkjakx::kSpriteBuckets[0], true, false, nullptr, nullptr, nullptr,
                            dkjakx::kSpriteBuckets[1]);
  };
  dksprite::set_game(GameVersion::JakX);
  Chain two;
  sprite_bucket(two, dkjakx::kSpriteBuckets[0], 1.f);
  sprite_bucket(two, dkjakx::kSpriteBuckets[1], 2.f);
  walk(two);
  EXPECT_TRUE(dksprite::capture_stats().ran);
  EXPECT_FALSE(dksprite::capture_stats().bad);
  float cam[2];
  memcpy(&cam[0], dksprite::captured_params(0).camera, 4);
  memcpy(&cam[1], dksprite::captured_params(1).camera, 4);
  EXPECT_EQ(cam[0], 1.f);
  EXPECT_EQ(cam[1], 2.f);
  // one player: player 2's bucket is empty, player 1's camera is not overwritten
  Chain one;
  sprite_bucket(one, dkjakx::kSpriteBuckets[0], 3.f);
  walk(one);
  EXPECT_FALSE(dksprite::capture_stats().bad);
  memcpy(&cam[0], dksprite::captured_params(0).camera, 4);
  EXPECT_EQ(cam[0], 3.f);
  dksprite::set_game(GameVersion::Jak1);
}
