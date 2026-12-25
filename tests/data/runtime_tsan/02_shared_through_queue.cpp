// ctest corpus_runtime_tsan: 'keeps_copy' sends a std::shared_ptr<int>
// through a queue port and reads it while the receiver's thread writes it;
// pork rejects the message (STN-207), and the run under TSan warns
// (caught). The receiver below makes the warning independent of the
// schedule: with a thread that could end before the read, a loaded machine
// gave a quiet run about three times in four.
// std-trust: builtin
#include <memory>

#include <pork/annotations.hpp>

class PORK_QUEUE ICounter {
 public:
  virtual ~ICounter() = default;
  virtual void send(std::shared_ptr<int> p) = 0;
};

int keeps_copy(ICounter& q) {
  auto p = std::make_shared<int>(0);
  q.send(p);
  int seen = 0;
  for (int i = 0; i < 1000; ++i) seen = *p > seen ? *p : seen;
  return seen;
}

#ifdef PORK_RUN
#include <atomic>
#include <thread>

#include <pork/run.hpp>
// The receiver writes before send returns, and lives until keeps_copy has
// read: both accesses are then in ThreadSanitizer's history on every
// schedule. The flags are relaxed, so they order nothing for the
// sanitizer: the race stays a race.
struct Counter final : ICounter {
  std::thread worker;
  std::atomic<bool> written{false}, done{false};
  void send(std::shared_ptr<int> p) override {
    worker = std::thread([this, p] {
      for (int i = 0; i < 1000; ++i) *p = i;
      written.store(true, std::memory_order_relaxed);
      while (!done.load(std::memory_order_relaxed)) std::this_thread::yield();
    });
    while (!written.load(std::memory_order_relaxed)) std::this_thread::yield();
  }
};
PORK_RUN_CASES({"keeps_copy", [] {
  Counter c;
  int r = keeps_copy(c);
  c.done.store(true, std::memory_order_relaxed);
  c.worker.join();
  return r >= 0 ? 0 : 1;
}})
#endif
