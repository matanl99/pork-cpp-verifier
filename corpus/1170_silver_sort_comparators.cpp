// pork-args: --silver
// std-trust: builtin
//
// SLV-203: std::sort and std::stable_sort with a lambda or a function of
// the program call it as the program's function, and check on the
// elements sorted that it is a strict weak ordering.
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

struct Item {
  int key;
  int tag;
};

// rules: SLV-110
// expect: silver
bool descending(int a, int b) { return a > b; }

// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::sort, strict weak order 'lambda at line 24'
int lambda_descending(std::array<int, 4> a) {
  std::sort(a.begin(), a.end(), [](int x, int y) { return x > y; });
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (a[0] >= a[1] && a[1] >= a[2] && a[2] >= a[3] ? 1 : 0);
}

// rules: SLV-203
// expect: stone: not silver (error): division by zero
int lambda_ascending_bad(std::array<int, 4> a) {
  std::sort(a.begin(), a.end(), [](int x, int y) { return x > y; });
  return 10 / (a[0] <= a[3] ? 1 : 0);
}

// rules: SLV-203
// expect: silver: assuming std::sort, std::vector size <= 16
int function_by_name(std::vector<int> v) {
  if (v.size() > 4) return 0;
  std::sort(v.begin(), v.end(), descending);
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return v.size() >= 2 ? 10 / (v[0] >= v[1] ? 1 : 0) : 0;
}

// rules: SLV-203
// expect: silver: assuming std::sort, strict weak order 'lambda at line 49'
int c_array() {
  int a[3] = {2, 3, 1};
  std::sort(a, a + 3, [](int x, int y) { return x > y; });
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (a[0] == 3 && a[1] == 2 && a[2] == 1 ? 1 : 0);
}

// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::sort, strict weak order 'lambda at line 57'
int generic_lambda(std::array<int, 3> a) {
  std::sort(a.begin(), a.end(), [](auto x, auto y) { return x < y; });
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (a[0] <= a[2] ? 1 : 0);
}

// A capture by value.
// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::sort, strict weak order 'lambda at line 66'
int captured_bound(std::array<int, 3> a, int m) {
  std::sort(a.begin(), a.end(), [m](int x, int y) { return (x > m) < (y > m); });
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (a[0] <= m || a[2] > m ? 1 : 0);
}

// Class elements, by a field, through const references.
// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::sort, strict weak order 'lambda at line 75'
int items_by_key(std::array<Item, 3> a) {
  std::sort(a.begin(), a.end(), [](const Item& x, const Item& y) { return x.key < y.key; });
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return 10 / (a[0].key <= a[1].key && a[1].key <= a[2].key ? 1 : 0);
}

// rules: SLV-203
// expect: silver: assuming std::sort, std::vector size <= 16
int vector_items(std::vector<Item> v) {
  if (v.size() > 4) return 0;
  std::sort(v.begin(), v.end(), [](const Item& x, const Item& y) { return x.key > y.key; });
  // analyzer: core.DivideZero: CSA does not model std::sort; Silver proves the divisor is 1
  return v.size() >= 2 ? 10 / (v[0].key >= v[1].key ? 1 : 0) : 0;
}

// std::sort is not stable: equal keys may come out in either order.
// rules: SLV-203
// expect: stone: not silver (error): division by zero
int unstable_bad() {
  std::array<Item, 2> a{{{1, 1}, {1, 2}}};
  std::sort(a.begin(), a.end(), [](const Item& x, const Item& y) { return x.key < y.key; });
  return 10 / (a[0].tag == 1 ? 1 : 0);
}

// rules: SLV-203
// expect: stone: not silver (error): division by zero
int unstable_other_bad() {
  std::array<Item, 2> a{{{1, 1}, {1, 2}}};
  std::sort(a.begin(), a.end(), [](const Item& x, const Item& y) { return x.key < y.key; });
  return 10 / (a[0].tag == 2 ? 1 : 0);
}

// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::stable_sort
int stable_keeps_order() {
  std::array<Item, 2> a{{{1, 1}, {1, 2}}};
  std::stable_sort(a.begin(), a.end(), [](const Item& x, const Item& y) { return x.key < y.key; });
  // analyzer: core.DivideZero: CSA does not model std::stable_sort; Silver proves the divisor is 1
  return 10 / (a[0].tag == 1 ? 1 : 0);
}

// A comparator with a projection.
// rules: SLV-203
// expect: silver: assuming std::array::operator[], std::ranges::sort
int ranges_projected(std::array<Item, 3> a) {
  std::ranges::sort(a, [](int x, int y) { return x > y; }, &Item::key);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0].key >= a[2].key ? 1 : 0);
}

// Not a strict weak ordering on some values: incomparability is not
// transitive for x % 3 < y.
// rules: SLV-203
// expect: stone: not silver (error): precondition of 'std::sort': the comparator is a strict weak ordering ([alg.sorting])
int not_an_ordering_bad(std::array<int, 3> a) {
  std::sort(a.begin(), a.end(), [](int x, int y) { return x % 3 < y; });
  return 0;
}

// The comparator's own errors are findings.
// rules: SLV-203
// expect: stone: not silver (error)
int overflow_bad(std::array<int, 2> a) {
  std::sort(a.begin(), a.end(), [](int x, int y) { return x - y < 0; });
  return 0;
}

[[clang::annotate("pork::trusted")]] double read_sensor();

// A NaN among the elements: x < y is no strict weak ordering on them.
// rules: SLV-203
// expect: stone: not silver (error): precondition of 'std::sort': the comparator is a strict weak ordering ([alg.sorting])
int nan_bad() {
  std::array<double, 3> a{1.0, read_sensor(), 2.0};
  std::sort(a.begin(), a.end(), [](double x, double y) { return x < y; });
  return 0;
}

// rules: SLV-203
// expect: silver: assuming std::array::begin, std::array::end, std::array::operator[], std::isnan, std::sort
int nan_excluded() {
  std::array<double, 3> a{1.0, read_sensor(), 2.0};
  if (std::isnan(a[1])) return 0;
  std::sort(a.begin(), a.end(), [](double x, double y) { return x < y; });
  return 10 / (a[0] <= a[2] ? 1 : 0);
}

// rules: SLV-203
// expect: stone: not silver (not supported yet): Silver does not handle std::sort with a lambda that captures by reference
int by_reference(std::array<int, 3> a) {
  int m = 1;
  std::sort(a.begin(), a.end(), [&m](int x, int y) { return x + m < y + m; });
  return 0;
}
