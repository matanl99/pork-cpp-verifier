// pork-args: --silver
//
// The initializer forms of a task (SLV-159, STN-206): a std::future in
// braces from std::async, and `auto t = std::jthread(f, args...)`, whose
// temporary is t itself (no move). A jthread from another one is still a
// move.

#include <functional>
#include <future>
#include <thread>

namespace task_forms {

// rules: SLV-159
// expect: silver
int run(int x) { return x; }
// rules: SLV-159
// expect: silver
void worker(int& x) { x = 42; }

// rules: SLV-159
// expect: silver: assuming std::async, std::future::get
int task_braces() {
  std::future<int> f{std::async(std::launch::deferred, run, 42)};
  return f.get();
}

// rules: STN-206, SLV-159
// expect: silver: assuming std::jthread::join
int thread_init() {
  // expect-warning: the initialisation of 'x' has no effect
  int x = 0;
  auto t = std::jthread(worker, std::ref(x));
  t.join();
  return x;
}

// rules: STN-206
// expect: not-stone: does not start a thread of its own
void thread_moved() {
  int x = 0;
  auto t = std::jthread(std::jthread(worker, std::ref(x)));
  t.join();
}

}  // namespace task_forms
