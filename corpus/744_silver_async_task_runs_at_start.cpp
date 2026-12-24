// pork-args: --silver
// std-trust: builtin
//
// SLV-159: `auto t = std::async(policy, f, args...)` with a function of the
// program is the call f(args...) where it starts: what the task writes
// through std::ref is there after get(), the result is f's, a copied
// argument keeps its value from the start, and f's precondition and throws
// are checked as for a call. get() and wait() require valid().

#include <cassert>
#include <functional>
#include <future>
#include <stdexcept>
#include <pork/annotations.hpp>

// rules: SLV-159
// expect: silver
void store(int& level) { level = 120; }

// rules: SLV-159
// expect: silver
int halve(int amount) { return amount / 2; }

// rules: SLV-159
// expect: silver
int share(int parts) {
  PORK_PRE(parts != 0);
  return 600 / parts;
}

// rules: SLV-159
// expect: stone: not silver: throw std::invalid_argument is reachable
void checked_store(int& level) {
  if (level == 0) throw std::invalid_argument("level");
  level = 7;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'level == 0'
int stored_stale() {
  int level = 0;
  auto task = std::async(std::launch::async, store, std::ref(level));
  task.get();
  assert(level == 0);
  return level;
}

// rules: SLV-159
// expect: silver: assuming std::async
int stored_written() {
  int level = 0;
  auto task = std::async(std::launch::async, store, std::ref(level));
  task.get();
  assert(level == 120);
  return level;
}

// rules: SLV-159
// expect: silver: assuming std::async
int deferred_written() {
  int level = 0;
  auto task = std::async(std::launch::deferred, store, std::ref(level));
  task.get();
  assert(level == 120);
  return level;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'half == 51'
int result_wrong() {
  auto task = std::async(halve, 100);
  int half = task.get();
  assert(half == 51);
  return half;
}

// rules: SLV-159
// expect: silver: assuming std::async
int result_from_start() {
  int amount = 100;
  auto task = std::async(halve, amount);
  amount = 4;
  int half = task.get();
  assert(half == 50);
  return half + amount;
}

// rules: SLV-159
// expect: stone: not silver: precondition of 'share'
int share_none() {
  auto task = std::async(share, 0);
  return task.get();
}

// rules: SLV-159
// expect: stone: not silver: precondition of 'share'
int share_never_fetched() {
  // expect-warning: the initialisation of 'task' has no effect
  auto task = std::async(std::launch::deferred, share, 0);
  return 1;
}

// rules: SLV-159
// expect: silver: assuming std::async
int share_three() {
  auto task = std::async(share, 3);
  return task.get();
}

// rules: SLV-159
// expect: stone: not silver: throw std::invalid_argument is reachable
int checked_empty() {
  int level = 0;
  auto task = std::async(checked_store, std::ref(level));
  task.get();
  return level;
}

// rules: SLV-159
// expect: silver: assuming std::async
int checked_full() {
  int level = 5;
  auto task = std::async(checked_store, std::ref(level));
  task.wait();
  return 0;
}

// rules: SLV-159
// expect: silver: assuming std::async
int readers() {
  int amount = 100;
  auto first = std::async(std::launch::async, halve, amount);
  auto second = std::async(std::launch::async, halve, amount);
  assert(first.valid());
  int sum = first.get();
  sum += second.get();
  assert(sum == 100);
  return sum;
}

// valid() is false after get() ([futures.unique.future]/3).
// rules: SLV-159
// expect: silver: assuming std::async
int fetched_not_valid() {
  auto task = std::async(std::launch::deferred, halve, 84);
  int half = task.get();
  assert(!task.valid());
  return half;
}

// rules: SLV-159
// expect: silver: assuming std::async
int stored_not_valid() {
  int level = 0;
  auto task = std::async(store, std::ref(level));
  task.get();
  assert(!task.valid() && level == 120);
  return level;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'task.valid()'
int fetched_still_valid() {
  auto task = std::async(halve, 84);
  int half = task.get();
  assert(task.valid());
  return half;
}
