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
// expect: silver: std::vector size <= 16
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
// expect: silver: std::vector size <= 16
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
// expect: silver: std::vector size <= 16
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
// expect: silver: std::vector size <= 16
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
// expect: silver: std::vector size <= 16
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
