// STN-225: a function may return a lambda written in it that reads what it
// captures by reference; the caller's local borrows the arguments.
// std-trust: builtin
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
// expect: stone: assuming type std::allocator, type std::vector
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

// A capture of a non-const object by reference.
// rules: STN-225
// expect: not-stone: return type
auto writable(int& x) { return [&x] { return x; }; }

struct Counter {
  int n = 0;
  // rules: STN-225
  // expect: not-stone: return type
  auto reader() const { return [this] { return n; }; }
};
