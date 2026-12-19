// pork-args: --silver
// std-trust: builtin
//
// SLV-159: a lambda expression as the task of std::async or a std::jthread
// is called where the task starts, as `[...]{...}(args)` is (STN-147): a
// capture by reference is written by then, a capture by value keeps its
// value from the start, and what the body calls is checked as for a call.

#include <cassert>
#include <future>
#include <thread>
#include <pork/annotations.hpp>

// rules: SLV-159
// expect: silver
int portion(int parts) {
  PORK_PRE(parts != 0);
  return 360 / parts;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'speed == 0'
int captured_stale() {
  int speed = 0;
  auto task = std::async([&speed] { speed = 30; });
  task.get();
  assert(speed == 0);
  return speed;
}

// rules: SLV-159
// expect: silver: assuming std::async
int captured_written() {
  int speed = 0;
  auto task = std::async([&speed] { speed = 30; });
  task.get();
  assert(speed == 30);
  return speed;
}

// rules: SLV-159
// expect: silver: assuming std::async
int copied_at_start() {
  int start = 10;
  auto task = std::async(std::launch::deferred, [start] { return start * 3; });
  start = 1;
  int tripled = task.get();
  assert(tripled == 30);
  return tripled + start;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'gap == 4'
int with_arguments() {
  auto task = std::async([](int high, int low) { return high - low; }, 9, 4);
  int gap = task.get();
  assert(gap == 4);
  return gap;
}

// rules: SLV-159
// expect: stone: not silver: precondition of 'portion'
int portion_of_none() {
  auto task = std::async([] { return portion(0); });
  return task.get();
}

// rules: SLV-159
// expect: stone: not silver: arithmetic overflow on signed +
int past_the_top() {
  int top = 2147483647;
  auto task = std::async([&top] { return top + 1; });
  return task.get();
}

// rules: SLV-159
// expect: stone: not silver: assertion 'speed == 0'
int thread_stale() {
  int speed = 0;
  std::jthread worker([&speed] { speed = 50; });
  worker.join();
  assert(speed == 0);
  return speed;
}

// rules: SLV-159
// expect: silver: std::jthread
int thread_at_block_end() {
  int speed = 0;
  {
    std::jthread worker([&speed](int value) { speed = value; }, 50);
  }
  assert(speed == 50);
  return speed;
}
