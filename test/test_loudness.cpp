// AI-assisted: the louder mix must stay clean (all four games).
#include <cmath>

#include "game/sound/common/loudness.h"
#include "gtest/gtest.h"

namespace {
s16 tone(int i, float level) {
  return s16(level * std::sin(i * 2.f * 3.14159265f * 440.f / 48000.f));
}
}  // namespace

TEST(Loudness, GainOneChangesNothing) {
  snd::Loudness l(1.f);
  for (int v : {-32768, -5, 0, 7, 32767}) {
    const auto o = l.Run({s16(v), s16(-1)});
    EXPECT_EQ(o.left, v);
    EXPECT_EQ(o.right, -1);
  }
}

TEST(Loudness, QuietSoundGetsExactlyTheGain) {
  snd::Loudness l(4.f);
  for (int i = 0; i < 48000; i++) {
    const s16 in = tone(i, 3000.f);
    const auto o = l.Run({in, s16(-in)});
    ASSERT_EQ(o.left, in * 4);
    ASSERT_EQ(o.right, -in * 4);
  }
}

TEST(Loudness, NeverCutsOffAndKeepsTheSign) {
  snd::Loudness l(8.f);
  for (int i = 0; i < 96000; i++) {
    const s16 in = i % 5000 == 0 ? s16(-32768) : tone(i, 32000.f);
    const auto o = l.Run({in, s16(in / 2)});
    ASSERT_LE(std::abs(int(o.left)), 32001);
    ASSERT_GE(int(o.left) * in, 0);
    ASSERT_NEAR(o.right, o.left / 2.0, 2.0);  // left and right keep their balance
  }
}

TEST(Loudness, ComesBackAfterALoudMoment) {
  snd::Loudness l(4.f);
  l.Run({32767, 32767});
  EXPECT_LT(l.Run({1000, 0}).left, 1100);
  for (int i = 0; i < 48000; i++) {
    l.Run({1000, 0});
  }
  EXPECT_NEAR(l.Run({1000, 0}).left, 4000, 40);
}

TEST(Loudness, ReportsTheLoudestSampleOnce) {
  snd::Loudness l(2.f);
  l.Run({-1000, 10});
  l.Run({500, 0});
  int in, out;
  l.TakeLoudest(in, out);
  EXPECT_EQ(in, 1000);
  EXPECT_EQ(out, 2000);
  l.TakeLoudest(in, out);
  EXPECT_EQ(in, 0);
  EXPECT_EQ(out, 0);
}

TEST(Loudness, SilenceStaysSilent) {
  snd::Loudness l(8.f);
  for (int i = 0; i < 1000; i++) {
    const auto o = l.Run({0, 0});
    ASSERT_EQ(o.left, 0);
    ASSERT_EQ(o.right, 0);
  }
}

TEST(Loudness, TheQuietGamesGetMore) {
  EXPECT_FLOAT_EQ(snd::switch_gain(GameVersion::Jak1), 2.5f);
  for (auto g : {GameVersion::Jak2, GameVersion::Jak3, GameVersion::JakX}) {
    EXPECT_FLOAT_EQ(snd::switch_gain(g), 6.f);
  }
}
