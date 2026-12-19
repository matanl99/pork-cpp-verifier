// STN-210: a local std::vector<std::jthread>, filled by emplace_back(f,
// args...), holds the loans of every thread it started until clear() or the
// end of its block, whose destructor joins them.
// std-trust: builtin
#include <exception>
#include <functional>
#include <thread>
#include <vector>

// rules: STN-210
// expect: stone: assuming
long total(const std::vector<int>& in, int offset) {
  long s = 0;
  for (int x : in) s += x + offset;
  return s;
}

// rules: STN-210
// expect: stone: assuming
void consume(const std::vector<int>& in, int offset) {
  (void)total(in, offset);
}

// rules: STN-210
// expect: stone
void step(int& x) {
  x = x + 1 > 1000 ? 0 : x + 1;
}

// rules: STN-210
// expect: stone
void spin(int& x) {
  for (int i = 0; i < 100; ++i) step(x);
}

// One reader per part; all of them read the same vector.
// rules: STN-210, STN-192
// expect: stone: assuming std::cref
void readers(const std::vector<int>& in, int n) {
  std::vector<std::jthread> workers;
  workers.reserve(4);
  for (int i = 0; i < n; ++i) workers.emplace_back(consume, std::cref(in), i);
}

// rules: STN-210, STN-208
// expect: stone: assuming
int one_writer() {
  int a = 0;
  {
    std::vector<std::jthread> workers;
    workers.emplace_back(spin, std::ref(a));
  }
  return a;
}

// clear() joins the threads; after it the function may use a again.
// rules: STN-210
// expect: stone: assuming
int writer_then_clear(int n) {
  int a = 0;
  std::vector<std::jthread> workers;
  for (int i = 0; i < n; ++i) {
    workers.emplace_back(spin, std::ref(a));
    workers.clear();
  }
  return a;
}

// clear() joins the threads before the reads: it has an effect, though the
// vector is not used after it (no warning).
// rules: STN-210, STN-209
// expect: stone: assuming
int larger_after_clear(int x, int y) {
  std::vector<std::jthread> workers;
  workers.emplace_back([&x] { step(x); });
  workers.emplace_back([&y] { step(y); });
  workers.clear();
  return x > y ? x : y;
}

// rules: STN-210, STN-209
// expect: stone: assuming
int lambda_readers(const std::vector<int>& in, int n) {
  std::vector<std::jthread> workers;
  for (int i = 0; i < n; ++i) workers.emplace_back([&in, i] { consume(in, i); });
  return static_cast<int>(workers.size());
}

// A new vector each turn joins its threads at the end of the turn.
// rules: STN-210
// expect: stone: assuming
int vector_each_turn(int n) {
  int a = 0;
  for (int r = 0; r < n; ++r) {
    std::vector<std::jthread> workers;
    workers.emplace_back(spin, std::ref(a));
  }
  return a;
}

// --- rejected ---

// rules: STN-210
// expect: not-stone: uses 'a' while the task of 'workers' may write 'a' (STN-210)
int two_writers() {
  int a = 0;
  std::vector<std::jthread> workers;
  workers.emplace_back(spin, std::ref(a));
  workers.emplace_back(spin, std::ref(a));
  workers.clear();
  return a;
}

// rules: STN-210
// expect: not-stone: uses 'a' while the task of 'workers' may write 'a' (STN-210)
int writers_in_loop(int n) {
  int a = 0;
  std::vector<std::jthread> workers;
  for (int i = 0; i < n; ++i) workers.emplace_back(spin, std::ref(a));
  workers.clear();
  return a;
}

// rules: STN-210
// expect: not-stone: uses 'a' while the task of 'workers' may write 'a' (STN-210)
int read_while_writing() {
  int a = 0;
  std::vector<std::jthread> workers;
  workers.emplace_back(spin, std::ref(a));
  return a;
}

// rules: STN-210, STN-192
// expect: not-stone: changes 'v' while the task of 'workers' may read 'v' (STN-192)
int grow_while_reading() {
  std::vector<int> v(3, 1);
  std::vector<std::jthread> workers;
  workers.emplace_back(consume, std::cref(v), 0);
  v.push_back(2);
  return 0;
}

// rules: STN-210, STN-192
// expect: not-stone: changes 'v' while the task of 'workers' may read 'v' (STN-192)
int reader_then_writer() {
  std::vector<int> v(3, 1);
  std::vector<std::jthread> workers;
  workers.emplace_back(consume, std::cref(v), 0);
  workers.emplace_back([&v] { v.push_back(1); });
  workers.clear();
  return 0;
}

// a is destroyed before the vector's destructor joins the thread.
// rules: STN-210
// expect: not-stone: 'workers' lends its thread 'a', which is declared after 'workers' and so is destroyed before 'workers' joins the thread (STN-210)
void declared_after() {
  std::vector<std::jthread> workers;
  int a = 0;
  workers.emplace_back(spin, std::ref(a));
}

// rules: STN-210
// expect: not-stone: local variable 'workers' of type std::vector<std::jthread> is used other than by emplace_back(f, args...), size(), empty(), reserve(n), clear() or a loop
void join_by_index(const std::vector<int>& in) {
  std::vector<std::jthread> workers;
  workers.emplace_back(consume, std::cref(in), 0);
  workers[0].join();
}

// rules: STN-210
// expect: not-stone: local variable 'workers' of type std::vector<std::jthread> is used other than by emplace_back(f, args...), size(), empty(), reserve(n), clear() or a loop
void pushed(const std::vector<int>& in) {
  std::vector<std::jthread> workers;
  workers.push_back(std::jthread(consume, std::cref(in), 0));
}

// rules: STN-210
// expect: not-stone: local variable 'workers' of type std::vector<std::jthread> gets a std::jthread in emplace_back: only the arguments of a new thread (STN-210)
void moved_in(const std::vector<int>& in) {
  std::vector<std::jthread> workers;
  workers.emplace_back(std::jthread(consume, std::cref(in), 0));
}

// rules: STN-210, STN-169
// expect: not-stone: return type std::vector<std::jthread>
std::vector<std::jthread> returned(const std::vector<int>& in) {
  std::vector<std::jthread> workers;
  workers.emplace_back(consume, std::cref(in), 0);
  return workers;
}

// A loop that only joins every thread ends the vector's loans, without the
// stop that clear() requests first.
// rules: STN-210
// expect: stone: assuming
int joined_in_loop(const std::vector<int>& in) {
  int a = 0;
  std::vector<std::jthread> workers;
  workers.emplace_back(spin, std::ref(a));
  workers.emplace_back(consume, std::cref(in), 1);
  for (std::jthread& worker : workers) worker.join();
  return a;
}

// rules: STN-210
// expect: not-stone: uses 'a' while the task of 'workers' may write 'a' (STN-210)
int read_before_join_loop() {
  int a = 0;
  std::vector<std::jthread> workers;
  workers.emplace_back(spin, std::ref(a));
  int seen = a;
  for (std::jthread& worker : workers) worker.join();
  return seen;
}

// A loop with more than join() (here a break) may leave threads running.
// rules: STN-210
// expect: not-stone: local variable 'workers' of type std::vector<std::jthread> is used other than by emplace_back(f, args...), size(), empty(), reserve(n), clear() or a loop
int join_first_only() {
  int a = 0;
  std::vector<std::jthread> workers;
  workers.emplace_back(spin, std::ref(a));
  for (std::jthread& worker : workers) {
    worker.join();
    break;
  }
  return a;
}

// A join() that throws leaves the loop with threads that may still run.
// rules: STN-210, STN-175
// expect: not-stone: uses 'a' while the task of 'workers' may write 'a' (STN-210)
int read_in_handler() {
  int a = 0;
  std::vector<std::jthread> workers;
  workers.emplace_back(spin, std::ref(a));
  try {
    for (std::jthread& worker : workers) worker.join();
  } catch (const std::exception&) {
    return a;
  }
  return a;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"readers", [] { std::vector<int> in(8, 1); readers(in, 4); return 0; }},
               {"one_writer", [] { return one_writer() == 100 ? 0 : 1; }},
               {"writer_then_clear", [] { return writer_then_clear(3) == 300 ? 0 : 1; }},
               {"lambda_readers", [] { std::vector<int> in(8, 1); return lambda_readers(in, 3) == 3 ? 0 : 1; }},
               {"larger_after_clear", [] { return larger_after_clear(1, 5) == 6 ? 0 : 1; }},
               {"joined_in_loop", [] { std::vector<int> in(8, 1); return joined_in_loop(in) == 100 ? 0 : 1; }},
               {"read_before_join_loop", [] { return read_before_join_loop() >= 0 ? 0 : 1; }},
               {"vector_each_turn", [] { return vector_each_turn(3) == 300 ? 0 : 1; }},
               {"two_writers", [] { return two_writers() >= 0 ? 0 : 1; }},
               {"writers_in_loop", [] { return writers_in_loop(3) >= 0 ? 0 : 1; }},
               {"read_while_writing", [] { return read_while_writing() >= 0 ? 0 : 1; }},
               {"grow_while_reading", [] { return grow_while_reading(); }},
               {"reader_then_writer", [] { return reader_then_writer(); }},
               {"declared_after", [] { declared_after(); return 0; }})
#endif
