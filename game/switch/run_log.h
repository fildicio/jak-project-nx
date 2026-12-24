#pragma once

/*!
 * @file run_log.h
 * FIX 7: whole-session SD-card trace for the Switch port.
 *
 * boot_log.h (gk_boot_log.txt) latches itself off at "boot complete" because most of
 * its call sites are per-frame renderer hooks. But the post-FIX6 intro deaths are
 * silent: the process exits cleanly ~15-30s into the intro (Sony logo shown, no
 * title screen), which leaves no Atmosphère creport at all -- only the post-mortem
 * 0x1159 HID teardown screen. Everything after "boot complete" was a blind zone.
 *
 * run_log (gk_run_log.txt) stays armed for the whole session. Discipline:
 *   - events and a 2s kernel heartbeat only, never per-frame;
 *   - one fd opened lazily, one mutex, ordered against other fsdev users via the
 *     shared SWITCH_FS_LOCK() (newlib's fsdev layer is not thread-safe);
 *   - no-op on every other platform.
 */

#if defined(__SWITCH__)

#include <atomic>
#include <chrono>
#include <fcntl.h>
#include <mutex>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "common/util/FsLock.h"
#include "game/switch/log_buffer.h"
#include "game/switch/log_paths.h"
#include "game/switch/log_writer.h"

/*!
 * FIX 7s -- live network log. Defined in game/switch/platform.cpp.
 *
 * Every hardware iteration so far has cost a full SD-card round trip (build, copy, eject,
 * run, re-insert, read), which is why this investigation has burned so many runs. This
 * streams the same lines to a TCP listener on the development machine instead, so a test
 * is "press A and watch". It is also a strictly better instrument: it does not touch fsdev,
 * so it survives the exact conditions that can silence the SD log.
 *
 * No-op when the connection was not established, so the SD log remains the fallback.
 */
void switch_net_log_write(const char* data, int len);

/*!
 * FIX 7g -- dispatch breadcrumbs.
 *
 * 7d/7e/7f all died ~0.5s into the GOAL dispatch loop, i.e. within ~30 iterations. Logging
 * every iteration would mean ~180 fsync'd writes/second on the kernel thread -- precisely
 * the fsdev write storm that killed the 7c run. Instead the kernel thread only stores a
 * stage code (one relaxed atomic store, no I/O), and the gfx thread -- the writer that has
 * survived every run so far -- prints it with its existing 250ms heartbeat. Cost on the
 * kernel thread: a few stores per iteration. Resolution at death: 250ms.
 */
enum SwitchGoalStage : unsigned int {
  SWITCH_STAGE_NOT_STARTED = 0,
  SWITCH_STAGE_LOOP_TOP = 1,
  SWITCH_STAGE_LISTENER_WAIT = 2,
  SWITCH_STAGE_LISTENER_PROCESS = 3,
  SWITCH_STAGE_GOAL_CALL = 4,   // inside call_goal_on_stack -- GOAL code is running
  SWITCH_STAGE_GOAL_RETURNED = 5,
  SWITCH_STAGE_CLEAR_PENDING = 6,
  SWITCH_STAGE_LOOP_SLEEP = 7,
};

inline std::atomic<unsigned int> g_switch_goal_stage{SWITCH_STAGE_NOT_STARTED};
inline std::atomic<unsigned long long> g_switch_goal_iter{0};

inline void switch_goal_stage(unsigned int stage) {
  g_switch_goal_stage.store(stage, std::memory_order_relaxed);
}

inline void switch_goal_tick() {
  g_switch_goal_iter.fetch_add(1, std::memory_order_relaxed);
}

/*!
 * FIX 7j -- audio-thread probe window.
 *
 * The 7i run proved the VAG file open and the audio device init both succeed; death comes
 * ~130ms after the stream is armed, i.e. around the first time 989snd actually mixes the
 * streamed voice. The IOP thread arms a small counter when it keys the voice on, and the
 * audio callback logs only that many callbacks -- enough to see whether the audio thread
 * survives the first mixes, without turning the 48kHz callback into a write storm.
 */
inline std::atomic<int> g_switch_audio_probe{0};

inline void switch_audio_probe_arm(int n) {
  g_switch_audio_probe.store(n, std::memory_order_relaxed);
}

inline bool switch_audio_probe_take() {
  int v = g_switch_audio_probe.load(std::memory_order_relaxed);
  if (v <= 0) {
    return false;
  }
  g_switch_audio_probe.store(v - 1, std::memory_order_relaxed);
  return true;
}

/*!
 * FIX 8b -- runtime toggle for the periodic diagnostics.
 *
 * The heartbeats ([gfx] alive + its [chan] mirror) and the [vag]/[snd]/[MC] breadcrumbs
 * are invaluable during a debugging session and pure noise during normal play. Hold
 * R3 + Minus together to flip this; the combo is detected on the render thread, which
 * owns the SDL event pump. One-shot forensic lines (session start/exit, [disp], [net],
 * crash paths) always log regardless of this flag.
 *
 * FIX 41 (AI-assisted): DEFAULTS TO OFF. This used to default to on "so a fresh boot is
 * always measurable", and that decision quietly cost more than every optimisation in this
 * port put together:
 *
 *   - each logged line took ~6 ms on the console (spike dump line timestamps: 341.268,
 *     341.274, 341.280, 341.286, ... - see FIX 40);
 *   - a 2-second report block is ~20 lines, so ~120 ms, which is exactly the 150-260 ms
 *     frames the spike log recorded every 2.05 s with an idle loader;
 *   - the [gfx] heartbeat fired every ~265 ms, and its [chan] mirror in gk_fatal.txt
 *     fsync()s the SD card on every single line for the whole t=8..30 s window - i.e. it
 *     runs a synchronous card flush four times a second during exactly the part of the
 *     boot where the game was freezing;
 *   - the FIX 39 spike dump made it self-amplifying: a frame over 45 ms writes 7 more
 *     lines, which makes the next frame slow too. In a busy scene (Jak 1 Sandover) that is
 *     a permanent tax, which is why performance there got "way worse" after a build whose
 *     only change was more instrumentation.
 *
 * So normal play is now silent, and measurement is opt-in: hold R3+Minus to start a
 * capture. The game the player boots is no longer an instrument.
 */
inline std::atomic<bool> g_switch_diag_enabled{false};

inline bool switch_diag_enabled() {
  return g_switch_diag_enabled.load(std::memory_order_relaxed);
}

inline void switch_set_diag_enabled(bool enabled) {
  g_switch_diag_enabled.store(enabled, std::memory_order_relaxed);
}

#define switch_diag_logf(...)      \
  do {                             \
    if (switch_diag_enabled()) {   \
      switch_run_logf(__VA_ARGS__); \
    }                              \
  } while (0)

/*!
 * FIX 155 (AI-assisted; Switch 2 fork port): with sdmc:/gk_sync_log.txt on the card EVERY
 * line is forensic (written + fsync'd at once). A whole-console power-off otherwise loses the
 * last ~2 s of buffered lines, which is the part that matters. Costs ~6 ms per line (FIX 40),
 * so it is opt-in. Checked once per session.
 */
inline bool switch_run_log_sync_every_line() {
  static const bool s_on = access("sdmc:/gk_sync_log.txt", F_OK) == 0;
  return s_on;
}

/*!
 * FIX 40 -- THE TELEMETRY WAS THE STUTTER. (AI-assisted)
 *
 * Every line written here cost about 6 ms on the console. That is not a guess; the
 * spike dump timestamps its own lines:
 *
 *   [341.268] [spike] 201.3ms frame ... unaccounted 167.8
 *   [341.274] [spike]   [ 3] blit    12.62ms
 *   [341.280] [spike]   [205] merc-l2-pris 2.72ms
 *   [341.286] ... [341.292] ... [341.299] ... [341.310] ... [341.317] [fps] ...
 *
 * Six milliseconds apart, every line. A 2-second report block is ~20 lines, so roughly
 * 120 ms - and the spike log showed exactly that, a 150-260 ms frame arriving every
 * 2.05 seconds with `loader 0.01` and only 32 ms of buckets, the rest unaccounted. The
 * periodic hitch the player feels on the zoomer *is the measurement*, and it has been in
 * every build since the phase telemetry was added.
 *
 * Two things made a single line that expensive:
 *   1. it waited up to 500 ms for the global filesystem lock, which the ISO streaming
 *      thread holds constantly while an area loads;
 *   2. it then did its own unbuffered write() syscall to the SD card.
 *
 * So lines are now formatted into memory and flushed in one write: ~20 syscalls and ~20
 * lock acquisitions per report become one. The FS lock wait drops from 500 ms to 2 ms -
 * if the card is busy we simply keep buffering, which is strictly better than today's
 * behaviour (it waited, then wrote *anyway* without the lock). Forensic lines - crashes,
 * exits, fatal paths - still flush immediately and still wait for the lock, because for
 * those an unflushed line is a lost clue.
 */
inline SwitchLogBuffer& switch_run_log_buffer() {
  static SwitchLogBuffer s_buffer("log");
  return s_buffer;
}

/*!
 * FIX 184: called by the background writer every 2 s, and directly by a thread that logs a forensic
 * line. LOCK ORDER (FIX 7l): filesystem lock first, then the log mutex inside take(). The lock is
 * held until the text is on the card, so two flushes can neither overlap nor swap their order.
 */
inline void switch_run_log_flush(int lock_ms) {
  if (!switch_fs_mutex().try_lock_for(std::chrono::milliseconds(lock_ms))) {
    return;  // the card is busy: the text stays buffered for the next flush
  }
  static int s_fd = -1;  // opened on first use, kept for the whole session
  int len = 0;
  const char* text = switch_run_log_buffer().take(&len);
  if (len > 0) {
    if (s_fd < 0) {
      s_fd = open(SWITCH_LOG_PATH("gk_run_log.txt"), O_WRONLY | O_CREAT | O_APPEND, 0644);
    }
    if (s_fd >= 0) {
      // FIX 7d: a write() that starts failing (fd smashed by an fsdev race) used to fail
      // silently forever. Drop the fd on failure so the next flush re-opens the file.
      if (write(s_fd, text, len) < 0) {
        close(s_fd);
        s_fd = -1;
      } else {
        fsync(s_fd);
      }
    }
  }
  switch_fs_mutex().unlock();
}

inline void switch_run_logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
inline void switch_run_logf(const char* fmt, ...) {
  static const std::chrono::steady_clock::time_point s_t0 = std::chrono::steady_clock::now();

  // FIX 137b (AI-assisted, J14): 512 was too small for the dkgl stats line -- it grew past
  // 512 chars with FIX 135/136 (the `late` and `revblit` tails), and HW logs showed the
  // line silently truncated at ~"sky halfres N fail 0", hiding the A/B readouts. 2048
  // covers it with room for more counters.
  char buf[2048];
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - s_t0)
                      .count();
  int n = snprintf(buf, sizeof(buf), "[%lld.%03lld] ", (long long)ms / 1000,
                   (long long)ms % 1000);
  va_list ap;
  va_start(ap, fmt);
  int m = vsnprintf(buf + n, sizeof(buf) - n - 1, fmt, ap);
  va_end(ap);
  if (m < 0) {
    return;
  }
  n += m;
  if (n > (int)sizeof(buf) - 2) {
    n = (int)sizeof(buf) - 2;
  }
  buf[n++] = '\n';

  // A forensic line must reach the card even if this is the last instruction the process
  // executes, so it is worth blocking for. Everything else is telemetry and is not.
  const bool forensic = switch_run_log_sync_every_line() || strstr(buf, "EXCEPTION") ||
                        strstr(buf, "[exit]") || strstr(buf, "fatal") ||
                        strstr(buf, "FATAL") || strstr(buf, "abort");

  // FIX 7s: the network channel goes first and outside the fd path. It shares nothing
  // with fsdev, so it keeps reporting even when SD logging is wedged.
  {
    static std::mutex s_net_mtx;
    std::lock_guard<std::mutex> lk(s_net_mtx);
    switch_net_log_write(buf, n);
  }
  switch_run_log_buffer().append(buf, n);
  if (forensic) {
    switch_run_log_flush(500);
    return;
  }
  // FIX 41/184: the ordinary path never touches the filesystem; the writer thread does.
  static std::atomic<bool> s_registered{false};
  if (!s_registered.exchange(true)) {
    switch_log_writer_register(0, switch_run_log_flush,
                               [] { return switch_run_log_buffer().pending(); });
  }
}

#else

#define switch_run_logf(...) \
  do {                       \
  } while (0)

#define switch_diag_logf(...) \
  do {                        \
  } while (0)

// FIX 8b: off-Switch the toggle does not exist, but call sites in shared code (kmemcard's
// [MC] formatter) must keep their original always-on behaviour.
inline bool switch_diag_enabled() {
  return true;
}

inline void switch_set_diag_enabled(bool) {}

#define switch_goal_stage(...) \
  do {                         \
  } while (0)

#define switch_goal_tick(...) \
  do {                        \
  } while (0)

#define switch_audio_probe_arm(...) \
  do {                              \
  } while (0)

#define switch_audio_probe_take() false

#endif
