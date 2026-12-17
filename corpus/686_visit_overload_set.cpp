// std::visit with an overload set of lambdas (STN-40): every call operator
// of every lambda is taken as a call with the variant. The lambdas capture
// nothing by reference and return no reference.

#include <string>
#include <variant>
#include <vector>

template <class... F> struct Overloaded : F... { using F::operator()...; };

struct Circle { double r; };
struct Rect { double w; double h; };
using Shape = std::variant<Circle, Rect>;

// rules: STN-40
// expect: stone: assuming std::visit, type std::variant
double area(const Shape& s) {
  return std::visit(Overloaded{[](const Circle& c) { return 3.0 * c.r * c.r; },
                               [](const Rect& r) { return r.w * r.h; }},
                    s);
}

// A generic lambda as the fallback: only its instance for std::string is
// defined and checked.
// rules: STN-40
// expect: stone: assuming std::visit, type std::allocator, type std::basic_string, type std::variant
int kind(const std::variant<int, double, std::string>& v) {
  return std::visit(Overloaded{[](int) { return 1; }, [](double) { return 2; }, [](const auto&) { return 3; }}, v);
}

// Captures by copy are values.
// rules: STN-40
// expect: stone: assuming std::visit, type std::variant
int offset(const std::variant<int, double>& v, int k) {
  return std::visit(Overloaded{[k](int i) { return i + k; }, [k](double d) { return static_cast<int>(d) + k; }}, v);
}

// The lambdas write the alternative they are given.
// rules: STN-40
// expect: stone: assuming std::vector::push_back, std::visit, type std::allocator, type std::variant, type std::vector
void grow(std::variant<int, std::vector<int>>& v) {
  std::visit(Overloaded{[](int& i) { ++i; }, [](std::vector<int>& w) { w.push_back(1); }}, v);
}

// The call writes the variant: a loan into it does not survive.
// rules: STN-40, STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*][*]' and is used later
int grow_while_borrowed(std::variant<int, std::vector<int>>& v) {
  auto& w = std::get<std::vector<int>>(v);
  if (w.empty()) return 0;
  int& r = w[0];
  std::visit(Overloaded{[](int& i) { ++i; }, [](std::vector<int>& x) { x.push_back(1); }}, v);
  return r;
}

// Each lambda body is checked.
// rules: STN-40
// expect: not-stone: loans: lambda at line 61: dereferences 'p', which may be null
int bad_body(const std::variant<int, double>& v) {
  return std::visit(Overloaded{[](int i) { return i + 1; },
                               [](double d) {
                                 const int* p = nullptr;
                                 return *p + static_cast<int>(d);
                               }},
                    v);
}

// A capture by reference is rejected.
// rules: STN-40
// expect: not-stone: lambda in an overload set for std::visit captures by reference
int count_kind(const Shape& s) {
  int n = 0;
  std::visit(Overloaded{[&n](const Circle&) { n = 1; }, [&n](const Rect&) { n = 2; }}, s);
  return n;
}

// A lambda that returns a reference is rejected.
// rules: STN-40
// expect: not-stone
const double& first_length(const Shape& s) {
  return std::visit(Overloaded{[](const Circle& c) -> const double& { return c.r; },
                               [](const Rect& r) -> const double& { return r.w; }},
                    s);
}

// A class with an own operator() is not an overload set of lambdas.
template <class... F> struct WithOwn : F... {
  using F::operator()...;
  // rules: STN-40
  // expect: stone
  int operator()(double) const { return 7; }
};

// rules: STN-40
// expect: not-stone: std::visit needs a lambda or an overload set of lambdas
int with_own(const std::variant<int, double>& v) {
  return std::visit(WithOwn{[](int) { return 1; }}, v);
}

// A named overload set is not written in the call.
// rules: STN-40
// expect: not-stone: std::visit needs a lambda or an overload set of lambdas
int named(const std::variant<int, double>& v) {
  auto ov = Overloaded{[](int) { return 1; }, [](double) { return 2; }};
  return std::visit(ov, v);
}
