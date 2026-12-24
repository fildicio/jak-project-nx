#pragma once
/*!
 * FIX 184 (AI-assisted): the one background thread that writes both SD-card logs (log_buffer.h).
 */
#if defined(__SWITCH__)

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>

//! Write everything pending to the card. lock_ms = how long to wait for the filesystem lock.
using SwitchLogFlushFn = void (*)(int lock_ms);
//! Bytes pending, to flush early when a burst fills the buffer.
using SwitchLogPendingFn = int (*)();

struct SwitchLogSink {
  std::atomic<SwitchLogFlushFn> flush{nullptr};
  SwitchLogPendingFn pending = nullptr;
};
inline SwitchLogSink g_switch_log_sinks[2];
inline std::atomic<bool> g_switch_log_writer_stop{false};

inline void switch_log_writer_main() {
  int quiet_ms = 0;
  while (!g_switch_log_writer_stop.load(std::memory_order_acquire)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    quiet_ms += 250;
    const bool due = quiet_ms >= 2000;
    for (auto& sink : g_switch_log_sinks) {
      const SwitchLogFlushFn flush = sink.flush.load(std::memory_order_acquire);
      if (flush && (due || sink.pending() > 24 * 1024)) {
        flush(1000);  // our own thread: waiting for a busy card costs the game nothing
      }
    }
    if (due) {
      quiet_ms = 0;
    }
  }
}

//! Register sink `slot` (0 = run log, 1 = stdout). The first call starts the thread.
inline void switch_log_writer_register(int slot, SwitchLogFlushFn flush, SwitchLogPendingFn pending) {
  g_switch_log_sinks[slot].pending = pending;
  g_switch_log_sinks[slot].flush.store(flush, std::memory_order_release);
  static std::atomic<bool> s_started{false};
  if (!s_started.exchange(true)) {
    // FIX 190 (AI-assisted): NEVER detach a thread here. libnx's pthread_detach always returns
    // ENOSYS, so std::thread::detach() throws and the game quit at boot (_exit(1) right after
    // "locale initialized"). Keep the object and stop the thread at exit: it must be gone before the
    // launcher unmaps our code.
    static std::thread* s_thread = nullptr;
    s_thread = new std::thread(switch_log_writer_main);
    std::atexit([] {
      g_switch_log_writer_stop.store(true, std::memory_order_release);
      s_thread->join();
      for (auto& sink : g_switch_log_sinks) {
        if (const SwitchLogFlushFn flush = sink.flush.load(std::memory_order_acquire)) {
          flush(500);
        }
      }
    });
  }
}

#endif
