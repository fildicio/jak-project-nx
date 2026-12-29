#pragma once
/*!
 * FIX 222 (AI-assisted): one thread for slow file writing (saves, settings), so the game thread does
 * not wait for the SD card. On the Switch it runs on the 4th core (role "saver" in thread_plan.h).
 * Jobs run one at a time, in order. exec_runtime starts the thread: the game thread runs on GOAL
 * stacks and must not start one.
 */
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

class FileSaver {
 public:
  ~FileSaver() { stop(); }
  void start();
  //! Without a thread the job runs right here: a save must never get lost.
  void post(std::function<void()> job);
  //! Returns when every job posted so far is done.
  void wait_idle();
  //! Finishes all jobs and ends the thread.
  void stop();

 private:
  void run();
  std::mutex m_mutex;
  std::condition_variable m_wake, m_idle;
  std::deque<std::function<void()>> m_jobs;
  std::thread m_thread;
  bool m_running = false;  // a job is running now
  bool m_stop = false;
};

FileSaver& file_saver();
