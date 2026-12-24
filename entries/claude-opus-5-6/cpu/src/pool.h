// Persistent thread pool: dynamic index scheduling, workers spin briefly between passes then sleep.
#pragma once
#include <atomic>
#include <thread>
#include <vector>
#if defined(__x86_64__)
#include <immintrin.h>
inline void cpuRelax() { _mm_pause(); }
#else
inline void cpuRelax() { std::this_thread::yield(); }
#endif

class Pool {
 public:
  explicit Pool(int threads = 0) {
    const int n = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
    for (int i = 1; i < n; ++i) workers_.emplace_back([this, i] { work(i); });
  }
  ~Pool() {
    quit_ = true;
    generation_.fetch_add(1); generation_.notify_all();
    for (auto& t : workers_) t.join();
  }
  int size() const { return int(workers_.size()) + 1; }
  template <class Fn> void run(int count, Fn&& fn, int limit = 1 << 20) {
    fn_ = [](void* c, int i) { (*static_cast<std::remove_reference_t<Fn>*>(c))(i); };
    ctx_ = &fn; count_ = count; limit_ = limit;
    next_.store(0, std::memory_order_relaxed);
    busy_.store(int(workers_.size()), std::memory_order_relaxed);
    generation_.fetch_add(1, std::memory_order_release); generation_.notify_all();
    drain();
    while (busy_.load(std::memory_order_acquire)) cpuRelax();
  }

 private:
  void drain() { for (int i; (i = next_.fetch_add(1, std::memory_order_relaxed)) < count_;) fn_(ctx_, i); }
  void work(int index) {
    unsigned seen = 0;
    for (;;) {
      for (int s = 0; s < 4000 && generation_.load(std::memory_order_acquire) == seen; ++s) cpuRelax();
      generation_.wait(seen, std::memory_order_acquire);
      ++seen;
      if (quit_) return;
      if (index < limit_) drain();
      busy_.fetch_sub(1, std::memory_order_release);
    }
  }
  std::vector<std::thread> workers_;
  void (*fn_)(void*, int) = nullptr;
  void* ctx_ = nullptr;
  int count_ = 0, limit_ = 0;
  alignas(64) std::atomic<int> next_{0};
  alignas(64) std::atomic<int> busy_{0};
  alignas(64) std::atomic<unsigned> generation_{0};
  std::atomic<bool> quit_{false};
};
