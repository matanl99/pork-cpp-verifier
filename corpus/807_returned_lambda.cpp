// STN-225: a function may return a lambda written in it that reads what it
// captures by reference, as the closure or as a std::function; the result
// borrows the arguments.
// std-trust: builtin
#include <functional>
#include <string>
#include <utility>
#include <vector>

// rules: STN-225
// expect: stone
auto add_one(const int& x) { return [&x] { return x + 1; }; }

// rules: STN-225
// expect: stone
int use_add_one(const int& y) {
  auto f = add_one(y);
  return f();
}

// Copies of values beside the reference; arguments at the call.
// rules: STN-225
// expect: stone
auto offset(const int& x, int k) { return [&x, k](int d) { return x + k + d; }; }

// rules: STN-225
// expect: stone
int use_offset(const int& y) {
  auto f = offset(y, 2);
  return f(1) + f(2);
}

// The closure reads the current value: y changed in between is read.
// rules: STN-225
// expect: stone
int reads_current(int& y) {
  auto f = add_one(y);
  y = 2;
  return f();
}

// rules: STN-225
// expect: stone: assuming
auto size_of(const std::vector<int>& v) { return [&v] { return v.size(); }; }

// rules: STN-225, STN-62
// expect: not-stone: loans: 'f' borrows a temporary that is destroyed at the end of the full-expression
int dangling_temp() {
  auto f = add_one(int{3});
  return f();
}

// rules: STN-225, STN-10
// expect: not-stone: loans: returns a loan of 'z', which does not outlive the function
auto dangling_local() {
  const int z = 1;
  return [&z] { return z; };
}

// A loan of an element ends when the vector may move its elements.
// rules: STN-225, STN-62
// expect: not-stone: loans: changes 'v' while 'f' borrows 'v[*]' and is used later
int element_after_growth(std::vector<int>& v) {
  auto f = add_one(v[0]);
  v.push_back(1);
  return f();
}

// rules: STN-225, STN-62
// expect: stone: assuming
int element_before_growth(std::vector<int>& v) {
  auto f = add_one(v[0]);
  int r = f();
  v.push_back(1);
  return r;
}

// rules: STN-225
// expect: not-stone: local variable 'g' of lambda type must be initialized with a lambda or with a call of a function that returns one
int copied(const int& y) {
  auto f = add_one(y);
  auto g = f;
  return g();
}

// Only the function that writes the lambda returns it.
// rules: STN-225
// expect: not-stone: return type
auto forwarded(const int& y) { return add_one(y); }

// A non-const capture that the body only reads.
// rules: STN-225
// expect: stone
auto reader(int& x) { return [&x] { return x * 2; }; }

// A local, not const, borrowed past the function.
// rules: STN-225, STN-10
// expect: not-stone: loans: returns a loan of 'w', which does not outlive the function
auto dangling_writable_local() {
  int w = 1;
  return [&w] { return w; };
}

// rules: STN-225
// expect: not-stone: returns a lambda that writes 'v', captured by reference: a returned lambda may only read what it captures (STN-225)
auto appender(std::vector<int>& v) {
  return [&v] {
    v.push_back(1);
    return 0;
  };
}

// The same through std::function.
// rules: STN-225, STN-199
// expect: stone: assuming std::function
std::function<int()> boxed(const int& x) { return [&x] { return x; }; }

// rules: STN-225, STN-199
// expect: stone: assuming dispatch std::function::operator()
int use_boxed(const int& y) {
  std::function<int()> f = boxed(y);
  return f();
}

// rules: STN-225, STN-62
// expect: not-stone: loans: 'f' borrows a temporary that is destroyed at the end of the full-expression
int boxed_temp() {
  std::function<int()> f = boxed(3);
  return f();
}

// Rejected conversions get another signature than boxed's, whose calls
// would dispatch to them (STN-199).
// rules: STN-225, STN-10
// expect: not-stone: loans: returns a loan of 'z', which does not outlive the function
std::function<int(int)> boxed_local() {
  const int z = 1;
  return [&z](int d) { return z + d; };
}

// The std::function carries the loan when it is copied out.
// rules: STN-225, STN-10
// expect: not-stone: loans: returns a loan of 'a', which does not outlive the function
std::function<int()> boxed_copied_out() {
  int a = 1;
  std::function<int()> f = boxed(a);
  std::function<int()> g = f;
  return g;
}

// rules: STN-225, STN-10
// expect: stone: assuming std::function
std::function<int()> boxed_forwarded(const int& y) { return boxed(y); }

// rules: STN-225, STN-199
// expect: not-stone: returns a lambda that writes 'v', captured by reference
std::function<int(int)> boxed_appender(std::vector<int>& v) {
  return [&v](int x) {
    v.push_back(x);
    return 0;
  };
}

struct Counter {
  int n = 0;
  // rules: STN-225
  // expect: not-stone: return type
  auto reader() const { return [this] { return n; }; }
};
