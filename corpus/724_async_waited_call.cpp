// STN-208, STN-209: a std::async call whose result is waited for right away,
// with get() or wait() on the call (`std::async(f, std::ref(v)).wait();`),
// may lend its task what a local future would. The call runs to its end
// before get() or wait() starts, and they change only the temporary future,
// so in STN-21 they read the call's result. What the task may write, the
// function changes when the task starts, as for a local future: a loan of it
// from before is invalid afterwards. Two tasks in one expression without an
// order between them stay rejected: both may run at once.
// std-trust: builtin
#include <functional>
#include <future>
#include <span>
#include <vector>

// rules: STN-208
// expect: stone: assuming
void push_one(std::vector<int>& v) {
  v.push_back(1);
}

// rules: STN-208
// expect: stone
int bump(int& n) {
  n = n > 1000 ? 0 : n + 1;
  return n;
}

// rules: STN-192
// expect: stone
int peek(const int& n) {
  return n;
}

// rules: STN-208
// expect: stone: assuming
void grow_by(std::vector<int>& a, const std::vector<int>& b) {
  a.push_back(static_cast<int>(b.size()));
}

// rules: STN-208
// expect: stone: assuming std::async, std::future::wait, std::ref
std::size_t wait_then_use(std::vector<int>& v) {
  std::async(std::launch::async, push_one, std::ref(v)).wait();
  return v.size();
}

// rules: STN-208, STN-21
// expect: stone: assuming std::async, std::future::get, std::ref
void get_on_call(std::vector<int>& v) {
  std::async(std::launch::async, push_one, std::ref(v)).get();
}

// rules: STN-208, STN-21
// expect: stone: assuming std::async, std::future::get, std::ref
int get_value() {
  int a = 0;
  int r = std::async(std::launch::async, bump, std::ref(a)).get();
  return r + a;
}

// rules: STN-208, STN-21
// expect: stone: assuming std::async, std::future::get, std::ref
int return_get() {
  int a = 4;
  return std::async(std::launch::async, bump, std::ref(a)).get();
}

// rules: STN-208
// expect: stone: assuming std::async, std::future::wait, std::ref
void in_loop(std::vector<int>& v) {
  for (int i = 0; i < 3; ++i) std::async(std::launch::async, push_one, std::ref(v)).wait();
}

// rules: STN-208
// expect: stone: assuming std::async, std::future::get, std::future::wait, std::ref
void one_after_another(std::vector<int>& v) {
  std::async(std::launch::async, push_one, std::ref(v)).wait();
  std::async(std::launch::async, push_one, std::ref(v)).get();
}

// rules: STN-209
// expect: stone: assuming std::async, std::future::wait
std::size_t lambda_waited() {
  std::vector<int> v;
  std::async(std::launch::async, [&v] { v.push_back(1); }).wait();
  return v.size();
}

// Both tasks only read.
// rules: STN-192, STN-21
// expect: stone: assuming std::async, std::cref, std::future::get
int two_readers(const int& a) {
  return std::async(std::launch::async, peek, std::cref(a)).get() +
         std::async(std::launch::async, peek, std::cref(a)).get();
}

// rules: STN-208
// expect: not-stone: changes 'v' while 'it' borrows 'v[*]' and is used later
int iterator_across() {
  std::vector<int> v(1, 5);
  auto it = v.begin();
  std::async(std::launch::async, push_one, std::ref(v)).wait();
  return *it;
}

// rules: STN-208
// expect: not-stone: changes 'v' while 's' borrows 'v[*]' and is used later
int span_across() {
  std::vector<int> v(1, 5);
  std::span<int> s(v);
  std::async(std::launch::async, push_one, std::ref(v)).get();
  return s[0];
}

// rules: STN-209
// expect: not-stone: changes 'v' while 'r' borrows 'v[*]' and is used later
int lambda_reference_across() {
  std::vector<int> v(1, 5);
  int& r = v[0];
  std::async(std::launch::async, [&v] { v.push_back(1); }).wait();
  return r;
}

// rules: STN-208
// expect: not-stone: the call of std::async lends its task 'v' and 'v' in two arguments, one to write
void same_object_twice() {
  std::vector<int> v;
  std::async(std::launch::async, grow_by, std::ref(v), std::cref(v)).wait();
}

// rules: STN-208
// expect: not-stone: uses 'v' while the task of 'f' may write 'v' (STN-208)
void future_still_holds() {
  std::vector<int> v;
  auto f = std::async(std::launch::async, push_one, std::ref(v));
  std::async(std::launch::async, push_one, std::ref(v)).wait();
  f.get();
}

// Both tasks may run at once: the operands of + have no order.
// rules: STN-208, STN-21
// expect: not-stone: side effect inside expression
int two_writers() {
  int a = 0;
  return std::async(std::launch::async, bump, std::ref(a)).get() +
         std::async(std::launch::async, bump, std::ref(a)).get();
}

// rules: STN-208, STN-21
// expect: not-stone: side effect inside expression
int writer_and_reader() {
  int a = 0;
  return std::async(std::launch::async, bump, std::ref(a)).get() +
         std::async(std::launch::async, peek, std::cref(a)).get();
}

// rules: STN-208
// expect: not-stone: calls std::async with the argument std::ref(v), which lends the task what it borrows
void not_waited(std::vector<int>& v) {
  std::async(std::launch::async, push_one, std::ref(v)).valid();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"wait_then_use", [] { std::vector<int> v; return wait_then_use(v) == 1 ? 0 : 1; }},
               {"get_on_call", [] { std::vector<int> v; get_on_call(v); return v.size() == 1 ? 0 : 1; }},
               {"get_value", [] { return get_value() == 2 ? 0 : 1; }},
               {"return_get", [] { return return_get() == 5 ? 0 : 1; }},
               {"in_loop", [] { std::vector<int> v; in_loop(v); return v.size() == 3 ? 0 : 1; }},
               {"one_after_another", [] { std::vector<int> v; one_after_another(v); return v.size() == 2 ? 0 : 1; }},
               {"lambda_waited", [] { return lambda_waited() == 1 ? 0 : 1; }},
               {"two_readers", [] { int a = 3; return two_readers(a) == 6 ? 0 : 1; }},
               {"iterator_across", [] { return iterator_across() >= 0 ? 0 : 1; }},
               {"span_across", [] { return span_across() >= 0 ? 0 : 1; }},
               {"lambda_reference_across", [] { return lambda_reference_across() >= 0 ? 0 : 1; }},
               {"two_writers", [] { return two_writers() >= 0 ? 0 : 1; }},
               {"writer_and_reader", [] { return writer_and_reader() >= 0 ? 0 : 1; }})
#endif
