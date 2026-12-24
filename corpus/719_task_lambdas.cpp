// STN-209: a lambda given to std::async or a std::jthread may capture local
// variables of value types by reference. Each capture lends the task that
// variable, as std::ref or std::cref would: to write when the lambda writes
// a capture, to read otherwise. The function uses nothing the task may
// write, and writes nothing the task may read, until the task is waited
// for; the task changes what it may write when it starts.
// std-trust: builtin
#include <future>
#include <span>
#include <thread>
#include <vector>

// rules: STN-209
// expect: stone
void step(int& x) {
  x = x + 1 > 1000 ? 0 : x + 1;
}

// rules: STN-209
// expect: stone: assuming
int count_in_task() {
  int a = 0;
  auto f = std::async(std::launch::async, [&a] {
    for (int i = 0; i < 100; ++i) step(a);
  });
  f.get();
  return a;
}

// rules: STN-209, STN-206
// expect: stone: assuming
int count_in_thread() {
  int a = 0;
  {
    std::jthread t([&a] {
      for (int i = 0; i < 100; ++i) step(a);
    });
  }
  return a;
}

// Both only read: the task and the function.
// rules: STN-209
// expect: stone: assuming
int read_in_both() {
  int a = 7;
  auto f = std::async(std::launch::async, [&a] { return a + 1; });
  int x = a;
  return f.get() + x;
}

// A copy beside a reference; [&] captures what the body names.
// rules: STN-209
// expect: stone: assuming
int copy_beside_reference() {
  int a = 0;
  int k = 3;
  auto f = std::async(std::launch::async, [&a, k] { a = k; });
  f.get();
  auto g = std::async(std::launch::async, [&] { a = a + k; });
  g.get();
  return a;
}

// rules: STN-209
// expect: stone: assuming
int fill_vector() {
  std::vector<int> v;
  auto f = std::async(std::launch::async, [&v] {
    for (int i = 0; i < 10; ++i) v.push_back(i);
  });
  f.get();
  return static_cast<int>(v.size());
}

// --- rejected ---

// rules: STN-209
// expect: not-stone: uses 'a' while the task of 'f' may write 'a' (STN-209)
int write_while_task() {
  int a = 0;
  auto f = std::async(std::launch::async, [&a] {
    for (int i = 0; i < 100; ++i) step(a);
  });
  a = 3;
  f.get();
  return a;
}

// rules: STN-209
// expect: not-stone: uses 'a' while the task of 'f' may write 'a' (STN-209)
int two_writers() {
  int a = 0;
  auto f = std::async(std::launch::async, [&a] {
    for (int i = 0; i < 100; ++i) step(a);
  });
  auto g = std::async(std::launch::async, [&a] {
    for (int i = 0; i < 100; ++i) step(a);
  });
  f.get();
  g.get();
  return a;
}

// rules: STN-209, STN-192
// expect: not-stone: changes 'a' while the task of 'f' may read 'a' (STN-192)
int reader_then_writer() {
  int a = 0;
  auto f = std::async(std::launch::async, [&a] {
    int seen = 0;
    for (int i = 0; i < 100; ++i) seen = seen + (a > 0 ? 1 : 0);
    return seen;
  });
  auto g = std::async(std::launch::async, [&a] {
    for (int i = 0; i < 100; ++i) step(a);
  });
  g.get();
  return f.get();
}

// rules: STN-209
// expect: not-stone: changes 'v' while 'it' borrows 'v[*]' and is used later
int iterator_across_task() {
  std::vector<int> v(1, 5);
  auto it = v.begin();
  auto f = std::async(std::launch::async, [&v] {
    for (int i = 0; i < 100; ++i) v.push_back(i);
  });
  f.get();
  return *it;
}

// rules: STN-209, STN-206
// expect: not-stone: uses 'a' while the task of 't' may write 'a' (STN-206)
int read_beside_thread() {
  int a = 0;
  std::jthread t([&a] {
    for (int i = 0; i < 100; ++i) step(a);
  });
  return a;
}

// rules: STN-209
// expect: not-stone: calls std::async with a lambda that captures by reference, which lends the task what it captures: only a local std::future initialized by the call, or get() or wait() on the call, may hold the task (STN-209)
void not_waited() {
  int a = 0;
  (void)std::async(std::launch::async, [&a] { a = 1; });
}

// rules: STN-209, STN-250
// expect: not-stone: calls std::async with a lambda that captures 'local' by reference, which lends the task a std::vector<std::span<int>>, which may not change thread: it borrows
void borrowing_capture(std::vector<std::span<int>>& parts) {
  std::vector<std::span<int>> local = parts;
  auto f = std::async(std::launch::async, [&local] { return local.size(); });
  f.get();
}

struct Counter {
  int n = 0;
  // rules: STN-209
  // expect: not-stone: calls std::async with a lambda that captures this: the task would share *this (STN-190)
  int count() {
    auto f = std::async(std::launch::async, [this] { step(n); });
    f.get();
    return n;
  }
};

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"count_in_task", [] { return count_in_task() == 100 ? 0 : 1; }},
               {"count_in_thread", [] { return count_in_thread() == 100 ? 0 : 1; }},
               {"read_in_both", [] { return read_in_both() == 15 ? 0 : 1; }},
               {"copy_beside_reference", [] { return copy_beside_reference() == 6 ? 0 : 1; }},
               {"fill_vector", [] { return fill_vector() == 10 ? 0 : 1; }},
               {"write_while_task", [] { return write_while_task() >= 0 ? 0 : 1; }},
               {"two_writers", [] { return two_writers() >= 0 ? 0 : 1; }},
               {"reader_then_writer", [] { return reader_then_writer() >= 0 ? 0 : 1; }},
               {"iterator_across_task", [] { return iterator_across_task() >= 0 ? 0 : 1; }},
               {"read_beside_thread", [] { return read_beside_thread() >= 0 ? 0 : 1; }})
#endif
