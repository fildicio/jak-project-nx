// AI-assisted: game text carries font tags such as ~[~32L (colour) and ~] (flag). format must
// pass them through silently. An "unknown code" report writes to the log under the SD card lock
// on Switch, and stalled the game thread on every frame a hint was on screen.
#include <cstring>
#include <string>
#include <vector>

#include "common/goal_constants.h"
#include "common/listener_common.h"

#include "game/kernel/common/kmalloc.h"
#include "game/kernel/common/kprint.h"
#include "game/kernel/common/kscheme.h"
#include "game/kernel/common/memory_layout.h"
#include "game/kernel/jak2/kprint.h"
#include "game/kernel/jak3/kprint.h"
#include "gtest/gtest.h"

namespace {
std::string run_format(s32 (*format_fn)(uint64_t*), const char* text) {
  constexpr int size = 32 * 1024 * 1024;
  std::vector<u8> mem(size);
  u8* old_mem = g_ee_main_mem;
  const u32 old_debug = MasterDebug;
  g_ee_main_mem = mem.data();
  MasterDebug = 1;
  const int heap_size = (size - HEAP_START) / 2;
  kmalloc_init_globals_common();
  kprint_init_globals_common();
  kinitheap(kglobalheap, Ptr<u8>(HEAP_START), heap_size);
  kinitheap(kdebugheap, Ptr<u8>(HEAP_START + heap_size), heap_size);
  init_output();
  s7 = kmalloc(kglobalheap, 0x20000, KMALLOC_MEMSET, "fake-symbols").cast<u32>() + 0x8000;

  // GOAL string: 4 byte length, then the characters
  auto str = kmalloc(kglobalheap, (s32)strlen(text) + 16, KMALLOC_MEMSET, "fmt");
  strcpy((char*)str.c() + 4, text);

  uint64_t args[8] = {0, str.offset, 0, 0, 0, 0, 0, 0};  // dest 0 = print right away
  testing::internal::CaptureStdout();
  format_fn(args);
  fflush(stdout);
  std::string out = testing::internal::GetCapturedStdout();
  g_ee_main_mem = old_mem;
  MasterDebug = old_debug;
  return out;
}
const char* kHint = "Press ~[~32L<X>~[~0L to jump ~22]flag~] ~Z";
}  // namespace

TEST(KernelFormatTags, Jak2PassesFontTagsThrough) {
  EXPECT_EQ(run_format(format_impl_jak2, kHint), kHint);
}

TEST(KernelFormatTags, Jak3PassesFontTagsThrough) {
  EXPECT_EQ(run_format(format_impl_jak3, kHint), kHint);
}

TEST(KernelFormatTags, UnknownCodesAreStillReported) {
  EXPECT_NE(run_format(format_impl_jak3, "bad ~? code").find("unknown code"), std::string::npos);
}
