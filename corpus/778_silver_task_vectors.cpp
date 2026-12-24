// pork-args: --silver
// std-trust: builtin
//
// SLV-159: a std::vector<std::future<R>> is a vector of the results in C,
// each task run where push_back starts it, and get() in the range-for is
// the element; a std::vector<std::jthread> runs each thread where
// emplace_back starts it, and is whether it is joinable() in C: join() in
// the range-for checks it.

#include <cassert>
#include <functional>
#include <future>
#include <thread>
#include <vector>
#include <pork/annotations.hpp>

// rules: SLV-159
// expect: silver
int squared(int side) {
  PORK_PRE(side >= 0 && side <= 100);
  return side * side;
}

// rules: SLV-159
// expect: silver
void advance(int& step) { step = step < 500 ? step + 1 : 0; }

// rules: SLV-159
// expect: stone: not silver: assertion 'area == 12'
long areas_wrong() {
  std::vector<std::future<int>> pending;
  pending.push_back(std::async(squared, 2));
  pending.push_back(std::async(std::launch::deferred, squared, 3));
  long area = 0;
  for (std::future<int>& f : pending) area += f.get();
  assert(area == 12);
  return area;
}

// rules: SLV-159
// expect: silver: assuming std::async
long areas_right() {
  std::vector<std::future<int>> pending;
  pending.reserve(2);
  pending.push_back(std::async(squared, 2));
  pending.emplace_back(std::async(std::launch::deferred, squared, 3));
  long area = 0;
  for (auto& f : pending) {
    f.wait();
    area += f.get();
  }
  assert(area == 13);
  return area;
}

// rules: SLV-159
// expect: stone: not silver: precondition of 'squared'
long area_of_negative() {
  std::vector<std::future<int>> pending;
  pending.push_back(std::async(squared, -1));
  long area = 0;
  for (auto& f : pending) area += f.get();
  return area;
}

// rules: SLV-159
// expect: silver: assuming std::async
long areas_in_loop(int count) {
  std::vector<std::future<int>> pending;
  for (int side = 0; side < count && side < 4; ++side) pending.push_back(std::async(squared, side));
  long area = 0;
  for (auto& f : pending) area += f.get();
  assert(area <= 14);
  return area;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'step == 0'
int stepped_stale() {
  int step = 0;
  {
    std::vector<std::jthread> workers;
    workers.emplace_back(advance, std::ref(step));
  }
  assert(step == 0);
  return step;
}

// rules: SLV-159
// expect: silver: assuming std::vector::clear
int stepped_each_turn(int turns) {
  int step = 0;
  std::vector<std::jthread> workers;
  for (int turn = 0; turn < turns && turn < 5; ++turn) {
    workers.emplace_back(advance, std::ref(step));
    workers.clear();
  }
  assert(step <= 5);
  return step;
}

// rules: SLV-159
// expect: silver: assuming std::vector::clear
int two_lambdas(int left, int right) {
  PORK_PRE(left >= 0 && right >= 0);
  std::vector<std::jthread> workers;
  workers.emplace_back([&left] { advance(left); });
  workers.emplace_back([&right] { advance(right); });
  workers.clear();
  return left > right ? left : right;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'first == 0'
int joined_in_loop_stale() {
  int first = 0, second = 0;
  std::vector<std::jthread> workers;
  workers.emplace_back(advance, std::ref(first));
  workers.emplace_back(advance, std::ref(second));
  for (std::jthread& worker : workers) worker.join();
  assert(first == 0);
  return first + second;
}

// rules: SLV-159
// expect: silver: assuming std::jthread::join
int joined_in_loop() {
  int first = 0, second = 0;
  std::vector<std::jthread> workers;
  workers.emplace_back(advance, std::ref(first));
  workers.emplace_back(advance, std::ref(second));
  for (std::jthread& worker : workers) worker.join();
  assert(first == 1 && second == 1);
  return first + second;
}

// rules: SLV-159
// expect: stone: not silver: std::jthread::join throws std::system_error: the thread is not joinable
int joined_twice_in_loops() {
  int first = 0;
  std::vector<std::jthread> workers;
  workers.emplace_back(advance, std::ref(first));
  for (std::jthread& worker : workers) worker.join();
  for (std::jthread& worker : workers) worker.join();
  return first;
}

// valid() on an element of a vector of futures is true in its turn until
// get() empties it.
// rules: SLV-159
// expect: silver
int answer() { return 42; }

// rules: SLV-159
// expect: silver
void nothing() {}

// rules: SLV-159
// expect: silver: std::future::valid
bool valid_after_get() {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  bool valid = true;
  for (auto& f : tasks) {
    int n = f.get();
    assert(n == 42);
    valid = f.valid();
  }
  assert(!valid);
  return valid;
}


// rules: SLV-159
// expect: stone: not silver: assertion 'valid'
bool valid_after_get_wrong() {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  bool valid = false;
  for (auto& f : tasks) {
    (void)f.get();
    valid = f.valid();
  }
  assert(valid);
  return valid;
}


// rules: SLV-159
// expect: silver: std::future::valid
bool valid_before_get() {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  bool all = true;
  for (auto& f : tasks) {
    all = all && f.valid();
    (void)f.get();
  }
  assert(all);
  return all;
}


// rules: SLV-159
// expect: silver: std::future::valid
bool valid_after_wait() {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  bool all = true;
  for (auto& f : tasks) {
    f.wait();
    all = all && f.valid();
  }
  assert(all);
  return all;
}


// rules: SLV-159
// expect: stone: not silver: assertion '!all'
bool valid_after_wait_wrong() {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  bool all = true;
  for (auto& f : tasks) {
    f.wait();
    all = all && f.valid();
  }
  assert(!all);
  return all;
}


// rules: SLV-159
// expect: silver: std::future::valid
int valid_next_turn() {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  tasks.push_back(std::async(std::launch::async, answer));
  int valid_at_start = 0;
  for (auto& f : tasks) {
    if (f.valid()) ++valid_at_start;
    (void)f.get();
  }
  assert(valid_at_start == 2);
  return valid_at_start;
}


// rules: SLV-159
// expect: stone: not silver: assertion 'valid_at_start == 1'
int valid_next_turn_wrong() {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  tasks.push_back(std::async(std::launch::async, answer));
  int valid_at_start = 0;
  for (auto& f : tasks) {
    if (f.valid()) ++valid_at_start;
    (void)f.get();
  }
  assert(valid_at_start == 1);
  return valid_at_start;
}


// rules: SLV-159
// expect: silver: std::future::valid
bool valid_conditional(bool fetch) {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  bool valid = false;
  for (auto& f : tasks) {
    if (fetch) (void)f.get();
    valid = f.valid();
  }
  assert(valid == !fetch);
  return valid;
}


// rules: SLV-159
// expect: stone: not silver: assertion 'valid'
bool valid_conditional_wrong(bool fetch) {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  bool valid = false;
  for (auto& f : tasks) {
    if (fetch) (void)f.get();
    valid = f.valid();
  }
  assert(valid);
  return valid;
}


// rules: SLV-159
// expect: silver: std::future::valid
bool valid_void_tasks() {
  std::vector<std::future<void>> done;
  done.push_back(std::async(std::launch::async, nothing));
  bool valid = true;
  for (auto& f : done) {
    f.get();
    valid = f.valid();
  }
  assert(!valid);
  return valid;
}


// rules: STN-190
// expect: not-stone: 'f' is used after f.get() (STN-190)
int valid_twice() {
  std::vector<std::future<int>> tasks;
  tasks.push_back(std::async(std::launch::async, answer));
  int s = 0;
  for (auto& f : tasks) {
    s += f.get();
    s += f.get();
  }
  return s;
}
