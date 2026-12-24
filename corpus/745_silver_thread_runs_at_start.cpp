// pork-args: --silver
// std-trust: builtin
//
// SLV-159: `std::jthread t(f, args...)` with a function of the program is the
// call f(args...) where it starts, as a task of std::async is: what the
// thread writes through std::ref or a part of an array is there after
// join(), and f's precondition and throws are checked as for a call. join()
// throws std::system_error on a thread that is not joinable. A part of an
// array (STN-205) is also an argument of a std::async task. A function that
// takes a std::stop_token gets one that carries nothing (777).

#include <array>
#include <cassert>
#include <functional>
#include <future>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <thread>
#include <pork/annotations.hpp>

// rules: SLV-159
// expect: silver
void store(int& level) { level = 120; }

// rules: SLV-159
// expect: silver: assuming
void paint(std::span<int> tile) {
  for (int& x : tile) x = 7;
}

// rules: SLV-159
// expect: silver
void scale(int& level, int by) {
  PORK_PRE(by >= 0 && by <= 10);
  PORK_PRE(level >= 0 && level <= 1000);
  level = level * by;
}

// rules: SLV-159
// expect: stone: not silver: throw std::invalid_argument is reachable
void checked_store(int& level) {
  if (level == 0) throw std::invalid_argument("level");
  level = 7;
}

// rules: SLV-159
// expect: silver: assuming
void watch(std::stop_token stop, int& level) {
  if (!stop.stop_requested()) level = 1;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'level == 0'
int stored_stale() {
  // expect-warning: the initialisation of 'level' has no effect
  int level = 0;
  std::jthread t(store, std::ref(level));
  t.join();
  assert(level == 0);
  return level;
}

// rules: SLV-159
// expect: silver: assuming std::jthread::join
int stored_written() {
  // expect-warning: the initialisation of 'level' has no effect
  int level = 0;
  std::jthread t(store, std::ref(level));
  t.join();
  assert(level == 120);
  return level;
}

// rules: SLV-159
// expect: silver: assuming std::jthread::join, std::jthread::joinable
int joined_when_joinable() {
  // expect-warning: the initialisation of 'level' has no effect
  int level = 0;
  std::jthread t(store, std::ref(level));
  if (t.joinable()) t.join();
  assert(level == 120);
  return level;
}

// The destructor joins at the end of the block.
// rules: SLV-159
// expect: silver: assuming type std::jthread
int joined_by_scope() {
  // expect-warning: the initialisation of 'level' has no effect
  int level = 0;
  {
    std::jthread t(store, std::ref(level));
  }
  assert(level == 120);
  return level;
}

// rules: SLV-159
// expect: stone: not silver: std::jthread::join throws std::system_error: the thread is not joinable
int joined_twice() {
  // expect-warning: the initialisation of 'level' has no effect
  int level = 0;
  std::jthread t(store, std::ref(level));
  t.join();
  t.join();
  return level;
}

// rules: SLV-159
// expect: stone: not silver: precondition of 'scale'
int precondition_at_start(int by) {
  int level = 10;
  std::jthread t(scale, std::ref(level), by);
  t.join();
  return level;
}

// rules: SLV-159
// expect: silver: assuming std::jthread::join
int precondition_met(int by) {
  PORK_PRE(by >= 0 && by <= 10);
  int level = 10;
  std::jthread t(scale, std::ref(level), by);
  t.join();
  assert(level == 10 * by);
  return level;
}

// rules: SLV-159
// expect: stone: not silver: throw std::invalid_argument is reachable
int thread_throws() {
  int level = 0;
  std::jthread t(checked_store, std::ref(level));
  t.join();
  return level;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'pixels[15] == 0'
int painted_stale() {
  std::array<int, 16> pixels{};
  std::span<int> s(pixels);
  std::jthread a(paint, s.first(8));
  std::jthread b(paint, s.last(8));
  a.join();
  b.join();
  assert(pixels[15] == 0);
  return pixels[0];
}

// rules: SLV-159
// expect: silver: assuming std::array::operator[], std::jthread::join
int painted_threads() {
  std::array<int, 16> pixels{};
  std::span<int> s(pixels);
  std::jthread a(paint, s.first(8));
  std::jthread b(paint, s.last(8));
  a.join();
  b.join();
  assert(pixels[0] == 7 && pixels[7] == 7 && pixels[8] == 7 && pixels[15] == 7);
  return pixels[0];
}

// rules: SLV-159
// expect: silver: assuming std::array::operator[], std::async
int painted_tasks() {
  std::array<int, 16> pixels{};
  std::span<int> s(pixels);
  auto a = std::async(std::launch::async, paint, s.first(8));
  auto b = std::async(std::launch::async, paint, s.last(8));
  a.get();
  b.get();
  assert(pixels[0] == 7 && pixels[15] == 7);
  return pixels[0];
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int stop_token_thread() {
  int level = 0;
  std::jthread t(watch, std::ref(level));
  t.join();
  return level;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"stored_written", [] { return stored_written() == 120 ? 0 : 1; }},
               {"joined_when_joinable", [] { return joined_when_joinable() == 120 ? 0 : 1; }},
               {"joined_by_scope", [] { return joined_by_scope() == 120 ? 0 : 1; }},
               {"precondition_met", [] { return precondition_met(3) == 30 ? 0 : 1; }},
               {"painted_threads", [] { return painted_threads() == 7 ? 0 : 1; }},
               {"painted_tasks", [] { return painted_tasks() == 7 ? 0 : 1; }},
               {"stop_token_thread", [] { return stop_token_thread() == 1 ? 0 : 1; }})
#endif
