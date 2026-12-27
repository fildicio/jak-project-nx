// AI-assisted: no press may get lost between the controller and the game (all four games).
#include <atomic>
#include <thread>

#include "game/system/hid/input_bindings.h"
#include "gtest/gtest.h"

TEST(LatchedButton, NormalPressIsSeenAtOnceAndHeld) {
  LatchedButton b;
  EXPECT_FALSE(b.look());
  b = true;
  for (int i = 0; i < 5; i++) {
    EXPECT_TRUE(b.look());
  }
  b = false;
  EXPECT_FALSE(b.look());
  EXPECT_FALSE(b.look());
}

TEST(LatchedButton, PressBetweenTwoLooksIsSeenOnce) {
  LatchedButton b;
  b.look();
  b = true;
  b = false;
  EXPECT_FALSE(bool(b));
  EXPECT_TRUE(b.look());
  EXPECT_FALSE(b.look());
}

TEST(LatchedButton, QuickReleaseWhileHeldIsSeenOnce) {
  LatchedButton b;
  b = true;
  EXPECT_TRUE(b.look());
  b = false;
  b = true;
  EXPECT_FALSE(b.look());
  EXPECT_TRUE(b.look());
  EXPECT_TRUE(b.look());
}

TEST(LatchedButton, SecondQuickPressRightAfterTheFirstIsSeen) {
  LatchedButton b;
  b = true;
  b = false;
  EXPECT_TRUE(b.look());
  b = true;
  b = false;
  EXPECT_FALSE(b.look());
  EXPECT_TRUE(b.look());
  EXPECT_FALSE(b.look());
}

TEST(LatchedButton, RepeatedValuesAreNotNewPresses) {  // analog triggers report all the time
  LatchedButton b;
  b = true;
  EXPECT_TRUE(b.look());
  b = true;
  EXPECT_TRUE(b.look());
  b = false;
  EXPECT_FALSE(b.look());
  b = false;
  EXPECT_FALSE(b.look());
}

TEST(LatchedButton, ClearForgetsEverything) {
  PadData pad;
  pad.button_data.at(PadData::R1) = true;
  EXPECT_TRUE(pad.button_data.at(PadData::R1).look());
  pad.button_data.at(PadData::L1) = true;
  pad.clear();
  EXPECT_FALSE(pad.button_data.at(PadData::R1).look());
  EXPECT_FALSE(pad.button_data.at(PadData::L1).look());
}

TEST(LatchedButton, TwoThreadsLoseNoPress) {
  LatchedButton b;
  std::atomic<int> seen{0};
  std::atomic<bool> done{false};
  std::thread game([&] {
    bool was = false;
    while (!done) {
      const bool now = b.look();
      if (now && !was) {
        seen++;
      }
      was = now;
    }
  });
  constexpr int kPresses = 20000;
  for (int i = 1; i <= kPresses; i++) {
    b = true;
    b = false;  // gone at once
    while (seen < i) {
      std::this_thread::yield();
    }
  }
  done = true;
  game.join();
  EXPECT_EQ(seen, kPresses);
}
