// STN-199: std::function without loans. A callable converted to it holds
// nothing that borrows: a lambda that captures copies, a function name or a
// value object with a const call operator. A call dispatches to every
// function where a callable is converted to a std::function of the same
// signature, so the cases that are rejected use signatures of their own.
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <vector>

// --- accepted: std::function<int(int)> -----------------------------------

// rules: STN-199
// expect: stone
int square(int x) { return x * x; }

struct Offset {
  int k;
  // rules: STN-199
  // expect: stone
  int operator()(int x) const { return x + k; }
};

// rules: STN-199
// expect: stone: assuming dispatch std::function::operator()
int apply(const std::function<int(int)>& f, int x) { return f(x); }

// rules: STN-199, STN-40
// expect: stone: assuming dispatch std::function::operator()
int apply_lambda() { return apply([](int x) { return x + 1; }, 5); }

// rules: STN-199, STN-79
// expect: stone: assuming dispatch std::function::operator()
int apply_name() { return apply(square, 5); }

// rules: STN-199
// expect: stone: assuming dispatch std::function::operator()
int apply_object() { return apply(Offset{3}, 5); }

// A factory: the closure keeps a copy of k.
// rules: STN-199
// expect: stone: assuming std::function::function, type std::function
std::function<int(int)> make_adder(int k) {
  return [k](int x) { return x + k; };
}

// Assigned, then called; the empty one is checked first.
// rules: STN-199
// expect: stone: assuming dispatch std::function::operator()
int assigned(int k) {
  std::function<int(int)> f;
  if (k > 0) f = [k](int x) { return x * k; };
  return f ? f(2) : 0;
}

// A field: a class holding a std::function is a value type.
struct Rule {
  std::function<int(int)> step;
  // rules: STN-199
  // expect: stone: assuming dispatch std::function::operator()
  int run(int x) const { return step ? step(x) : x; }
};

// rules: STN-199
// expect: stone: assuming dispatch std::function::operator()
int with_rule() {
  Rule r{make_adder(2)};
  return r.run(1);
}

// --- rejected where the callable is converted ----------------------------

// Assigned, not returned: the std::function keeps it.
// rules: STN-199
// expect: not-stone: lambda converted to std::function that captures by reference, captures this or a type that is not a value type: the std::function keeps it (STN-199)
int assigned(const int& x) {
  std::function<int()> f;
  f = [&x]() { return x; };
  return f();
}

// A returned lambda that reads (STN-225) borrows the value parameter.
// rules: STN-199, STN-225
// expect: not-stone: loans: returns a loan of 'x', which does not outlive the function
std::function<int()> dangling(int x) {
  return [&x]() { return x; };
}

// rules: STN-199
// expect: not-stone: mutable lambda converted to std::function: its state would change through a const call operator (STN-199) [HLP-MUTABLE-1]
std::function<long()> counter() {
  long n = 0;
  return [n]() mutable { return ++n; };
}

struct Borrowing {
  const int& r;
  // rules: STN-199
  // expect: stone
  short operator()(short x) const { return static_cast<short>(x + r); }
};

// rules: STN-199
// expect: not-stone: converts Borrowing, which may hold a reference, pointer or view, to std::function (STN-199)
short borrowing(const int& k) {
  std::function<short(short)> f{Borrowing{k}};
  return f(1);
}

struct Bump {
  char k;
  // rules: STN-199
  // expect: stone
  char operator()(char x) { return static_cast<char>(x + k); }
};

// rules: STN-199
// expect: not-stone: converts Bump, whose operator() is not const, to std::function (STN-199)
char bumping() {
  std::function<char(char)> f{Bump{1}};
  return f(1);
}

// rules: STN-199
// expect: not-stone: converts const std::function<long (long)> to another std::function (STN-199)
int other_signature(const std::function<long(long)>& g) {
  std::function<int(long)> f = g;
  return f(1);
}

// rules: STN-199
// expect: not-stone: parameter 'v' has type std::vector<std::function<void ()>> &
void table(std::vector<std::function<void()>>& v) { v.clear(); }

// --- a target that is not Stone ------------------------------------------

double divisor = 2;

// rules: STN-199
// expect: not-stone: uses variable 'divisor' with static storage
double halve(double x) { return x / divisor; }

// The call is a dispatching call: two in one expression are side effects
// (STN-54), so they are two statements.
// rules: STN-199, STN-52
// expect: not-stone: dispatches to non-stone 'make_halver'
double run_twice(const std::function<double(double)>& f, double x) {
  double once = f(x);
  return f(once);
}

// rules: STN-199
// expect: not-stone: calls non-stone 'halve'
std::function<double(double)> make_halver() { return halve; }

// A conversion in the initializer of a variable with static storage.
// rules: STN-199
// expect: not-stone: dispatches to non-stone 'initializer of 'start''
unsigned run_start(const std::function<unsigned()>& f) { return f(); }

// rules: STN-199
// expect: not-stone: the initializer of a variable with static storage is no function
std::function<unsigned()> start = [] { return 1u; };

// --- a std::function given to std ----------------------------------------

// rules: STN-199, STN-177
// expect: stone
bool at_most(int a, int b) { return a <= b; }

// std::sort calls it as a comparator, and at_most, one of its targets, is
// no strict weak ordering.
// rules: STN-201, STN-177
// expect: not-stone: orders by std::function<bool (int, int)>, which may hold the comparator 'at_most' (a <= b), which is not a strict weak ordering (STN-177, [alg.sorting]) (converted in 'sort_by', STN-201)
void sort_by(std::vector<int>& v) {
  std::function<bool(int, int)> f = at_most;
  std::sort(v.begin(), v.end(), f);
}

// rules: STN-201, STN-79
// expect: stone: assuming dispatch std::function::operator()
void each(std::vector<int>& v, const std::function<void(int&)>& g) { std::for_each(v.begin(), v.end(), g); }

// Called from a lambda, the dispatch shows.
// rules: STN-199, STN-79
// expect: stone: assuming dispatch std::function::operator()
void each_via_lambda(std::vector<int>& v, const std::function<void(int&)>& g) {
  std::for_each(v.begin(), v.end(), [&g](int& x) { g(x); });
}
