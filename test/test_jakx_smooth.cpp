// FIX 220-222 (AI-assisted): smaller smoke layers in explosions, loading on several threads, saves
// and settings written by the 4th core.
#include <atomic>
#include <chrono>
#include <cstring>
#include <future>
#include <stdexcept>
#include <thread>
#include <vector>

#include "common/util/FileUtil.h"

#include "game/graphics/deko3d_renderer/dk_particle_steps.h"
#include "game/graphics/opengl_renderer/loader/parallel_jobs.h"
#include "game/graphics/opengl_renderer/loader/track_parts.h"
#include "game/kernel/common/kmemcard.h"
#include "game/kernel/jakx/kmemcard.h"
#include "game/runtime.h"
#include "game/sce/sif_ee.h"
#include "game/system/file_saver.h"

#include "gtest/gtest.h"

TEST(JakXSmooth, NormalEffectsKeepTheirSize) {
  dkparticles::StepPicker p;
  for (float cover : {0.f, 0.5f, 6.f, 9.9f}) {
    EXPECT_EQ(p.pick(cover), 0) << cover;
  }
  EXPECT_EQ(dkparticles::step_height(360, 0), 360);
  EXPECT_EQ(dkparticles::step_height(360, 1), 270);
  EXPECT_EQ(dkparticles::step_height(360, 2), 180);
  EXPECT_EQ(dkparticles::step_height(360, 3), 144);
}

TEST(JakXSmooth, ExplosionShrinksAtOnceAndGrowsBackSlowly) {
  dkparticles::StepPicker p;
  EXPECT_EQ(p.pick(1.f), 0);
  EXPECT_EQ(p.pick(85.f), 3);  // the first heavy frame already
  int frames = 0;
  int last = 3;
  while (last > 0 && frames < 1000) {
    const int s = p.pick(0.5f);
    EXPECT_GE(s, last - 1);  // one step at a time
    last = s;
    frames++;
  }
  EXPECT_EQ(frames, 3 * dkparticles::kHoldFrames);
}

TEST(JakXSmooth, NoFlickerAroundALimit) {
  dkparticles::StepPicker p;
  p.pick(11.f);
  for (int i = 0; i < 300; i++) {
    EXPECT_EQ(p.pick(i % 2 ? 9.f : 11.f), 1);
  }
}

TEST(JakXSmooth, HeavySmokeStaysAffordable) {
  // measured on the Switch: about 0.55 ms per screen of smoke at 360 lines
  for (float cover = 0; cover <= 90; cover += 0.5f) {
    dkparticles::StepPicker p;
    const float s = dkparticles::kScale[p.pick(cover)];
    EXPECT_LT(cover * s * s * 0.55f, 8.f) << cover;
  }
}

TEST(JakXSmooth, EveryUnpackJobRunsOnce) {
  for (int count : {0, 2, 8}) {
    std::atomic<int> started{0};
    {
      parallel_jobs::Helpers helpers;
      helpers.start(count, [&] { started++; });
      EXPECT_EQ(helpers.count(), count);
      for (int level = 0; level < 300; level++) {  // the same threads for every level
        std::vector<std::atomic<int>> ran(level % 20);
        std::vector<parallel_jobs::Job> jobs;
        for (auto& r : ran) {
          jobs.push_back({jobs.size(), [&r] { r++; }});
        }
        helpers.run_all(std::move(jobs));
        for (auto& r : ran) {
          ASSERT_EQ(r, 1);
        }
      }
    }
    EXPECT_EQ(started, count);
  }
}

TEST(JakXSmooth, UnpackErrorsReachTheLoader) {
  parallel_jobs::Helpers helpers;
  helpers.start(2);
  std::atomic<int> ran{0};
  std::vector<parallel_jobs::Job> jobs;
  jobs.push_back({9, [] { throw std::runtime_error("bad level"); }});
  for (int i = 0; i < 9; i++) {
    jobs.push_back({1, [&] { ran++; }});
  }
  EXPECT_THROW(helpers.run_all(jobs), std::runtime_error);
  EXPECT_EQ(ran, 9);
  jobs.erase(jobs.begin());
  helpers.run_all(jobs);  // and the next level loads normally
  EXPECT_EQ(ran, 18);
}

// FIX 223: old tracks must go while there is still room for the next part of this one
TEST(JakXSmooth, OldTracksGoBeforeMemoryRunsOut) {
  constexpr uint64_t mb = 1 << 20;
  for (uint64_t free_mb : {0, 23, 46, 159, 160, 220}) {  // 23-46: the log of 2026-12-30
    EXPECT_TRUE(track_parts::make_room(free_mb * mb)) << free_mb;
  }
  EXPECT_FALSE(track_parts::make_room(300 * mb));  // plenty: keep them, the next race may be there
  // one more part (60 MB) fits between "throw out" and "no room to read ahead"
  EXPECT_GE(track_parts::kKeepFree, track_parts::kRoomForPart + 60 * mb);
}

TEST(JakXSmooth, RaceLoadIsAWaitToo) {
  track_parts::load_screen() = false;
  EXPECT_TRUE(track_parts::player_waits({"menu2"}));
  EXPECT_FALSE(track_parts::player_waits({"kcross", "kcrosss"}));
  track_parts::load_screen() = true;
  EXPECT_TRUE(track_parts::player_waits({"kcross", "kcrosss"}));
  track_parts::load_screen() = false;
}

TEST(FileSaver, KeepsTheOrderAndFinishesBeforeStopping) {
  FileSaver s;
  std::vector<int> out;
  s.start();
  for (int i = 0; i < 100; i++) {
    s.post([&out, i] { out.push_back(i); });
  }
  s.post([] { throw std::runtime_error("card full"); });  // must not end the thread
  s.post([&out] { out.push_back(100); });
  s.stop();
  ASSERT_EQ(out.size(), 101u);
  for (int i = 0; i <= 100; i++) {
    EXPECT_EQ(out[i], i);
  }
  s.post([&out] { out.push_back(101); });  // no thread any more: still written
  EXPECT_EQ(out.size(), 102u);
}

namespace {
class JakXSaver : public ::testing::Test {
 protected:
  static constexpr u32 kData = 0x100000, kSummary = 0x200000, kOut = 0x300000;
  void SetUp() override {
    m_old_mem = g_ee_main_mem;
    m_old_version = g_game_version;
    g_game_version = GameVersion::JakX;
    m_mem.assign(16 << 20, 0);
    g_ee_main_mem = m_mem.data();
    m_dir = fs::temp_directory_path() / "jakx-saver-test";
    fs::remove_all(m_dir);
    fs::create_directories(m_dir);
    file_util::override_user_config_dir(m_dir, true);
    jakx::kmemcard_init_globals();
    file_saver().start();
  }
  void TearDown() override {
    file_saver().stop();
    jakx::kmemcard_init_globals();
    g_ee_main_mem = m_old_mem;
    g_game_version = m_old_version;
    fs::remove_all(m_dir);
  }
  u32 finish() {
    for (int i = 0; i < 5000 && jakx::MC_check_result() == (u32)McStatusCode::BUSY; i++) {
      jakx::MC_run();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return jakx::MC_check_result();
  }
  std::vector<u8> m_mem;
  u8* m_old_mem = nullptr;
  GameVersion m_old_version = GameVersion::Jak1;
  fs::path m_dir;
};
constexpr u32 kOk = (u32)McStatusCode::OK, kBusy = (u32)McStatusCode::BUSY;
}  // namespace

TEST_F(JakXSaver, TheGameGoesOnWhileTheCardIsSlow) {
  std::promise<void> card;
  file_saver().post([f = card.get_future().share()] { f.wait(); });  // a card that hangs
  memset(m_mem.data() + kData, 0x5a, 0x6400);
  ASSERT_EQ(jakx::MC_save(0, 2, Ptr<u8>(kData), Ptr<u8>(kSummary)), 1u);
  for (int frame = 0; frame < 10; frame++) {
    jakx::MC_run();  // returns at once
    EXPECT_EQ(jakx::MC_check_result(), kBusy);
  }
  EXPECT_EQ(jakx::MC_save(0, 1, Ptr<u8>(kData), Ptr<u8>(kSummary)), 0u);  // one at a time
  memset(m_mem.data() + kData, 0xff, 0x6400);  // the game reuses its memory: not in the save
  card.set_value();
  EXPECT_EQ(finish(), kOk);

  ASSERT_EQ(jakx::MC_load(0, 2, Ptr<u8>(kOut)), 1u);
  EXPECT_EQ(finish(), kOk);
  EXPECT_EQ(m_mem[kOut], 0x5a);
  EXPECT_EQ(m_mem[kOut + 0x63ff], 0x5a);
  EXPECT_EQ(m_mem[kOut + 0x6400], 0);
}

TEST_F(JakXSaver, FailedLoadLeavesTheGamesMemoryAlone) {
  m_mem[kOut] = 0x77;
  ASSERT_EQ(jakx::MC_load(0, 3, Ptr<u8>(kOut)), 1u);
  EXPECT_NE(finish(), kOk);
  EXPECT_EQ(m_mem[kOut], 0x77);
}

TEST_F(JakXSaver, CommonDataComesBack) {
  memset(m_mem.data() + kData, 0x21, 0x400);
  ASSERT_EQ(jakx::MC_save_common(0, Ptr<u8>(kData)), 1u);
  EXPECT_EQ(finish(), kOk);
  ASSERT_EQ(jakx::MC_load_common(0, Ptr<u8>(kOut)), 1u);
  EXPECT_EQ(finish(), kOk);
  EXPECT_EQ(memcmp(m_mem.data() + kOut, m_mem.data() + kData, 0x400), 0);
}

TEST_F(JakXSaver, SettingsAreReadBackAsWritten) {
  const std::string name = (m_dir / "sub" / "pc-settings.gc").string();
  for (const std::string text : {"(settings (fps 60) (long version))", "(settings)"}) {
    const s32 fd = ee::sceOpen(name.c_str(), SCE_TRUNC | SCE_CREAT | SCE_WRONLY);
    ASSERT_GT(fd, 0);
    for (char c : text) {
      EXPECT_EQ(ee::sceWrite(fd, &c, 1), 1);
    }
    EXPECT_EQ(ee::sceLseek(fd, 0, SCE_SEEK_END), (s32)text.size());
    ee::sceClose(fd);
    const s32 in = ee::sceOpen(name.c_str(), SCE_RDONLY);  // waits for the saver
    ASSERT_GT(in, 0);
    char buf[100] = {};
    EXPECT_EQ(ee::sceRead(in, buf, sizeof(buf)), (s32)text.size());
    ee::sceClose(in);
    EXPECT_EQ(std::string(buf), text);
  }
}
