#pragma once
/*!
 * FIX 221 (AI-assisted): spread independent work of the loader thread over a few helper threads.
 * On the Switch the helpers have the lowest priority, so they only use time the game leaves free.
 * The threads are made once, at boot, and sleep between loads: the console has almost no memory left
 * for new thread stacks later on (FIX 34c, 71b: starting one during a load killed the game).
 * Pure C++, host tested.
 */
#include <algorithm>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace parallel_jobs {
struct Job {
  size_t size = 0;  // the biggest start first
  std::function<void()> run;
};

class Helpers {
 public:
  Helpers() = default;
  Helpers(const Helpers&) = delete;
  Helpers& operator=(const Helpers&) = delete;
  ~Helpers() {
    {
      std::lock_guard<std::mutex> lk(m_mutex);
      m_stop = true;
    }
    m_wake.notify_all();
    for (auto& t : m_threads) {
      t.join();
    }
  }

  /*! Call at boot. on_start = called first on each helper. Fewer threads than asked is fine. */
  void start(int count, const std::function<void()>& on_start = {}) {
    for (int i = 0; i < count; i++) {
      try {
        m_threads.emplace_back([this, on_start]() {
          if (on_start) {
            on_start();
          }
          std::unique_lock<std::mutex> lk(m_mutex);
          while (true) {
            m_wake.wait(lk, [this] { return m_stop || m_next < m_jobs.size(); });
            if (m_stop) {
              return;
            }
            run_one(lk);
          }
        });
      } catch (std::system_error&) {
        break;
      }
    }
  }

  int count() const { return (int)m_threads.size(); }

  /*! Runs every job once (the caller works too) and returns when all are done. One caller at a time. */
  void run_all(std::vector<Job> jobs) {
    std::stable_sort(jobs.begin(), jobs.end(),
                     [](const Job& a, const Job& b) { return a.size > b.size; });
    std::unique_lock<std::mutex> lk(m_mutex);
    m_jobs = std::move(jobs);
    m_next = 0;
    m_open = m_jobs.size();
    m_error = nullptr;
    m_wake.notify_all();
    while (m_next < m_jobs.size()) {
      run_one(lk);
    }
    m_done.wait(lk, [this] { return m_open == 0; });
    m_jobs.clear();
    m_next = 0;
    if (m_error) {
      std::rethrow_exception(std::exchange(m_error, nullptr));
    }
  }

 private:
  void run_one(std::unique_lock<std::mutex>& lk) {
    const Job& job = m_jobs[m_next++];
    lk.unlock();
    std::exception_ptr error;
    try {
      job.run();
    } catch (...) {
      error = std::current_exception();
    }
    lk.lock();
    if (error && !m_error) {
      m_error = error;
    }
    if (--m_open == 0) {
      m_done.notify_all();
    }
  }

  std::vector<std::thread> m_threads;
  std::mutex m_mutex;
  std::condition_variable m_wake, m_done;
  std::vector<Job> m_jobs;
  size_t m_next = 0;  // first job nobody has taken
  size_t m_open = 0;  // jobs not finished yet
  std::exception_ptr m_error;
  bool m_stop = false;
};
}  // namespace parallel_jobs
