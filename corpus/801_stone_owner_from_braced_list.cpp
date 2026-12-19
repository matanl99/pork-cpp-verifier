// STN-160, STN-62: a std container built from a braced list written in
// place copies the elements: it borrows what they borrow, not the list's
// temporary array. Its pointer elements are known non-null when every
// element of the list is.
// std-trust: builtin

#include <deque>
#include <list>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// ---- allowed

// rules: STN-160, STN-62
// expect: stone: assuming
int sum_listed(const int& x, const int& y) {
  std::vector<const int*> v{&x, &y};
  return *v[0] + *v[1];
}
// rules: STN-160, STN-62
// expect: stone: assuming
int tested_first(const int* p) {
  if (p == nullptr) return 0;
  std::vector<const int*> v{p};
  return *v[0];
}
// rules: STN-160, STN-62
// expect: stone: assuming
std::vector<const int*> addresses_of(const int& x, const int& y) {
  std::vector<const int*> v{&x, &y};
  return v;
}
// rules: STN-160, STN-62
// expect: stone: assuming
int front_of_deque(const int& x) {
  std::deque<const int*> v{&x};
  return *v[0];
}
// rules: STN-160, STN-62
// expect: stone: assuming
int front_of_list(const int& x) {
  std::list<const int*> v{&x};
  return *v.front();
}
// rules: STN-160, STN-62
// expect: stone: assuming
int count_in_set(const int& x, const int& y) {
  std::set<const int*> v{&x, &y};
  return static_cast<int>(v.size());
}
// rules: STN-160, STN-62
// expect: stone: assuming
int views_of_parameter(const std::string& s) {
  std::vector<std::string_view> v{s, s};
  return static_cast<int>(v[1].size());
}

// ---- rejected

// rules: STN-160
// expect: not-stone: loans: dereferences a pointer, which may be null
int listed_null(const int& x) {
  std::vector<const int*> v{&x, nullptr};
  return *v[1];
}
// rules: STN-160
// expect: not-stone: loans: dereferences a pointer, which may be null
int untested(const int* p) {
  std::vector<const int*> v{p};
  return *v[0];
}
// rules: STN-160, STN-62
// expect: not-stone: loans: returns a loan of 'z', which does not outlive the function
std::vector<const int*> address_of_local() {
  int z = 1;
  std::vector<const int*> v{&z};
  return v;
}
// rules: STN-160, STN-62
// expect: not-stone: loans: changes 'src' while 'v' borrows 'src[*]' and is used later
int element_then_growth(std::vector<int>& src) {
  const int& e = src[0];
  std::vector<const int*> v{&e};
  src.push_back(1);
  return *v[0];
}
// rules: STN-160, STN-62
// expect: not-stone: loans: changes 'src' while 'vv' borrows 'src[*]' and is used later
int nested_then_growth(std::vector<int>& src) {
  const int& e = src[0];
  std::vector<std::vector<const int*>> vv{{&e}};
  src.push_back(1);
  return static_cast<int>(vv[0].size());
}
// rules: STN-160, STN-62
// expect: not-stone: loans: 'v' borrows a temporary that is destroyed at the end of the full-expression: 'std::string("ab")'
int view_of_temporary() {
  std::vector<std::string_view> v{std::string("ab")};
  return static_cast<int>(v[0].size());
}
// rules: STN-160, STN-62
// expect: not-stone: loans: changes 's' while 'v' borrows 's[*]' and is used later
int view_then_change() {
  std::string s = "ab";
  std::vector<std::string_view> v{s};
  s += "c";
  return static_cast<int>(v[0].size());
}
