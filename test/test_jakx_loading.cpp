// Jak X (AI-assisted): car paint textures and loading the whole track ahead.
#include <chrono>
#include <cstring>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "common/util/FileUtil.h"

#include "game/graphics/deko3d_renderer/dk_limits.h"
#include "game/graphics/opengl_renderer/loader/tex_share.h"
#include "game/graphics/opengl_renderer/loader/track_parts.h"
#include "game/kernel/common/kmemcard.h"
#include "game/kernel/jakx/kmemcard.h"
#include "game/runtime.h"
#include "game/system/hid/fire_press_count.h"
#include "game/graphics/opengl_renderer/car_paint_cache.h"
#include "game/graphics/opengl_renderer/invisible_draw.h"

#include "gtest/gtest.h"

TEST(JakXLoading, EveryCarPanelKeepsItsOwnPaint) {
  // same grey square on disk: the roof's paint must not show up on the door
  EXPECT_FALSE(tex_share::can_share(true, "falcon-l-door-a-dest", 7, "falcon-roof-a-dest", 61));
  EXPECT_NE(tex_share::hash_key(true, "falcon-l-door-a-dest", 7),
            tex_share::hash_key(true, "falcon-roof-a-dest", 61));
  // copies of one texture still share, and so does everything that is never painted
  EXPECT_TRUE(tex_share::can_share(true, "environment-cars-01-dest", 5,
                                   "environment-cars-01-dest", 5));
  EXPECT_TRUE(tex_share::can_share(true, "falcon-door-b-damage", 1, "falcon-roof-b-damage", 2));
  EXPECT_NE(tex_share::hash_key(true, "a-dest", 0), 0u);  // combo id 0 is a real id
}

TEST(JakXLoading, OtherGamesShareAsBefore) {
  EXPECT_TRUE(tex_share::can_share(false, "a-dest", 1, "b-dest", 2));
  EXPECT_EQ(tex_share::hash_key(false, "a-dest", 1), 0u);
  EXPECT_FALSE(tex_share::is_painted("dest"));
  EXPECT_FALSE(tex_share::is_painted(""));
}

TEST(JakXLoading, FindsTheTrackOfAPart) {
  int part = -1;
  ASSERT_NE(track_parts::find("icec", &part), nullptr);
  EXPECT_EQ(part, 2);
  // sky, water and network versions, single-piece tracks, cars: not parts of a cut-up track
  for (const char* other : {"ices", "icew", "icex", "icee", "ice", "cliffs", "snow", "falcl", "",
                            "krasd", "sewera2", "icebergx"}) {
    EXPECT_EQ(track_parts::find(other), nullptr) << other;
  }
}

TEST(JakXLoading, NextPartOnTheRoadIsLoadedFirst) {
  const std::vector<std::string> held = {"menu2", "junglea", "jungleb", "jungles", "falcl"};
  const auto ahead = track_parts::parts_ahead(held);
  ASSERT_EQ(ahead.size(), 5u);
  EXPECT_EQ(ahead[0], "junglec");
  EXPECT_EQ(ahead[1], "jungleg");  // the same distance the other way round
  EXPECT_EQ(std::set<std::string>(ahead.begin(), ahead.end()).size(), 5u);
}

TEST(JakXLoading, WholeTrackHeldMeansNothingToDo) {
  EXPECT_TRUE(track_parts::parts_ahead({"krasa", "krasb", "krasc"}).empty());
  EXPECT_TRUE(track_parts::parts_ahead({"menu2", "cliffs", "falcl"}).empty());
  EXPECT_TRUE(track_parts::parts_ahead({}).empty());
}

TEST(JakXLoading, ALeftTrackGivesItsMemoryBack) {
  // the 2026-12-26 run: Kras City stayed in both slots for the rest of the session
  EXPECT_FALSE(track_parts::on_held_track({"icea", "iceb"}, "krasa"));
  EXPECT_TRUE(track_parts::on_held_track({"icea", "iceb"}, "iced"));
  EXPECT_FALSE(track_parts::on_held_track({"icea"}, "falcl"));
}

TEST(JakXLoading, WhatTheGameNeedsComesBeforeWhatIsAhead) {
  std::set<std::string> have = {"menu2", "icea"};
  auto next = [&](bool ahead) {
    return track_parts::next_request({"menu2", "icea", "iceb", "falcl"}, ahead,
                                     [&](const std::string& n) { return have.count(n) > 0; });
  };
  EXPECT_EQ(next(true), "iceb");
  have.insert("iceb");
  EXPECT_EQ(next(true), "falcl");
  have.insert("falcl");
  EXPECT_EQ(next(false), "");
  EXPECT_EQ(next(true), "icec");
  have.insert("icec");
  EXPECT_EQ(next(true), "iced");
  have.insert("iced");
  EXPECT_EQ(next(true), "");
}

TEST(JakXLoading, OtherGamesKeepTheirLimits) {
  EXPECT_EQ(dklimits::kTexSlots, 4096u);
  EXPECT_EQ(dklimits::kLevelBufferBytes, 512u * 1024 * 1024);
  EXPECT_EQ(dklimits::kImageBytes, 256u * 1024 * 1024);
}

// The main loop asks for the memory card status on every frame. It used to list the save folder and
// open every save each time, on the game thread.
namespace {
class JakXCardStatus : public ::testing::Test {
 protected:
  static constexpr u32 kData = 0x100000, kSummary = 0x200000, kInfo = 0x700000;
  void SetUp() override {
    m_old_mem = g_ee_main_mem;
    m_mem.assign(16 << 20, 0);
    g_ee_main_mem = m_mem.data();
    m_dir = fs::temp_directory_path() / "jakx-card-status-test";
    fs::remove_all(m_dir);
    fs::create_directories(m_dir);
    file_util::override_user_config_dir(m_dir, true);
    jakx::kmemcard_init_globals();
  }
  void TearDown() override {
    jakx::kmemcard_init_globals();
    g_ee_main_mem = m_old_mem;
    fs::remove_all(m_dir);
  }
  const jakx::McSlotInfo& status() {
    jakx::MC_get_status(0, Ptr<jakx::McSlotInfo>(kInfo));
    return *Ptr<jakx::McSlotInfo>(kInfo).c();
  }
  void save(int slot, u8 v) {
    memset(m_mem.data() + kSummary, v, jakx::MC_SUMMARY_SIZE);
    ASSERT_EQ(jakx::MC_save(0, slot, Ptr<u8>(kData), Ptr<u8>(kSummary)), 1u);
    for (int frame = 0; frame < 5000 && jakx::MC_check_result() == (u32)McStatusCode::BUSY; frame++) {
      jakx::MC_run();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_EQ(jakx::MC_check_result(), (u32)McStatusCode::OK);
  }
  std::vector<u8> m_mem;
  u8* m_old_mem = nullptr;
  fs::path m_dir;
};
}  // namespace

TEST_F(JakXCardStatus, AskingEveryFrameReadsTheCardOnce) {
  for (int frame = 0; frame < 600; frame++) {
    EXPECT_EQ(status().files[0].present, 0u);
    jakx::MC_run();  // nothing to do
  }
  EXPECT_EQ(jakx::kmemcard_status_scans(), 1u);
}

TEST_F(JakXCardStatus, ANewSaveShowsUpAtOnce) {
  EXPECT_EQ(status().files[1].present, 0u);
  save(1, 0x11);
  EXPECT_EQ(status().files[1].present, 1u);
  EXPECT_EQ(status().files[1].summary[0], 0x11);
  EXPECT_EQ(status().last_file, 1);
  save(1, 0x22);  // the same slot again
  save(3, 0x33);
  EXPECT_EQ(status().files[1].summary[0], 0x22);
  EXPECT_EQ(status().files[3].summary[0], 0x33);
  EXPECT_EQ(status().files[0].present, 0u);
  EXPECT_LE(jakx::kmemcard_status_scans(), 4u);
}

// motion_blur.frag: 8 filtered samples instead of 16 must keep the game's 4-pass weights.
TEST(JakXLoading, MotionBlurKeepsTheGamesWeights) {
  const auto text = file_util::read_text_file(
      file_util::get_jak_project_dir() / "game/graphics/opengl_renderer/shaders/motion_blur.frag");
  const double pass[4] = {0.125, 0.25, 0.375, 0.5};
  auto weight = [&](int step) {
    double w = 1;
    for (int p = 0; p < 4; p++) {
      w *= (step >> p) & 1 ? pass[p] : 1 - pass[p];
    }
    return w;
  };
  size_t at = 0;
  int found = 0;
  double sum = 0;
  while ((at = text.find("step_pair(", at)) != std::string::npos) {
    double step, w;
    if (sscanf(text.c_str() + at, "step_pair(%lf, %lf)", &step, &w) == 2) {
      EXPECT_NEAR(w, weight((int)step) + weight((int)step + 1), 1e-9) << step;
      EXPECT_NEAR(weight((int)step + 1) / w, 0.125, 1e-9);  // where the one sample is taken
      sum += w;
      found++;
    }
    at++;
  }
  EXPECT_EQ(found, 8);
  EXPECT_NEAR(sum, 1.0, 1e-9);
}

TEST(JakXCarPaint, PaintsOnlyWhatChanged) {
  CarPaintCache cache;
  int painted = 0;
  for (u64 frame = 1; frame <= 300; frame++) {  // 6 cars, nothing changes
    for (u32 car = 10; car < 16; car++) {
      painted += cache.needs_paint(car, {1, 2, car}, frame);
    }
  }
  EXPECT_GE(painted, 6 * 10);  // the first time and the refreshes
  EXPECT_LE(painted, 6 * 12);
  // a new color shows at once, whatever the frame
  for (u64 frame = 301; frame < 340; frame++) {
    EXPECT_TRUE(cache.needs_paint(10, {1, 2, frame}, frame));
  }
  // another car in the same texture (reloaded level) too
  cache.needs_paint(11, {1, 2, 11}, 341);
  EXPECT_TRUE(cache.needs_paint(11, {2, 2, 11}, 342));
  // a car that was away for a while is painted again
  EXPECT_TRUE(cache.needs_paint(11, {2, 2, 11}, 900));
}

TEST(JakXLoading, FastLoadsOnlyInTheMenus) {
  EXPECT_TRUE(track_parts::in_menus({"jaklev", "menu2", "spargusa"}));
  EXPECT_FALSE(track_parts::in_menus({"jaklev", "spargusa", "menumap"}));
  EXPECT_FALSE(track_parts::in_menus({}));
}

TEST(JakXLoading, DoesNotLookForTrackPartsOnEveryFrame) {
  track_parts::LookAgainLater check;
  int looks = 0;
  for (int frame = 0; frame < 600; frame++) {  // 10 s with nothing to read
    const double now = 1000 + frame * 16.67;
    if (check.may_look(now)) {
      looks++;
      check.nothing_found(now);
    }
  }
  EXPECT_GE(looks, 15);
  EXPECT_LE(looks, 21);
  EXPECT_TRUE(track_parts::LookAgainLater().may_look(0));  // the first look is at once
}

TEST(JakXGraphics, OnlyAFullyTransparentLayerIsSkipped) {
  struct V {
    unsigned char rgba[4];
  };
  V clear[3] = {{{0, 0, 0, 0}}, {{9, 9, 9, 0}}, {{0, 0, 0, 0}}};
  EXPECT_TRUE(invisible_draw::all_alpha_zero(clear, 3));
  clear[2].rgba[3] = 1;  // the first frame of a fade must be drawn
  EXPECT_FALSE(invisible_draw::all_alpha_zero(clear, 3));
  EXPECT_FALSE(invisible_draw::all_alpha_zero(clear, 0));
  using M = GsAlpha::BlendMode;
  EXPECT_TRUE(invisible_draw::blend_keeps_dest_at_zero_alpha(M::SOURCE, M::DEST, M::SOURCE, M::DEST));
  // fixed alpha: the vertex alpha says nothing
  EXPECT_FALSE(invisible_draw::blend_keeps_dest_at_zero_alpha(M::SOURCE, M::DEST, M::ZERO_OR_FIXED,
                                                              M::DEST));
  EXPECT_FALSE(invisible_draw::blend_keeps_dest_at_zero_alpha(M::SOURCE, M::ZERO_OR_FIXED,
                                                              M::SOURCE, M::ZERO_OR_FIXED));
}

TEST(JakXInput, GunPressCounterShowsAPressTheGameMissed) {
  fire_press::Counter c;
  c.sent();
  for (bool down : {false, true, true, true, false}) {  // held for 3 frames: one press
    c.game_read(down);
  }
  EXPECT_EQ(c.total_sent(), 1u);
  EXPECT_EQ(c.total_seen(), 1u);
  c.sent();  // came and went between two reads
  c.game_read(false);
  EXPECT_EQ(c.total_sent(), 2u);
  EXPECT_EQ(c.total_seen(), 1u);
}
