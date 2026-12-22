// FIX 182 (AI-assisted): a paused 989snd sound must stay silent, and must resume with the volume and
// pitch it had, not the ones it was started with (jak3: engine loops after pressing Start).
#include <array>
#include <cstdlib>

#include "game/sound/989snd/blocksound_handler.h"
#include "game/sound/989snd/sfxblock.h"

#include "gtest/gtest.h"

namespace {
struct LoopingSound {
  // One ADPCM block that loops on itself: a constant loud signal.
  std::array<u16, 8> sample{0x0700, 0x7777, 0x7777, 0x7777, 0x7777, 0x7777, 0x7777, 0x7777};
  snd::Synth synth;
  snd::VoiceManager vm{synth};
  snd::SFXBlock bank;
  snd::SFXBlock::SFX sfx{};
  std::unique_ptr<snd::BlockSoundHandler> handler;
  std::shared_ptr<snd::BlockSoundVoice> voice;

  explicit LoopingSound(s32 volume) {
    snd::Tone tone{};
    tone.Vol = 127;
    tone.CenterNote = 60;
    tone.PBLow = tone.PBHigh = 12;
    tone.ADSR1 = 0x000f;  // fastest attack, full sustain
    tone.Sample = (u8*)sample.data();
    snd::Grain play{};
    play.Type = snd::GrainType::TONE;
    play.data = tone;
    snd::Grain wait{};
    wait.Type = snd::GrainType::CONTROL_NULL;
    wait.Delay = 1000000;
    sfx.Vol = 127;
    sfx.Grains = {play, wait};
    snd::SndPlayParams params{};
    params.vol = volume;
    params.pan = 0;
    handler = std::make_unique<snd::BlockSoundHandler>(bank, sfx, vm, -1, -1, params, 0, 0, 1);
    voice = handler->m_voices.front().lock();
  }
  // loudness after the envelope and the volume settle
  int level() {
    for (int i = 0; i < 4000; i++) {
      voice->Run();
    }
    const auto out = voice->Run();
    return std::abs((int)out.left) + std::abs((int)out.right);
  }
  // sample words played in 700 output samples = playback speed
  int speed() {
    int moved = 0;
    u32 last = voice->GetNax();
    for (int i = 0; i < 700; i++) {
      voice->Run();
      moved += voice->GetNax() != last;
      last = voice->GetNax();
    }
    return moved;
  }
};
}  // namespace

TEST(SoundPause, ResumeKeepsCurrentVolume) {
  LoopingSound s(0);  // engine loops start silent
  EXPECT_EQ(s.level(), 0);
  s.handler->SetVolPan(1024, 0);
  const int driving = s.level();
  ASSERT_GT(driving, 1000);
  s.handler->Pause();
  EXPECT_EQ(s.level(), 0);
  s.handler->Unpause();
  EXPECT_NEAR(s.level(), driving, 4);
}

TEST(SoundPause, ResumeKeepsCurrentPitch) {
  LoopingSound s(1024);
  const int idle = s.speed();
  s.handler->SetPMod(12 * 128);  // one octave up
  const int driving = s.speed();
  ASSERT_GT(driving, idle * 3 / 2);
  s.handler->Pause();
  EXPECT_LE(s.speed(), 4);  // only tops up the decode buffer
  s.handler->Unpause();
  EXPECT_NEAR(s.speed(), driving, 2);
}

TEST(SoundPause, UpdatesWhilePausedStaySilentAndApplyOnResume) {
  LoopingSound s(1024);
  s.handler->Pause();
  s.handler->SetVolPan(512, 0);  // what the game or a running LFO does during a pause
  s.handler->SetPMod(12 * 128);
  EXPECT_EQ(s.level(), 0);
  EXPECT_LE(s.speed(), 4);  // only tops up the decode buffer
  s.handler->Unpause();
  const int resumed = s.level();

  LoopingSound ref(1024);
  ref.handler->SetVolPan(512, 0);
  ref.handler->SetPMod(12 * 128);
  EXPECT_NEAR(resumed, ref.level(), 4);
  EXPECT_NEAR(s.speed(), ref.speed(), 2);
}
