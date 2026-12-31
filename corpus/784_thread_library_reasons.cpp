// The rest of the thread library gets the reason of STN-169, not a hint to
// trust it: a trust line would only claim what nothing checks, the sharing
// between threads (STN-79). The reasons of every thread rule are grouped
// as `threads` in --reasons-out (docs/reasons.md), also those of the loans
// of a task.
#include <atomic>
#include <barrier>
#include <future>
#include <latch>
#include <semaphore>

// rules: STN-169
// reasons: STN-169 threads
// expect: not-stone: parameter 'f' has type std::shared_future<int> & (threads are not supported (STN-169))
int shared_result(std::shared_future<int>& f) { return f.get(); }

// An atomic of another type than an integer or bool (STN-265).
// rules: STN-169
// reasons: STN-169 threads
// expect: not-stone: threads are not supported (STN-169)
double load(std::atomic<double>& a) { return a.load(); }

// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
void add_one(std::atomic<float>& a) { a.fetch_add(1.0F); }

// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
bool claim(std::atomic_flag& f) { return f.test_and_set(); }

// rules: STN-169
// expect: not-stone: local variable 'r' has type std::atomic_ref<int> (threads are not supported (STN-169))
int load_in_place(int& x) {
  std::atomic_ref<int> r(x);
  return r.load();
}

// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
void arrive(std::latch& l) { l.count_down(); }

// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
void give_back(std::counting_semaphore<4>& s) { s.release(); }

// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
void take(std::binary_semaphore& s) { s.acquire(); }

// rules: STN-169
// expect: not-stone: parameter 'b' has type std::barrier<> & (threads are not supported (STN-169))
void meet(std::barrier<>& b) { b.arrive_and_wait(); }

// rules: STN-190
// reasons: STN-190 threads
// expect: not-stone: calls std::async with a mutable lambda: the task would share its state (STN-190)
int mutable_task() {
  int n = 0;
  auto f = std::async(std::launch::async, [n]() mutable { return ++n; });
  return f.get();
}

// rules: STN-192
// reasons: STN-192 threads
// expect: not-stone: loans: changes 'v' while the task of 'f' may read 'v' (STN-192) (line 69)
int changes_while_read() {
  int v = 1;
  auto f = std::async(std::launch::async, [&v] { return v; });
  v = 2;
  return f.get();
}
