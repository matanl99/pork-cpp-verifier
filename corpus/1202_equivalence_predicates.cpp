// std-trust: builtin
// STN-177, [alg.unique], [alg.is.permutation], [list.ops]: the predicate
// of std::unique, unique_copy, is_permutation and list::unique shall be an
// equivalence relation. A form that is never one is rejected; another
// predicate of the program is named as an assumption.
#include <algorithm>
#include <forward_list>
#include <functional>
#include <iterator>
#include <list>
#include <vector>

// rules: STN-1
// expect: stone
bool less_than(int a, int b) { return a < b; }
// rules: STN-1
// expect: stone
bool same(int a, int b) { return a == b; }
// rules: STN-1
// expect: stone
bool same_tens(int a, int b) { return a / 10 == b / 10; }

// rules: STN-177
// expect: stone: assuming equivalence relation 'same'
int unique_by_function(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), same);
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: stone: assuming equivalence relation 'same_tens'
int unique_by_tens(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), same_tens);
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: stone: assuming equivalence relation 'lambda at line
int unique_by_lambda(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), [](int a, int b) { return a == b; });
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: unique_by_less: not-stone: calls std::unique with the predicate 'less_than' (a < b), which is not an equivalence relation (STN-177, [alg.unique])
int unique_by_less(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), less_than);
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: unique_by_less_lambda: not-stone: calls std::unique with the predicate a lambda (a < b), which is not an equivalence relation
int unique_by_less_lambda(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), [](int a, int b) { return a < b; });
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: unique_by_std_less: not-stone: calls std::unique with the predicate std::less<>, which is not an equivalence relation
int unique_by_std_less(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), std::less<>{});
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: ranges_unique_differs: not-stone: calls std::ranges::unique with the predicate a lambda (b != a, that is a != b), which is not an equivalence relation
int ranges_unique_differs(std::vector<int>& v) {
  auto r = std::ranges::unique(v, [](int a, int b) { return b != a; });
  return static_cast<int>(r.begin() - v.begin());
}

// rules: STN-177
// expect: copy_by_less: not-stone: calls std::unique_copy with the predicate 'less_than' (a < b), which is not an equivalence relation
int copy_by_less(const std::vector<int>& v, std::vector<int>& out) {
  std::unique_copy(v.begin(), v.end(), std::back_inserter(out), less_than);
  return 0;
}

// rules: STN-177
// expect: stone: assuming equivalence relation 'same'
bool permutation_by_function(const std::vector<int>& a, const std::vector<int>& b) {
  return std::is_permutation(a.begin(), a.end(), b.begin(), b.end(), same);
}

// rules: STN-177
// expect: permutation_by_less: not-stone: calls std::is_permutation with the predicate 'less_than' (a < b), which is not an equivalence relation (STN-177, [alg.is.permutation])
bool permutation_by_less(const std::vector<int>& a, const std::vector<int>& b) {
  return std::is_permutation(a.begin(), a.end(), b.begin(), b.end(), less_than);
}

// rules: STN-177
// expect: ranges_permutation_greater: not-stone: calls std::ranges::is_permutation with the predicate std::greater<int>, which is not an equivalence relation
bool ranges_permutation_greater(const std::vector<int>& a, const std::vector<int>& b) {
  return std::ranges::is_permutation(a, b, std::greater<int>{});
}

// rules: STN-177
// expect: stone: assuming equivalence relation 'same'
int list_unique_by_function(std::list<int>& l) {
  l.unique(same);
  return 0;
}

// rules: STN-177
// expect: list_unique_by_less: not-stone: calls std::list::unique with the predicate 'less_than' (a < b), which is not an equivalence relation (STN-177, [list.ops])
int list_unique_by_less(std::list<int>& l) {
  l.unique(less_than);
  return 0;
}

// rules: STN-177
// expect: forward_list_never: not-stone: calls std::forward_list::unique with the predicate a lambda (always false), which is not an equivalence relation
int forward_list_never(std::forward_list<int>& l) {
  l.unique([](int, int) { return false; });
  return 0;
}

// rules: STN-1
// expect: stone
bool at_most(int a, int b) { return a <= b; }
// rules: STN-1
// expect: stone
bool not_same(int a, int b) { return !(a == b); }
// rules: STN-1
// expect: stone
bool not_differs(int a, int b) { return !(a != b); }

// <= is reflexive but not symmetric.
// rules: STN-177
// expect: unique_by_at_most: not-stone: calls std::unique with the predicate 'at_most' (a <= b), which is not an equivalence relation
int unique_by_at_most(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), at_most);
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: unique_by_not_same: not-stone: calls std::unique with the predicate 'not_same' (!(a == b), that is a != b), which is not an equivalence relation
int unique_by_not_same(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), not_same);
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: unique_by_reversed_at_least: not-stone: calls std::unique with the predicate a lambda (b >= a, that is a <= b), which is not an equivalence relation
int unique_by_reversed_at_least(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), [](int a, int b) { return b >= a; });
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: unique_by_less_equal: not-stone: calls std::unique with the predicate std::less_equal<>, which is not an equivalence relation
int unique_by_less_equal(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), std::less_equal<>{});
  return static_cast<int>(e - v.begin());
}

// !(a != b) is a == b: assumed.
// rules: STN-177
// expect: stone: assuming equivalence relation 'not_differs'
int unique_by_not_differs(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), not_differs);
  return static_cast<int>(e - v.begin());
}

// std::equal_to and no predicate give no assumption.
// rules: STN-177
// expect: unique_by_equal_to: stone: assuming std::unique, std::vector::begin
int unique_by_equal_to(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), std::equal_to<>{});
  return static_cast<int>(e - v.begin());
}
