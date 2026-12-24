// BRZ-15: the task of std::async and of a std::jthread is a call of the
// function it runs, where it starts, with copies of the arguments; std::ref
// passes the place itself. A deferred task may never run, so what it writes
// through std::ref is only maybe written.
// std-trust: builtin
#include <pork/annotations.hpp>
#include <functional>
#include <future>
#include <thread>

// rules: BRZ-15
// expect: stone
int half(int x) { return x / 2; }
// rules: BRZ-15
// expect: stone
void put(int& out, int v) { out = v; }
// rules: BRZ-15
// expect: stone
void put_if(int& out, int v, bool on) {
  if (on) out = v;
}

// Positive cases.
// rules: BRZ-15
// expect: bronze: assuming std::async
int by_function(int x, int unused) {
  PORK_DEPENDS_RESULT(x);
  auto f = std::async(std::launch::async, half, x);
  return f.get();
}

// rules: BRZ-15
// expect: bronze: assuming std::async
int default_policy(int x, int unused) {
  PORK_DEPENDS_RESULT(x);
  auto f = std::async(half, x);
  f.wait();
  return f.get();
}

// rules: BRZ-15
// expect: bronze: assuming type std::jthread
int thread_ref(int x, bool on, int unused) {
  PORK_DEPENDS_RESULT(x, on);
  int out = 0;
  {
    std::jthread t(put_if, std::ref(out), x, on);
  }
  return out;
}

// rules: BRZ-15
// expect: bronze: assuming type std::jthread
int thread_lambda(int x, int factor, int unused) {
  PORK_DEPENDS_RESULT(x, factor);
  int out = 0;
  {
    std::jthread t([&out, x, factor] { out = x * factor; });
  }
  return out;
}

// A deferred task may never run: its write through std::ref is only maybe,
// so the old value of out still counts.
// rules: BRZ-15
// expect: bronze: assuming std::async
int deferred_ref(int x, int old) {
  PORK_DEPENDS_RESULT(x, old);
  int out = old;
  {
    auto f = std::async(std::launch::deferred, put, std::ref(out), x);
  }
  return out;
}

// Copy initialization from a temporary starts the task once, as the
// direct form does: put always writes out, so only its initialisation has
// no effect, not the task. (A std::async task that writes through std::ref
// only maybe writes, so there no note is due either way.)
// rules: BRZ-7, BRZ-15
// expect: stone: assuming type std::jthread
int copy_init_thread(int x) {
  // expect-warning: the initialisation of 'out' has no effect
  int out = 0;
  {
    auto t = std::jthread(put, std::ref(out), x);
  }
  return out;
}

// rules: BRZ-7, BRZ-15
// expect: stone: assuming type std::jthread
int typed_copy_init_thread(int x) {
  // expect-warning: the initialisation of 'out' has no effect
  int out = 0;
  {
    std::jthread t = std::jthread(put, std::ref(out), x);
  }
  return out;
}

// rules: BRZ-15
// expect: bronze: assuming std::async
int copy_init_async(int x, int unused) {
  PORK_DEPENDS_RESULT(x);
  int out = 0;
  auto f = std::async(std::launch::async, put, std::ref(out), x);
  f.get();
  return out;
}

// Negative cases: each requirement leaves out what the result depends on.
// rules: BRZ-15
// expect: stone: not bronze: the result depends on x, which PORK_DEPENDS does not allow
// expect-violation
int missing_x(int x, int unused) {
  PORK_DEPENDS_RESULT(unused);
  auto f = std::async(std::launch::async, half, x);
  return f.get();
}

// rules: BRZ-15
// expect: stone: not bronze: the result depends on factor, which PORK_DEPENDS does not allow
// expect-violation
int missing_factor(int x, int factor) {
  PORK_DEPENDS_RESULT(x);
  int out = 0;
  {
    std::jthread t([&out, x, factor] { out = x * factor; });
  }
  return out;
}

// rules: BRZ-15
// expect: stone: not bronze: the result depends on on, which PORK_DEPENDS does not allow
// expect-violation
int missing_flag(int x, bool on) {
  PORK_DEPENDS_RESULT(x);
  int out = 0;
  {
    std::jthread t(put_if, std::ref(out), x, on);
  }
  return out;
}

// rules: BRZ-15
// expect: stone: not bronze: the result depends on old, which PORK_DEPENDS does not allow
// expect-violation
int missing_old(int x, int old) {
  PORK_DEPENDS_RESULT(x);
  int out = old;
  {
    auto f = std::async(std::launch::deferred, put, std::ref(out), x);
  }
  return out;
}
