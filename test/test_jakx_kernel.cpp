// AI-assisted: Jak X support in the game kernel. Jak 1, 2 and 3 must keep their old values and
// behaviour, so most tests check them next to Jak X. No ISO needed.
#include <array>
#include <cstring>
#include <string>
#include <vector>

#include "common/goal_constants.h"
#include "common/listener_common.h"
#include "common/versions/versions.h"

#include "game/common/dgo_rpc_types.h"
#include "game/common/game_common_types.h"
#include "game/common/loader_rpc_types.h"
#include "game/common/play_rpc_types.h"
#include "game/common/player_rpc_types.h"
#include "game/common/ramdisk_rpc_types.h"
#include "game/common/str_rpc_types.h"
#include "game/kernel/common/kboot.h"
#include "game/kernel/common/klisten.h"
#include "game/kernel/common/kmachine.h"
#include "game/kernel/common/kmalloc.h"
#include "game/kernel/common/kprint.h"
#include "game/kernel/common/kscheme.h"
#include "game/kernel/common/memory_layout.h"
#include "game/kernel/jakx/kprint.h"
#include "game/mips2c/mips2c_table.h"
#include "game/overlord/jakx/rpc_interface.h"
#include "game/runtime.h"
#include "gtest/gtest.h"

namespace {

constexpr std::array<GameVersion, 3> kOldGames = {GameVersion::Jak1, GameVersion::Jak2,
                                                  GameVersion::Jak3};

struct ScopedGameVersion {
  GameVersion old = g_game_version;
  explicit ScopedGameVersion(GameVersion v) { g_game_version = v; }
  ~ScopedGameVersion() { g_game_version = old; }
};

// Enough of a GOAL heap for the kernel print functions (same idea as test_kernel_format_tags).
struct FakeKernel {
  static constexpr int kSize = 32 * 1024 * 1024;
  ScopedGameVersion version;
  std::vector<u8> mem;
  u8* old_mem = g_ee_main_mem;
  u32 old_debug = MasterDebug;

  explicit FakeKernel(GameVersion v) : version(v), mem(kSize) {
    g_ee_main_mem = mem.data();
    MasterDebug = 1;
    const int heap_size = (kSize - HEAP_START) / 2;
    kmalloc_init_globals_common();
    kprint_init_globals_common();
    klisten_init_globals();
    kinitheap(kglobalheap, Ptr<u8>(HEAP_START), heap_size);
    kinitheap(kdebugheap, Ptr<u8>(HEAP_START + heap_size), heap_size);
    init_output();
    s7 = kmalloc(kglobalheap, 0x20000, KMALLOC_MEMSET, "fake-symbols").cast<u32>() + 0x8000;
  }

  ~FakeKernel() {
    g_ee_main_mem = old_mem;
    MasterDebug = old_debug;
  }

  std::string format_jakx(const char* text) {
    // GOAL string: 4 byte length, then the characters
    auto str = kmalloc(kglobalheap, (s32)strlen(text) + 16, KMALLOC_MEMSET, "fmt");
    strcpy((char*)str.c() + 4, text);
    uint64_t args[8] = {0, str.offset, 0, 0, 0, 0, 0, 0};  // dest 0 = print right away
    testing::internal::CaptureStdout();
    format_impl_jakx(args);
    fflush(stdout);
    return testing::internal::GetCapturedStdout();
  }
};

size_t mips2c_link_count(GameVersion v) {
  size_t count = 0;
  for (const auto& [object, links] : Mips2C::gMips2CLinkCallbacks[v]) {
    count += links.size();
  }
  return count;
}

}  // namespace

TEST(JakXKernel, RpcChannelsAndIds) {
  for (auto v : kOldGames) {
    EXPECT_EQ(PLAYER_RPC_CHANNEL[v], 0);
    EXPECT_EQ(LOADER_RPC_CHANNEL[v], 1);
    EXPECT_EQ(RAMDISK_RPC_CHANNEL[v], 2);
    EXPECT_EQ(DGO_RPC_CHANNEL[v], 3);
    EXPECT_EQ(STR_RPC_CHANNEL[v], 4);
    EXPECT_EQ(PLAY_RPC_CHANNEL[v], 5);
  }
  const auto x = GameVersion::JakX;
  EXPECT_EQ(PLAYER_RPC_CHANNEL[x], 1);
  EXPECT_EQ(LOADER_RPC_CHANNEL[x], 2);
  EXPECT_EQ(RAMDISK_RPC_CHANNEL[x], 3);
  EXPECT_EQ(DGO_RPC_CHANNEL[x], 4);
  EXPECT_EQ(STR_RPC_CHANNEL[x], 5);
  EXPECT_EQ(PLAY_RPC_CHANNEL[x], 6);

  EXPECT_EQ(PLAYER_RPC_ID[GameVersion::Jak1], 0xdeb1);
  EXPECT_EQ(LOADER_RPC_ID[GameVersion::Jak1], 0xdeb2);
  EXPECT_EQ(RAMDISK_RPC_ID[GameVersion::Jak1], 0xdeb3);
  EXPECT_EQ(DGO_RPC_ID[GameVersion::Jak1], 0xdeb4);
  EXPECT_EQ(STR_RPC_ID[GameVersion::Jak1], 0xdeb5);
  EXPECT_EQ(PLAY_RPC_ID[GameVersion::Jak1], 0xdeb6);
  for (auto v : {GameVersion::Jak2, GameVersion::Jak3, GameVersion::JakX}) {
    EXPECT_EQ(PLAYER_RPC_ID[v], 0xfab0);
    EXPECT_EQ(LOADER_RPC_ID[v], 0xfab1);
    EXPECT_EQ(RAMDISK_RPC_ID[v], 0xfab2);
    EXPECT_EQ(DGO_RPC_ID[v], 0xfab3);
    EXPECT_EQ(STR_RPC_ID[v], 0xfab4);
    EXPECT_EQ(PLAY_RPC_ID[v], 0xfab5);
  }
}

TEST(JakXKernel, ServerPorts) {
  // Jak 1-3 ignore the requested port, as before.
  EXPECT_EQ(deci2_server_port(GameVersion::Jak1, 1234), 8112);
  EXPECT_EQ(deci2_server_port(GameVersion::Jak2, DECI2_PORT), 8113);
  EXPECT_EQ(deci2_server_port(GameVersion::Jak3, DECI2_PORT), 8114);
  EXPECT_EQ(deci2_server_port(GameVersion::JakX, 1234), 1234);

  EXPECT_EQ(GameLaunchOptions().server_port, 8112);
  const GameLaunchOptions x(GameVersion::JakX, true);
  EXPECT_EQ(x.server_port, 8115);
  EXPECT_TRUE(x.disable_display);
}

TEST(JakXKernel, DgoCommandIsAligned) {
  // Jak X's RpcCall refuses buffers that are not 16 byte aligned.
  EXPECT_EQ(alignof(jakx::RPC_Dgo_Cmd), 16u);
  EXPECT_EQ(sizeof(jakx::RPC_Dgo_Cmd), 0x40u);
  // The Jak 1-3 command must not change.
  EXPECT_EQ(sizeof(RPC_Dgo_Cmd), 64u);
}

TEST(JakXKernel, FontTagsAreNotFormatCodes) {
  FakeKernel kernel(GameVersion::JakX);
  const char* hint = "Press ~[~32L<X>~[~0L to jump ~22]flag~] ~Z";
  EXPECT_EQ(kernel.format_jakx(hint), hint);
}

TEST(JakXKernel, UnknownFormatCodesAreStillReported) {
  FakeKernel kernel(GameVersion::JakX);
  EXPECT_NE(kernel.format_jakx("bad ~? code").find("unknown code"), std::string::npos);
}

TEST(JakXKernel, ClearPendingWithoutListener) {
  for (auto v : {GameVersion::Jak1, GameVersion::Jak2, GameVersion::Jak3, GameVersion::JakX}) {
    FakeKernel kernel(v);
    ListenerStatus = 0;
    PrintPending = (PrintBufArea + sizeof(ListenerMessageHeader)).cast<u8>();
    strcpy(PrintPending.cast<char>().c(), "pending text");
    testing::internal::CaptureStdout();
    ClearPending();
    fflush(stdout);
    const auto out = testing::internal::GetCapturedStdout();
    if (v == GameVersion::JakX) {
      // debugging without a listener: kept for later
      EXPECT_EQ(out, "");
      EXPECT_NE(PrintPending.offset, 0u);
    } else {
      EXPECT_EQ(out, "pending text");
      EXPECT_EQ(PrintPending.offset, 0u);
    }
  }
}

TEST(JakXKernel, SymbolHashPerGame) {
  const u8* data = (const u8*)"123456789";
  for (auto v : kOldGames) {
    ScopedGameVersion version(v);
    kscheme_init_globals_common();
    EXPECT_EQ(crc32(data, 9), 0x3342cb1du);
  }
  ScopedGameVersion version(GameVersion::JakX);
  kscheme_init_globals_common();
  EXPECT_EQ(crc32(data, 9), 0xcbf43926u);
  kscheme_init_globals_common();
}

TEST(JakXKernel, Mips2CTables) {
  // Jak 1-3 keep the same functions.
  EXPECT_EQ(mips2c_link_count(GameVersion::Jak1), 93u);
  EXPECT_EQ(mips2c_link_count(GameVersion::Jak2), 138u);
  EXPECT_EQ(mips2c_link_count(GameVersion::Jak3), 136u);
  // Every Jak X entry is a real function (a missing definition also fails to link).
  EXPECT_EQ(mips2c_link_count(GameVersion::JakX), 99u);
  for (const auto& [object, links] : Mips2C::gMips2CLinkCallbacks[GameVersion::JakX]) {
    for (auto* link : links) {
      EXPECT_NE(link, nullptr) << object;
    }
  }
}

TEST(JakXKernel, SplashResizeOnlyForJakX) {
  EXPECT_EQ(splash_data_size(GameVersion::JakX, 917520), 917504u);
  EXPECT_EQ(splash_data_size(GameVersion::JakX, 917504), 917504u);
  EXPECT_EQ(splash_data_size(GameVersion::JakX, 1000), 1000u);
  for (auto v : kOldGames) {
    EXPECT_EQ(splash_data_size(v, 917520), 917520u);
  }
}
