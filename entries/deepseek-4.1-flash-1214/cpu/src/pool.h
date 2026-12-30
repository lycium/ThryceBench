#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

// Persistent worker pool. parallelFor() participates from the calling thread
// and uses an atomic counter for dynamic load balancing. Nested calls are not
// supported (none are used).
class ThreadPool {
 public:
  explicit ThreadPool(int n = 0) {
    if (n <= 0) n = int(std::thread::hardware_concurrency());
    if (n < 1) n = 1;
    threads_ = n;
    for (int i = 1; i < n; ++i) workers_.emplace_back([this, i] { workerLoop(i); });
  }
  ~ThreadPool() {
    {
      std::lock_guard<std::mutex> lk(m_);
      stop_ = true;
      gen_++;
    }
    cvStart_.notify_all();
    for (auto& t : workers_) t.join();
  }
  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;
  int size() const { return threads_; }

  template <class F>
  void parallelFor(int count, F&& fn) {
    if (count <= 0) return;
    if (threads_ == 1 || count == 1) {
      for (int i = 0; i < count; ++i) fn(i);
      return;
    }
    {
      std::lock_guard<std::mutex> lk(m_);
      job_ = Job{static_cast<void*>(&fn), [](void* ctx, int i) { (*static_cast<F*>(ctx))(i); }, count, false};
      next_.store(0, std::memory_order_relaxed);
      remaining_.store(count, std::memory_order_relaxed);
      seen_ = 0;
      finished_ = 0;
      gen_++;
    }
    cvStart_.notify_all();
    runTasks();
    std::unique_lock<std::mutex> lk(m_);
    cvDone_.wait(lk, [&] {
      return remaining_.load(std::memory_order_acquire) == 0 && seen_ == int(workers_.size()) &&
             finished_ == int(workers_.size());
    });
  }

  // Runs fn(threadId) once on every thread in the pool (0 = calling thread).
  template <class F>
  void parallelRun(F&& fn) {
    if (threads_ == 1) {
      fn(0);
      return;
    }
    {
      std::lock_guard<std::mutex> lk(m_);
      job_ = Job{static_cast<void*>(&fn), [](void* ctx, int t) { (*static_cast<F*>(ctx))(t); }, threads_, true};
      remaining_.store(threads_, std::memory_order_relaxed);
      seen_ = 0;
      finished_ = 0;
      gen_++;
    }
    cvStart_.notify_all();
    fn(0);
    if (remaining_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      std::lock_guard<std::mutex> lk(m_);
      cvDone_.notify_all();
    }
    std::unique_lock<std::mutex> lk(m_);
    cvDone_.wait(lk, [&] {
      return remaining_.load(std::memory_order_acquire) == 0 && seen_ == int(workers_.size()) &&
             finished_ == int(workers_.size());
    });
  }

 private:
  struct Job {
    void* ctx;
    void (*fn)(void*, int);
    int count;
    bool fixed;
  };
  void runTasks() {
    const int count = job_.count;
    void* ctx = job_.ctx;
    auto fn = job_.fn;
    for (;;) {
      int i = next_.fetch_add(1, std::memory_order_relaxed);
      if (i >= count) break;
      fn(ctx, i);
      if (remaining_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        std::lock_guard<std::mutex> lk(m_);
        cvDone_.notify_all();
      }
    }
  }
  void finishTask() {
    if (remaining_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      std::lock_guard<std::mutex> lk(m_);
      cvDone_.notify_all();
    }
  }
  void workerLoop(int tid) {
    int myGen = 0;
    for (;;) {
      Job job;
      {
        std::unique_lock<std::mutex> lk(m_);
        cvStart_.wait(lk, [&] { return stop_ || gen_ != myGen; });
        if (stop_) return;
        myGen = gen_;
        job = job_;
        seen_++;
        cvDone_.notify_all();
      }
      if (job.fixed) {
        job.fn(job.ctx, tid);
        finishTask();
      } else {
        for (;;) {
          int i = next_.fetch_add(1, std::memory_order_relaxed);
          if (i >= job.count) break;
          job.fn(job.ctx, i);
          finishTask();
        }
      }
      {
        std::lock_guard<std::mutex> lk(m_);
        finished_++;
        cvDone_.notify_all();
      }
    }
  }

  int threads_ = 1;
  std::vector<std::thread> workers_;
  std::mutex m_;
  std::condition_variable cvStart_, cvDone_;
  Job job_{nullptr, nullptr, 0, false};
  std::atomic<int> next_{0};
  std::atomic<int> remaining_{0};
  int seen_ = 0;
  int finished_ = 0;
  int gen_ = 0;
  bool stop_ = false;
};
