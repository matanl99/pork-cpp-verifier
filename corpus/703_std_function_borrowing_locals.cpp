// STN-202: a local std::function initialised with a lambda that captures by
// reference. It can be called, tested, or given to a std::function parameter
// of the program's own function, where it is a callback (STN-200); any
// other use is rejected. Each rejected case has a signature of its own: a
// call dispatches to every conversion of its signature (STN-199).
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

// --- accepted: std::function<void(int)> ----------------------------------

// rules: STN-200
// expect: stone: assuming dispatch std::function::operator()
void for_each_value(const std::vector<int>& v, const std::function<void(int)>& visit) {
  for (int x : v) visit(x);
}

// rules: STN-200
// expect: stone: assuming dispatch std::function::operator()
void visit_one(std::function<void(int)> visit) { visit(1); }

// Called, tested, and given by reference and by value.
// rules: STN-202
// expect: stone: assuming dispatch std::function::operator()
int total(const std::vector<int>& v) {
  int sum = 0;
  std::function<void(int)> add = [&sum](int x) { sum += x; };
  for_each_value(v, add);
  visit_one(add);
  if (add) add(3);
  return sum;
}

// A call of the local is a call of its lambda: no dispatch.
// rules: STN-202
// expect: stone: assuming std::function
int twice(int start) {
  int sum = start;
  const std::function<void(int)> add = [&sum](int x) { sum += x; };
  add(1);
  sum *= 2;
  add(1);
  return sum;
}

// --- rejected: loans -----------------------------------------------------

// The lambda's captures are arguments of the call it is given to.
// rules: STN-200
// expect: not-stone: dispatches to non-stone 'writes_argument'
void apply_and_clear(const std::function<void(short)>& f, int& x) {
  f(1);
  x = 0;
}

// rules: STN-202
// expect: not-stone: lambda argument writes 'sum', captured by reference
int writes_argument() {
  int sum = 0;
  std::function<void(short)> add = [&sum](short x) { sum += x; };
  apply_and_clear(add, sum);
  return sum;
}

// rules: STN-202
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int dangles(std::vector<int> v) {
  std::function<void()> grow = [&v]() { v.push_back(1); };
  int& r = v[0];
  grow();
  return r;
}

// rules: STN-202
// expect: not-stone: loans: changes 'v' while the range-for iterator borrows 'v[*]' and is used later
int grows_in_loop(std::vector<int> v) {
  std::function<void()> grow = [&v]() { v.push_back(1); };
  for (int x : v)
    if (x == 0) grow();
  return 0;
}

// --- rejected: other uses ------------------------------------------------

// rules: STN-202
// expect: not-stone: std::function 'add' that captures by reference can only be called, tested or given to a std::function parameter of the program's own function (STN-202)
std::function<void(long)> returned() {
  long sum = 0;
  std::function<void(long)> add = [&sum](long x) { sum += x; };
  return add;
}

// rules: STN-202
// expect: not-stone: std::function 'add' that captures by reference can only be called, tested or given to a std::function parameter of the program's own function (STN-202)
long moved() {
  long sum = 0;
  std::function<void(long long)> add = [&sum](long long x) { sum += x; };
  std::function<void(long long)> other = std::move(add);
  other(1);
  return sum;
}

// rules: STN-202
// expect: not-stone: std::function 'add' that captures by reference can only be called, tested or given to a std::function parameter of the program's own function (STN-202)
int to_std(const std::vector<unsigned>& v) {
  unsigned sum = 0;
  std::function<void(unsigned)> add = [&sum](unsigned x) { sum += x; };
  std::for_each(v.begin(), v.end(), add);
  return static_cast<int>(sum);
}

// rules: STN-202
// expect: not-stone: lambda captures local reference 'add'
int captured() {
  int sum = 0;
  std::function<void(char)> add = [&sum](char x) { sum += x; };
  auto both = [&add](char x) {
    add(x);
    add(x);
  };
  both('a');
  return sum;
}

// --- rejected: kept beyond the call --------------------------------------

struct Kept {
  std::function<void(double)> f;
};

// Keeping it is fine for a std::function that holds no loans (STN-199).
// rules: STN-199
// expect: stone: assuming std::function
Kept keep(const std::function<void(double)>& f) { return Kept{f}; }

// rules: STN-202
// expect: not-stone: gives 'keep' a std::function that borrows, and it keeps parameter 1 beyond the call (STN-200)
double kept() {
  double sum = 0;
  std::function<void(double)> add = [&sum](double x) { sum += x; };
  Kept k = keep(add);
  (void)k;
  return sum;
}
