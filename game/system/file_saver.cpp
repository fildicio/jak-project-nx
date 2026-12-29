#include "file_saver.h"

#include <exception>
#include <system_error>

#include "common/log/log.h"

#if defined(__SWITCH__)
#include "game/switch/platform.h"
#endif

namespace {
void run_job(const std::function<void()>& job) {
  try {
    job();
  } catch (std::exception& e) {
    lg::error("[saver] job failed: {}", e.what());
  }
}
}  // namespace

void FileSaver::start() {
  std::lock_guard<std::mutex> lk(m_mutex);
  if (m_thread.joinable()) {
    return;
  }
  m_stop = false;
  try {
    m_thread = std::thread(&FileSaver::run, this);
  } catch (std::system_error& e) {
    lg::error("[saver] no thread, files are written by the game thread: {}", e.what());
  }
}

void FileSaver::post(std::function<void()> job) {
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (!m_thread.joinable() || m_stop) {
      run_job(job);
      return;
    }
    m_jobs.push_back(std::move(job));
  }
  m_wake.notify_one();
}

void FileSaver::wait_idle() {
  std::unique_lock<std::mutex> lk(m_mutex);
  m_idle.wait(lk, [&] { return m_jobs.empty() && !m_running; });
}

void FileSaver::stop() {
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_stop = true;
  }
  m_wake.notify_all();
  if (m_thread.joinable()) {
    m_thread.join();
  }
}

void FileSaver::run() {
#if defined(__SWITCH__)
  switch_platform::switch_pin_current_thread("saver", 2);
#endif
  std::unique_lock<std::mutex> lk(m_mutex);
  while (true) {
    m_wake.wait(lk, [&] { return m_stop || !m_jobs.empty(); });
    if (m_jobs.empty()) {
      return;  // stop, and nothing left to write
    }
    auto job = std::move(m_jobs.front());
    m_jobs.pop_front();
    m_running = true;
    lk.unlock();
    run_job(job);
    job = nullptr;
    lk.lock();
    m_running = false;
    m_idle.notify_all();
  }
}

FileSaver& file_saver() {
  static FileSaver worker;
  return worker;
}
