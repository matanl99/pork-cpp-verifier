// STN-208: std::ref(x) as an argument of std::async lends the task x to
// write, as for a std::jthread (STN-206): the future holds it as an
// exclusive loan until get() returns or the future ends, and until then the
// function uses nothing that may reach x. No other argument of the call may
// lend the task the same object. A std::reference_wrapper the function
// holds is no such argument (STN-224).
// std-trust: builtin
#include <functional>
#include <future>
#include <thread>
#include <vector>

// rules: STN-208
// expect: stone
void bump(int& x) {
  x = x + 1 > 1000 ? 0 : x + 1;
}

// rules: STN-208
// expect: stone
void both(int& x, const int& y) {
  x = y > 100 ? 0 : y + 1;
}

// rules: STN-208
// expect: stone
void two(int& x, int& y) {
  x = 1;
  y = 2;
}

// rules: STN-208
// expect: stone: assuming
int first_to(std::vector<int>& v, int k) {
  if (!v.empty()) v[0] = k;
  return k;
}

// rules: STN-208
// expect: stone: assuming std::async, std::future::get, std::ref, type std::future
int bump_and_get() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  f.get();
  return a;
}

// The future's destructor waits for the task.
// rules: STN-208
// expect: stone: assuming std::async, std::ref, type std::future
int bump_in_block() {
  int a = 0;
  {
    auto f = std::async(std::launch::async, bump, std::ref(a));
  }
  return a;
}

// Two objects, one argument each.
// rules: STN-208
// expect: stone: assuming
int two_objects() {
  int a = 0;
  int b = 0;
  auto f = std::async(std::launch::async, two, std::ref(a), std::ref(b));
  f.get();
  return a + b;
}

// rules: STN-208
// expect: stone: assuming
int fill_vector() {
  std::vector<int> v(3);
  auto f = std::async(std::launch::async, first_to, std::ref(v), 4);
  int k = f.get();
  return v[0] + k;
}

// rules: STN-208
// expect: not-stone: uses 'a' while the task of 'f' may write 'a' (STN-208)
int write_while_task() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  a = 2;
  f.get();
  return a;
}

// rules: STN-208
// expect: not-stone: uses 'a' while the task of 'f' may write 'a' (STN-208)
int read_while_task() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  int x = a;
  f.get();
  return x;
}

// rules: STN-208
// expect: not-stone: uses 'a' while the task of 'f' may write 'a' (STN-208)
void two_tasks() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  auto g = std::async(std::launch::async, bump, std::ref(a));
  f.get();
  g.get();
}

// rules: STN-208
// expect: not-stone: uses 'v' while the task of 'f' may write 'v' (STN-208)
int grow_while_task() {
  std::vector<int> v(3);
  auto f = std::async(std::launch::async, first_to, std::ref(v), 4);
  v.push_back(1);
  return f.get();
}

// rules: STN-208
// expect: not-stone: which lends the task what it borrows: only a local std::future initialized by the call, or get() or wait() on the call, may hold the task (STN-208)
void not_waited() {
  int a = 0;
  (void)std::async(std::launch::async, bump, std::ref(a));
}

// The task's function would get a T& and a const T& to one object.
// rules: STN-208
// expect: not-stone: 'f' lends its task 'a' and 'a' in two arguments, one to write: the task's function may get two references to the same object (STN-208)
int ref_and_cref() {
  int a = 0;
  auto f = std::async(std::launch::async, both, std::ref(a), std::cref(a));
  f.get();
  return a;
}

// The same for a std::jthread (STN-206).
// rules: STN-208, STN-206
// expect: not-stone: 't' lends its task 'a' and 'a' in two arguments, one to write
int twice_to_thread() {
  int a = 0;
  {
    std::jthread t(two, std::ref(a), std::ref(a));
  }
  return a;
}

// A std::ref elsewhere (STN-224) holds a loan of a, used after get().
// rules: STN-208, STN-224
// expect: stone: assuming std::async, std::future::get, std::ref
int ref_elsewhere() {
  int a = 0;
  auto r = std::ref(a);
  auto f = std::async(std::launch::async, bump, std::ref(a));
  f.get();
  return r.get();
}

// ... but not while the task may write a.
// rules: STN-208, STN-224
// expect: not-stone: uses 'a' while the task of 'f' may write 'a' (STN-208)
int ref_elsewhere_while_running() {
  int a = 0;
  auto r = std::ref(a);
  auto f = std::async(std::launch::async, bump, std::ref(a));
  int b = r.get();
  f.get();
  return b;
}

// A wrapper the function holds is no std::ref in the call: a second task
// with it could write a beside the first.
// rules: STN-208, STN-224
// expect: not-stone: calls std::async with the argument r, a std::reference_wrapper other than std::ref(x) in the call
int wrapper_to_task() {
  int a = 0;
  auto r = std::ref(a);
  auto f = std::async(std::launch::async, bump, r);
  auto g = std::async(std::launch::async, bump, r);
  f.get();
  g.get();
  return a;
}

// rules: STN-206, STN-224
// expect: not-stone: starts a std::jthread with the argument r, a std::reference_wrapper other than std::ref(x) in the call
int wrapper_to_thread() {
  int a = 0;
  auto r = std::ref(a);
  {
    std::jthread t(bump, r);
  }
  return a;
}

// A field lent from a method: *this is used, through a field or a method,
// also implicitly, only after get().
struct Tally {
  int n = 0;

  // rules: STN-208
  // expect: stone
  int peek() const { return n; }

  // rules: STN-208
  // expect: stone: assuming
  int bump_then_read() {
    auto f = std::async(std::launch::async, bump, std::ref(n));
    f.get();
    return peek() + n;
  }

  // rules: STN-208
  // expect: not-stone: uses '*this' while the task of 'f' may write '*this.n' (STN-208)
  int read_field() {
    auto f = std::async(std::launch::async, bump, std::ref(n));
    int x = n;
    f.get();
    return x;
  }

  // rules: STN-208
  // expect: not-stone: uses '*this' while the task of 'f' may write '*this.n' (STN-208)
  int read_by_method() {
    auto f = std::async(std::launch::async, bump, std::ref(n));
    int x = peek();
    f.get();
    return x;
  }

  // rules: STN-208, STN-206
  // expect: not-stone: uses '*this' while the task of 't' may write '*this.n' (STN-206)
  int read_beside_thread() {
    std::jthread t(bump, std::ref(n));
    return this->n;
  }
};

// What a task writes, the function that starts it writes: its summary says
// so, and its callers' loans and aliasing rule see it.
// rules: STN-208
// expect: stone: assuming
void push_one(std::vector<int>& v) {
  v.push_back(1);
}

// rules: STN-208
// expect: stone: assuming
void grow_in_task(std::vector<int>& v) {
  auto f = std::async(std::launch::async, push_one, std::ref(v));
  f.get();
}

// rules: STN-208
// expect: stone: assuming
void grow_in_thread(std::vector<int>& v) {
  std::jthread t(push_one, std::ref(v));
}

// rules: STN-208
// expect: not-stone: changes 'v' while 'it' borrows 'v[*]' and is used later
int iterator_across_task() {
  std::vector<int> v(1);
  auto it = v.begin();
  grow_in_task(v);
  return *it;
}

// rules: STN-208, STN-206
// expect: not-stone: changes 'v' while 'it' borrows 'v[*]' and is used later
int iterator_across_thread() {
  std::vector<int> v(1);
  auto it = v.begin();
  grow_in_thread(v);
  return *it;
}

// rules: STN-208
// expect: stone: assuming
void bump_beside(int& a, const int& b, int& out) {
  auto f = std::async(std::launch::async, bump, std::ref(a));
  out = b;
  f.get();
}

// a and b would be one object while the task writes it.
// rules: STN-208
// expect: not-stone: operands 'z' and 'z' of the call to 'bump_beside' may be the same object and one is changed
int one_object_twice() {
  int z = 0;
  int o = 0;
  bump_beside(z, z, o);
  return o;
}

// The task changes what it is lent when it starts: a task that reads it
// already races, and a loan of it from before is invalid after get().
// rules: STN-208, STN-192
// expect: stone
int peek_at(const int& x) {
  return x;
}

// rules: STN-208, STN-192
// expect: not-stone: changes 'a' while the task of 'f' may read 'a' (STN-192)
int read_then_write() {
  int a = 0;
  auto f = std::async(std::launch::async, peek_at, std::cref(a));
  auto g = std::async(std::launch::async, bump, std::ref(a));
  g.get();
  return f.get();
}

// rules: STN-208, STN-206, STN-192
// expect: not-stone: changes 'a' while the task of 'f' may read 'a' (STN-192)
int read_then_thread_writes() {
  int a = 0;
  auto f = std::async(std::launch::async, peek_at, std::cref(a));
  std::jthread t(bump, std::ref(a));
  return f.get();
}

// rules: STN-208
// expect: not-stone: changes 'v' while 'it' borrows 'v[*]' and is used later
int iterator_in_function() {
  std::vector<int> v(1, 5);
  auto it = v.begin();
  auto f = std::async(std::launch::async, push_one, std::ref(v));
  f.get();
  return *it;
}

// rules: STN-208, STN-206
// expect: not-stone: changes 'v' while the range-for iterator borrows 'v[*]' and is used later
int grow_in_range_for() {
  std::vector<int> v(2, 1);
  int sum = 0;
  for (int x : v) {
    std::jthread t(push_one, std::ref(v));
    sum = sum + x;
  }
  return sum;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"bump_and_get", [] { return bump_and_get() == 1 ? 0 : 1; }},
               {"bump_in_block", [] { return bump_in_block() == 1 ? 0 : 1; }},
               {"two_objects", [] { return two_objects() == 3 ? 0 : 1; }},
               {"fill_vector", [] { return fill_vector() == 8 ? 0 : 1; }},
               {"write_while_task", [] { return write_while_task() >= 0 ? 0 : 1; }},
               {"Tally::bump_then_read", [] { Tally t; return t.bump_then_read() == 2 ? 0 : 1; }},
               {"Tally::read_field", [] { Tally t; return t.read_field() >= 0 ? 0 : 1; }},
               {"iterator_across_task", [] { return iterator_across_task() >= 0 ? 0 : 1; }},
               {"iterator_across_thread", [] { return iterator_across_thread() >= 0 ? 0 : 1; }},
               {"one_object_twice", [] { return one_object_twice() >= 0 ? 0 : 1; }},
               {"read_then_write", [] { return read_then_write() >= 0 ? 0 : 1; }},
               {"read_then_thread_writes", [] { return read_then_thread_writes() >= 0 ? 0 : 1; }},
               {"iterator_in_function", [] { return iterator_in_function() >= 0 ? 0 : 1; }},
               {"grow_in_range_for", [] { return grow_in_range_for() >= 0 ? 0 : 1; }})
#endif
