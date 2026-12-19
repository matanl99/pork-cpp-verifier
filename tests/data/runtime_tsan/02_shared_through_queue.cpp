// ctest corpus_runtime_tsan: a race that ThreadSanitizer sees only without
// optimization. 'keeps_copy' sends a std::shared_ptr<int> through a queue
// port and reads it while the receiver's thread writes it; pork rejects
// the message (STN-207), and the run under TSan warns (caught). At -O1 the
// read stays in a register and the run was quiet.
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
#include <thread>

#include <pork/run.hpp>
struct Counter final : ICounter {
  std::thread worker;
  void send(std::shared_ptr<int> p) override {
    worker = std::thread([p] {
      for (int i = 0; i < 1000; ++i) *p = i;
    });
  }
};
PORK_RUN_CASES({"keeps_copy", [] {
  Counter c;
  int r = keeps_copy(c);
  c.worker.join();
  return r >= 0 ? 0 : 1;
}})
#endif
