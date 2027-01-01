// STN-270, STN-271: with --allocation, each function of Stone or above says
// whether it or anything it calls may allocate, and names the first
// allocation, followed into callees.
// pork-args: --allocation
// std-trust: builtin
#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <pork/annotations.hpp>

// Reading a vector, by index and by a range-for, allocates nothing.
// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: nothing
int sum(const std::vector<int>& v) {
  int s = 0;
  for (int x : v) s += x;
  return s;
}

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: std::vector::push_back at
void fill(std::vector<int>& v, int n) {
  for (int i = 0; i < n; ++i) v.push_back(i);
}

// The callee's first allocation, with the function it is in.
// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::vector::push_back at
int caller(std::vector<int>& v) {
  fill(v, 3);
  return sum(v);
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
std::size_t length(std::string_view s) {
  return s.size();
}

// A copy the source does not write as a call is named as implicit.
// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::basic_string::basic_string(const std::basic_string<char> &) at
std::size_t copy_length(const std::string& s) {
  std::string t = s;
  return t.size();
}

// A listed function that may throw allocates its exception.
// rules: STN-271
// expect: stone: assuming
// expect-allocates: std::vector::at (may throw)
int first_checked(const std::vector<int>& v) {
  return v.at(0);
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
int first_or_zero(const std::vector<int>& v) {
  return v.empty() ? 0 : v[0];
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
int value_or_zero(const std::optional<int>& o) {
  return o ? *o : 0;
}

// A recursion that allocates nothing allocates nothing.
// rules: STN-270
// expect: stone
// expect-allocates: nothing
int factorial(int n) {
  return n <= 1 ? 1 : n * factorial(n - 1);
}

// clear destroys the strings; their destructor is listed.
// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
int clear_strings(std::vector<std::string>& v) {
  v.clear();
  return 0;
}

// rules: STN-270
// expect: stone: assuming
// expect-allocates: throw at
int checked(int x) {
  if (x < 0) throw std::out_of_range("negative");
  return x;
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
int smaller(int a, int b) {
  return std::min(a, b);
}

// std::min compares the strings: operations on a std class that is not
// listed allocate (STN-271 `elements`).
// rules: STN-271
// expect: stone: assuming
// expect-allocates: std::basic_string (operations on its values) at
std::size_t shorter(const std::string& a, const std::string& b) {
  return std::min(a, b).size();
}

// --- Destructors are followed --------------------------------------------

struct Logger {
  int n = 0;
  // rules: STN-270
  // expect: stone: assuming
  // expect-allocates: std::vector::push_back at
  ~Logger() {
    std::vector<int> v;
    v.push_back(n);
  }
};

struct Plain {
  int n = 0;
};

// rules: STN-270
// expect: stone: assuming
// expect-allocates: (in Logger::~Logger)
int with_logger(int x) {
  Logger l;
  l.n = x;
  return x;
}

// rules: STN-270
// expect: stone
// expect-allocates: nothing
int with_plain(int x) {
  Plain p;
  p.n += x;
  return p.n;
}

// Destroying the elements runs Logger's destructor.
// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: (in Logger::~Logger)
int clear_loggers(std::vector<Logger>& v) {
  v.clear();
  return 0;
}

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: (in Logger::~Logger)
int reset_box(std::unique_ptr<Logger>& b) {
  b.reset();
  return 0;
}

// The implicit copy constructor copies the string.
struct Named {
  std::string name;
  int id = 0;
};

// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::basic_string::basic_string(const std::basic_string<char> &) at
int copy_named(const Named& a) {
  Named b = a;
  return b.id;
}

// --- Indirect calls -------------------------------------------------------

struct Shape {
  virtual ~Shape() = default;
  virtual int area() const = 0;
};

// An implementation outside the run may allocate.
// rules: STN-270
// expect: stone: assuming
// expect-allocates: dispatch Shape::area at
int area_of(const Shape& s) {
  return s.area();
}

namespace {
// A class with internal linkage: every override is in this unit.
struct Inner {
  // rules: STN-270
  // expect: stone
  // expect-allocates: nothing
  virtual ~Inner() = default;
  // rules: STN-270
  // expect: stone
  // expect-allocates: nothing
  virtual int get() const { return 1; }
};
struct Quiet : Inner {
  // rules: STN-270
  // expect: stone
  // expect-allocates: nothing
  int get() const override { return 2; }
};
struct Loud : Inner {
  // rules: STN-270
  // expect: stone: assuming
  // expect-allocates: std::basic_string::basic_string at
  int get() const override {
    std::string s(16, 'x');
    return static_cast<int>(s.size());
  }
};
// rules: STN-270
// expect: stone: assuming
// expect-allocates: (in (anonymous namespace)::Loud::get)
int inner_get(const Inner& i) {
  return i.get();
}
}  // namespace

// A pointer whose targets are not known.
// rules: STN-270
// expect: stone: requires
// expect-allocates: a call through a pointer at
int via_pointer(int (*f)(int), int x) {
  return f(x);
}

namespace {
// rules: STN-270
// expect: stone
// expect-allocates: nothing
int twice(int x) {
  return 2 * x;
}
// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::vector::push_back at
std::size_t grown(int x) {
  std::vector<int> v;
  v.push_back(x);
  return v.size();
}
// A parameter whose targets the unit knows (STN-223) follows each one.
// rules: STN-270
// expect: stone
// expect-allocates: nothing
int apply(int (*op)(int), int x) {
  return op(x);
}
// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::vector::push_back at
std::size_t apply_size(std::size_t (*op)(int), int x) {
  return op(x);
}
}  // namespace

// rules: STN-270
// expect: stone
// expect-allocates: nothing
int doubled(int x) {
  return apply(twice, x);
}

// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::vector::push_back at
std::size_t grown_size(int x) {
  return apply_size(grown, x);
}

// A lambda's body is part of the function that writes it.
// rules: STN-270
// expect: stone
// expect-allocates: nothing
int plus_one(int x) {
  auto f = [](int y) { return y + 1; };
  return f(x);
}

// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::basic_string::basic_string at
int plus_length(int x) {
  auto f = [](int y) {
    std::string s(10, 'a');
    return y + static_cast<int>(s.size());
  };
  return f(x);
}

// --- Trusted functions ----------------------------------------------------

PORK_TRUSTED int outside(int x);
PORK_TRUSTED PORK_NO_ALLOC int outside_quiet(int x);

// rules: STN-270
// expect: stone: assuming
// expect-allocates: outside (trusted) at
int call_outside(int x) {
  return outside(x);
}

// The mark on a trusted function is believed (STN-272).
// rules: STN-272
// expect: stone: assuming
// expect-allocates: nothing (assuming no allocation in outside_quiet)
int call_outside_quiet(int x) {
  return outside_quiet(x);
}

// --- Default arguments ----------------------------------------------------

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
std::size_t name_length(const std::string& s) {
  return s.size();
}

// The default argument's std::string is built in the caller.
// rules: STN-270
// expect: stone: assuming
// expect-allocates: nothing
std::size_t explicit_argument(const std::string& s) {
  return name_length(s);
}

// rules: STN-270
// expect: stone: assuming
// expect-allocates: nothing
std::size_t with_default(const std::string& s = "default name") {
  return s.size();
}

// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::basic_string::basic_string(const char *, const std::allocator<char> &) at
std::size_t default_argument() {
  return with_default();
}

// --- PORK_NO_ALLOC (STN-272) ----------------------------------------------

// A marked function that allocates nothing passes.
// rules: STN-272
// expect: stone: assuming
// expect-allocates: nothing
PORK_NO_ALLOC int marked_sum(const std::vector<int>& v) {
  return sum(v);
}

// A believed mark on a trusted callee is named as an assumption.
// rules: STN-272
// expect: stone: assuming
// expect-allocates: nothing (assuming no allocation in outside_quiet)
PORK_NO_ALLOC int marked_quiet(int x) {
  return outside_quiet(x);
}

// rules: STN-272
// expect: stone: assuming
// expect-allocates: std::vector::push_back at
// expect-violation
PORK_NO_ALLOC int marked_caller(std::vector<int>& v) {
  return caller(v);
}

int calls_made = 0;

// rules: STN-272
// expect: not-stone
// expect-violation
PORK_NO_ALLOC int marked_not_stone() {
  return ++calls_made;
}

// --- Contracts ----------------------------------------------------------------

// Pork's contract macros expand to nothing in a build: they allocate nothing.
// rules: STN-270
// expect: stone
// expect-allocates: nothing
int halved(int x) {
  PORK_PRE(x >= 0);
  PORK_POST(int r, r <= x);
  return x / 2;
}

// std::array's copy assignment is written by the compiler: it copies the
// elements.
// rules: STN-270
// expect: stone: assuming
// expect-allocates: nothing
int copy_array(std::array<int, 4>& to, const std::array<int, 4>& from) {
  to = from;
  return to[0];
}

// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::basic_string::operator= at
int copy_names(std::array<std::string, 2>& to, const std::array<std::string, 2>& from) {
  to = from;
  return 0;
}

// --- Unevaluated operands ---------------------------------------------------

// The operand of sizeof or noexcept is not evaluated (STN-18, STN-176): it
// constructs nothing.
// rules: STN-270, STN-272
// expect: stone
// expect-allocates: nothing
PORK_NO_ALLOC std::size_t size_of_string() {
  return sizeof(std::string("abc"));
}

// rules: STN-270, STN-272
// expect: stone
// expect-allocates: nothing
PORK_NO_ALLOC std::size_t size_of_string_type() {
  return sizeof(std::string);
}

// rules: STN-270, STN-272
// expect: stone
// expect-allocates: nothing
PORK_NO_ALLOC bool constructs_without_throwing() {
  return noexcept(std::string("abc"));
}

// The same construction, evaluated, allocates.
// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::basic_string::basic_string at
std::size_t length_of_string() {
  return std::string("abc").size();
}

// A generic lambda's body is looked at as a template too, where the operand
// of a delete-expression has a type-dependent type: its destructor is not
// known. The delete makes the function not-stone (STN-106), so it gets no
// answer; pork says so without failing.
struct Counted {
  int id;
};
// rules: STN-106, STN-270
// expect: not-stone: in lambda 'del': delete-expression outside the destructor of an owning field
int deletes_through_a_generic_lambda() {
  auto del = [](auto p) { delete p; };
  del(new Counted{1});
  return 0;
}
