#pragma once
/*!
 * FIX 184 (AI-assisted): double buffer for the SD-card logs.
 *
 * The logs were buffered (FIX 40), but every 2 s the thread that happened to log next wrote the
 * whole buffer to the card and waited for it. With per-frame render logging that was nearly always
 * the render thread: about 5 missed frames every 10 s. Now game threads only copy text into memory
 * and a background thread does the card I/O (see log_writer.h).
 *
 * No platform calls in here, so the host tests can run it.
 */
#include <cstdio>
#include <cstring>
#include <mutex>

class SwitchLogBuffer {
 public:
  static constexpr int kBytes = 64 * 1024;

  explicit SwitchLogBuffer(const char* tag) : m_tag(tag) {}

  //! Any thread. Never waits for the card. Text that does not fit is counted and dropped.
  void append(const char* text, int n) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_len + n > kBytes) {
      m_dropped++;
      return;
    }
    memcpy(m_buf[m_front] + m_len, text, n);
    m_len += n;
  }

  int pending() {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_len;
  }

  //! Hand out the pending text and continue in the other half. The returned text stays valid until
  //! the next take(): callers must hold the filesystem lock from take() until it is written.
  const char* take(int* n) {
    std::lock_guard<std::mutex> lk(m_mtx);
    const char* out = m_buf[m_front];
    *n = m_len;
    m_front ^= 1;
    m_len = 0;
    if (m_dropped > 0) {
      m_len = snprintf(m_buf[m_front], 96, "[%s] %d lines dropped (buffer full)\n", m_tag,
                       m_dropped);
      m_dropped = 0;
    }
    return out;
  }

 private:
  const char* m_tag;
  std::mutex m_mtx;
  char m_buf[2][kBytes];
  int m_front = 0;
  int m_len = 0;
  int m_dropped = 0;
};
