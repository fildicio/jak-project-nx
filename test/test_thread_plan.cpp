// FIX 188 (AI-assisted)
#include "game/switch/thread_plan.h"
#include "gtest/gtest.h"

using switch_platform::thread_plan;

namespace {
constexpr int kDefault = 0x3B;  // libnx std::thread
constexpr int kMain = 0x2C;     // render thread
int prio(const char* role) {
  const int p = thread_plan(role, 0x7).priority;
  return p < 0 ? kDefault : p;
}
}  // namespace

TEST(ThreadPlan, LoaderNeverBeatsTheGame) {
  // smaller = more important
  EXPECT_LT(prio("audio"), prio("IOP"));
  EXPECT_LT(prio("IOP"), prio("EE"));
  for (const char* background : {"loader", "loader-help", "saver", "DMP", "EE-Worker", "deci2"}) {
    EXPECT_LT(prio("EE"), prio(background)) << background;
  }
  EXPECT_GT(prio("audio"), kMain);
  EXPECT_EQ(thread_plan("render", 0x7).priority, -1);
}

TEST(ThreadPlan, CoresUntouchedWithoutTheFourthCore) {
  for (const char* r : {"EE", "IOP", "loader", "render", "audio"}) {
    EXPECT_EQ(thread_plan(r, 0x7).mask, 0u) << r;
  }
}

TEST(ThreadPlan, OnlyBackgroundWorkMovesToTheFourthCore) {
  EXPECT_EQ(thread_plan("loader", 0xF).mask, 0x8u);
  EXPECT_EQ(thread_plan("saver", 0xF).mask, 0x8u);  // FIX 222
  EXPECT_EQ(thread_plan("loader", 0xF).ideal_core, 3);
  for (const char* r : {"EE", "IOP", "render", "audio", "DMP", "EE-Worker", "loader-help"}) {
    EXPECT_EQ(thread_plan(r, 0xF).mask, 0x7u) << r;
  }
}
