// STN-10, STN-62: a call of a function of the program that returns a const
// reference may itself be returned. Which argument the result borrows comes
// from the loan model, which names an argument that does not outlive the call.
// std-trust: builtin

#include <algorithm>
#include <string>
#include <vector>

// rules: STN-10
// expect: stone
const int& same(const int& x) { return x; }
// rules: STN-10
// expect: stone
const int& left(const int& x, const int& y) { return x; }
// rules: STN-10
// expect: stone
const int& right(const int& x, const int& y) { return y; }
// rules: STN-10
// expect: stone
const int& either(const int& x, const int& y, bool c) { return c ? x : y; }

struct Point {
  int x;
  int y;
};
// rules: STN-10
// expect: stone
const int& x_of(const Point& p) { return p.x; }
// rules: STN-10
// expect: stone: assuming std::vector
const int& head(const std::vector<int>& v) { return v[0]; }
// rules: STN-10
// expect: stone: assuming type std::allocator, type std::basic_string, type std::char_traits
const std::string& same_text(const std::string& s) { return s; }

struct Ref {
  const int& r;
};
// rules: STN-10, STN-158
// expect: stone
const int& held(const Ref& h) { return h.r; }

// ---- allowed

// rules: STN-10, STN-62
// expect: stone
const int& forward(const int& x) { return same(x); }
// The result is x; y is a local of this function and is not borrowed.
// rules: STN-10, STN-62
// expect: stone
const int& first_of_two(const int& x) {
  // expect-warning: the initialisation of 'y' has no effect
  int y = 2;
  return left(x, y);
}
// rules: STN-10, STN-62
// expect: stone
const int& one_of_two(const int& x, const int& y, bool c) { return either(x, y, c); }
// rules: STN-10, STN-62
// expect: stone
const int& twice_forwarded(const int& x) { return same(same(x)); }
// rules: STN-10, STN-62
// expect: stone
const int& field_forwarded(const Point& p) { return x_of(p); }
// rules: STN-10, STN-62
// expect: stone: assuming std::vector
const int& element_forwarded(const std::vector<int>& v) { return head(v); }
// rules: STN-10, STN-62
// expect: stone: assuming type std::allocator, type std::basic_string, type std::char_traits
const std::string& text_forwarded(const std::string& s) { return same_text(s); }
// rules: STN-10, STN-158
// expect: stone
const int& held_forwarded(const Ref& h) { return held(h); }
// rules: STN-10, STN-158
// expect: stone
const int& held_param(const int& x) {
  Ref h{x};
  return held(h);
}

// rules: STN-10, STN-62
// expect: stone
const int& swap_down(const int& x, const int& y, int n) { return n == 0 ? x : swap_down(y, x, n - 1); }
// rules: STN-10, STN-62
// expect: stone
const int& both_through_recursion(const int& x, const int& y) { return swap_down(x, y, 3); }

// ---- rejected

// rules: STN-10, STN-62
// expect: not-stone: loans: returns a loan of 'y', which does not outlive the function
const int& second_of_two(const int& x) {
  int y = 2;
  return right(x, y);
}
// rules: STN-10, STN-62
// expect: not-stone: loans: returns a loan of 'y', which does not outlive the function
const int& maybe_local(const int& x, bool c) {
  int y = 1;
  return either(x, y, c);
}
// rules: STN-10, STN-62
// expect: not-stone: loans: returns a loan of 'z', which does not outlive the function
const int& local_twice() {
  int z = 1;
  return same(same(z));
}
// rules: STN-10, STN-62
// expect: not-stone: loans: returns a loan of 'a temporary', which does not outlive the function
const int& temporary_argument() { return same(3); }
// rules: STN-10, STN-62
// expect: not-stone: loans: returns a loan of 'a temporary', which does not outlive the function
const std::string& temporary_text() { return same_text(std::string("t")); }
// rules: STN-10, STN-62
// expect: not-stone: loans: returns a loan of 'v', which does not outlive the function
const int& by_value(int v) { return same(v); }
// rules: STN-10, STN-62
// expect: not-stone: loans: returns a loan of 'p.x', which does not outlive the function
const int& local_field() {
  Point p{1, 2};
  return x_of(p);
}
// rules: STN-10, STN-62
// expect: not-stone: loans: returns a loan of 'v[*]', which does not outlive the function
const int& local_element() {
  std::vector<int> v{1};
  return head(v);
}
// rules: STN-10, STN-158
// expect: not-stone: loans: returns a loan of 'z', which does not outlive the function
const int& held_local() {
  int z = 1;
  Ref h{z};
  return held(h);
}
// The local comes back through the recursion.
// rules: STN-10, STN-62
// expect: not-stone: loans: returns a loan of 'z', which does not outlive the function
const int& local_through_recursion(const int& x) {
  int z = 0;
  return swap_down(x, z, 1);
}

// Not a function of the program: std::min is trusted, its body is not checked.
// rules: STN-10
// expect: not-stone: returns a reference that is not a field of *this or a const& parameter
const int& smaller(const int& x, const int& y) { return std::min(x, y); }
// Only declared here: its returns are not checked.
const int& elsewhere(const int& x);
// rules: STN-10
// expect: not-stone: returns a reference that is not a field of *this or a const& parameter
const int& declared_only(const int& x) { return elsewhere(x); }
