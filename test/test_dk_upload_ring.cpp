// FIX 186 (AI-assisted): the GPU must never still be reading the upload slot the CPU writes next.
#include <deque>

#include "game/graphics/pipelines/dk_upload_ring.h"
#include "gtest/gtest.h"

namespace {
// One GPU queue: copies finish strictly in order; waiting for one finishes all older ones.
struct FakeGpu {
  std::deque<uint32_t> running;
  int waits = 0;
  bool wait(uint32_t slot) {
    waits++;
    while (!running.empty()) {
      const uint32_t s = running.front();
      running.pop_front();
      if (s == slot) {
        return true;
      }
    }
    return true;  // already finished earlier
  }
  bool reads(uint32_t slot) const {
    for (uint32_t s : running) {
      if (s == slot) {
        return true;
      }
    }
    return false;
  }
};
}  // namespace

TEST(DkUploadRing, NeverOverwritesASlotInUse) {
  dkupload::Ring ring;
  FakeGpu gpu;
  auto wait = [&](uint32_t s) { return gpu.wait(s); };
  uint32_t seed = 7;
  for (int frame = 0; frame < 500; frame++) {
    seed = seed * 1103515245u + 12345u;
    const int uploads = (seed >> 16) % 30;
    for (int i = 0; i < uploads; i++) {
      ASSERT_FALSE(gpu.reads(ring.current()));
      gpu.running.push_back(ring.current());
      ASSERT_TRUE(ring.submitted(wait));
    }
    ASSERT_TRUE(ring.drain(wait));
    ASSERT_TRUE(gpu.running.empty());  // the frame may sample everything uploaded so far
  }
}

TEST(DkUploadRing, OneWaitPerFrameAndNoneWhenIdle) {
  dkupload::Ring ring;
  FakeGpu gpu;
  auto wait = [&](uint32_t s) { return gpu.wait(s); };
  ring.drain(wait);
  EXPECT_EQ(gpu.waits, 0);
  for (int i = 0; i < 4; i++) {
    gpu.running.push_back(ring.current());
    ring.submitted(wait);
  }
  ring.drain(wait);
  ring.drain(wait);
  EXPECT_EQ(gpu.waits, 1);  // was 4
}

TEST(DkUploadRing, ReportsATimeout) {
  dkupload::Ring ring;
  auto dead = [](uint32_t) { return false; };
  for (uint32_t i = 0; i + 1 < dkupload::kSlots; i++) {
    EXPECT_TRUE(ring.submitted(dead));
  }
  EXPECT_FALSE(ring.submitted(dead));
  EXPECT_FALSE(ring.drain(dead));
}
