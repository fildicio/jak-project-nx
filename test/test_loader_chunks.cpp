// FIX 183 / FIX 184 (AI-assisted): loading budget use and the SD-card log buffer.
#include <string>
#include <thread>
#include <vector>

#include "game/graphics/opengl_renderer/loader/loader_chunks.h"
#include "game/switch/log_buffer.h"
#include "common/custom_data/Tfrag3Data.h"

#include "gtest/gtest.h"

namespace {
// Calls needed to send `total` elements; checks that every element is sent once, in order.
int frames_to_send(u32 total, u32 elem, u32 max_kb, bool always_late = false) {
  u32 next = 0, expect = 0;
  int frames = 0;
  bool done = false;
  while (!done && frames < 100000) {
    u32 sent = 0;
    done = loader_chunks::upload(
        &next, total, elem, max_kb, &sent,
        [&](u32 first, u32 count) {
          EXPECT_EQ(first, expect);
          EXPECT_LE(count * elem, loader_chunks::kChunkBytes);
          expect += count;
        },
        [&] { return always_late; });
    EXPECT_LE(sent, max_kb * 1024 + loader_chunks::kChunkBytes);
    frames++;
  }
  EXPECT_EQ(expect, total);
  return frames;
}
}  // namespace

TEST(LoaderChunks, DesertGroundFitsInTheSmallestBudget) {
  // desert.fr3: 5100 KB of indices + 1,044,484 vertices of 16 B, 512 KB per frame (pf-lean).
  const int frames = frames_to_send(5100 * 256, 4, 512) + frames_to_send(1044484, 16, 512);
  EXPECT_LE(frames, 45);  // was ~290: one 32 KB / 128 KB chunk per frame
}

TEST(LoaderChunks, AlwaysProgressesWhenOutOfTime) {
  EXPECT_EQ(frames_to_send(1044484, 16, 512, true), 64);  // one 256 KB chunk per call
  EXPECT_EQ(frames_to_send(0, 16, 512, true), 1);         // an empty level is done at once
  EXPECT_EQ(frames_to_send(10, 16, 0), 1);
}

TEST(SwitchLogBuffer, TakeSwapsAndCountsDrops) {
  auto b = std::make_unique<SwitchLogBuffer>("t");
  int n = 0;
  b->append("one\n", 4);
  const char* p = b->take(&n);
  b->append("two\n", 4);  // must not overwrite the text being written
  EXPECT_EQ(std::string(p, n), "one\n");
  EXPECT_EQ(std::string(b->take(&n), 4), "two\n");
  EXPECT_EQ(n, 4);
  const std::string big(SwitchLogBuffer::kBytes, 'x');
  b->append(big.data(), (int)big.size());
  b->append("lost\n", 5);
  b->take(&n);
  EXPECT_EQ(n, SwitchLogBuffer::kBytes);
  p = b->take(&n);
  EXPECT_EQ(std::string(p, n), "[t] 1 lines dropped (buffer full)\n");
}

TEST(SwitchLogBuffer, ThreadsLoseNothing) {
  auto b = std::make_unique<SwitchLogBuffer>("t");
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; t++) {
    threads.emplace_back([&] {
      for (int i = 0; i < 2000; i++) {
        b->append("abc\n", 4);
      }
    });
  }
  std::string all;
  auto drain = [&] {
    int n = 0;
    const char* p = b->take(&n);
    all.append(p, n);
  };
  for (int i = 0; i < 50; i++) {
    drain();
  }
  for (auto& t : threads) {
    t.join();
  }
  drain();
  EXPECT_EQ(all.size(), 4u * 2000 * 4);
}

TEST(LoaderChunks, OnlyModelLevelsSkipTheWait) {
  auto level = std::make_unique<tfrag3::Level>();
  EXPECT_TRUE(loader_chunks::only_models(*level));
  level->merc_data.models.emplace_back();
  level->textures.emplace_back();
  EXPECT_TRUE(loader_chunks::only_models(*level));
  level->tie_trees.back().emplace_back();  // any detail level counts, not only the first
  EXPECT_FALSE(loader_chunks::only_models(*level));
  level->tie_trees.back().clear();
  level->tfrag_trees[1].emplace_back();
  EXPECT_FALSE(loader_chunks::only_models(*level));
  level->tfrag_trees[1].clear();
  level->shrub_trees.emplace_back();
  EXPECT_FALSE(loader_chunks::only_models(*level));
  level->shrub_trees.clear();
  level->hfrag.vertices.emplace_back();
  EXPECT_FALSE(loader_chunks::only_models(*level));
}
