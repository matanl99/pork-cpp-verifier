// STN-206: a local `std::jthread t(f, args...);` starts a thread that is
// joined at the end of t's block, or by t.join(). f and the arguments are
// checked as for std::async (STN-190, STN-192, STN-205); std::ref lends the
// thread an object to write. Until the thread is joined, the function uses
// nothing it writes and changes nothing it reads. t is only joined, asked
// whether joinable, or asked to stop.
// std-trust: builtin
#include <array>
#include <functional>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

// rules: STN-206
// expect: stone
void bump(int& x) {
  x = x + 1 > 1000 ? 0 : x + 1;
}

// rules: STN-206
// expect: stone: assuming
long sum(const std::vector<int>& v) {
  long t = 0;
  for (int x : v) t += x % 100;
  return t;
}

// rules: STN-206
// expect: stone: assuming
void fill(std::span<int> s, int k) {
  for (int& x : s) x = k;
}

// rules: STN-206
// expect: stone
void idle(int k) {
  (void)k;
}

// Only values.
// rules: STN-206
// expect: stone: assuming type std::jthread
void values_only() {
  // expect-warning: the task of 'std::jthread' has no effect
  std::jthread t(idle, 3);
}

// The thread writes a; the block's end joins it before a is read.
// rules: STN-206
// expect: stone: assuming type std::jthread
int write_then_read() {
  int a = 0;
  {
    std::jthread t(bump, std::ref(a));
  }
  return a;
}

// Both threads read v.
// rules: STN-206, STN-192
// expect: stone: assuming
long read_both(const std::vector<int>& v) {
  long r = 0;
  {
    std::jthread t([](const std::vector<int>& w) { (void)sum(w); }, std::cref(v));
    r = sum(v);
  }
  return r;
}

// join() ends the loans; a second join() throws.
// rules: STN-206
// expect: stone: throws std::system_error
int joined(bool stop) {
  int a = 0;
  {
    std::jthread t(bump, std::ref(a));
    if (stop) t.request_stop();
    t.join();
    a = a + 1;
  }
  return a;
}

// Joined on one path only: on the other the thread may still write a.
// rules: STN-206
// expect: not-stone: uses 'a' while the task of 't' may write 'a' (STN-206)
int joined_on_one_path(bool wait) {
  int a = 0;
  {
    std::jthread t(bump, std::ref(a));
    if (wait) t.join();
    a = a + 1;
  }
  return a;
}

// Disjoint parts of an array, one per thread.
// rules: STN-206, STN-205
// expect: stone: assuming
int halves() {
  std::array<int, 8> a{};
  std::span<int> s(a);
  {
    std::jthread t1(fill, s.first(4), 1);
    std::jthread t2(fill, s.last(4), 2);
  }
  return a[0] + a[7];
}

// A thread per round, joined at the end of each.
// rules: STN-206
// expect: stone: assuming type std::jthread
int rounds() {
  int a = 0;
  for (int i = 0; i < 3; ++i) {
    std::jthread t(bump, std::ref(a));
  }
  return a;
}

// rules: STN-206
// expect: not-stone: uses 'a' while the task of 't' may write 'a' (STN-206)
int read_while_writing() {
  int a = 0;
  std::jthread t(bump, std::ref(a));
  return a;
}

// rules: STN-206
// expect: not-stone: uses 'a' while the task of 't1' may write 'a' (STN-206)
void two_writers() {
  int a = 0;
  std::jthread t1(bump, std::ref(a));
  std::jthread t2(bump, std::ref(a));
}

// rules: STN-206, STN-192
// expect: not-stone: changes 'v[*]' while the task of 't' may read 'v' (STN-192)
void write_while_reading() {
  std::vector<int> v(10, 3);
  std::jthread t([](const std::vector<int>& w) { (void)sum(w); }, std::cref(v));
  v[0] = 1;
}

// rules: STN-206
// expect: not-stone: is used other than by join(), joinable() or request_stop(): its thread may outlive what it borrows (STN-206)
void detached() {
  int a = 0;
  std::jthread t(bump, std::ref(a));
  t.detach();
}

// rules: STN-206
// expect: not-stone: is used other than by join(), joinable() or request_stop()
void moved_away() {
  int a = 0;
  std::jthread t(bump, std::ref(a));
  std::jthread u(std::move(t));
}

// rules: STN-206
// expect: not-stone: does not start a thread of its own: only `std::jthread t(f, args...);` (STN-206)
void assigned_later() {
  std::jthread out;
  int a = 0;
  out = std::jthread(bump, std::ref(a));
}

// rules: STN-206
// expect: not-stone: return type std::jthread (threads are not supported (STN-169))
std::jthread returned(int k) {
  std::jthread t(idle, k);
  return t;
}

// rules: STN-206
// expect: not-stone: 't' borrows a temporary for its task, which may still read it after the full-expression
void temporary() {
  std::jthread t([](std::span<const int> s) { (void)s.size(); }, std::span<const int>(std::vector<int>(4, 1)));
}

int counter = 0;
// rules: STN-206
// expect: not-stone: uses variable 'counter' with static storage
void touch_counter() {
  counter = 1;
}

// rules: STN-206, STN-190
// expect: not-stone: starts a std::jthread with 'touch_counter', which runs in another thread and is not stone (STN-190)
void shares_a_global() {
  std::jthread t(touch_counter);
}

// rules: STN-206, STN-190, STN-209
// expect: stone: assuming
int captures_by_reference() {
  int a = 0;
  {
    std::jthread t([&a] { bump(a); });
  }
  return a;
}

// std::thread is not joined by its destructor: still rejected.
// rules: STN-169
// expect: not-stone: local variable 't' has type std::thread (threads are not supported (STN-169); a local std::jthread, whose destructor joins, is (STN-206))
int plain_thread() {
  int a = 0;
  std::thread t(bump, std::ref(a));
  t.join();
  return a;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"write_then_read", [] { return write_then_read() == 1 ? 0 : 1; }},
               {"read_both", [] { std::vector<int> v(4, 3); return read_both(v) == 12 ? 0 : 1; }},
               {"joined", [] { return joined(false) == 2 ? 0 : 1; }},
               {"halves", [] { return halves() == 3 ? 0 : 1; }},
               {"rounds", [] { return rounds() == 3 ? 0 : 1; }})
#endif
