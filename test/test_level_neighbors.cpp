// FIX 189 (AI-assisted): which jak1 levels are loaded ahead and thrown away.
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "game/graphics/opengl_renderer/loader/level_neighbors.h"
#include "gtest/gtest.h"

namespace {
const std::unordered_map<std::string, std::vector<std::string>> kGraph = {
    {"village1", {"beach", "jungle", "firecanyon"}},
    {"village2", {"rolling", "sunken", "swamp", "ogre", "firecanyon"}},
};
using Learned = std::map<std::string, std::map<std::string, int>>;
const Learned kNone;
}

TEST(LevelNeighbors, OldAreasGiveTheirSlotBack) {
  const std::vector<std::string> cached = {"jungle", "beach"};
  EXPECT_EQ(level_neighbors::find_stale(kGraph, kNone, {"village1", "firecanyon"}, cached), "");
  EXPECT_EQ(level_neighbors::find_stale(kGraph, kNone, {"village2", "swamp"}, cached), "jungle");
  const std::vector<std::string> good = {"rolling", "sunken"};
  EXPECT_EQ(level_neighbors::find_stale(kGraph, kNone, {"village2"}, good), "");
}

TEST(LevelNeighbors, LearnedRoutesAreNotStale) {
  const Learned learned = {{"village2", {{"beach", 1}}}};
  const std::vector<std::string> cached = {"beach", "rolling"};
  EXPECT_EQ(level_neighbors::find_stale(kGraph, learned, {"village2"}, cached), "");
  EXPECT_EQ(level_neighbors::find_stale(kGraph, learned, {"village1"}, cached), "rolling");
}

TEST(LevelNeighbors, FarLevelsAreEvictedFirst) {
  EXPECT_TRUE(level_neighbors::evict_before(false, 10, true, 5000));
  EXPECT_FALSE(level_neighbors::evict_before(true, 5000, false, 10));
  EXPECT_TRUE(level_neighbors::evict_before(true, 20, true, 10));
  EXPECT_FALSE(level_neighbors::evict_before(false, 10, false, 20));
}

TEST(LevelNeighbors, BudgetStaysInsideSpareTime) {
  EXPECT_DOUBLE_EQ(level_neighbors::stream_budget_ms(-1, 4, 2, 8), 8);    // not measured
  EXPECT_DOUBLE_EQ(level_neighbors::stream_budget_ms(8.5, 4, 2, 8), 4.5);
  EXPECT_DOUBLE_EQ(level_neighbors::stream_budget_ms(30, 4, 2, 8), 8);
  EXPECT_DOUBLE_EQ(level_neighbors::stream_budget_ms(0, 4, 2, 8), 2);     // always progresses
  EXPECT_DOUBLE_EQ(level_neighbors::stream_budget_ms(0, 4, 2, 1), 1);
}

// FIX 192: jak3 garage at the Spargus gate.
TEST(LevelNeighbors, GateIsOnlyTheGarageOnTheCitySide) {
  EXPECT_TRUE(level_neighbors::at_gate({"wasall", "wascitya", "wasdoors"}));
  EXPECT_FALSE(level_neighbors::at_gate({"wasall", "wascitya", "wascityb"}));
  EXPECT_FALSE(level_neighbors::at_gate({"wasall", "wasdoors", "desert"}));  // coming from the desert
  EXPECT_FALSE(level_neighbors::at_gate({}));
}

TEST(LevelNeighbors, GateLevelsInTheOrderTheGameWantsThem) {
  EXPECT_EQ(level_neighbors::gate_levels(), (std::vector<std::string>{"desert", "desertb"}));
  EXPECT_TRUE(level_neighbors::is_gate_level("desertb"));
  EXPECT_FALSE(level_neighbors::is_gate_level("waspala"));
  EXPECT_FALSE(level_neighbors::is_gate_level(""));
}
