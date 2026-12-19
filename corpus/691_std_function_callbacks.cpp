// STN-200: a lambda that captures by reference, converted to a temporary
// std::function for a parameter of the program's own function: a callback.
// It lives for the call, its captures are arguments of the call, and no
// function along its way may keep it. Each rejected case has a signature
// of its own: a call dispatches to every conversion of its signature
// (STN-199).
// std-trust: builtin
#include <functional>
#include <vector>

// --- accepted: std::function<void(int)> ----------------------------------

// rules: STN-200
// expect: stone: assuming dispatch std::function::operator()
void for_each_value(const std::vector<int>& v, const std::function<void(int)>& visit) {
  for (int x : v) visit(x);
}

// The callback handed on: for_each_value keeps it no more than this does.
// rules: STN-200
// expect: stone: assuming dispatch std::function::operator()
void for_each_twice(const std::vector<int>& v, const std::function<void(int)>& visit) {
  for_each_value(v, visit);
  if (visit) for_each_value(v, visit);
}

// rules: STN-200
// expect: stone: assuming dispatch std::function::operator()
int total(const std::vector<int>& v) {
  int sum = 0;
  for_each_value(v, [&sum](int x) { sum += x; });
  return sum;
}

// rules: STN-200
// expect: stone: assuming dispatch std::function::operator()
int total_twice(const std::vector<int>& v) {
  int sum = 0;
  for_each_twice(v, [&sum](int x) { sum += x; });
  return sum;
}

// --- rejected: kept beyond the call --------------------------------------

struct Kept {
  std::function<void(long)> f;
};

// Keeping it is fine for a std::function that holds no loans (STN-199).
// rules: STN-199
// expect: stone: assuming std::function
Kept keep(const std::function<void(long)>& f) { return Kept{f}; }

// rules: STN-200
// expect: stone: assuming std::function
Kept keep_through(const std::function<void(long)>& f) { return keep(f); }

// rules: STN-200
// expect: not-stone: gives 'keep' a std::function that borrows, and it keeps parameter 1 beyond the call (STN-200)
void keeps_callback() {
  long n = 0;
  Kept k = keep([&n](long x) { n += x; });
}

// rules: STN-200
// expect: not-stone: gives 'keep_through' a std::function that borrows, and it keeps parameter 1 beyond the call (STN-200)
void keeps_callback_further() {
  long n = 0;
  Kept k = keep_through([&n](long x) { n += x; });
}

void declared(const std::function<void(short)>& f);

// rules: STN-200
// expect: not-stone: gives 'declared' a std::function that borrows, and its body is not analysed: it may keep it (STN-200)
void to_declared() {
  short n = 0;
  declared([&n](short x) { n = static_cast<short>(n + x); });
}

// --- rejected: the callback writes what the call is given ----------------

// rules: STN-200
// expect: not-stone: dispatches to non-stone 'grows_while_walking'
void bump_each(std::vector<char>& v, const std::function<void(char)>& visit) {
  for (char& c : v) {
    c = static_cast<char>(c + 1);
    visit(c);
  }
}

// rules: STN-200, STN-154
// expect: not-stone: lambda argument writes 'v', captured by reference
void grows_while_walking(std::vector<char>& v) {
  bump_each(v, [&v](char c) { v.push_back(c); });
}

// --- constructors --------------------------------------------------------

// A constructor that only calls the callback does not keep it.
struct Runner {
  int runs = 0;
  // rules: STN-200
  // expect: stone: assuming dispatch std::function::operator()
  explicit Runner(const std::function<void(unsigned)>& f) {
    f(1);
    runs = 1;
  }
};

// rules: STN-200
// expect: stone: assuming dispatch std::function::operator()
unsigned run_once() {
  unsigned n = 0;
  Runner r([&n](unsigned x) { n += x; });
  return n + static_cast<unsigned>(r.runs);
}

// A constructor keeps it when a member initializer copies it: returned,
// the object would call a lambda whose captures are gone.
struct Holder {
  std::function<void(unsigned long)> f;
  // rules: STN-199
  // expect: stone: assuming std::function
  explicit Holder(const std::function<void(unsigned long)>& g) : f(g) {}
};

// rules: STN-200
// expect: not-stone: gives 'Holder::Holder' a std::function that borrows, and it keeps parameter 1 beyond the call (STN-200)
Holder make_holder() {
  unsigned long n = 0;
  Holder h([&n](unsigned long x) { n += x; });
  return h;
}
