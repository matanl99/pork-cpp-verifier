// STN-35: a std::ranges::iota_view of integers in a variable is a value.
// Its constructors, size, empty and the view_interface members front, back,
// operator bool and operator[] give numbers and change nothing. They are
// trusted for that view only.
// std-trust: builtin
#include <cassert>
#include <ranges>
#include <vector>

// rules: STN-35
// expect: stone: assuming std::ranges::iota_view::iota_view, std::ranges::view_interface::front
bool starts_at_one() {
  auto i = std::ranges::iota_view(1, 5);
  return i.front() == 1;
}

// rules: STN-35
// expect: stone: assuming std::ranges::iota_view::empty, std::ranges::iota_view::iota_view, std::ranges::view_interface::front
void checked_front() {
  auto i = std::ranges::iota_view(1, 5);
  assert(not i.empty() and i.front() == 1);
}

// Several reads in one expression: each gives a number.
// rules: STN-35
// expect: stone: assuming std::ranges::iota_view::iota_view, std::ranges::iota_view::size, std::ranges::view_interface::back, std::ranges::view_interface::operator[]
int ends_and_middle(int a, int b) {
  std::ranges::iota_view<int, int> v(a, b);
  return static_cast<int>(v.size()) + v[0] + v.back();
}

// rules: STN-35
// expect: stone: assuming std::ranges::iota_view::iota_view, std::ranges::iota_view::size, std::ranges::view_interface::operator bool
bool non_empty_long() {
  std::ranges::iota_view<long, long> v(0, 3);
  return static_cast<bool>(v) && v.size() == 3;
}

// rules: STN-35
// expect: stone: assuming std::ranges::iota_view::empty, std::ranges::iota_view::iota_view
int copied_view(unsigned n) {
  std::ranges::iota_view<unsigned, unsigned> v(0u, n);
  auto w = v;
  return w.empty() ? 0 : 1;
}

// No bound: B is std::unreachable_sentinel_t, and the view is never empty.
// rules: STN-35
// expect: stone: assuming std::ranges::iota_view::empty, std::ranges::iota_view::iota_view, std::ranges::view_interface::front
void unbounded() {
  auto i = std::ranges::iota_view(4);
  assert(!i.empty() && i.front() == 4);
}

// An iota_view over iterators: its elements are positions in w.
// rules: STN-35
// expect: not-stone: of a std::ranges::iota_view over a type other than an integer
int over_iterators(const std::vector<int>& w) {
  auto v = std::ranges::iota_view(w.begin(), w.end());
  return v.empty() ? 0 : *v.front();
}

// front() of a ref_view is a reference into the vector: not this rule.
// rules: STN-35
// expect: not-stone: std::ranges::ref_view<std::vector<int>> is not a trusted type
int ref_view_front(std::vector<int>& w) {
  std::ranges::ref_view r(w);
  int& x = r.front();
  w.push_back(1);
  return x;
}

// views::iota in a variable stays rejected (only in a range-for or as an
// argument).
// rules: STN-35
// expect: not-stone: calls 'std::ranges::views::_Iota::operator()
int iota_variable(int n) {
  auto v = std::views::iota(0, n);
  return v.empty() ? 0 : v.back();
}

// begin() of an iota_view in a variable stays rejected.
// rules: STN-35
// expect: not-stone: std::ranges::iota_view
int by_hand(int n) {
  std::ranges::iota_view<int, int> v(0, n);
  return v.begin() == v.end() ? 0 : 1;
}
