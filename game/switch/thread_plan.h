#pragma once
/*!
 * FIX 188 (AI-assisted): which priority and cores each thread gets. Pure logic, host tested.
 *
 * Every thread made with std::thread starts at Horizon priority 0x3B (59), so the level loader
 * (file unpacking, up to ~250 ms of pure CPU) counted as much as the EE thread (the game logic).
 * When both landed on one core the game waited for the loader's time slices, and a lock held by the
 * loader stayed held just as long: the kernel's priority inheritance can only help a waiter that
 * is MORE important than the holder.
 *
 * Lower number = more important. The render (main) thread keeps its 0x2C.
 *  - IOP above EE: the EE busy-waits for IOP answers (rpc sync), so on a shared core the IOP must be
 *    able to interrupt it. The IOP sleeps when it has no work.
 *  - audio above both: very short work with a deadline.
 *
 * Core 3 belongs to the system. Only an installed title whose NPDM says highest_cpu_id 3 may use it
 * (process core mask bit 3); then only the loader and the saver (FIX 222) go there, everything else
 * stays on 0-2.
 */
#include <cstdint>
#include <cstring>

namespace switch_platform {
struct ThreadPlan {
  int priority;    // -1 = leave as it is
  int ideal_core;  // -1 = none; only used when mask != 0
  uint64_t mask;   // 0 = leave as it is
};

inline ThreadPlan thread_plan(const char* role, uint64_t process_mask) {
  auto is = [&](const char* r) { return std::strcmp(role, r) == 0; };
  ThreadPlan p{-1, -1, 0};
  if (is("audio")) {
    p.priority = 0x38;
  } else if (is("IOP")) {
    p.priority = 0x39;
  } else if (is("EE")) {
    p.priority = 0x3A;
  }
  if (process_mask & 0x8) {
    if (is("loader") || is("saver")) {
      p.ideal_core = 3;
      // Only core 3: with cores 0-2 also allowed the kernel may move it there and leave it there, next
      // to the game (core 3 is a preference, not a promise).
      p.mask = 0x8;
    } else {
      p.mask = process_mask & 0x7;
    }
  }
  return p;
}
}  // namespace switch_platform
