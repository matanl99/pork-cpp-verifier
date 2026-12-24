// The thread rules, forms the rules allow and messages that say what the
// rule checks: wait() on a local future (STN-192 (b)), size() of a span while
// a part of it is lent (STN-205 (a)), a loan that only reads through a
// reference or view (STN-192), and the program's copy constructor that a
// std::jthread's constructor runs (STN-206). The execution policies are in
// 737.
// std-trust: builtin
#include <array>
#include <functional>
#include <future>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// rules: STN-208
// expect: stone
void bump(int& n) {
  n = n > 1000 ? 0 : n + 1;
}

// rules: STN-192
// expect: stone
int peek(const int& n) {
  return n;
}

// rules: STN-205
// expect: stone: assuming
void fill(std::span<int> part, int k) {
  for (int& x : part) x = k;
}

// rules: STN-192
// expect: stone: assuming
long length(std::string_view v) {
  return static_cast<long>(v.size());
}

// rules: STN-206
// expect: stone: assuming
void append(std::string& s) {
  s.push_back('x');
}

// wait() ends the loans; get() after it still has the result.
// rules: STN-208, STN-192
// expect: stone: assuming std::async, std::future::get, std::future::wait, std::ref
int wait_then_get() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  f.wait();
  f.get();
  return a;
}

// rules: STN-208, STN-192
// expect: stone: assuming std::async, std::future::wait, std::ref
void wait_only() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  f.wait();
}

// rules: STN-208, STN-192
// expect: stone: assuming std::async, std::future::valid, std::ref
bool valid_only() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  return f.valid();
}

// wait() returns when the task has ended: its loans end there (STN-192).
// rules: STN-208
// expect: stone: assuming std::async, std::future::wait, std::ref
int write_after_wait() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  f.wait();
  a = 2;
  return a;
}

// rules: STN-205
// expect: stone: assuming
int size_while_part_lent() {
  std::array<int, 4> a{};
  std::span<int> s(a);
  auto f = std::async(std::launch::async, fill, s.first(2), 1);
  int n = static_cast<int>(s.size());
  f.get();
  return n;
}

// rules: STN-205
// expect: not-stone: calls std::async with the argument s.first(2), a std::span that the task may write through: only a constant part (first, last, subspan) of a span of a std::array or array, made from it and only read (STN-205)
int element_while_part_lent() {
  std::array<int, 4> a{};
  std::span<int> s(a);
  auto f = std::async(std::launch::async, fill, s.first(2), 1);
  int n = s[3];
  f.get();
  return n;
}

// rules: STN-192
// expect: not-stone: changes 'a' while the task of 'f' may read 'a' (STN-192)
int cref_through_reference() {
  int a = 0;
  int& r = a;
  auto f = std::async(std::launch::async, peek, std::cref(r));
  a = 3;
  return f.get();
}

// rules: STN-192, STN-206
// expect: not-stone: changes 's' while the task of 'f' may read 's[*]' (STN-192)
long view_then_thread_writes() {
  std::string s = "abc";
  std::string_view v = s;
  auto f = std::async(std::launch::async, length, v);
  std::jthread t(append, std::ref(s));
  return f.get();
}

struct Counted {
  int v = 0;
  // rules: STN-206
  // expect: stone
  Counted() = default;
  // rules: STN-206
  // expect: stone
  Counted(const Counted& o) : v(o.v > 1000 ? 0 : o.v + 1) {}
};

// rules: STN-206
// expect: stone
int take_counted(Counted c) {
  return c.v;
}

// The constructor copies c in the calling thread and again in the thread.
// rules: STN-206
// expect: stone: assuming type std::jthread
int thread_copies() {
  // expect-warning: the initialisation of 'c' has no effect
  Counted c;
  // expect-warning: the task of 'std::jthread' has no effect
  std::jthread t(take_counted, c);
  return 0;
}

int g_hits = 0;

// rules: STN-190
// expect: not-stone: uses variable 'g_hits' with static storage
int hit() {
  g_hits = g_hits + 1;
  return g_hits;
}

struct Logged {
  int v = 0;
  // rules: STN-190
  // expect: stone
  Logged() = default;
  // rules: STN-190
  // expect: not-stone: calls non-stone 'hit'
  Logged(const Logged& o) : v(o.v + hit()) {}
};

// rules: STN-206
// expect: stone
int take_logged(Logged c) {
  return c.v;
}

// rules: STN-206, STN-190
// expect: not-stone: starts a std::jthread with 'take_logged' (whose thread runs 'Logged::Logged'), which runs in another thread and calls 'hit', which is not stone (STN-190)
int thread_copies_logged() {
  Logged c;
  std::jthread t(take_logged, c);
  return 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"wait_then_get", [] { return wait_then_get() == 1 ? 0 : 1; }},
               {"wait_only", [] { wait_only(); return 0; }},
               {"valid_only", [] { return valid_only() ? 0 : 1; }},
               {"write_after_wait", [] { return write_after_wait() == 2 ? 0 : 1; }},
               {"size_while_part_lent", [] { return size_while_part_lent() == 4 ? 0 : 1; }},
               {"element_while_part_lent", [] { return element_while_part_lent() >= 0 ? 0 : 1; }},
               {"cref_through_reference", [] { return cref_through_reference() >= 0 ? 0 : 1; }},
               {"view_then_thread_writes", [] { return view_then_thread_writes() >= 0 ? 0 : 1; }},
               {"thread_copies", [] { return thread_copies(); }})
#endif
