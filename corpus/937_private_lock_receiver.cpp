// std-trust: builtin
#include <mutex>
#include <memory>
#include <thread>
class Counter {
  std::mutex m;
  int n = 0;
  // rules: STN-238
  // expect: stone
  void write() { ++n; }
public:
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  void inc() { std::scoped_lock lock(m); write(); }
  // rules: STN-238
  // expect: not-stone: calls private helper
  static void unsafe(Counter& c) { c.write(); }
  // rules: STN-238
  // expect: not-stone: calls private helper
  void peer(Counter& c) { std::scoped_lock lock(m); c.write(); }
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  static void safe(Counter& c) { c.inc(); }
};
// rules: STN-238
// expect: not-stone
void worker(std::shared_ptr<Counter> c) { Counter::unsafe(*c); }
// rules: STN-238
// expect: not-stone
void two_threads() {
  auto p = std::make_shared<Counter>();
  std::jthread a(worker, p);
  std::jthread b(worker, p);
}
